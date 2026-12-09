/* The crash report and screen (#39): the report's fields, its registers
 * and the log's recent lines, cut to the buffer but always ended; the
 * screen's technical lines, cut to the screen; and the screen compared
 * with reference images (tests/osd/crash-*.ppm, made by this program and
 * checked by eye; regenerate with: test_crash tests/osd OUT --update),
 * with a negative control.
 *
 * Usage: test_crash REFERENCE_DIR OUTPUT_DIR [--update] */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/crash.h"
#include "core/log.h"
#include "core/osd.h"

static int failures;

#define CHECK(cond)                                                      \
	do {                                                             \
		if (!(cond)) {                                           \
			fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
			failures++;                                      \
		}                                                        \
	} while (0)

#define W LW_CRASH_SCREEN_W
#define H LW_CRASH_SCREEN_H

static uint32_t pix[W * H], sd_pix[W * H];
static char report[LW_CRASH_REPORT_MAX];

static void sink(void *user, const char *line)
{
	(void)user, (void)line;
}

static uint32_t clock_ms(void)
{
	return 1234;
}

static void draw(const struct lw_crash_screen *s)
{
	int y;

	for (y = 0; y < H; y++)
		lw_crash_screen_row(s, y, pix + (size_t)y * W);
}

static bool write_ppm(const char *path)
{
	FILE *f = fopen(path, "wb");
	int i;

	if (!f)
		return false;
	fprintf(f, "P6\n%d %d\n255\n", W, H);
	for (i = 0; i < W * H; i++) {
		fputc((int)(pix[i] >> 16 & 0xFF), f);
		fputc((int)(pix[i] >> 8 & 0xFF), f);
		fputc((int)(pix[i] & 0xFF), f);
	}
	return fclose(f) == 0;
}

static bool same_file(const char *a, const char *b)
{
	FILE *fa = fopen(a, "rb"), *fb = fopen(b, "rb");
	bool same = fa && fb;
	int ca, cb;

	while (same) {
		ca = fgetc(fa);
		cb = fgetc(fb);
		if (ca != cb)
			same = false;
		if (ca == EOF || cb == EOF)
			break;
	}
	if (fa)
		fclose(fa);
	if (fb)
		fclose(fb);
	return same;
}

/* Draws s, writes it to OUT (or REFERENCE with --update) and compares. */
static void reference(const char *ref, const char *out, bool update, const char *name,
                      const struct lw_crash_screen *s)
{
	char rpath[512], opath[512];

	snprintf(rpath, sizeof rpath, "%s/%s", ref, name);
	snprintf(opath, sizeof opath, "%s/%s", out, name);
	draw(s);
	CHECK(write_ppm(update ? rpath : opath));
	if (!update && !same_file(rpath, opath)) {
		fprintf(stderr, "%s differs from %s (look at both; --update if the change is right)\n",
		        opath, rpath);
		failures++;
	}
}

static size_t count_color(int y0, int y1, uint32_t color)
{
	size_t n = 0;
	int i;

	for (i = y0 * W; i < y1 * W; i++)
		n += pix[i] == color;
	return n;
}

/* A crash on the Wii, as the screen's preview showed. */
static void wii_crash(struct lw_crash *c)
{
	static const char *const gpr[] = { "r0", "r1", "r2", "r3", "r4", "r5" };
	static const uint64_t stack[] = { 0x8003A1C8, 0x80019E30, 0x80004B7C, 0x80003F10,
		                          0x80003E00, 0x80003D00, 0x80003C00, 0x80003B00 };
	size_t i;

	memset(c, 0, sizeof *c);
	c->platform = "wii";
	c->version = "0.1.0";
	c->build = "cb91ae550242";
	c->core = "fceumm";
	c->what = "DSI (a bad memory access)";
	c->thread = "the game's";
	c->digits = 8;
	c->has_address = true;
	c->address = 0;
	c->pc = 0x8003A1F4;
	for (i = 0; i < sizeof stack / sizeof stack[0]; i++)
		c->stack[c->n_stack++] = stack[i];
	for (i = 0; i < sizeof gpr / sizeof gpr[0]; i++)
		lw_crash_add_reg(c, gpr[i], 0x80000000u + i);
	lw_crash_add_reg(c, "lr", 0x8003A1C8);
	lw_crash_add_reg(c, "dsisr", 0x42000000);
}

int main(int argc, char **argv)
{
	struct lw_crash c;
	struct lw_crash_screen s;
	bool update = argc > 3 && strcmp(argv[3], "--update") == 0;
	size_t len, i;
	char small[64];

	if (argc < 3) {
		fprintf(stderr, "usage: test_crash REFERENCE_DIR OUTPUT_DIR [--update]\n");
		return 2;
	}
	lw_log_init(clock_ms, sink, NULL);
	LW_LOGI("fe", "loaded sd:/luwii/roms/Game.nes with fceumm");
	LW_LOGW("pace", "a line before the crash");

	/* The report: every field, the registers, the log, the end. */
	wii_crash(&c);
	len = lw_crash_report(report, sizeof report, &c);
	CHECK(len == strlen(report));
	CHECK(strstr(report, "\nversion: 0.1.0\n") != NULL);
	CHECK(strstr(report, "\nbuild: cb91ae550242\n") != NULL);
	CHECK(strstr(report, "\nplatform: wii\n") != NULL);
	CHECK(strstr(report, "\ncore: fceumm\n") != NULL);
	CHECK(strstr(report, "\nwhat: DSI (a bad memory access)\n") != NULL);
	CHECK(strstr(report, "\nthread: the game's\n") != NULL);
	CHECK(strstr(report, "\naddress: 00000000\n") != NULL);
	CHECK(strstr(report, "\npc: 8003A1F4\n") != NULL);
	CHECK(strstr(report, "\nbase:") == NULL);
	CHECK(strstr(report, "\nstack: 8003A1C8 80019E30 80004B7C") != NULL);
	/* Four to a line: the fifth starts the next. */
	CHECK(strstr(report, "\n  r0   80000000  r1   80000001  r2   80000002  r3   80000003\n"
	                     "  r4   80000004  r5   80000005  lr   8003A1C8  dsisr 42000000\n") != NULL);
	CHECK(strstr(report, "  [  1234 ms] [fe  ] I loaded sd:/luwii/roms/Game.nes with fceumm\n")
	      != NULL);
	CHECK(strstr(report, "  [  1234 ms] [pace] W a line before the crash\n") != NULL);
	CHECK(len > 0 && strcmp(report + len - strlen("end of the report\n"),
	                        "end of the report\n") == 0);

	/* No address, a PC's 16 digits and its load address. */
	c.has_address = false;
	c.digits = 16;
	c.has_base = true;
	c.base = 0x55550000;
	lw_crash_report(report, sizeof report, &c);
	CHECK(strstr(report, "\naddress:") == NULL);
	CHECK(strstr(report, "\npc: 000000008003A1F4\n") != NULL);
	CHECK(strstr(report, "\nbase: 0000000055550000\n") != NULL);
	/* Empty fields are left out. */
	c.build = "";
	c.core = "";
	c.thread = NULL;
	lw_crash_report(report, sizeof report, &c);
	CHECK(strstr(report, "\nbuild:") == NULL && strstr(report, "\ncore:") == NULL &&
	      strstr(report, "\nthread:") == NULL);

	/* Cut to the buffer, always ended. */
	memset(small, 'x', sizeof small);
	len = lw_crash_report(small, sizeof small, &c);
	CHECK(len == sizeof small - 1 && small[sizeof small - 1] == '\0');
	CHECK(lw_crash_report(small, 1, &c) == 0 && small[0] == '\0');

	/* Registers past the room are dropped. */
	for (i = 0; i < LW_CRASH_REGS_MAX + 5; i++)
		lw_crash_add_reg(&c, "x", i);
	CHECK(c.n_regs == LW_CRASH_REGS_MAX);

	/* The screen's technical lines, each within the screen. */
	wii_crash(&c);
	lw_crash_screen_init(&s, &c, "luwii/crash/3.txt");
	CHECK(s.saved == LW_CRASH_SAVING && s.home);
	CHECK(strcmp(s.path, "luwii/crash/3.txt") == 0);
	CHECK(strcmp(s.tech[0], "DSI (a bad memory access) at 8003A1F4, LR 8003A1C8") == 0);
	CHECK(strcmp(s.tech[1], "memory address 00000000, thread: the game's") == 0);
	CHECK(strcmp(s.tech[2], "stack 8003A1C8 80019E30 80004B7C 80003F10 80003E00 80003D00 "
	                        "80003C00") == 0);
	CHECK(strcmp(s.tech[3], "LuWii 0.1.0, build cb91ae550242, core fceumm") == 0);
	for (i = 0; i < LW_CRASH_TECH_LINES; i++)
		CHECK(strlen(s.tech[i]) <= LW_CRASH_LINE_MAX);
	c.digits = 16;
	lw_crash_screen_init(&s, &c, "luwii/crash/a-path-much-longer-than-the-screen-has-room-for-"
	                             "on-one-line.txt");
	for (i = 0; i < LW_CRASH_TECH_LINES; i++)
		CHECK(strlen(s.tech[i]) <= LW_CRASH_LINE_MAX);
	CHECK(strlen(s.path) == LW_CRASH_LINE_MAX);
	/* No address and no thread: the line is empty. */
	c.has_address = false;
	c.thread = "";
	lw_crash_screen_init(&s, &c, "luwii/crash/3.txt");
	CHECK(s.tech[1][0] == '\0');

	/* The screens, as the preview: saved, not saved, and while saving. */
	wii_crash(&c);
	lw_crash_screen_init(&s, &c, "luwii/crash/3.txt");
	s.saved = LW_CRASH_SAVED;
	reference(argv[1], argv[2], update, "crash-saved-640x480.ppm", &s);
	CHECK(count_color(32, 48, LW_OSD_COLOR_GOLD) > 100);       /* the title */
	CHECK(count_color(56, 58, LW_OSD_COLOR_GOLD) == 2 * 560);  /* its rule */
	CHECK(count_color(138, 154, LW_OSD_COLOR_GOLD) > 100);     /* the file */
	CHECK(count_color(300, 372, 0xFF7A6A5Au) > 500);           /* technical lines */
	CHECK(count_color(0, 32, LW_OSD_COLOR_PANEL) == (size_t)W * 32);
	s.saved = LW_CRASH_NOT_SAVED;
	s.home = false;
	reference(argv[1], argv[2], update, "crash-not-saved-640x480.ppm", &s);
	CHECK(count_color(138, 154, LW_OSD_COLOR_GOLD) == 0);      /* no file named */
	s.saved = LW_CRASH_SAVING;
	s.home = true;
	reference(argv[1], argv[2], update, "crash-saving-640x480.ppm", &s);

	/* From a USB drive: the second line names it, nothing else moves. */
	s.saved = LW_CRASH_SAVED;
	draw(&s);
	memcpy(sd_pix, pix, sizeof pix);
	s.usb = true;
	draw(&s);
	{
		int y, x, differ_in = 0, differ_out = 0;

		for (y = 0; y < H; y++)
			for (x = 0; x < W; x++)
				if (pix[y * W + x] != sd_pix[y * W + x]) {
					if (y >= 114 && y < 130)
						differ_in++;
					else
						differ_out++;
				}
		CHECK(differ_in > 0 && differ_out == 0);
	}
	s.usb = false;

	/* Negative control: one character changed must not match. */
	if (!update) {
		char rpath[512], cpath[512];

		s.saved = LW_CRASH_SAVED;
		s.path[12] = '4';
		draw(&s);
		snprintf(rpath, sizeof rpath, "%s/crash-saved-640x480.ppm", argv[1]);
		snprintf(cpath, sizeof cpath, "%s/crash-changed.ppm", argv[2]);
		CHECK(write_ppm(cpath) && !same_file(rpath, cpath));
	}

	if (failures) {
		fprintf(stderr, "test_crash: %d failure(s)\n", failures);
		return 1;
	}
	printf("test_crash: ok\n");
	return 0;
}
