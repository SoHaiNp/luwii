#include "core/zip.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <zlib.h>

#include "core/extensions.h"
#include "core/log.h"

#define MOD "zip"

#define EOCD_SIG 0x06054b50u
#define CENTRAL_SIG 0x02014b50u
#define LOCAL_SIG 0x04034b50u
#define EOCD_LEN 22
#define CENTRAL_LEN 46
#define LOCAL_LEN 30
#define COMMENT_MAX 0xffff
#define FLAG_ENCRYPTED 0x0001u
#define METHOD_STORED 0
#define METHOD_DEFLATE 8
/* The compressed data goes through a buffer this size. */
#define CHUNK 16384

/* The central directory's facts about one file. */
struct entry {
	char name[LW_ZIP_NAME_MAX + 1];
	unsigned flags, method;
	uint32_t crc, packed, size, local;
	unsigned too_long; /* files skipped: a name over LW_ZIP_NAME_MAX bytes */
};

static unsigned get16(const unsigned char *p)
{
	return (unsigned)p[0] | (unsigned)p[1] << 8;
}

static uint32_t get32(const unsigned char *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static char lower(char c)
{
	return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

bool lw_zip_is_zip_name(const char *path)
{
	size_t len = strlen(path);
	const char *ext;

	if (len <= 4)
		return false;
	ext = path + len - 4;
	return ext[0] == '.' && lower(ext[1]) == 'z' && lower(ext[2]) == 'i' && lower(ext[3]) == 'p';
}

/* A file that may be the game: not a folder, not hidden, not macOS's
 * resource copy, and with an extension the core takes. */
static bool is_game(const char *name, const char *extensions)
{
	const char *base = strrchr(name, '/');
	const char *dot;

	base = base ? base + 1 : name;
	if (!*base || *base == '.' || strncmp(name, "__MACOSX/", 9) == 0)
		return false;
	dot = strrchr(base, '.');
	return dot && dot != base &&
	       (!extensions || lw_extension_listed(dot + 1, strlen(dot + 1), extensions));
}

/* Adds name's extension to k, lower case, once. One that is not 1 to 8
 * letters or digits is no core's: left out. */
static void add_kind(struct lw_zip_kinds *k, const char *name)
{
	const char *dot = strrchr(name, '.');
	char ext[9];
	size_t n = 0, have = strlen(k->exts);
	const char *p;

	for (p = dot + 1; *p; p++) {
		if (n == sizeof ext - 1 || !((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
		                             (*p >= '0' && *p <= '9')))
			return;
		ext[n++] = (char)(*p >= 'A' && *p <= 'Z' ? *p - 'A' + 'a' : *p);
	}
	ext[n] = '\0';
	if (!n || lw_extension_listed(ext, n, k->exts))
		return;
	if (have + (have ? 1 : 0) + n > LW_ZIP_KINDS_MAX) {
		k->unknown = true; /* more than fit: it might hold anything */
		return;
	}
	if (have)
		k->exts[have++] = '|';
	memcpy(k->exts + have, ext, n + 1);
}

static bool read_at(const struct lw_zip_source *src, size_t offset, void *buf, size_t n)
{
	if (offset > src->size || n > src->size - offset)
		return false;
	return src->read(src->user, offset, buf, n);
}

/* Whether the end record at e (at offset at in the archive) holds up: the
 * directory's place, size and file count, or why not. */
static enum lw_zip_result check_end(const unsigned char *e, size_t at, size_t *dir_offset,
                                    size_t *dir_size, unsigned *count, const char **why)
{
	if (get16(e + 4) != 0 || get16(e + 6) != 0 || get16(e + 8) != get16(e + 10)) {
		*why = "a zip in several parts";
		return LW_ZIP_UNSUPPORTED;
	}
	if (get16(e + 10) == 0xffff || get32(e + 12) == 0xffffffffu || get32(e + 16) == 0xffffffffu) {
		*why = "a Zip64 archive";
		return LW_ZIP_UNSUPPORTED;
	}
	if (get32(e + 16) > at || get32(e + 12) > at - get32(e + 16)) {
		*why = "the central directory is past its end record";
		return LW_ZIP_DAMAGED;
	}
	if (get32(e + 12) > LW_ZIP_DIR_MAX) {
		*why = "a central directory over 1 MiB";
		return LW_ZIP_UNSUPPORTED;
	}
	*dir_offset = get32(e + 16);
	*dir_size = get32(e + 12);
	*count = get16(e + 10);
	return LW_ZIP_OK;
}

/* The end of central directory record: in the last 22 bytes (read alone
 * first: a zip without a comment, the usual one, costs one small read), or
 * before a comment of up to 64 KB. Finds the directory's place and size.
 * Problems are logged at level lvl ('E', or 'D' when only probing). */
static enum lw_zip_result find_directory(const struct lw_zip_source *src, size_t *dir_offset,
                                         size_t *dir_size, unsigned *count, char lvl)
{
	size_t tail = src->size < EOCD_LEN + COMMENT_MAX ? src->size : EOCD_LEN + COMMENT_MAX;
	size_t start = src->size - tail, i;
	unsigned char last[EOCD_LEN], *buf;
	const char *first_why = NULL, *why;
	enum lw_zip_result r = LW_ZIP_DAMAGED, bad;

	if (src->size < EOCD_LEN) {
		lw_log(MOD, lvl, "not a zip: %lu bytes", (unsigned long)src->size);
		return LW_ZIP_DAMAGED;
	}
	if (!read_at(src, src->size - EOCD_LEN, last, EOCD_LEN)) {
		lw_log(MOD, lvl, "cannot read the end of the zip");
		return LW_ZIP_READ_ERROR;
	}
	if (get32(last) == EOCD_SIG && get16(last + 20) == 0 &&
	    check_end(last, src->size - EOCD_LEN, dir_offset, dir_size, count, &why) == LW_ZIP_OK)
		return LW_ZIP_OK;
	buf = malloc(tail);
	if (!buf)
		return LW_ZIP_NO_MEMORY;
	if (!read_at(src, start, buf, tail)) {
		lw_log(MOD, lvl, "cannot read the end of the zip");
		free(buf);
		return LW_ZIP_READ_ERROR;
	}
	/* The last record whose comment fits and that makes sense: a comment
	 * may itself hold the signature, so search from the end, and go on
	 * past a record that does not hold up. The reason given is that of
	 * the record nearest the end. */
	for (i = tail - EOCD_LEN + 1; i-- > 0;) {
		const unsigned char *e = buf + i;

		if (get32(e) != EOCD_SIG || i + EOCD_LEN + get16(e + 20) > tail)
			continue;
		bad = check_end(e, start + i, dir_offset, dir_size, count, &why);
		if (bad == LW_ZIP_OK) {
			free(buf);
			return LW_ZIP_OK;
		}
		LW_LOGD(MOD, "an end record at %lu passed over: %s", (unsigned long)(start + i), why);
		if (!first_why) {
			first_why = why;
			r = bad;
		}
	}
	lw_log(MOD, lvl, "%s", first_why ? first_why
	                                : "not a zip, or cut short: no end of central directory record");
	free(buf);
	return r;
}

/* The first game in the central directory. Problems logged at level lvl
 * (as find_directory's). */
static enum lw_zip_result find_entry(const struct lw_zip_source *src, const char *extensions,
                                     struct entry *out, char lvl, struct lw_zip_kinds *kinds)
{
	size_t dir_offset = 0, dir_size = 0, pos = 0;
	unsigned count = 0, i, files = 0, too_long = 0;
	unsigned char *dir;
	enum lw_zip_result r;

	if ((r = find_directory(src, &dir_offset, &dir_size, &count, lvl)) != LW_ZIP_OK)
		return r;
	dir = malloc(dir_size ? dir_size : 1);
	if (!dir)
		return LW_ZIP_NO_MEMORY;
	if (!read_at(src, dir_offset, dir, dir_size)) {
		lw_log(MOD, lvl, "cannot read the central directory");
		free(dir);
		return LW_ZIP_READ_ERROR;
	}
	r = LW_ZIP_NO_GAME;
	for (i = 0; i < count; i++) {
		const unsigned char *c = dir + pos;
		size_t name_len, len;

		if (dir_size - pos < CENTRAL_LEN || get32(c) != CENTRAL_SIG) {
			lw_log(MOD, lvl, "a bad central directory entry (%u of %u)", i + 1, count);
			r = LW_ZIP_DAMAGED;
			break;
		}
		name_len = get16(c + 28);
		len = CENTRAL_LEN + name_len + get16(c + 30) + get16(c + 32);
		if (dir_size - pos < len) {
			lw_log(MOD, lvl, "a central directory entry cut short (%u of %u)", i + 1, count);
			r = LW_ZIP_DAMAGED;
			break;
		}
		pos += len;
		if (!name_len || c[CENTRAL_LEN + name_len - 1] == '/')
			continue; /* a folder */
		files++;
		if (name_len > LW_ZIP_NAME_MAX) {
			too_long++;
			continue;
		}
		memcpy(out->name, c + CENTRAL_LEN, name_len);
		out->name[name_len] = '\0';
		if (strlen(out->name) != name_len || !is_game(out->name, extensions))
			continue;
		if (kinds) { /* every file's kind, not the first game */
			add_kind(kinds, out->name);
			continue;
		}
		out->flags = get16(c + 8);
		out->method = get16(c + 10);
		out->crc = get32(c + 16);
		out->packed = get32(c + 20);
		out->size = get32(c + 24);
		out->local = get32(c + 42);
		r = LW_ZIP_OK;
		break;
	}
	out->too_long = too_long;
	if (kinds) {
		if (too_long)
			kinds->unknown = true; /* a name too long to read might be a game */
		free(dir);
		return r == LW_ZIP_NO_GAME ? LW_ZIP_OK : r;
	}
	if (r == LW_ZIP_NO_GAME && too_long)
		lw_log(MOD, lvl, "no file with an extension of %s among its %u files (%u skipped: name "
		             "over %d bytes)", extensions, files, too_long, LW_ZIP_NAME_MAX);
	else if (r == LW_ZIP_NO_GAME)
		lw_log(MOD, lvl, "no file with an extension of %s among its %u files", extensions, files);
	else if (too_long)
		lw_log(MOD, lvl == 'E' ? 'W' : lvl, "%u file(s) before %s skipped: name over %d bytes",
		       too_long, out->name,
		        LW_ZIP_NAME_MAX);
	free(dir);
	return r;
}

static enum lw_zip_result inflate_into(const struct lw_zip_source *src, size_t offset,
                                       const struct entry *e, unsigned char *out)
{
	unsigned char *chunk = malloc(CHUNK);
	size_t left = e->packed;
	z_stream z;
	int ret = Z_OK;
	enum lw_zip_result r = LW_ZIP_DAMAGED;

	if (!chunk)
		return LW_ZIP_NO_MEMORY;
	memset(&z, 0, sizeof z);
	/* Negative window bits: raw deflate, as zips hold it (no zlib header). */
	if (inflateInit2(&z, -MAX_WBITS) != Z_OK) {
		free(chunk);
		return LW_ZIP_NO_MEMORY;
	}
	z.next_out = out;
	z.avail_out = (uInt)e->size;
	do {
		/* Input not taken yet (no room left for output) stays: a new
		 * chunk is read only once it is all used. */
		if (!z.avail_in) {
			size_t n = left < CHUNK ? left : CHUNK;

			if (!n)
				break;
			if (!read_at(src, offset, chunk, n)) {
				LW_LOGE(MOD, "cannot read %s's data", e->name);
				r = LW_ZIP_READ_ERROR;
				goto out;
			}
			offset += n;
			left -= n;
			z.next_in = chunk;
			z.avail_in = (uInt)n;
		}
		ret = inflate(&z, Z_NO_FLUSH);
		if (ret == Z_MEM_ERROR) {
			r = LW_ZIP_NO_MEMORY;
			goto out;
		}
		if (ret != Z_OK && ret != Z_STREAM_END) {
			/* Z_BUF_ERROR: input left but no room, so the data holds
			 * more than its declared size; Z_DATA_ERROR: not deflate. */
			LW_LOGE(MOD, "%s's compressed data is damaged (%s)", e->name,
			        ret == Z_BUF_ERROR ? "longer than its size" : z.msg ? z.msg : "?");
			goto out;
		}
	} while (ret != Z_STREAM_END);
	if (ret != Z_STREAM_END || z.total_out != e->size) {
		LW_LOGE(MOD, "%s's compressed data is cut short (%lu of %lu bytes)", e->name,
		        (unsigned long)z.total_out, (unsigned long)e->size);
		goto out;
	}
	r = LW_ZIP_OK;
out:
	inflateEnd(&z);
	free(chunk);
	return r;
}

enum lw_zip_result lw_zip_find_game(const struct lw_zip_source *src, const char *extensions,
                                    size_t max_size, struct lw_zip_game *out)
{
	struct entry e;
	unsigned char local[LOCAL_LEN];
	unsigned char *data = NULL;
	size_t offset;
	uint32_t crc;
	enum lw_zip_result r;

	memset(out, 0, sizeof *out);
	if ((r = find_entry(src, extensions, &e, 'E', NULL)) != LW_ZIP_OK)
		return r;
	if (e.flags & FLAG_ENCRYPTED) {
		LW_LOGE(MOD, "%s is encrypted", e.name);
		return LW_ZIP_UNSUPPORTED;
	}
	if (e.method != METHOD_STORED && e.method != METHOD_DEFLATE) {
		LW_LOGE(MOD, "%s is compressed with method %u (only stored and deflate are read)",
		        e.name, e.method);
		return LW_ZIP_UNSUPPORTED;
	}
	if (e.size == 0xffffffffu || e.packed == 0xffffffffu || e.local == 0xffffffffu) {
		LW_LOGE(MOD, "%s is in Zip64 form", e.name);
		return LW_ZIP_UNSUPPORTED;
	}
	/* Before any allocation: a damaged or hostile size never reaches malloc. */
	if (e.size > max_size) {
		LW_LOGE(MOD, "%s is %lu bytes, larger than %lu", e.name, (unsigned long)e.size,
		        (unsigned long)max_size);
		return LW_ZIP_TOO_LARGE;
	}
	if (e.size == 0 || (e.method == METHOD_STORED && e.packed != e.size)) {
		LW_LOGE(MOD, "%s: sizes %lu (in the zip) and %lu make no sense for method %u", e.name,
		        (unsigned long)e.packed, (unsigned long)e.size, e.method);
		return LW_ZIP_DAMAGED;
	}
	/* The local header repeats the name and may have an extra field of
	 * another length: the data starts after both. */
	if (!read_at(src, e.local, local, sizeof local) || get32(local) != LOCAL_SIG) {
		LW_LOGE(MOD, "%s's local header is missing or bad (at %lu)", e.name,
		        (unsigned long)e.local);
		return LW_ZIP_DAMAGED;
	}
	offset = (size_t)e.local + LOCAL_LEN + get16(local + 26) + get16(local + 28);
	if (offset > src->size || e.packed > src->size - offset) {
		LW_LOGE(MOD, "%s's data runs past the end of the zip", e.name);
		return LW_ZIP_DAMAGED;
	}
	data = malloc(e.size);
	if (!data) {
		LW_LOGE(MOD, "out of memory for %s (%lu bytes)", e.name, (unsigned long)e.size);
		return LW_ZIP_NO_MEMORY;
	}
	if (e.method == METHOD_STORED) {
		if (!read_at(src, offset, data, e.size)) {
			LW_LOGE(MOD, "cannot read %s's data", e.name);
			r = LW_ZIP_READ_ERROR;
		}
	} else {
		r = inflate_into(src, offset, &e, data);
	}
	if (r == LW_ZIP_OK && (crc = (uint32_t)crc32(0L, data, (uInt)e.size)) != e.crc) {
		LW_LOGE(MOD, "%s does not match its CRC (%08lx, the zip says %08lx)", e.name,
		        (unsigned long)crc, (unsigned long)e.crc);
		r = LW_ZIP_DAMAGED;
	}
	if (r != LW_ZIP_OK) {
		free(data);
		return r;
	}
	out->data = data;
	out->size = e.size;
	memcpy(out->name, e.name, sizeof out->name);
	return LW_ZIP_OK;
}

struct memory {
	const unsigned char *bytes;
};

enum lw_zip_result lw_zip_kinds(const struct lw_zip_source *src, struct lw_zip_kinds *out)
{
	struct entry e;

	out->exts[0] = '\0';
	out->unknown = false;
	return find_entry(src, NULL, &e, 'D', out);
}

bool lw_zip_kinds_have(const struct lw_zip_kinds *k, const char *extensions)
{
	const char *p = k->exts;

	while (*p) {
		size_t n = strcspn(p, "|");

		if (lw_extension_listed(p, n, extensions))
			return true;
		p += n + (p[n] == '|');
	}
	return false;
}

enum lw_zip_result lw_zip_has_game(const struct lw_zip_source *src, const char *extensions)
{
	struct lw_zip_kinds k;
	enum lw_zip_result r = lw_zip_kinds(src, &k);

	if (r != LW_ZIP_OK)
		return r;
	if (lw_zip_kinds_have(&k, extensions))
		return LW_ZIP_OK;
	/* A name too long to read might be the game: not "no game", so the
	 * zip stays listed and opening it says what is wrong. */
	return k.unknown ? LW_ZIP_UNSUPPORTED : LW_ZIP_NO_GAME;
}

static bool memory_read(void *user, size_t offset, void *buf, size_t n)
{
	memcpy(buf, ((struct memory *)user)->bytes + offset, n);
	return true;
}

enum lw_zip_result lw_zip_find_game_in_memory(const void *zip, size_t zip_size,
                                              const char *extensions, size_t max_size,
                                              struct lw_zip_game *out)
{
	struct memory m;
	struct lw_zip_source src;

	m.bytes = zip;
	src.user = &m;
	src.size = zip_size;
	src.read = memory_read;
	return lw_zip_find_game(&src, extensions, max_size, out);
}

const char *lw_zip_result_text(enum lw_zip_result r)
{
	switch (r) {
	case LW_ZIP_OK:
		return "No problem.";
	case LW_ZIP_DAMAGED:
		return "The zip file is damaged.";
	case LW_ZIP_NO_GAME:
		return "There is no game for this emulator in the zip file.";
	case LW_ZIP_TOO_LARGE:
		return "The game in the zip file is too large (more than 8 MB).";
	case LW_ZIP_UNSUPPORTED:
		return "The zip file uses a kind of zip LuWii cannot open (encrypted, Zip64 or another "
		       "compression).";
	case LW_ZIP_NO_MEMORY:
		return "Not enough memory to open the zip file.";
	case LW_ZIP_READ_ERROR:
		return "The zip file could not be read.";
	}
	return "The zip file could not be opened.";
}
