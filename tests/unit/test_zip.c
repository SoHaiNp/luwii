/* core/zip: the first game in a .zip (#81). The archives are made here,
 * byte by byte (deflate through zlib), so each test can damage exactly
 * one field. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <zlib.h>

#include "core/log.h"
#include "core/zip.h"

static int failures;

#define CHECK(cond)                                                          \
	do {                                                                 \
		if (!(cond)) {                                               \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
			        __LINE__, #cond);                            \
			failures++;                                          \
		}                                                            \
	} while (0)

#define EXT "gb|gbc|dmg"
#define MAX_FILES 12

struct file {
	const char *name;
	const unsigned char *data;
	size_t size;
	unsigned method;     /* 0 stored, 8 deflate, or another to refuse */
	unsigned flags;
	long size_override;  /* >= 0: the uncompressed size written instead */
	long crc_xor;        /* xored into the CRC written */
};

struct zip {
	unsigned char bytes[1 << 17];
	size_t len;
	size_t local[MAX_FILES];  /* each local header's offset */
	size_t data[MAX_FILES];   /* each file's data offset */
	size_t packed[MAX_FILES];
	size_t central;           /* the central directory's offset */
	size_t eocd;
};

static void put16(unsigned char *p, unsigned v)
{
	p[0] = (unsigned char)v;
	p[1] = (unsigned char)(v >> 8);
}

static void put32(unsigned char *p, uint32_t v)
{
	put16(p, v & 0xffff);
	put16(p + 2, v >> 16);
}

static size_t raw_deflate(const unsigned char *in, size_t n, unsigned char *out, size_t cap)
{
	z_stream z;
	size_t len;

	memset(&z, 0, sizeof z);
	if (deflateInit2(&z, 9, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK)
		abort();
	z.next_in = (unsigned char *)in;
	z.avail_in = (uInt)n;
	z.next_out = out;
	z.avail_out = (uInt)cap;
	if (deflate(&z, Z_FINISH) != Z_STREAM_END)
		abort();
	len = z.total_out;
	deflateEnd(&z);
	return len;
}

/* A zip of these files, in this order, with an optional comment. */
static void make_zip(struct zip *z, const struct file *files, int count, const char *comment)
{
	unsigned char *p = z->bytes;
	size_t central_len = 0;
	int i;

	if (count > MAX_FILES)
		abort(); /* the arrays above hold MAX_FILES */
	memset(z, 0, sizeof *z);
	for (i = 0; i < count; i++) {
		const struct file *f = &files[i];
		size_t name_len = strlen(f->name), packed;
		uint32_t crc = (uint32_t)crc32(0L, f->data, (uInt)f->size) ^ (uint32_t)f->crc_xor;
		uint32_t size = f->size_override >= 0 ? (uint32_t)f->size_override : (uint32_t)f->size;

		z->local[i] = z->len;
		z->data[i] = z->len + 30 + name_len;
		if (f->method == 8)
			packed = raw_deflate(f->data, f->size, p + z->data[i], sizeof z->bytes / 2);
		else {
			memcpy(p + z->data[i], f->data, f->size);
			packed = f->size;
		}
		z->packed[i] = packed;
		put32(p + z->len, 0x04034b50);
		put16(p + z->len + 4, 20);
		put16(p + z->len + 6, f->flags);
		put16(p + z->len + 8, f->method);
		put32(p + z->len + 14, crc);
		put32(p + z->len + 18, (uint32_t)packed);
		put32(p + z->len + 22, size);
		put16(p + z->len + 26, (unsigned)name_len);
		put16(p + z->len + 28, 0);
		memcpy(p + z->len + 30, f->name, name_len);
		z->len = z->data[i] + packed;
	}
	z->central = z->len;
	for (i = 0; i < count; i++) {
		const struct file *f = &files[i];
		unsigned char *c = p + z->len;
		size_t name_len = strlen(f->name);

		memset(c, 0, 46);
		put32(c, 0x02014b50);
		put16(c + 4, 20);
		put16(c + 6, 20);
		memcpy(c + 8, p + z->local[i] + 6, 24); /* flags to name length, as the local header */
		put16(c + 30, 0);
		put32(c + 42, (uint32_t)z->local[i]);
		memcpy(c + 46, f->name, name_len);
		z->len += 46 + name_len;
		central_len += 46 + name_len;
	}
	z->eocd = z->len;
	memset(p + z->len, 0, 22);
	put32(p + z->len, 0x06054b50);
	put16(p + z->len + 8, (unsigned)count);
	put16(p + z->len + 10, (unsigned)count);
	put32(p + z->len + 12, (uint32_t)central_len);
	put32(p + z->len + 16, (uint32_t)z->central);
	put16(p + z->len + 20, comment ? (unsigned)strlen(comment) : 0);
	z->len += 22;
	if (comment) {
		memcpy(p + z->len, comment, strlen(comment));
		z->len += strlen(comment);
	}
}

static struct file file(const char *name, const unsigned char *data, size_t size, unsigned method)
{
	struct file f;

	memset(&f, 0, sizeof f);
	f.name = name;
	f.data = data;
	f.size = size;
	f.method = method;
	f.size_override = -1;
	return f;
}

static enum lw_zip_result find(const struct zip *z, size_t max, struct lw_zip_game *g)
{
	return lw_zip_find_game_in_memory(z->bytes, z->len, EXT, max, g);
}

static bool same(const struct lw_zip_game *g, const unsigned char *data, size_t size)
{
	return g->data && g->size == size && memcmp(g->data, data, size) == 0;
}

/* Lines logged at each level ('E', 'W', ...), through the sink below. */
static int logged_at[128];

static void sink(void *user, const char *line)
{
	const char *lvl = strstr(line, "] ");

	(void)user;
	/* "[   0 ms] [zip ] E ...": the level after the module. */
	if (lvl && (lvl = strstr(lvl + 2, "] ")) != NULL)
		logged_at[(unsigned char)lvl[2] & 127]++;
}

/* A zip in memory that counts its reads. */
struct counted {
	const struct zip *z;
	unsigned reads;
	size_t bytes;
};

static bool counted_read(void *user, size_t offset, void *buf, size_t n)
{
	struct counted *c = user;

	c->reads++;
	c->bytes += n;
	memcpy(buf, c->z->bytes + offset, n);
	return true;
}

/* As the game list decides (platform/common/cli.c's lw_cli_zip_listed):
 * OK, NO_GAME, UNSUPPORTED for "may hold anything", or why it is unread. */
static enum lw_zip_result game_for(const struct lw_zip_source *src, const char *ext)
{
	struct lw_zip_kinds k;
	enum lw_zip_result r = lw_zip_kinds(src, &k);

	if (r != LW_ZIP_OK)
		return r;
	if (lw_zip_kinds_have(&k, ext))
		return LW_ZIP_OK;
	return k.unknown ? LW_ZIP_UNSUPPORTED : LW_ZIP_NO_GAME;
}

static enum lw_zip_result has(const struct zip *z, const char *ext, struct counted *c)
{
	struct lw_zip_source src;

	c->z = z;
	c->reads = 0;
	c->bytes = 0;
	src.user = c;
	src.size = z->len;
	src.read = counted_read;
	return game_for(&src, ext);
}

static enum lw_zip_result probe(const struct zip *z, const char *ext)
{
	struct counted c;

	return has(z, ext, &c);
}

static bool failing_read(void *user, size_t offset, void *buf, size_t n)
{
	(void)user;
	(void)offset;
	(void)buf;
	(void)n;
	return false;
}

int main(void)
{
	static struct zip z;
	static unsigned char rom[40000], other[3000];
	static const unsigned char readme[] = "Read me first.\n";
	struct lw_zip_game g;
	struct file f[MAX_FILES];
	size_t i;

	/* Compressible, but not trivially: a game-like mix. */
	for (i = 0; i < sizeof rom; i++)
		rom[i] = (unsigned char)(i % 97 < 40 ? 0 : (i * 2654435761u) >> 24);
	for (i = 0; i < sizeof other; i++)
		other[i] = (unsigned char)(i * 7);

	CHECK(lw_zip_is_zip_name("a.zip") && lw_zip_is_zip_name("sd:/roms/A Game.ZIP"));
	CHECK(!lw_zip_is_zip_name(".zip") && !lw_zip_is_zip_name("a.gb") &&
	      !lw_zip_is_zip_name("a.zip.gb") && !lw_zip_is_zip_name("zip"));

	/* Stored. */
	f[0] = file("Game.gb", rom, sizeof rom, 0);
	make_zip(&z, f, 1, NULL);
	CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_OK && same(&g, rom, sizeof rom) &&
	      strcmp(g.name, "Game.gb") == 0);
	free(g.data);

	/* Deflate, and really compressed. */
	f[0] = file("Game.gbc", rom, sizeof rom, 8);
	make_zip(&z, f, 1, NULL);
	CHECK(z.packed[0] < sizeof rom);
	CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_OK && same(&g, rom, sizeof rom));
	free(g.data);

	/* Sizes and CRC after the data (flag bit 3, as zips written to a
	 * stream): zeros in the local header; the central directory has them. */
	f[0].flags = 8;
	make_zip(&z, f, 1, NULL);
	memset(z.bytes + z.local[0] + 14, 0, 12);
	CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_OK && same(&g, rom, sizeof rom));
	free(g.data);
	f[0].flags = 0;

	/* A comment after the directory. */
	make_zip(&z, f, 1, "a comment, with PK in it");
	CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_OK && same(&g, rom, sizeof rom));
	free(g.data);

	/* A comment holding an end record of its own that fits but makes no
	 * sense (its directory 1 MB away): passed over for the real one. */
	{
		static const unsigned char fake[22] = { 'P', 'K', 5, 6, 0, 0, 0, 0, 1, 0, 1, 0,
		                                        0x10, 0, 0, 0, 0, 0, 0x10, 0, 0, 0 };

		make_zip(&z, f, 1, NULL);
		put16(z.bytes + z.eocd + 20, sizeof fake);
		memcpy(z.bytes + z.len, fake, sizeof fake);
		z.len += sizeof fake;
		CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_OK && same(&g, rom, sizeof rom));
		free(g.data);
		/* Without the real one, the fake one's reason. */
		memset(z.bytes + z.eocd, 0, 4);
		CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_DAMAGED && !g.data);
	}

	/* Names over LW_ZIP_NAME_MAX are skipped: alone, no game; before a
	 * game, the game. */
	{
		static char long_name[LW_ZIP_NAME_MAX + 10];

		memset(long_name, 'a', sizeof long_name - 1);
		memcpy(long_name + sizeof long_name - 4, ".gb", 4);
		f[0] = file(long_name, other, sizeof other, 0);
		make_zip(&z, f, 1, NULL);
		CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_NO_GAME && !g.data);
		/* For the game list, a name too long to read might be the game:
		 * not "no game", so the zip stays listed (#114). */
		CHECK(probe(&z, EXT) == LW_ZIP_UNSUPPORTED);
		f[1] = file("Game.gb", rom, sizeof rom, 8);
		make_zip(&z, f, 2, NULL);
		CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_OK && same(&g, rom, sizeof rom) &&
		      strcmp(g.name, "Game.gb") == 0);
		free(g.data);
	}

	/* Several files: a readme first, then two games: the first game. */
	f[0] = file("readme.txt", readme, sizeof readme, 0);
	f[1] = file("First.DMG", other, sizeof other, 8);
	f[2] = file("Second.gb", rom, sizeof rom, 8);
	make_zip(&z, f, 3, NULL);
	CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_OK && same(&g, other, sizeof other) &&
	      strcmp(g.name, "First.DMG") == 0);
	free(g.data);

	/* Not games: a folder, macOS's resource copy, a hidden file, another
	 * extension; then a game in a folder. */
	f[0] = file("roms/", readme, 0, 0);
	f[1] = file("__MACOSX/roms/._Game.gb", readme, sizeof readme, 0);
	f[2] = file("roms/.Game.gb", readme, sizeof readme, 0);
	f[3] = file("roms/Game.gb", rom, sizeof rom, 8);
	make_zip(&z, f, 4, NULL);
	CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_OK && same(&g, rom, sizeof rom) &&
	      strcmp(g.name, "roms/Game.gb") == 0);
	free(g.data);

	/* No game inside. */
	f[0] = file("readme.txt", readme, sizeof readme, 8);
	f[1] = file("Game.gba", rom, sizeof rom, 8);
	f[2] = file("gb", rom, 100, 0);
	make_zip(&z, f, 3, NULL);
	CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_NO_GAME && !g.data);
	make_zip(&z, f, 0, NULL); /* an empty zip */
	CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_NO_GAME && !g.data);

	/* A CRC that does not match, stored and deflate. */
	f[0] = file("Game.gb", rom, sizeof rom, 0);
	f[0].crc_xor = 1;
	make_zip(&z, f, 1, NULL);
	CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_DAMAGED && !g.data);
	f[0].method = 8;
	make_zip(&z, f, 1, NULL);
	CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_DAMAGED && !g.data);

	/* A byte of the game changed in the zip: the CRC catches it. */
	f[0] = file("Game.gb", rom, sizeof rom, 0);
	make_zip(&z, f, 1, NULL);
	z.bytes[z.data[0] + 1000] ^= 0x10;
	CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_DAMAGED && !g.data);

	/* Deflate data damaged: not deflate any more, or a different game. */
	f[0] = file("Game.gb", rom, sizeof rom, 8);
	make_zip(&z, f, 1, NULL);
	z.bytes[z.data[0]] ^= 0xff;
	CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_DAMAGED && !g.data);

	/* Truncated: the file cut short (no end record), at several places. */
	make_zip(&z, f, 1, NULL);
	{
		size_t full = z.len, cuts[] = { 0, 10, z.data[0] + 5, z.central + 20, full - 1 };

		for (i = 0; i < sizeof cuts / sizeof cuts[0]; i++) {
			CHECK(lw_zip_find_game_in_memory(z.bytes, cuts[i], EXT, LW_ZIP_GAME_MAX, &g) ==
			      LW_ZIP_DAMAGED && !g.data);
		}
	}
	/* The deflate stream shorter than the game, or longer: the declared
	 * size is the CRC's and the buffer's. */
	f[0].size_override = (long)sizeof rom + 1;
	make_zip(&z, f, 1, NULL);
	CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_DAMAGED && !g.data);
	f[0].size_override = (long)sizeof rom - 1;
	make_zip(&z, f, 1, NULL);
	CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_DAMAGED && !g.data);
	/* Stored with two sizes that differ. */
	f[0] = file("Game.gb", rom, sizeof rom, 0);
	f[0].size_override = 100;
	make_zip(&z, f, 1, NULL);
	CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_DAMAGED && !g.data);

	/* Bad headers: the local one, the central one, the end record's
	 * directory offset, and something that is no zip at all. */
	f[0] = file("Game.gb", rom, sizeof rom, 8);
	make_zip(&z, f, 1, NULL);
	z.bytes[z.local[0]] = 'X';
	CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_DAMAGED && !g.data);
	make_zip(&z, f, 1, NULL);
	z.bytes[z.central] = 'X';
	CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_DAMAGED && !g.data);
	make_zip(&z, f, 1, NULL);
	put32(z.bytes + z.eocd + 16, (uint32_t)z.central + 1000000);
	CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_DAMAGED && !g.data);
	make_zip(&z, f, 1, NULL);
	put32(z.bytes + z.central + 42, (uint32_t)z.len - 10); /* the local header past the end */
	CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_DAMAGED && !g.data);
	CHECK(lw_zip_find_game_in_memory(rom, sizeof rom, EXT, LW_ZIP_GAME_MAX, &g) ==
	      LW_ZIP_DAMAGED && !g.data);
	CHECK(lw_zip_find_game_in_memory(rom, 0, EXT, LW_ZIP_GAME_MAX, &g) == LW_ZIP_DAMAGED);

	/* Too large: refused by its declared size, before any allocation (a
	 * 4 GB size here: allocating it would fail, or worse, on the Wii). */
	f[0] = file("Game.gb", rom, sizeof rom, 8);
	f[0].size_override = 0xfffffffe;
	make_zip(&z, f, 1, NULL);
	CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_TOO_LARGE && !g.data);
	f[0].size_override = (long)LW_ZIP_GAME_MAX + 1;
	make_zip(&z, f, 1, NULL);
	CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_TOO_LARGE && !g.data);
	/* The limit itself is allowed: the game fits exactly, or by one byte too many. */
	f[0] = file("Game.gb", rom, sizeof rom, 8);
	make_zip(&z, f, 1, NULL);
	CHECK(find(&z, sizeof rom, &g) == LW_ZIP_OK && same(&g, rom, sizeof rom));
	free(g.data);
	CHECK(find(&z, sizeof rom - 1, &g) == LW_ZIP_TOO_LARGE && !g.data);

	/* Refused kinds: encrypted, another method, Zip64 sizes. */
	f[0].flags = 1;
	make_zip(&z, f, 1, NULL);
	CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_UNSUPPORTED && !g.data);
	f[0] = file("Game.gb", rom, sizeof rom, 12); /* bzip2 */
	make_zip(&z, f, 1, NULL);
	CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_UNSUPPORTED && !g.data);
	f[0] = file("Game.gb", rom, sizeof rom, 0);
	f[0].size_override = 0xffffffff;
	make_zip(&z, f, 1, NULL);
	CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_UNSUPPORTED && !g.data);

	/* A source that cannot be read. */
	{
		struct lw_zip_source src = { NULL, 1000, failing_read };

		CHECK(lw_zip_find_game(&src, EXT, LW_ZIP_GAME_MAX, &g) == LW_ZIP_READ_ERROR && !g.data);
	}

	/* lw_zip_kinds (#114): the directory only, quiet. */
	{
		static const unsigned char nes[100] = { 'N', 'E', 'S', 0x1a };
		struct counted c;

		lw_log_init(NULL, sink, NULL);
		memset(logged_at, 0, sizeof logged_at);
		f[0] = file("readme.txt", readme, sizeof readme, 0);
		f[1] = file("Game.nes", nes, sizeof nes, 8);
		make_zip(&z, f, 2, NULL);
		CHECK(has(&z, EXT, &c) == LW_ZIP_NO_GAME);
		CHECK(has(&z, "nes|fds", &c) == LW_ZIP_OK);
		/* No comment: the end record and the directory, two reads, no
		 * file data. */
		CHECK(c.reads == 2 && c.bytes == 22 + (z.eocd - z.central));
		/* The reverse: a Game Boy game's zip is not the NES's. */
		f[0] = file("Game.gbc", rom, sizeof rom, 8);
		make_zip(&z, f, 1, NULL);
		CHECK(has(&z, "nes|fds", &c) == LW_ZIP_NO_GAME && has(&z, EXT, &c) == LW_ZIP_OK);
		f[0] = file("readme.txt", readme, sizeof readme, 0);
		/* Both consoles' games: in both lists. */
		f[2] = file("Game.gb", rom, sizeof rom, 8);
		make_zip(&z, f, 3, NULL);
		CHECK(has(&z, EXT, &c) == LW_ZIP_OK && has(&z, "nes|fds", &c) == LW_ZIP_OK);
		/* The kinds themselves: every file's extension, once, lower
		 * case, in the directory's order; hidden files, __MACOSX/,
		 * folders and extensions no core has (not 1 to 8 letters or
		 * digits) left out. */
		{
			struct file fs[8];
			struct lw_zip_kinds k;
			struct lw_zip_source src;

			fs[0] = file("readme.txt", readme, sizeof readme, 0);
			fs[1] = file("roms/", readme, 0, 0);
			fs[2] = file("roms/Game.NES", rom, sizeof rom, 8);
			fs[3] = file("__MACOSX/roms/._Game.gb", rom, sizeof rom, 0);
			fs[4] = file("roms/.hidden.gbc", rom, sizeof rom, 0);
			fs[5] = file("roms/Other.nes", rom, sizeof rom, 0);
			fs[6] = file("notes.a-b", readme, sizeof readme, 0);
			fs[7] = file("long.abcdefghi", readme, sizeof readme, 0);
			make_zip(&z, fs, 8, NULL);
			src.user = &c;
			src.size = z.len;
			src.read = counted_read;
			c.z = &z;
			CHECK(lw_zip_kinds(&src, &k) == LW_ZIP_OK && strcmp(k.exts, "txt|nes") == 0 &&
			      !k.unknown);
			CHECK(lw_zip_kinds_have(&k, "nes|fds") && lw_zip_kinds_have(&k, "NES") &&
			      !lw_zip_kinds_have(&k, EXT) && !lw_zip_kinds_have(&k, "ne"));
			/* More kinds than LW_ZIP_KINDS_MAX holds: may hold anything. */
			{
				static char names[12][16];
				struct file many[12];
				int n;

				for (n = 0; n < 12; n++) {
					snprintf(names[n], sizeof names[n], "f.ext%03d", n);
					many[n] = file(names[n], readme, sizeof readme, 0);
				}
				make_zip(&z, many, 12, NULL);
				src.size = z.len;
				CHECK(lw_zip_kinds(&src, &k) == LW_ZIP_OK && k.unknown &&
				      strlen(k.exts) <= LW_ZIP_KINDS_MAX);
				CHECK(game_for(&src, "nes") == LW_ZIP_UNSUPPORTED);
			}
		}
		/* A comment: the long way, and the same answer. */
		make_zip(&z, f, 3, "a comment after the end record");
		CHECK(has(&z, "nes|fds", &c) == LW_ZIP_OK && c.reads == 3);
		/* Damaged: said so (the list keeps it), never a game. */
		make_zip(&z, f, 3, NULL);
		z.bytes[z.eocd] ^= 0xff;
		CHECK(has(&z, EXT, &c) == LW_ZIP_DAMAGED);
		z.len = 10;
		CHECK(has(&z, EXT, &c) == LW_ZIP_DAMAGED);
		/* Nothing above debug level in all of it. */
		CHECK(logged_at['E'] == 0 && logged_at['W'] == 0);
		/* Negative control: opening the game logs its problem as an error. */
		make_zip(&z, f, 2, NULL);
		CHECK(find(&z, LW_ZIP_GAME_MAX, &g) == LW_ZIP_NO_GAME && logged_at['E'] == 1);
		lw_log_init(NULL, NULL, NULL);
	}

	/* Every result has words for the player. */
	for (i = LW_ZIP_OK; i <= LW_ZIP_READ_ERROR; i++)
		CHECK(strlen(lw_zip_result_text((enum lw_zip_result)i)) > 10);

	if (failures) {
		fprintf(stderr, "test_zip: %d failure(s)\n", failures);
		return 1;
	}
	printf("test_zip: ok\n");
	return 0;
}
