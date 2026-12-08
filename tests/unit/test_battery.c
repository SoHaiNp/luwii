/* Unit tests for src/core/battery.c and src/core/save_file.c (#30), in a
 * temporary folder. Run by `make test`. Linked with -Wl,--wrap=rename: the
 * renames go through __wrap_rename below, which can act as libfat's (the
 * Wii) and fail on purpose. */
#define _DEFAULT_SOURCE /* mkdtemp */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "core/battery.h"
#include "core/log.h"
#include "core/osd.h"
#include "core/save_file.h"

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

/* ---- the log ------------------------------------------------------------ */

#define MAX_LINES 100

static char lines[MAX_LINES][1024];
static int line_count;

static void sink(void *user, const char *line)
{
	(void)user;
	if (line_count < MAX_LINES)
		snprintf(lines[line_count], sizeof lines[0], "%s", line);
	line_count++;
}

static void reset_log(void)
{
	lw_log_init(NULL, sink, NULL);
	line_count = 0;
}

/* How many lines have text. */
static int logged(const char *text)
{
	int i, n = 0;

	for (i = 0; i < line_count && i < MAX_LINES; i++)
		if (strstr(lines[i], text))
			n++;
	return n;
}

/* ---- rename, as on the PC or as libfat ---------------------------------- */

static bool rename_libfat; /* an existing name refused with EEXIST, as libfat does */
static int rename_fail;    /* the next renames that would go through fail (EIO) */
static int rename_pass;    /* ...after this many have gone through */

int __real_rename(const char *from, const char *to);
int __wrap_rename(const char *from, const char *to);

int __wrap_rename(const char *from, const char *to)
{
	struct stat st;

	if (rename_libfat && stat(to, &st) == 0) {
		errno = EEXIST;
		return -1;
	}
	if (rename_fail > 0 && rename_pass > 0) {
		rename_pass--;
	} else if (rename_fail > 0) {
		rename_fail--;
		errno = EIO;
		return -1;
	}
	return __real_rename(from, to);
}

/* ---- files ------------------------------------------------------------- */

static const char *path(const char *name)
{
	static char p[4][256];
	static unsigned n;
	char *out = p[n++ % 4];

	snprintf(out, sizeof p[0], "%s/%s", dir, name);
	return out;
}

static void put(const char *name, const void *data, size_t size)
{
	FILE *f = fopen(path(name), "wb");

	if (!f) {
		perror(path(name));
		exit(1);
	}
	fwrite(data, 1, size, f);
	fclose(f);
}

/* The file's size, or -1 if it is missing. */
static long file_size(const char *name)
{
	struct stat st;

	return stat(path(name), &st) == 0 ? (long)st.st_size : -1;
}

/* The file holds exactly size bytes equal to data. */
static int holds(const char *name, const void *data, size_t size)
{
	unsigned char buf[4096];
	FILE *f = fopen(path(name), "rb");
	size_t n;

	if (!f)
		return 0;
	n = fread(buf, 1, sizeof buf, f);
	fclose(f);
	return n == size && memcmp(buf, data, size) == 0;
}

static void remove_all(void)
{
	static const char *const names[] = {
		"g.srm", "g.srm.tmp", "g.srm.kept", "g.srm.kept2", "g.srm.kept3", "g.srm.kept4",
		"g.srm.kept5", "g.srm.kept6", "g.srm.kept7", "g.srm.kept8", "g.srm.kept9", "g.rtc",
		"g.rtc.tmp", "x.srm",
	};
	size_t i;

	for (i = 0; i < sizeof names / sizeof names[0]; i++)
		remove(path(names[i]));
	rmdir(path("g.srm"));
}

/* ---- a platform writer, for the battery's policy ------------------------ */

struct fake_io {
	unsigned writes, failures;
	bool busy, fail;
	unsigned last_slot;
	char last_path[LW_SAVE_PATH_MAX];
	unsigned char last[64];
	size_t last_size;
};

static bool fake_write(void *user, unsigned slot, const char *p, const void *data, size_t size)
{
	struct fake_io *io = user;

	if (io->busy)
		return false;
	io->writes++;
	io->last_slot = slot;
	snprintf(io->last_path, sizeof io->last_path, "%s", p);
	io->last_size = size < sizeof io->last ? size : sizeof io->last;
	memcpy(io->last, data, io->last_size);
	if (io->fail)
		io->failures++;
	return true;
}

static unsigned fake_failures(void *user)
{
	return ((struct fake_io *)user)->failures;
}

/* ---- tests ------------------------------------------------------------- */

static void test_path(void)
{
	char out[64];

	CHECK(lw_battery_path(out, sizeof out, "sd:/luwii/saves", "sd:/luwii/roms/Game (USA).gbc",
	                      ".srm"));
	CHECK(strcmp(out, "sd:/luwii/saves/Game (USA).srm") == 0);
	CHECK(lw_battery_path(out, sizeof out, "s", "roms/a.b.gb", ".rtc"));
	CHECK(strcmp(out, "s/a.b.rtc") == 0);
	CHECK(lw_battery_path(out, sizeof out, "s", "noext", ".srm"));
	CHECK(strcmp(out, "s/noext.srm") == 0);
	CHECK(lw_battery_path(out, sizeof out, "s", "dir.d/noext", ".srm")); /* a dot in the folder */
	CHECK(strcmp(out, "s/noext.srm") == 0);
	CHECK(lw_battery_path(out, sizeof out, "s", ".hidden", ".srm"));
	CHECK(strcmp(out, "s/.hidden.srm") == 0);
	CHECK(!lw_battery_path(out, 8, "saves", "game.gb", ".srm")); /* does not fit */
	CHECK(!lw_battery_path(out, sizeof out, "s", "roms/", ".srm")); /* no file name */
}

/* save_file: a write, read back; a second write replaces it. */
static void test_write_load(void)
{
	unsigned char a[16], b[16], mem[16];
	char kept[256];

	remove_all();
	reset_log();
	memset(a, 0xA5, sizeof a);
	memset(b, 0x5A, sizeof b);
	memset(mem, 0, sizeof mem);
	CHECK(lw_save_file_load(path("g.srm"), mem, sizeof mem, kept, sizeof kept) == LW_SAVE_NONE);
	CHECK(lw_save_file_write(path("g.srm"), a, sizeof a));
	CHECK(holds("g.srm", a, sizeof a));
	CHECK(file_size("g.srm.tmp") == -1);
	CHECK(lw_save_file_write(path("g.srm"), b, sizeof b));
	CHECK(holds("g.srm", b, sizeof b));
	CHECK(lw_save_file_load(path("g.srm"), mem, sizeof mem, kept, sizeof kept) == LW_SAVE_LOADED);
	CHECK(memcmp(mem, b, sizeof b) == 0);
	CHECK(logged("loaded "));
}

/* save_file: a write that stopped. */
static void test_unfinished(void)
{
	unsigned char old[16], cut[5], whole[16], mem[16];
	char kept[256];

	memset(old, 1, sizeof old);
	memset(cut, 2, sizeof cut);
	memset(whole, 3, sizeof whole);

	/* Stopped while writing the temporary file: the old save stays, the
	 * temporary one goes. */
	remove_all();
	reset_log();
	put("g.srm", old, sizeof old);
	put("g.srm.tmp", cut, sizeof cut);
	CHECK(lw_save_file_load(path("g.srm"), mem, sizeof mem, kept, sizeof kept) == LW_SAVE_LOADED);
	CHECK(memcmp(mem, old, sizeof old) == 0);
	CHECK(file_size("g.srm.tmp") == -1);
	CHECK(logged("an unfinished write was dropped"));

	/* Stopped between deleting the old save and the rename (the Wii): the
	 * temporary file is whole, and becomes the save. */
	remove_all();
	reset_log();
	put("g.srm.tmp", whole, sizeof whole);
	CHECK(lw_save_file_load(path("g.srm"), mem, sizeof mem, kept, sizeof kept) == LW_SAVE_LOADED);
	CHECK(memcmp(mem, whole, sizeof whole) == 0);
	CHECK(holds("g.srm", whole, sizeof whole));
	CHECK(file_size("g.srm.tmp") == -1);
	CHECK(logged("recovered from"));
}

/* save_file on libfat (the Wii): an existing save is deleted, then the new
 * one renamed. If that rename fails (a card failing), path.tmp is the only
 * copy: a later write never writes over it, it puts it back first. */
static void test_libfat(void)
{
	unsigned char v1[16], v2[16], v3[16], v4[16];

	memset(v1, 1, sizeof v1);
	memset(v2, 2, sizeof v2);
	memset(v3, 3, sizeof v3);
	memset(v4, 4, sizeof v4);
	remove_all();
	reset_log();
	rename_libfat = true;
	CHECK(lw_save_file_write(path("g.srm"), v1, sizeof v1)); /* no save yet: renamed */
	CHECK(holds("g.srm", v1, sizeof v1));
	CHECK(lw_save_file_write(path("g.srm"), v2, sizeof v2)); /* deleted, then renamed */
	CHECK(holds("g.srm", v2, sizeof v2));
	CHECK(file_size("g.srm.tmp") == -1);

	/* The rename after the delete fails. */
	rename_fail = 1;
	CHECK(!lw_save_file_write(path("g.srm"), v3, sizeof v3));
	CHECK(file_size("g.srm") == -1);
	CHECK(holds("g.srm.tmp", v3, sizeof v3));
	/* The next write cannot put it back either: it is left untouched. */
	reset_log();
	rename_fail = 1;
	CHECK(!lw_save_file_write(path("g.srm"), v4, sizeof v4));
	CHECK(holds("g.srm.tmp", v3, sizeof v3));
	CHECK(file_size("g.srm") == -1);
	CHECK(logged("cannot put"));
	/* Then it is put back first, and the new save written after it. */
	reset_log();
	CHECK(lw_save_file_write(path("g.srm"), v4, sizeof v4));
	CHECK(logged("put back from"));
	CHECK(holds("g.srm", v4, sizeof v4));
	CHECK(file_size("g.srm.tmp") == -1);
	rename_libfat = false;
	CHECK(rename_fail == 0);
}

/* LW_SAVE_KEEP_MAX files kept aside already: a save of another size is
 * left as it is, and never written over. */
static void test_keep_full(void)
{
	struct fake_io fio;
	struct lw_battery_io io = { &fio, fake_write, fake_failures };
	struct lw_battery b;
	unsigned char small[10], mem[16], before[16];
	char name[32], kept[256];
	unsigned n;
	uint32_t t;

	memset(small, 7, sizeof small);
	memset(before, 0xEE, sizeof before);
	remove_all();
	reset_log();
	for (n = 1; n <= LW_SAVE_KEEP_MAX; n++) {
		if (n == 1)
			snprintf(name, sizeof name, "g.srm.kept");
		else
			snprintf(name, sizeof name, "g.srm.kept%u", n);
		put(name, small, sizeof small);
	}
	put("g.srm", small, sizeof small);
	memcpy(mem, before, sizeof mem);
	CHECK(lw_save_file_load(path("g.srm"), mem, sizeof mem, kept, sizeof kept) ==
	      LW_SAVE_KEEP_FULL);
	CHECK(holds("g.srm", small, sizeof small));
	CHECK(memcmp(mem, before, sizeof mem) == 0);
	CHECK(logged("files are already kept aside"));

	reset_log();
	lw_osd_reset();
	memset(&fio, 0, sizeof fio);
	CHECK(lw_battery_open(&b, &io, dir, "g.gb", mem, sizeof mem, NULL, 0, 0));
	CHECK(!lw_battery_active(&b));
	CHECK(logged("will not be saved this time"));
	lw_osd_update(0);
	CHECK(lw_osd_showing());
	mem[0] = 1;
	for (t = 0; t < 10000; t += 16)
		lw_battery_tick(&b, t);
	CHECK(lw_battery_flush(&b, t));
	CHECK(fio.writes == 0);
	CHECK(holds("g.srm", small, sizeof small));
	lw_battery_close(&b);
}

/* Paths up to LW_SAVE_PATH_LEN_MAX are taken (path.kept9 fits); a longer
 * one is refused before any file is touched, and the player told. */
static void test_path_limit(void)
{
	struct fake_io fio;
	struct lw_battery_io io = { &fio, fake_write, fake_failures };
	struct lw_battery b;
	unsigned char ram[8] = { 0 };
	char p[LW_SAVE_PATH_MAX + 8], kept[8];
	size_t len;

	/* Folders that do not exist, each name short enough for Linux. */
	snprintf(p, sizeof p, "%s/no", dir);
	while ((len = strlen(p)) < LW_SAVE_PATH_LEN_MAX - 4)
		snprintf(p + len, sizeof p - len, "%s",
		         LW_SAVE_PATH_LEN_MAX - 4 - len > 100 ? "/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" : "a");
	snprintf(p + strlen(p), sizeof p - strlen(p), ".srm");
	CHECK(strlen(p) == LW_SAVE_PATH_LEN_MAX);

	reset_log();
	lw_osd_reset();
	memset(&fio, 0, sizeof fio);
	lw_battery_init(&b, &io);
	CHECK(lw_battery_add(&b, LW_BATTERY_SAVE_RAM, p, ram, sizeof ram, 0));
	CHECK(lw_battery_active(&b)); /* no file yet */
	CHECK(!logged("path too long"));
	lw_battery_close(&b);

	/* One character more. */
	snprintf(p + strlen(p) - 4, sizeof p - (strlen(p) - 4), "a.srm");
	CHECK(strlen(p) == LW_SAVE_PATH_LEN_MAX + 1);
	lw_battery_init(&b, &io);
	CHECK(lw_battery_add(&b, LW_BATTERY_SAVE_RAM, p, ram, sizeof ram, 0));
	CHECK(!lw_battery_active(&b));
	CHECK(logged("path too long"));
	lw_osd_update(0);
	CHECK(lw_osd_showing());
	lw_battery_close(&b);
	CHECK(lw_save_file_load(p, ram, sizeof ram, kept, sizeof kept) == LW_SAVE_FAILED);
	CHECK(!lw_save_file_write(p, ram, sizeof ram));
}

/* save_file: another size is kept aside, never loaded nor written over;
 * something unreadable fails, the memory untouched. */
static void test_wrong_file(void)
{
	unsigned char small[10], big[20], mem[16], before[16];
	char kept[256];

	memset(small, 7, sizeof small);
	memset(big, 8, sizeof big);
	memset(before, 0xEE, sizeof before);

	remove_all();
	reset_log();
	memcpy(mem, before, sizeof mem);
	put("g.srm", small, sizeof small);
	CHECK(lw_save_file_load(path("g.srm"), mem, sizeof mem, kept, sizeof kept) ==
	      LW_SAVE_KEPT_ASIDE);
	CHECK(strcmp(kept, path("g.srm.kept")) == 0);
	CHECK(holds("g.srm.kept", small, sizeof small));
	CHECK(file_size("g.srm") == -1);
	CHECK(memcmp(mem, before, sizeof mem) == 0);
	CHECK(logged("has 10 bytes, the game 16: kept aside as"));

	/* A second one goes next to the first. */
	reset_log();
	put("g.srm", big, sizeof big);
	CHECK(lw_save_file_load(path("g.srm"), mem, sizeof mem, kept, sizeof kept) ==
	      LW_SAVE_KEPT_ASIDE);
	CHECK(strcmp(kept, path("g.srm.kept2")) == 0);
	CHECK(holds("g.srm.kept2", big, sizeof big));
	CHECK(holds("g.srm.kept", small, sizeof small));
	CHECK(logged("has more than 16 bytes"));

	/* A folder where the file should be: cannot be read. */
	remove_all();
	reset_log();
	mkdir(path("g.srm"), 0777);
	CHECK(lw_save_file_load(path("g.srm"), mem, sizeof mem, kept, sizeof kept) == LW_SAVE_FAILED);
	CHECK(memcmp(mem, before, sizeof mem) == 0);
	CHECK(logged("cannot read"));
	rmdir(path("g.srm"));
}

/* The policy: written once the game stops changing the memory for
 * LW_BATTERY_QUIET_MS, checked every LW_BATTERY_CHECK_MS. */
static void test_policy(void)
{
	struct fake_io fio;
	struct lw_battery_io io = { &fio, fake_write, fake_failures };
	struct lw_battery b;
	unsigned char ram[8] = { 1, 2, 3, 4, 5, 6, 7, 8 }, rtc[4] = { 9, 9, 9, 9 };
	unsigned char saved[8] = { 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88 };
	unsigned char clock[4] = { 4, 3, 2, 1 };
	uint32_t t;

	remove_all();
	reset_log();
	lw_osd_reset();
	memset(&fio, 0, sizeof fio);
	put("g.srm", saved, sizeof saved);
	put("g.rtc", clock, sizeof clock);
	CHECK(lw_battery_open(&b, &io, dir, "roms/g.gb", ram, sizeof ram, rtc, sizeof rtc, 0));
	CHECK(lw_battery_active(&b));
	CHECK(memcmp(ram, saved, sizeof ram) == 0); /* loaded */
	CHECK(memcmp(rtc, clock, sizeof rtc) == 0);

	/* Nothing changes: nothing written. */
	for (t = 0; t <= 10000; t += 16)
		lw_battery_tick(&b, t);
	CHECK(fio.writes == 0);

	/* The game saves at 10.5 s: seen at the next check (within a second),
	 * written once 2 s pass without a change: not before 12.5 s, at the
	 * latest a check after 13.5 s. */
	ram[0] = 0xAB;
	for (t = 10500; t < 12400; t += 16)
		lw_battery_tick(&b, t);
	CHECK(fio.writes == 0);
	for (; t <= 14600; t += 16)
		lw_battery_tick(&b, t);
	CHECK(fio.writes == 1);
	CHECK(fio.last_slot == LW_BATTERY_SAVE_RAM);
	CHECK(strcmp(fio.last_path, path("g.srm")) == 0);
	CHECK(fio.last_size == sizeof ram && memcmp(fio.last, ram, sizeof ram) == 0);

	/* A game that keeps changing it: written after LW_BATTERY_MAX_WAIT_MS. */
	for (t = 20000; t < 20000 + LW_BATTERY_MAX_WAIT_MS + 2100; t += 16) {
		ram[1] = (unsigned char)t;
		lw_battery_tick(&b, t);
	}
	CHECK(fio.writes == 2);

	/* The writer busy: written at the next check after it frees. */
	for (; t < 60000; t += 16)
		lw_battery_tick(&b, t); /* the last change, written */
	CHECK(fio.writes == 3);
	ram[2] = 0;
	fio.busy = true;
	for (; t < 64000; t += 16)
		lw_battery_tick(&b, t);
	CHECK(fio.writes == 3);
	fio.busy = false;
	for (; t < 65100; t += 16)
		lw_battery_tick(&b, t);
	CHECK(fio.writes == 4);

	/* The clock too, in its own slot. */
	rtc[0] = 0x77;
	for (; t < 69000; t += 16)
		lw_battery_tick(&b, t);
	CHECK(fio.writes == 5 && fio.last_slot == LW_BATTERY_CLOCK);
	CHECK(strcmp(fio.last_path, path("g.rtc")) == 0);

	/* At exit: handed over at once, without waiting. */
	ram[3] = 0x42;
	CHECK(lw_battery_flush(&b, t));
	CHECK(fio.writes == 6 && fio.last_slot == LW_BATTERY_SAVE_RAM && fio.last[3] == 0x42);
	CHECK(lw_battery_flush(&b, t)); /* nothing new: nothing written */
	CHECK(fio.writes == 6);
	fio.busy = true;
	ram[3] = 0x43;
	CHECK(!lw_battery_flush(&b, t)); /* busy: call again */
	fio.busy = false;
	CHECK(lw_battery_flush(&b, t));
	CHECK(fio.writes == 7);
	lw_battery_close(&b);
	CHECK(logged("7 writes handed over, 0 failed"));
}

/* A failed write: everything again after LW_BATTERY_RETRY_MS, and the
 * player told. */
static void test_failure(void)
{
	struct fake_io fio;
	struct lw_battery_io io = { &fio, fake_write, fake_failures };
	struct lw_battery b;
	unsigned char ram[8] = { 0 }, rtc[4] = { 0 };
	uint32_t t, t0;

	remove_all();
	reset_log();
	lw_osd_reset();
	memset(&fio, 0, sizeof fio);
	put("g.srm", ram, sizeof ram);
	put("g.rtc", rtc, sizeof rtc);
	CHECK(lw_battery_open(&b, &io, dir, "g.gb", ram, sizeof ram, rtc, sizeof rtc, 0));
	fio.fail = true;
	ram[0] = 1;
	for (t = 0; t < 4100; t += 16)
		lw_battery_tick(&b, t);
	CHECK(fio.writes == 1 && fio.failures == 1);
	CHECK(!lw_osd_showing());
	fio.fail = false;
	/* Seen at the next check; the retry waits. */
	for (; t < 4000 + LW_BATTERY_RETRY_MS; t += 16)
		lw_battery_tick(&b, t);
	CHECK(fio.writes == 1);
	CHECK(logged("1 write of the battery save failed"));
	lw_osd_update(t);
	CHECK(lw_osd_showing());
	/* Then both are written, the clock too (it may have been the one). */
	for (; t < 7000 + LW_BATTERY_RETRY_MS; t += 16)
		lw_battery_tick(&b, t);
	CHECK(fio.writes == 3);

	/* Another failure soon after: logged, but no new note on screen. */
	lw_osd_update(t + LW_OSD_SHOW_MS + 100);
	CHECK(!lw_osd_showing());
	t += LW_OSD_SHOW_MS + 100;
	fio.fail = true;
	ram[0] = 2;
	for (t0 = t; t < t0 + LW_BATTERY_QUIET_MS + 3100; t += 16)
		lw_battery_tick(&b, t);
	CHECK(logged("of the battery save failed") == 2);
	lw_osd_update(t);
	CHECK(!lw_osd_showing());
	/* Still failing LW_BATTERY_WARN_MS after the note: a new one. */
	for (; t < 5000 + LW_BATTERY_WARN_MS + 2 * LW_BATTERY_RETRY_MS; t += 16)
		lw_battery_tick(&b, t);
	lw_osd_update(t);
	CHECK(lw_osd_showing());
	lw_battery_close(&b);
}

/* No file yet: written once at the start, without a change, after the
 * quiet time; a file kept aside too. */
static void test_first_write(void)
{
	struct fake_io fio;
	struct lw_battery_io io = { &fio, fake_write, fake_failures };
	struct lw_battery b;
	unsigned char ram[8] = { 0 }, rtc[4] = { 1, 2, 3, 4 }, odd[3] = { 0 };
	uint32_t t;

	remove_all();
	reset_log();
	memset(&fio, 0, sizeof fio);
	put("g.srm", odd, sizeof odd); /* another size: kept aside */
	CHECK(lw_battery_open(&b, &io, dir, "g.gb", ram, sizeof ram, rtc, sizeof rtc, 0));
	CHECK(logged("no clock yet"));
	for (t = 0; t < LW_BATTERY_QUIET_MS - 100; t += 16)
		lw_battery_tick(&b, t);
	CHECK(fio.writes == 0);
	for (; t < LW_BATTERY_QUIET_MS + 1100; t += 16)
		lw_battery_tick(&b, t);
	CHECK(fio.writes == 2);
	CHECK(fio.last_slot == LW_BATTERY_CLOCK && memcmp(fio.last, rtc, sizeof rtc) == 0);
	for (; t < 20000; t += 16)
		lw_battery_tick(&b, t);
	CHECK(fio.writes == 2); /* once */
	lw_battery_close(&b);
}

/* A file that could not be read is never written over. */
static void test_unreadable(void)
{
	struct fake_io fio;
	struct lw_battery_io io = { &fio, fake_write, fake_failures };
	struct lw_battery b;
	unsigned char ram[8] = { 0 };
	uint32_t t;

	remove_all();
	reset_log();
	memset(&fio, 0, sizeof fio);
	mkdir(path("g.srm"), 0777);
	CHECK(lw_battery_open(&b, &io, dir, "g.gb", ram, sizeof ram, NULL, 0, 0));
	CHECK(!lw_battery_active(&b));
	CHECK(logged("will not be saved this time"));
	ram[0] = 1;
	for (t = 0; t < 10000; t += 16)
		lw_battery_tick(&b, t);
	CHECK(lw_battery_flush(&b, t));
	CHECK(fio.writes == 0);
	lw_battery_close(&b);
	rmdir(path("g.srm"));
}

/* Without a save directory, or a game without a battery: nothing. */
static void test_off(void)
{
	struct lw_battery b;
	unsigned char ram[8] = { 0 };

	reset_log();
	CHECK(lw_battery_open(&b, NULL, NULL, "g.gb", ram, sizeof ram, NULL, 0, 0));
	CHECK(!lw_battery_active(&b));
	CHECK(logged("no save directory"));
	lw_battery_close(&b);
	CHECK(lw_battery_open(&b, NULL, dir, "g.gb", NULL, 0, NULL, 0, 0));
	CHECK(!lw_battery_active(&b));
	lw_battery_close(&b);
}

/* The PC's io (NULL): written to the card at once. */
static void test_own_io(void)
{
	struct lw_battery b;
	unsigned char ram[8] = { 0 };
	uint32_t t;

	remove_all();
	reset_log();
	CHECK(lw_battery_open(&b, NULL, dir, "x.gbc", ram, sizeof ram, NULL, 0, 0));
	ram[5] = 5;
	for (t = 0; t < 4100; t += 16)
		lw_battery_tick(&b, t);
	CHECK(holds("x.srm", ram, sizeof ram));
	ram[6] = 6;
	CHECK(lw_battery_flush(&b, t));
	CHECK(holds("x.srm", ram, sizeof ram));
	CHECK(lw_battery_failures(&b) == 0);
	lw_battery_close(&b);
}

/* #109: the saves of before (one folder) move to the core's. */
static void test_adopt(void)
{
	static const unsigned char a[] = "old save", b[] = "new save", c[] = "clock";
	const char *got;
	char old_dir[256], new_dir[256];

	snprintf(old_dir, sizeof old_dir, "%s", path("old"));
	snprintf(new_dir, sizeof new_dir, "%s", path("new"));
	mkdir(old_dir, 0777);
	mkdir(new_dir, 0777);

	/* Both files move; the ROM's folder does not matter. */
	reset_log();
	rename_libfat = true;
	put("old/g.srm", a, sizeof a);
	put("old/g.rtc", c, sizeof c);
	got = lw_battery_adopt(old_dir, new_dir, "sd:/luwii/roms/g.gb");
	CHECK(got == new_dir);
	CHECK(holds("new/g.srm", a, sizeof a) && holds("new/g.rtc", c, sizeof c));
	CHECK(file_size("old/g.srm") < 0 && file_size("old/g.rtc") < 0);
	CHECK(logged("moved ") == 2);

	/* Nothing to move: nothing logged. */
	reset_log();
	CHECK(lw_battery_adopt(old_dir, new_dir, "g.zip") == new_dir);
	CHECK(line_count == 0);

	/* The core's folder has its own: the old one stays, untouched. */
	reset_log();
	put("old/g.srm", b, sizeof b);
	CHECK(lw_battery_adopt(old_dir, new_dir, "g.gb") == new_dir);
	CHECK(holds("new/g.srm", a, sizeof a) && holds("old/g.srm", b, sizeof b));
	CHECK(logged("is not moved") == 1);
	remove(path("old/g.srm"));
	remove(path("new/g.srm"));
	remove(path("new/g.rtc"));

	/* The first move fails: nothing moved, the old folder used. */
	reset_log();
	put("old/g.srm", a, sizeof a);
	put("old/g.rtc", c, sizeof c);
	rename_fail = 1;
	CHECK(lw_battery_adopt(old_dir, new_dir, "g.gb") == old_dir);
	CHECK(holds("old/g.srm", a, sizeof a) && holds("old/g.rtc", c, sizeof c));
	CHECK(file_size("new/g.srm") < 0 && file_size("new/g.rtc") < 0);
	CHECK(logged("could not move") == 1);

	/* The second fails: the first is moved back, both stay together. */
	reset_log();
	rename_pass = 1;
	rename_fail = 1;
	CHECK(lw_battery_adopt(old_dir, new_dir, "g.gb") == old_dir);
	CHECK(holds("old/g.srm", a, sizeof a) && holds("old/g.rtc", c, sizeof c));
	CHECK(file_size("new/g.srm") < 0 && file_size("new/g.rtc") < 0);
	CHECK(logged("moved ") == 1 && logged("could not move") == 1 && logged("back to") == 0);
	CHECK(rename_fail == 0 && rename_pass == 0);

	/* The second fails and so does the undo: the .srm is in the new
	 * folder, so that one is used (the .rtc left behind, logged). */
	reset_log();
	rename_pass = 1;
	rename_fail = 2;
	CHECK(lw_battery_adopt(old_dir, new_dir, "g.gb") == new_dir);
	CHECK(holds("new/g.srm", a, sizeof a) && holds("old/g.rtc", c, sizeof c));
	CHECK(logged("back to") == 1 && logged("are read from") == 1);
	rename(path("new/g.srm"), path("old/g.srm"));

	/* The new folder has its .srm, and the .rtc's move fails: the new
	 * folder is used, where the game's save RAM is. */
	reset_log();
	put("new/g.srm", b, sizeof b);
	rename_fail = 1;
	CHECK(lw_battery_adopt(old_dir, new_dir, "g.gb") == new_dir);
	CHECK(holds("new/g.srm", b, sizeof b) && holds("old/g.srm", a, sizeof a));
	CHECK(holds("old/g.rtc", c, sizeof c) && file_size("new/g.rtc") < 0);
	CHECK(logged("is not moved") == 1 && logged("could not move") == 1);
	remove(path("new/g.srm"));
	remove(path("old/g.srm"));
	remove(path("old/g.rtc"));

	/* A power cut in v0.1.0 between the delete and the rename left only
	 * the .tmp: it moves too, and loading in the new folder recovers it. */
	reset_log();
	put("old/g.srm.tmp", a, sizeof a);
	CHECK(lw_battery_adopt(old_dir, new_dir, "g.gb") == new_dir);
	CHECK(file_size("old/g.srm.tmp") < 0 && holds("new/g.srm.tmp", a, sizeof a));
	{
		unsigned char mem[sizeof a];

		CHECK(lw_save_file_load(path("new/g.srm"), mem, sizeof mem, NULL, 0) == LW_SAVE_LOADED);
		CHECK(memcmp(mem, a, sizeof a) == 0 && holds("new/g.srm", a, sizeof a));
	}
	remove(path("new/g.srm"));

	/* The new folder's newest save is its .tmp alone; an old .srm is not
	 * moved over it (loading would take the old one and drop the .tmp). */
	reset_log();
	put("new/g.srm.tmp", b, sizeof b);
	put("old/g.srm", a, sizeof a);
	CHECK(lw_battery_adopt(old_dir, new_dir, "g.gb") == new_dir);
	CHECK(holds("new/g.srm.tmp", b, sizeof b) && holds("old/g.srm", a, sizeof a));
	CHECK(file_size("new/g.srm") < 0 && logged("is not moved") == 1);
	remove(path("new/g.srm.tmp"));
	remove(path("old/g.srm"));

	rename_libfat = false;
	remove(path("old/g.srm"));
	remove(path("old/g.rtc"));
	rmdir(old_dir);
	rmdir(new_dir);
}

int main(void)
{
	snprintf(dir, sizeof dir, "/tmp/test_battery.XXXXXX");
	if (!mkdtemp(dir)) {
		perror("mkdtemp");
		return 1;
	}
	test_path();
	test_write_load();
	test_unfinished();
	test_wrong_file();
	test_libfat();
	test_keep_full();
	test_path_limit();
	test_policy();
	test_failure();
	test_first_write();
	test_unreadable();
	test_off();
	test_own_io();
	test_adopt();
	remove_all();
	rmdir(dir);
	if (failures) {
		fprintf(stderr, "test_battery: %d failure(s)\n", failures);
		return 1;
	}
	printf("test_battery: all checks passed\n");
	return 0;
}
