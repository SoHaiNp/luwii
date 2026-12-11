/* A save state's file (#103): see state_file.h. */
#include "core/state_file.h"

#include <stdint.h>
#include <string.h>

#define MAGIC "RASTATE"
#define MAGIC_LEN 7
#define VERSION 1
#define HEADER 8 /* the magic and version; each block's header too */
#define RZIP "#RZIPv"
#define SIZE_MAX32 0xFFFFFFFFu

static size_t align8(size_t n)
{
	return (n + 7) & ~(size_t)7;
}

bool lw_state_layout(struct lw_state_layout *out, size_t mem_size, size_t achv_size)
{
	size_t total;

	memset(out, 0, sizeof *out);
	/* Each size within 32 bits, and the total too (it fits a size_t then:
	 * 4 blocks of at most 4 GB). */
	if (!mem_size || mem_size > SIZE_MAX32 - 7 || achv_size > SIZE_MAX32 - 7)
		return false;
	total = HEADER + HEADER + align8(mem_size);
	out->mem_at = HEADER + HEADER;
	out->mem_size = mem_size;
	if (achv_size) {
		out->achv_at = total + HEADER;
		out->achv_size = achv_size;
		total += HEADER + align8(achv_size);
	}
	total += HEADER; /* END */
	if (total < mem_size) /* overflow on a 32-bit size_t */
		return false;
	out->total = total;
	return true;
}

static void block_header(unsigned char *p, const char *name, size_t size)
{
	memcpy(p, name, 4);
	p[4] = (unsigned char)(size & 0xFF);
	p[5] = (unsigned char)((size >> 8) & 0xFF);
	p[6] = (unsigned char)((size >> 16) & 0xFF);
	p[7] = (unsigned char)((size >> 24) & 0xFF);
}

void lw_state_frame(unsigned char *buf, const struct lw_state_layout *l)
{
	size_t end;

	memcpy(buf, MAGIC, MAGIC_LEN);
	buf[MAGIC_LEN] = VERSION;
	block_header(buf + l->mem_at - HEADER, "MEM ", l->mem_size);
	memset(buf + l->mem_at + l->mem_size, 0, align8(l->mem_size) - l->mem_size);
	end = l->mem_at + align8(l->mem_size);
	if (l->achv_size) {
		block_header(buf + l->achv_at - HEADER, "ACHV", l->achv_size);
		memset(buf + l->achv_at + l->achv_size, 0, align8(l->achv_size) - l->achv_size);
		end = l->achv_at + align8(l->achv_size);
	}
	block_header(buf + end, "END ", 0);
}

enum lw_state_kind lw_state_parse(const void *data, size_t size, struct lw_state_parts *out)
{
	const unsigned char *p = data, *stop = p + size;

	memset(out, 0, sizeof *out);
	if (size >= sizeof RZIP - 1 && memcmp(p, RZIP, sizeof RZIP - 1) == 0)
		return LW_STATE_COMPRESSED;
	if (size < MAGIC_LEN || memcmp(p, MAGIC, MAGIC_LEN) != 0) {
		if (!size)
			return LW_STATE_BAD;
		out->mem = p;
		out->mem_size = size;
		return LW_STATE_RAW;
	}
	if (size < HEADER || p[MAGIC_LEN] != VERSION)
		return LW_STATE_BAD;
	p += HEADER;
	/* As RetroArch reads it: blocks until END or the file's end. */
	while ((size_t)(stop - p) >= HEADER) {
		const unsigned char *name = p;
		size_t n = (size_t)p[4] | (size_t)p[5] << 8 | (size_t)p[6] << 16 | (size_t)p[7] << 24;

		p += HEADER;
		if (memcmp(name, "END ", 4) == 0)
			break;
		if (n > (size_t)(stop - p))
			return LW_STATE_BAD; /* cut short */
		if (memcmp(name, "MEM ", 4) == 0) {
			out->mem = p;
			out->mem_size = n;
		} else if (memcmp(name, "ACHV", 4) == 0) {
			out->achv = n ? p : NULL;
			out->achv_size = n;
		}
		/* The padding may be missing after the last block. */
		p += align8(n) <= (size_t)(stop - p) ? align8(n) : (size_t)(stop - p);
	}
	return out->mem && out->mem_size ? LW_STATE_RASTATE : LW_STATE_BAD;
}

/* A rolling hash of n bytes: h = sum of b[i] * B^(n - 1 - i), mod 2^32. */
#define HASH_B 257u

bool lw_state_holds(const void *state, size_t state_size, const void *save, size_t save_size)
{
	struct lw_state_parts parts;
	const unsigned char *hay, *needle = save;
	uint32_t want = 0, got = 0, top = 1;
	size_t n, i;
	enum lw_state_kind kind;

	if (save_size == 0)
		return true;
	kind = lw_state_parse(state, state_size, &parts);
	if (kind != LW_STATE_RASTATE && kind != LW_STATE_RAW)
		return false;
	hay = parts.mem;
	n = parts.mem_size;
	if (save_size > n)
		return false;
	for (i = 0; i < save_size; i++) {
		want = want * HASH_B + needle[i];
		got = got * HASH_B + hay[i];
		if (i)
			top *= HASH_B; /* B^(save_size - 1) */
	}
	for (i = 0;; i++) {
		if (got == want && memcmp(hay + i, needle, save_size) == 0)
			return true;
		if (i + save_size >= n)
			return false;
		got = (got - hay[i] * top) * HASH_B + hay[i + save_size];
	}
}
