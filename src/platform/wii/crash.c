/* Crash reports on the Wii (#39): our own handler of the CPU's exceptions
 * in place of libogc's red screen.
 *
 * libogc calls PPCExcptCurPanicFn for an exception it does not handle (a
 * bad memory access, a bad jump, an invalid instruction...), on its
 * exception stack, with the CPU's interrupts off. Without interrupts
 * nothing that waits for IOS works: no SD card, no Wii Remote. So the
 * handler only copies what it needs (the registers, the return addresses
 * of the stack, checked to lie in RAM before each read) and, if the code
 * that failed ran with interrupts on, returns from the exception into
 * crash_continue: the same thread, on a stack of its own, at the highest
 * priority, interrupts on. There:
 *
 *   - the main thread is suspended if another thread failed (it would go
 *     on drawing the game), the sound paused;
 *   - the screen (core/crash.c, the preview approved for #39) is drawn by
 *     the CPU straight into a TV framebuffer, a row at a time: the GPU may
 *     be what failed. "Saving a report...";
 *   - a thread of its own writes the report (core/crash.h's text) to
 *     luwii/crash/<n>.txt, as the thread that failed may hold the card's
 *     lock: after 10 s without an answer, the screen says it could not;
 *   - RESET, HOME (Wii Remote, Classic) or Start + Z (GameCube) leaves for
 *     the loader through _exit, as the program's own end; the power button
 *     turns the Wii off. A run with no one watching (--frames) leaves by
 *     itself once the report is written.
 *
 * If the failed code had interrupts off (an interrupt handler, a critical
 * section), returning there would not be safe: the screen is drawn from
 * the exception itself, says the report was not saved, and only RESET
 * (read directly) leaves, as libogc's red screen does. A second exception
 * while handling one falls back to that red screen.
 *
 * At start, lw_wii_crash_install also says (a warning in the log) when an
 * earlier run left a report not yet seen: luwii/crash/noticed.dat keeps
 * the last number seen. */
#define _DEFAULT_SOURCE /* usleep */
#include "platform/wii/wii.h"

#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <aesndlib.h>
#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/machine/processor.h>
#include <tuxedo/ppc/exception.h>
#include <wiiuse/wpad.h>

#include "core/crash.h"
#include "core/osd.h"
#include "core/save_file.h"
#include "core/version.h"

#define MOD "crash"

#define PATH_LEN 256
#define FILE_LEN (PATH_LEN + 32)
#define NOTICED_BYTES 16
#define MAX_THREADS 8
#define CONTINUE_STACK (32 * 1024)
#define WRITER_STACK (16 * 1024)
#define WRITER_PRIORITY 100 /* above every other thread, below crash_continue */
#define WRITER_NO_TIMESLICE 0x80
#define POLL_MS 20
#define SAVE_WAIT_MS 10000
#define UNATTENDED_EXIT_MS 1000
/* libogc's red screen draws at this address: MEM1's last megabyte, above
 * the arena (checked at install), so nothing else is there. */
#define PANIC_XFB 0xC1700000u
#define PANIC_XFB_END_K0 0x81800000u
#define PANIC_XFB_K0 0x81700000u

/* libogc's own, not in its headers (its red screen, default_panic.c,
 * declares them the same way). */
extern void VIDEO_SetFramebuffer(void *fb);
extern void __reload(void);
extern void __libogc_panic(unsigned exid, PPCContext *ctx);

static bool installed, unattended, panic_xfb_ok;
static char report_path[FILE_LEN];
static char shown_path[LW_CRASH_LINE_MAX + 1];
static const char *volatile core_name = "";
static lwp_t main_thread = LWP_THREAD_NULL;
static struct {
	lwp_t thread;
	const char *name;
} threads[MAX_THREADS];
static unsigned n_threads;

/* Filled by the exception handler, read by crash_continue. */
static volatile int crashes;
static struct lw_crash crash;
static const char *const gpr_names[32] = {
	"r0",  "r1",  "r2",  "r3",  "r4",  "r5",  "r6",  "r7",  "r8",  "r9",  "r10",
	"r11", "r12", "r13", "r14", "r15", "r16", "r17", "r18", "r19", "r20", "r21",
	"r22", "r23", "r24", "r25", "r26", "r27", "r28", "r29", "r30", "r31"
};

static u8 continue_stack[CONTINUE_STACK] ATTRIBUTE_ALIGN(32);
static u8 writer_stack[WRITER_STACK] ATTRIBUTE_ALIGN(32);
static char report[LW_CRASH_REPORT_MAX];
static struct lw_crash_screen screen;
static volatile bool written, write_ok, reset_now, power_now;

static void on_panic(unsigned exid, PPCContext *ctx);

/* ---- at start ---------------------------------------------------------- */

/* The highest n of the crash folder's <n>.txt (0: none). */
static unsigned last_report(const char *dir)
{
	DIR *d = opendir(dir);
	struct dirent *e;
	unsigned last = 0;

	if (!d)
		return 0;
	while ((e = readdir(d)) != NULL) {
		char *end;
		unsigned long n = strtoul(e->d_name, &end, 10);

		if (end != e->d_name && strcmp(end, ".txt") == 0 && n > last && n < 1000000)
			last = (unsigned)n;
	}
	closedir(d);
	return last;
}

/* An earlier run's report not seen yet: a warning, and noticed.dat moves
 * on (written only then). */
static void notice(const char *dir, unsigned last)
{
	char path[FILE_LEN], rec[NOTICED_BYTES];
	unsigned long seen = 0;
	enum lw_save_load r;

	snprintf(path, sizeof path, "%s/noticed.dat", dir);
	memset(rec, 0, sizeof rec);
	r = lw_save_file_load(path, rec, sizeof rec, NULL, 0);
	if (r == LW_SAVE_LOADED) {
		rec[sizeof rec - 1] = '\0';
		seen = strtoul(rec, NULL, 10);
	}
	if (last <= seen)
		return;
	if (last - seen == 1)
		LW_LOGW(MOD, "LuWii stopped working in an earlier run: its report is luwii/crash/%u.txt",
		        last);
	else
		LW_LOGW(MOD, "LuWii stopped working in %lu earlier runs: the last report is "
		             "luwii/crash/%u.txt", (unsigned long)last - seen, last);
	if (r == LW_SAVE_FAILED || r == LW_SAVE_KEEP_FULL)
		return;
	memset(rec, 0, sizeof rec);
	snprintf(rec, sizeof rec, "%u", last);
	lw_save_file_write(path, rec, sizeof rec);
}

void lw_wii_crash_install(const char *base, bool no_one_watching)
{
	char dir[PATH_LEN];
	unsigned last;

	snprintf(dir, sizeof dir, "%s/crash", base);
	mkdir(dir, 0777);
	last = last_report(dir);
	notice(dir, last);
	snprintf(report_path, sizeof report_path, "%s/%u.txt", dir, last + 1);
	snprintf(shown_path, sizeof shown_path, "luwii/crash/%u.txt", last + 1);
	unattended = no_one_watching;
	panic_xfb_ok = (u32)SYS_GetArena1Hi() <= PANIC_XFB_K0;
	main_thread = LWP_GetSelf();
	lw_wii_crash_thread(main_thread, "main");
	installed = true;
	LW_LOGD(MOD, "crash handler on: a report would go to %s; its screen at %s", report_path,
	        panic_xfb_ok ? "MEM1's last megabyte" : "the game's framebuffer");
	PPCExcptCurPanicFn = on_panic;
}

void lw_wii_crash_thread(uint32_t thread, const char *name)
{
	unsigned i;

	for (i = 0; i < n_threads; i++)
		if (strcmp(threads[i].name, name) == 0)
			break;
	if (i == MAX_THREADS)
		return;
	threads[i].thread = thread;
	threads[i].name = name;
	if (i == n_threads)
		n_threads++;
}

void lw_wii_crash_set_core(const char *name)
{
	core_name = name ? name : "";
}

void lw_wii_crash_test(void)
{
	/* Through a volatile address: the compiler may not turn a literal
	 * null write into a trap of its own. */
	volatile uintptr_t zero = 0;

	*(volatile u32 *)zero = 39; /* the planted crash (tests/dolphin.py looks for this line) */
}

/* ---- the screen ---------------------------------------------------------- */

static u8 clamp(int v)
{
	return (u8)(v < 0 ? 0 : v > 255 ? 255 : v);
}

/* Two ARGB pixels as one YUY2 word (BT.601, studio range), as the TV's
 * framebuffer holds them. */
static u32 yuyv(u32 a, u32 b)
{
	int r1 = (int)(a >> 16 & 0xFF), g1 = (int)(a >> 8 & 0xFF), b1 = (int)(a & 0xFF);
	int r2 = (int)(b >> 16 & 0xFF), g2 = (int)(b >> 8 & 0xFF), b2 = (int)(b & 0xFF);
	int r = (r1 + r2) / 2, g = (g1 + g2) / 2, bl = (b1 + b2) / 2;
	u8 y1 = clamp(((66 * r1 + 129 * g1 + 25 * b1 + 128) >> 8) + 16);
	u8 y2 = clamp(((66 * r2 + 129 * g2 + 25 * b2 + 128) >> 8) + 16);
	u8 u = clamp(((-38 * r - 74 * g + 112 * bl + 128) >> 8) + 128);
	u8 v = clamp(((112 * r - 94 * g - 18 * bl + 128) >> 8) + 128);

	return (u32)y1 << 24 | (u32)u << 16 | (u32)y2 << 8 | v;
}

/* The screen into a framebuffer of the TV's mode, centred, and on the TV
 * at once. */
static void show(void)
{
	static u32 row[LW_CRASH_SCREEN_W];
	GXRModeObj *mode = lw_wii_video_mode();
	u32 *fb;
	int w, h, x0, y0, x, y;

	if (!mode)
		return; /* no video mode at all: nothing can be shown */
	fb = panic_xfb_ok ? (u32 *)PANIC_XFB : (u32 *)lw_wii_video_xfb();
	if (!fb)
		return;
	w = mode->fbWidth;
	h = mode->xfbHeight;
	x0 = w > LW_CRASH_SCREEN_W ? (w - LW_CRASH_SCREEN_W) / 2 : 0;
	y0 = h > LW_CRASH_SCREEN_H ? (h - LW_CRASH_SCREEN_H) / 2 : 0;
	for (y = 0; y < h; y++) {
		u32 *line = fb + (size_t)y * (size_t)w / 2;
		int sy = y - y0;

		if (sy >= 0 && sy < LW_CRASH_SCREEN_H)
			lw_crash_screen_row(&screen, sy, row);
		for (x = 0; x + 1 < w; x += 2) {
			int sx = x - x0;
			u32 a = LW_OSD_COLOR_PANEL, b = LW_OSD_COLOR_PANEL;

			if (sy >= 0 && sy < LW_CRASH_SCREEN_H && sx >= 0 && sx + 1 < LW_CRASH_SCREEN_W) {
				a = row[sx];
				b = row[sx + 1];
			}
			line[x / 2] = yuyv(a, b);
		}
	}
	VIDEO_SetFramebuffer(fb);
}

/* ---- in the exception ---------------------------------------------------- */

static bool in_ram(u32 a)
{
	return (a & 3) == 0 && ((a >= 0x80000000u && a < 0x81800000u) ||
	                        (a >= 0x90000000u && a < 0x94000000u));
}

static const char *what_of(unsigned exid)
{
	switch (exid) {
	case PPC_EXCPT_DSI:
		return "DSI (a bad memory access)";
	case PPC_EXCPT_ISI:
		return "ISI (a jump to a bad address)";
	case PPC_EXCPT_ALIGN:
		return "Alignment (a misaligned memory access)";
	case PPC_EXCPT_UNDEF:
		return "Program (an invalid instruction or a trap)";
	case PPC_EXCPT_FPU:
		return "Floating point unavailable";
	case PPC_EXCPT_MCHK:
		return "Machine check (a hardware error)";
	case PPC_EXCPT_BKPT:
		return "Breakpoint";
	default:
		return "An exception";
	}
}

static void fill(unsigned exid, const PPCContext *ctx)
{
	struct lw_crash *c = &crash;
	u32 sp;
	unsigned i;

	memset(c, 0, sizeof *c);
	c->platform = "wii";
	c->version = LW_VERSION;
	c->build = lw_build_id;
	c->core = core_name;
	c->what = what_of(exid);
	c->digits = 8;
	c->pc = ctx->pc;
	if (exid == PPC_EXCPT_DSI || exid == PPC_EXCPT_ALIGN) {
		c->has_address = true;
		c->address = mfspr(DAR);
	}
	for (i = 0; i < 32; i++)
		lw_crash_add_reg(c, gpr_names[i], ctx->gpr[i]);
	lw_crash_add_reg(c, "lr", ctx->lr);
	lw_crash_add_reg(c, "ctr", ctx->ctr);
	lw_crash_add_reg(c, "cr", ctx->cr);
	lw_crash_add_reg(c, "xer", ctx->xer);
	lw_crash_add_reg(c, "msr", ctx->msr);
	if (exid == PPC_EXCPT_DSI)
		lw_crash_add_reg(c, "dsisr", mfspr(DSISR));
	/* The back chain: each frame's first word is the caller's frame, and
	 * the caller's frame + 4 holds the return address a function saved.
	 * Every address is checked before it is read: a bad one would fault
	 * again, here. */
	sp = ctx->gpr[1];
	while (c->n_stack < LW_CRASH_STACK_MAX && in_ram(sp)) {
		u32 next = *(const u32 *)sp;

		if (!in_ram(next) || next <= sp)
			break;
		if (*(const u32 *)(next + 4))
			c->stack[c->n_stack++] = *(const u32 *)(next + 4);
		sp = next;
	}
}

/* With interrupts off: the screen, then RESET only, read directly. */
static void stuck(void)
{
	screen.saved = LW_CRASH_NOT_SAVED;
	screen.home = false;
	show();
	for (;;) {
		udelay(20000);
		if (SYS_ResetButtonDown())
			__reload();
	}
}

static void crash_continue(void);

static void on_panic(unsigned exid, PPCContext *ctx)
{
	u32 sda, sda2, top;

	if (crashes++) {
		__libogc_panic(exid, ctx); /* a crash in the handling of one */
		return;
	}
	fill(exid, ctx);
	lw_crash_screen_init(&screen, &crash, shown_path);
	if (!(ctx->msr & MSR_EE))
		stuck();
	/* Back from the exception into crash_continue: its own stack (an
	 * empty back chain), the program's small-data pointers, the same MSR
	 * (interrupts on) without tracing. */
	top = ((u32)(continue_stack + CONTINUE_STACK) - 64) & ~15u;
	*(u32 *)top = 0;
	__asm__ volatile("mr %0, 2" : "=r"(sda2));
	__asm__ volatile("mr %0, 13" : "=r"(sda));
	ctx->gpr[1] = top;
	ctx->gpr[2] = sda2;
	ctx->gpr[13] = sda;
	ctx->lr = 0;
	ctx->pc = (u32)(uintptr_t)crash_continue;
	ctx->msr &= ~(u32)(MSR_SE | MSR_BE);
}

/* ---- after it, interrupts on -------------------------------------------- */

static void on_reset(u32 irq, void *ctx)
{
	(void)irq, (void)ctx;
	reset_now = true;
}

static void on_power(void)
{
	power_now = true;
}

static void *writer_main(void *arg)
{
	size_t len = strlen(report), done = 0;
	int fd = open(report_path, O_WRONLY | O_CREAT | O_TRUNC, 0666);

	(void)arg;
	if (fd >= 0) {
		while (done < len) {
			ssize_t n = write(fd, report + done, len - done);

			if (n <= 0)
				break;
			done += (size_t)n;
		}
		write_ok = done == len && fsync(fd) == 0;
		write_ok = close(fd) == 0 && write_ok;
	}
	written = true;
	return NULL;
}

static const char *thread_name(lwp_t self)
{
	unsigned i;

	for (i = 0; i < n_threads; i++)
		if (threads[i].thread == self)
			return threads[i].name;
	return "";
}

/* HOME newly pressed on a Wii Remote or its Classic, or Start + Z held on
 * the first GameCube controller. A button held at the first look does
 * not count until released. */
static bool home_pressed(void)
{
	static bool first = true, gc_was = true;
	u32 down = 0, held;
	bool gc;
	int ch;

	WPAD_ScanPads();
	for (ch = 0; ch < 4; ch++)
		down |= WPAD_ButtonsDown(ch);
	PAD_ScanPads();
	held = PAD_ButtonsHeld(0);
	gc = (held & PAD_BUTTON_START) && (held & PAD_TRIGGER_Z);
	if (first) {
		first = false;
		gc_was = gc;
		return false;
	}
	if (gc && !gc_was)
		return true;
	gc_was = gc;
	return (down & (WPAD_BUTTON_HOME | WPAD_CLASSIC_BUTTON_HOME)) != 0;
}

static void crash_continue(void)
{
	static lwp_t writer;
	lwp_t self = LWP_GetSelf();
	unsigned waited = 0, after = 0;
	bool done = false, leave = false;

	LWP_SetThreadPriority(LWP_THREAD_NULL, LWP_PRIO_HIGHEST);
	crash.thread = thread_name(self);
	lw_crash_screen_init(&screen, &crash, shown_path);
	if (self != main_thread && main_thread != LWP_THREAD_NULL)
		LWP_SuspendThread(main_thread); /* it would go on drawing the game */
	AESND_Pause(true);
	SYS_SetResetCallback(on_reset);
	SYS_SetPowerCallback(on_power);
	GX_AbortFrame();
	show();

	lw_crash_report(report, sizeof report, &crash);
	if (!installed || LWP_CreateThread(&writer, writer_main, NULL, writer_stack, WRITER_STACK,
	                                   WRITER_PRIORITY | WRITER_NO_TIMESLICE) < 0)
		written = true; /* not saved */
	for (;;) {
		usleep(POLL_MS * 1000);
		waited += POLL_MS;
		if (!done && (written || waited >= SAVE_WAIT_MS)) {
			done = true;
			screen.saved = written && write_ok ? LW_CRASH_SAVED : LW_CRASH_NOT_SAVED;
			show();
		}
		if (power_now)
			SYS_ResetSystem(SYS_POWEROFF, 0, 0);
		if (reset_now || home_pressed())
			leave = true;
		if (done && unattended && (after += POLL_MS) >= UNATTENDED_EXIT_MS)
			leave = true;
		/* Not before the report is written (or given up). */
		if (leave && done)
			_exit(1);
	}
}
