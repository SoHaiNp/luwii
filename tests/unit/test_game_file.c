/* platform/common/cli.c's lw_cli_is_game_file (#114), on real files in a
 * temporary folder: which names the Wii's game list shows. Run by
 * `make test`. */
#define _DEFAULT_SOURCE /* mkdtemp */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "platform/common/cli.h"

static int failures;
static char dir[64];

#define CHECK(cond)                                                          \
	do {                                                                 \
		if (!(cond)) {                                               \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
			        __LINE__, #cond);                            \
			failures++;                                          \
		}                                                            \
	} while (0)

#define GB "gb|gbc|dmg"
#define NES "nes|fds|unf|unif"

static unsigned char zb[1024];
static size_t zlen;

static void p16(unsigned v)
{
	zb[zlen++] = (unsigned char)v;
	zb[zlen++] = (unsigned char)(v >> 8);
}

static void p32(unsigned long v)
{
	p16((unsigned)(v & 0xffff));
	p16((unsigned)(v >> 16));
}

static void pname(const char *s, size_t n)
{
	memcpy(zb + zlen, s, n);
	zlen += n;
}

/* A zip of one stored, empty file, written byte by byte. */
static void put_zip(const char *name, const char *inner)
{
	size_t n = strlen(inner), central, size;
	char path[128];
	FILE *f;

	zlen = 0;
	p32(0x04034b50); p16(10); p16(0); p16(0); p16(0); p16(0);
	p32(0); p32(0); p32(0); p16((unsigned)n); p16(0);
	pname(inner, n);
	central = zlen;
	p32(0x02014b50); p16(20); p16(10); p16(0); p16(0); p16(0); p16(0);
	p32(0); p32(0); p32(0); p16((unsigned)n); p16(0); p16(0); p16(0); p16(0); p32(0); p32(0);
	pname(inner, n);
	size = zlen - central;
	p32(0x06054b50); p16(0); p16(0); p16(1); p16(1);
	p32(size); p32(central); p16(0);
	snprintf(path, sizeof path, "%s/%s", dir, name);
	f = fopen(path, "wb");
	if (!f) {
		perror(path);
		exit(1);
	}
	fwrite(zb, 1, zlen, f);
	fclose(f);
}

static void put(const char *name, const char *text)
{
	char path[128];
	FILE *f;

	snprintf(path, sizeof path, "%s/%s", dir, name);
	f = fopen(path, "wb");
	if (!f) {
		perror(path);
		exit(1);
	}
	fputs(text, f);
	fclose(f);
}

static bool listed(const char *name, const char *ext, bool *other)
{
	return lw_cli_is_game_file(dir, name, ext, other);
}

int main(void)
{
	static const char *const names[] = { "Game.gb", "NES game.zip", "GB game.zip", "Readme.zip",
	                                     "Broken.zip", "Game.GBC", ".hidden.zip", "notes.txt",
	                                     "Long name.zip" };
	char path[128];
	bool other;
	size_t i;

	snprintf(dir, sizeof dir, "/tmp/test_game_file.XXXXXX");
	if (!mkdtemp(dir)) {
		perror("mkdtemp");
		return 1;
	}
	put("Game.gb", "a loose game");
	put("Game.GBC", "a loose game");
	put("notes.txt", "not a game");
	put_zip("NES game.zip", "Game.nes");
	put_zip("GB game.zip", "sub/Game.gb");
	put_zip("Readme.zip", "readme.txt");
	put_zip(".hidden.zip", "Game.gb");
	put("Broken.zip", "PK\x03\x04 a zip cut short, longer than an end record");
	{
		/* Its only file's name is too long to read (over 255 bytes):
		 * it might be a game, so it stays in every list. */
		char inner[300] = "";
		int k;

		for (k = 0; k < 130; k++)
			strcat(inner, "d/");
		strcat(inner, "Game.nes");
		put_zip("Long name.zip", inner);
	}
	snprintf(path, sizeof path, "%s/Folder.zip", dir);
	mkdir(path, 0777);

	/* The Game Boy program. */
	CHECK(listed("Game.gb", GB, &other) && !other);
	CHECK(listed("Game.GBC", GB, &other) && !other);
	CHECK(listed("GB game.zip", GB, &other) && !other);
	CHECK(!listed("NES game.zip", GB, &other) && other);
	CHECK(!listed("Readme.zip", GB, &other) && other);
	/* Cannot be read: listed, so that opening it says why. */
	CHECK(listed("Broken.zip", GB, &other) && !other);
	CHECK(listed("Folder.zip", GB, &other) && !other);
	CHECK(listed("Missing.zip", GB, &other) && !other);
	CHECK(listed("Long name.zip", GB, &other) && !other);
	CHECK(listed("Long name.zip", NES, &other) && !other);
	/* By name: never opened. */
	CHECK(!listed(".hidden.zip", GB, &other) && !other);
	CHECK(!listed("notes.txt", GB, &other) && !other);
	CHECK(!listed(".", GB, &other) && !listed("..", GB, &other));

	/* The NES program: the reverse. */
	CHECK(listed("NES game.zip", NES, &other) && !other);
	CHECK(!listed("GB game.zip", NES, &other) && other);
	CHECK(!listed("Game.gb", NES, &other) && !other);

	for (i = 0; i < sizeof names / sizeof names[0]; i++) {
		snprintf(path, sizeof path, "%s/%s", dir, names[i]);
		remove(path);
	}
	snprintf(path, sizeof path, "%s/Folder.zip", dir);
	rmdir(path);
	rmdir(dir);
	if (failures) {
		fprintf(stderr, "test_game_file: %d failure(s)\n", failures);
		return 1;
	}
	printf("test_game_file: all checks passed\n");
	return 0;
}
