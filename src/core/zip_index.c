#include "core/zip_index.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HEADER "luwii zip index 1\n"

struct zip {
	char *name;
	uint64_t size;
	int64_t time;
	struct lw_zip_kinds kinds;
	bool seen;
};

struct lw_zip_index {
	struct zip *zips;
	size_t count, room;
	size_t *slots; /* open addressing: index + 1 into zips, 0 for empty */
	size_t slot_count; /* a power of two, over twice room */
	bool changed;
};

static uint32_t hash(const char *s)
{
	uint32_t h = 2166136261u; /* FNV-1a */

	for (; *s; s++)
		h = (h ^ (unsigned char)*s) * 16777619u;
	return h;
}

/* The slot holding name, or the empty one where it would go. */
static size_t slot_of(const struct lw_zip_index *ix, const char *name)
{
	size_t mask = ix->slot_count - 1, i = hash(name) & mask;

	while (ix->slots[i] && strcmp(ix->zips[ix->slots[i] - 1].name, name) != 0)
		i = (i + 1) & mask;
	return i;
}

static bool grow(struct lw_zip_index *ix)
{
	size_t room = ix->room ? ix->room * 2 : 64, slot_count = 1, i;
	struct zip *zips;
	size_t *slots;

	if (room > LW_ZIP_INDEX_MAX)
		room = LW_ZIP_INDEX_MAX;
	if (room <= ix->count)
		return false;
	while (slot_count < room * 2 + 1)
		slot_count *= 2;
	zips = realloc(ix->zips, room * sizeof *zips);
	if (!zips)
		return false;
	ix->zips = zips;
	slots = calloc(slot_count, sizeof *slots);
	if (!slots)
		return false;
	free(ix->slots);
	ix->slots = slots;
	ix->slot_count = slot_count;
	ix->room = room;
	for (i = 0; i < ix->count; i++)
		ix->slots[slot_of(ix, ix->zips[i].name)] = i + 1;
	return true;
}

struct lw_zip_index *lw_zip_index_new(void)
{
	struct lw_zip_index *ix = calloc(1, sizeof *ix);

	if (ix && !grow(ix)) {
		lw_zip_index_free(ix);
		return NULL;
	}
	return ix;
}

void lw_zip_index_free(struct lw_zip_index *ix)
{
	size_t i;

	if (!ix)
		return;
	for (i = 0; i < ix->count; i++)
		free(ix->zips[i].name);
	free(ix->zips);
	free(ix->slots);
	free(ix);
}

static bool valid_kinds(const char *s, size_t n)
{
	size_t i, run = 0;

	if (n > LW_ZIP_KINDS_MAX)
		return false;
	for (i = 0; i < n; i++) {
		char c = s[i];

		if (c == '|') {
			if (!run)
				return false;
			run = 0;
		} else if (((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) && run < 8) {
			run++;
		} else {
			return false;
		}
	}
	return run > 0;
}

/* Keeps name (a copy); seen says whether it counts as found. */
static bool keep(struct lw_zip_index *ix, const char *name, uint64_t size, int64_t time,
                 const struct lw_zip_kinds *k, bool seen)
{
	size_t s;
	struct zip *z;

	if (!*name || strpbrk(name, "\r\n"))
		return false;
	s = slot_of(ix, name);
	if (ix->slots[s]) {
		z = &ix->zips[ix->slots[s] - 1];
	} else {
		char *copy;

		if (ix->count == ix->room) {
			if (!grow(ix))
				return false;
			s = slot_of(ix, name);
		}
		copy = malloc(strlen(name) + 1);
		if (!copy)
			return false;
		strcpy(copy, name);
		z = &ix->zips[ix->count];
		z->name = copy;
		ix->slots[s] = ++ix->count;
	}
	z->size = size;
	z->time = time;
	z->kinds = *k;
	z->seen = seen;
	return true;
}

size_t lw_zip_index_parse(struct lw_zip_index *ix, const char *text, size_t len)
{
	const char *p = text, *end = text + len;
	size_t before = ix->count;

	if (len < sizeof HEADER - 1 || memcmp(text, HEADER, sizeof HEADER - 1) != 0)
		return 0;
	p += sizeof HEADER - 1;
	while (p < end) {
		const char *eol = memchr(p, '\n', (size_t)(end - p)), *f[4];
		char line[1024], *q;
		unsigned long long size;
		long long time;
		struct lw_zip_kinds k;
		size_t n, i, kn;

		if (!eol)
			break; /* cut short: the last line is not whole */
		n = (size_t)(eol - p);
		if (n >= sizeof line) {
			p = eol + 1;
			continue;
		}
		memcpy(line, p, n);
		line[n] = '\0';
		p = eol + 1;
		/* Four fields, then the name (spaces and all). */
		q = line;
		for (i = 0; i < 4; i++) {
			f[i] = q;
			q = strchr(q, ' ');
			if (!q)
				break;
			*q++ = '\0';
		}
		if (i < 4 || !*q)
			continue;
		if (sscanf(f[0], "%llu", &size) != 1 || sscanf(f[1], "%lld", &time) != 1 ||
		    strspn(f[0], "0123456789") != strlen(f[0]) ||
		    strspn(f[1], "-0123456789") != strlen(f[1]))
			continue;
		if (strcmp(f[2], "?") != 0 && strcmp(f[2], "-") != 0)
			continue;
		kn = strlen(f[3]);
		if (strcmp(f[3], "-") == 0) {
			k.exts[0] = '\0';
		} else if (valid_kinds(f[3], kn)) {
			memcpy(k.exts, f[3], kn + 1);
		} else {
			continue;
		}
		k.unknown = f[2][0] == '?';
		keep(ix, q, (uint64_t)size, (int64_t)time, &k, false);
	}
	return ix->count - before; /* a name twice counts once (the last line wins) */
}

void lw_zip_index_begin(struct lw_zip_index *ix)
{
	size_t i;

	for (i = 0; i < ix->count; i++)
		ix->zips[i].seen = false;
	ix->changed = false;
}

bool lw_zip_index_find(struct lw_zip_index *ix, const char *name, uint64_t size, int64_t time,
                       struct lw_zip_kinds *out)
{
	size_t s = slot_of(ix, name);
	struct zip *z;

	if (!ix->slots[s])
		return false;
	z = &ix->zips[ix->slots[s] - 1];
	if (z->size != size || z->time != time)
		return false;
	z->seen = true;
	*out = z->kinds;
	return true;
}

bool lw_zip_index_put(struct lw_zip_index *ix, const char *name, uint64_t size, int64_t time,
                      const struct lw_zip_kinds *k)
{
	if (!keep(ix, name, size, time, k, true))
		return false;
	ix->changed = true;
	return true;
}

bool lw_zip_index_changed(const struct lw_zip_index *ix)
{
	size_t i;

	if (ix->changed)
		return true;
	for (i = 0; i < ix->count; i++)
		if (!ix->zips[i].seen)
			return true;
	return false;
}

size_t lw_zip_index_count(const struct lw_zip_index *ix)
{
	size_t i, n = 0;

	for (i = 0; i < ix->count; i++)
		n += ix->zips[i].seen;
	return n;
}

char *lw_zip_index_text(const struct lw_zip_index *ix, size_t *len)
{
	size_t i, room = sizeof HEADER, used;
	char *text;

	for (i = 0; i < ix->count; i++)
		if (ix->zips[i].seen)
			room += strlen(ix->zips[i].name) + LW_ZIP_KINDS_MAX + 48;
	text = malloc(room);
	if (!text)
		return NULL;
	memcpy(text, HEADER, sizeof HEADER);
	used = sizeof HEADER - 1;
	for (i = 0; i < ix->count; i++) {
		const struct zip *z = &ix->zips[i];

		if (!z->seen)
			continue;
		used += (size_t)snprintf(text + used, room - used, "%" PRIu64 " %" PRId64 " %c %s %s\n",
		                         z->size, z->time, z->kinds.unknown ? '?' : '-',
		                         z->kinds.exts[0] ? z->kinds.exts : "-", z->name);
	}
	*len = used;
	return text;
}
