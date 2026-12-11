/* Wii frontend (libogc): runs one game, from the SD card (or a USB drive),
 * in the TV's own rhythm: one picture per vertical blank, the core's frames
 * paced by core/pace.h, the sound following (audio.c).
 *
 * Files, in luwii/ on the SD card (or on USB if the SD has no luwii/):
 *   args.txt      arguments, as on the PC (see usage); optional
 *   roms/         games: without a ROM argument, a console is picked on
 *                 screen, then one of its games (list.c; a test run,
 *                 --frames, without --test-list plays the first in
 *                 alphabetical order)
 *   last-console.dat, last-game/<console>.dat
 *                 the console of the last game picked in a list, where the
 *                 consoles screen starts, and each console's last game,
 *                 where its list starts (#115); v0.1.0's last-game.dat
 *                 stands in for a console with none yet
 *   system/       BIOS files (the core's system directory)
 *   saves/<console>/<core>/
 *                 battery saves (core/battery.h): <game>.srm, and <game>.rtc
 *                 for a cartridge with a clock, as RetroArch names them;
 *                 written on a thread of their own (save_writer.c) 2 to 3 s
 *                 after the game saves, and at exit. A folder per console
 *                 and core: the game's core's (#109; one program holds
 *                 several cores, #115, core/cores.h); Gambatte's own saves
 *                 of v0.1.0, all in saves/, move there as each game starts
 *   states/<console>/<core>/
 *                 save states (#103, core/savestate.h): <game>.state1 to
 *                 .state10 and each one's picture, <game>.stateN.png, as
 *                 RetroArch names them; made from the HOME menu
 *   luwii.log     this run's log (also sent to the debug UART: OSREPORT in
 *                 Dolphin, a USB Gecko on the console); the 4 before it are
 *                 luwii.1.log (the last) to luwii.4.log. Each log says
 *                 where the program was started from, its arguments, the
 *                 controllers and why it closed.
 *   retroachievements.cfg
 *                 the RetroAchievements login (user and token, never the
 *                 password), copied from the PC after --ra-login there:
 *                 achievements are on when it is present (casual only)
 *
 * Arguments come from the loader first (the Homebrew Channel's meta.xml,
 * wiiload), then from args.txt; a ROM given twice is an error.
 *
 * In a game, HOME (Wii Remote or Classic, or Start + Z held on a GameCube
 * controller) opens the HOME menu (home.c): Resume, Save state, Load
 * state, Achievements, Reset, Quit game (back to the list; the core and
 * the achievements' login stay).
 * In a game's details (#16), HOME goes back to the list; in the game list,
 * to the consoles (with one console in the program, to the loader); on the
 * consoles, to the loader. The console's Reset button
 * quits at once; its Power button (or a Wii Remote's) turns the Wii off.
 */
/* newlib: fileno, fsync and usleep with -std=c99. */
#define _DEFAULT_SOURCE
#include "platform/wii/wii.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h> /* mallinfo */
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <fat.h>
#include <sdcard/wiisd_io.h>
#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/machine/processor.h> /* _CPU_ISR_Disable, for --bench's sound */
#include <wiiuse/wpad.h>
#include <zlib.h> /* crc32, for --bench */

#include "core/audio_ring.h"
#include "core/battery.h"
#include "core/bench.h"
#include "core/cheevos.h"
#include "core/cores.h"
#include "core/extensions.h"
#include "core/frame_hash.h"
#include "core/frontend.h"
#include "core/game_list.h"
#include "core/log.h"
#include "core/health.h"
#include "core/missed.h"
#include "core/osd.h"
#include "core/settings.h"
#include "core/test_keys.h"
#include "core/version.h"
#include "platform/common/cli.h"
#include "platform/wii/args.h"
#include "platform/wii/log_rotate.h"
#include "platform/wii/net.h"
#include "libretro/libretro.h"

#define FAT_CACHE_PAGES 64
#define MOD "wii"
#define MAX_FRAMES 10000000ul
#define MAX_WORDS 64
#define ARGS_MAX_BYTES 4096
#define PATH_MAX_LEN 512
#define ERROR_WAIT_MS 30000
#define LOG_BUFFER_BYTES 65536 /* each of the two */
#define LOG_KEEP 5 /* luwii.log and luwii.1.log to luwii.4.log */
#define LOG_SYNC_MS 5000 /* new lines reach the card at least this often */
#define LOG_WRITER_PRIORITY 40 /* below the main thread (64) and the network (48) */
#define LOG_WRITER_NO_TIMESLICE 0x80
#define LOG_WRITER_STACK (32 * 1024)
#define LOG_WRITER_POLL_MS 20
#define LOG_STEP_WAIT_MS 3000 /* a closing step waits this long for its line */
#define MAX_SLOW_CARD_MS 2000ul
#define MAX_TEST_DROPOUT_POLLS 25ul /* below input.c's half second: a dropout, not a disconnection */
#define LOG_SLOW_CARD_MS 50 /* a write or sync this slow is logged (the game would have missed refreshes) */
#define MAX_STALL_MS 600000ul
#define MAX_TEST_NET_FAILS 10ul
#define SLOW_FRAME 60 /* --test-slow-frame */
#define SAVE_EXIT_WAIT_MS 5000 /* the battery save at exit waits this long for the card */
#define MAX_SLOW_MS 1000ul
#define MAX_SLOW_SET_MS 60000ul
#define MENU_TEST_FRAME 30 /* --test-menu: HOME pressed after this frame (--test-menu-frame) */
#define MENU_TEST_GAP 60   /* --test-menu: each further script's HOME this many frames later */
#define MENU_TEST_START_POLLS 10 /* --test-menu: HOME held this long at the start: no menu */

static u64 t0;
static bool video_ok;
static volatile bool reset_pressed, power_pressed;
static volatile s32 power_remote = -1; /* the Wii Remote whose Power was pressed */
/* Why the program closes, for the log's last lines. */
static char exit_note[256];

/* The last frame, for the test mode's hash (the texture holds it tiled). */
static struct {
	const void *pixels;
	unsigned width, height;
	size_t pitch;
	enum lw_pixel_format format;
	uint64_t hash;
	bool hashed;
} last;

static uint32_t clock_ms(void)
{
	return (uint32_t)ticks_to_millisecs(gettime() - t0);
}

/* ---- the log on the card ---------------------------------------------------
 *
 * Lines are added to log_fill by log_sink, under the log lock (core/log.c
 * calls the sink with it held, from any thread). A writer thread, below the
 * main thread and the network worker in priority, owns the file: it swaps
 * log_fill for the other buffer under the lock, then writes and, when asked,
 * syncs outside it. A real card now and then takes ~130 ms to sync (#73):
 * on the main thread that stopped the game for 8 refreshes; on the writer
 * the game goes on, the writer catching up while the main thread waits for
 * the next refresh.
 *
 * - Written: when a sync is asked, on an error line, or when the buffer is
 *   half full (checked every LOG_WRITER_POLL_MS).
 * - Synced (fsync: libfat writes a file's size only on close or sync, so a
 *   Wii forced off would leave an empty log otherwise, #63): when the main
 *   loop asks, every LOG_SYNC_MS, and before each closing step, which
 *   waits for it (at most LOG_STEP_WAIT_MS: a stuck card does not stop the
 *   exit).
 * - A line that does not fit is dropped and counted, never waited for; the
 *   writer says how many afterwards. With 64 KB buffers that takes 64 KB of
 *   lines during one slow sync, or 32 KB within one poll: far beyond what
 *   the program logs, even at debug level.
 * - Without the writer (until the log levels are set, if the thread could
 *   not start, after it stopped), the thread that logs writes itself, as
 *   before. Before the file is open, lines wait; the first ones are kept if
 *   the buffer fills.
 * - A closing step that waits LOG_STEP_WAIT_MS in vain marks the card as
 *   stuck: the next steps and the stop do not wait again. */
static FILE *log_file;
static char log_buffers[2][LOG_BUFFER_BYTES];
static char *log_fill = log_buffers[0];
static size_t log_used;
static unsigned long log_dropped;    /* not yet reported */
static bool log_urgent;              /* write soon: an error line, half full */
static unsigned log_sync_asked, log_sync_done; /* counters of sync requests */
static bool log_writer_on;           /* the writer owns the file */
static bool log_writer_quit;
static volatile bool log_writer_ended;
static lwp_t log_writer;
static uint32_t log_sync_asked_ms;   /* main thread only */
static bool log_card_stuck;          /* main thread only: a wait timed out, wait no more */
static unsigned slow_card_ms;        /* --test-slow-card: each sync takes this long more */
/* Time spent writing lines to the card, by any thread, since the main loop
 * last took it (core/missed.h's "card writes"); under the log lock. */
static u64 log_card_ticks;

/* Without the writer: writes log_fill (and syncs) itself. The caller holds
 * the log lock. */
static void log_write_locked(bool sync)
{
	static bool unsynced;
	u64 began;

	if (!log_file)
		return;
	began = gettime();
	if (log_used) {
		fwrite(log_fill, 1, log_used, log_file);
		fflush(log_file);
		log_used = 0;
		unsynced = true;
	}
	if (sync && unsynced) {
		fsync(fileno(log_file));
		unsynced = false;
	}
	log_card_ticks += gettime() - began;
}

static void *log_writer_main(void *arg)
{
	bool unsynced = false;

	(void)arg;
	for (;;) {
		char *buf = NULL;
		size_t len = 0;
		bool sync, quit;
		unsigned target;
		unsigned long dropped;
		u64 began;

		lw_log_lock();
		quit = log_writer_quit;
		target = log_sync_asked;
		sync = target != log_sync_done;
		if (log_used && (sync || quit || log_urgent || log_used >= LOG_BUFFER_BYTES / 2)) {
			buf = log_fill;
			len = log_used;
			log_fill = buf == log_buffers[0] ? log_buffers[1] : log_buffers[0];
			log_used = 0;
			log_urgent = false;
		}
		dropped = log_dropped;
		log_dropped = 0;
		lw_log_unlock();

		began = gettime();
		if (len) {
			fwrite(buf, 1, len, log_file);
			fflush(log_file);
			unsynced = true;
		}
		if (sync && unsynced) {
			if (slow_card_ms)
				usleep(slow_card_ms * 1000);
			fsync(fileno(log_file));
			unsynced = false;
		}
		/* The proof that the game no longer waits for the card (#73): this
		 * line, and no missed refresh at that moment. It also gives the
		 * next sync something to write. */
		if (ticks_to_millisecs(gettime() - began) >= LOG_SLOW_CARD_MS)
			LW_LOGI(MOD, "slow card: the log %s took %u ms, on the log writer thread",
			        sync ? "sync" : "write",
			        (unsigned)ticks_to_millisecs(gettime() - began));
		lw_log_lock();
		log_card_ticks += gettime() - began;
		if (sync)
			log_sync_done = target;
		lw_log_unlock();
		if (dropped)
			LW_LOGW(MOD, "%lu log lines dropped: the log buffer was full", dropped);
		else if (quit && !len && !sync)
			break;
		if (!len && !sync)
			usleep(LOG_WRITER_POLL_MS * 1000);
	}
	log_writer_ended = true;
	return NULL;
}

/* Once the file is open. false: the main thread keeps writing itself. */
static bool log_writer_start(void)
{
	if (!log_file || !lw_log_has_lock())
		return false;
	lw_log_lock();
	log_writer_on = true; /* from here on, only the writer touches the file */
	lw_log_unlock();
	if (LWP_CreateThread(&log_writer, log_writer_main, NULL, NULL, LOG_WRITER_STACK,
	                     LOG_WRITER_PRIORITY | LOG_WRITER_NO_TIMESLICE) < 0) {
		lw_log_lock();
		log_writer_on = false;
		lw_log_unlock();
		LW_LOGW(MOD, "the log writer could not start: the game will wait for the card");
		return false;
	}
	lw_wii_crash_thread(log_writer, "log writer");
	return true;
}

/* Writes what is left and ends the writer, waiting at most
 * LOG_STEP_WAIT_MS. false if it is stuck (in the card): then the file is
 * left to it, never closed. */
static bool log_writer_stop(void)
{
	uint32_t start = clock_ms();

	if (!log_writer_on)
		return true;
	unsigned long dropped;

	lw_log_lock();
	log_writer_quit = true;
	lw_log_unlock();
	while (!log_writer_ended && !log_card_stuck && clock_ms() - start < LOG_STEP_WAIT_MS)
		usleep(1000);
	if (!log_writer_ended)
		return false;
	LWP_JoinThread(log_writer, NULL);
	lw_log_lock();
	log_writer_on = false;
	dropped = log_dropped;
	log_dropped = 0;
	lw_log_unlock();
	if (dropped) /* between the writer's last pass and now: written below */
		LW_LOGW(MOD, "%lu log lines dropped: the log buffer was full", dropped);
	return true;
}

/* New lines to the card, synced: asked of the writer (with wait, until
 * they are there, at most LOG_STEP_WAIT_MS), or done here without it. */
static void log_sync(bool wait)
{
	uint32_t start = clock_ms();
	unsigned target;
	bool done = false;

	log_sync_asked_ms = start;
	lw_log_lock();
	if (!log_writer_on) {
		log_write_locked(true);
		lw_log_unlock();
		return;
	}
	target = ++log_sync_asked;
	lw_log_unlock();
	while (wait && !log_card_stuck && !done) {
		if (clock_ms() - start >= LOG_STEP_WAIT_MS) {
			log_card_stuck = true; /* the next steps go on without waiting */
			break;
		}
		usleep(1000);
		lw_log_lock();
		done = (int)(log_sync_done - target) >= 0;
		lw_log_unlock();
	}
}

/* Log lines and battery saves. */
static uint32_t take_card_us(void)
{
	u64 ticks;

	lw_log_lock();
	ticks = log_card_ticks;
	log_card_ticks = 0;
	lw_log_unlock();
	return (uint32_t)ticks_to_microsecs(ticks) + lw_wii_save_take_card_us();
}

/* The main loop's stopwatch: microseconds since the last lap. */
static u64 lap_mark;

static uint32_t lap_us(void)
{
	u64 now = gettime();
	uint32_t us = (uint32_t)ticks_to_microsecs(now - lap_mark);

	lap_mark = now;
	return us;
}

static void closing_step(const char *what)
{
	LW_LOGI(MOD, "closing: %s", what);
	log_sync(true);
}

/* The level letter of a line from core/log.c: "[  12 ms] [mod ] E text". */
static char line_level(const char *line)
{
	const char *p = strchr(line + 1, '[');

	p = p ? strstr(p, "] ") : NULL;
	return p ? p[2] : '\0';
}

static void log_sink(void *user, const char *line)
{
	size_t len = strlen(line);
	bool error = line_level(line) == 'E';

	(void)user;
	SYS_Report("%s\n", line);
	if (!log_writer_on && len + 1 > sizeof log_buffers[0] - log_used)
		log_write_locked(false);
	if (len + 1 <= sizeof log_buffers[0] - log_used) {
		memcpy(log_fill + log_used, line, len);
		log_fill[log_used + len] = '\n';
		log_used += len + 1;
	} else {
		log_dropped++;
	}
	if (log_writer_on)
		log_urgent = log_urgent || error;
	else if (error)
		log_write_locked(false);
}

static void on_reset(u32 irq, void *ctx)
{
	(void)irq, (void)ctx;
	reset_pressed = true;
}

static void on_power(void)
{
	power_pressed = true;
}

static void on_remote_power(s32 chan)
{
	power_remote = chan;
	power_pressed = true;
}

/* The console's Reset or Power button (or a Wii Remote's) was pressed. */
static bool stop_requested(void)
{
	return reset_pressed || power_pressed;
}

/* The button that asks to close (console, Wii Remote or controller), or
 * NULL. */
static const char *quit_button(void)
{
	static char text[48];

	if (power_pressed) {
		if (power_remote < 0)
			return "the console's Power button";
		snprintf(text, sizeof text, "the Power button of Wii Remote %d", (int)power_remote + 1);
		return text;
	}
	if (reset_pressed)
		return "the console's Reset button";
	return lw_wii_input_home_reason();
}

/* One log line with the words, quoted when they hold a space. */
static void log_words(const char *what, char **words, size_t n)
{
	char text[400];
	size_t used = 0, i;

	text[0] = '\0';
	/* Shorter than a log line (core/log), so that "..." shows. */
	for (i = 0; i < n && used < sizeof text; i++) {
		const char *q = strchr(words[i], ' ') || !words[i][0] ? "\"" : "";
		int len = snprintf(text + used, sizeof text - used, "%s%s%s%s", i ? " " : "", q,
		                   words[i], q);

		if (len < 0)
			break;
		for (; len > 0 && used < sizeof text - 1; len--, used++)
			if ((unsigned char)text[used] < ' ') /* a quoted tab or line break */
				text[used] = ' ';
		used += (size_t)len;
	}
	if (used >= sizeof text)
		memcpy(text + sizeof text - 4, "...", 4);
	LW_LOGI(MOD, "%s: %s", what, n ? text : "none");
}

static bool running_on_dolphin(void)
{
	s32 fd = IOS_Open("/dev/dolphin", IPC_OPEN_NONE);

	if (fd < 0)
		return false;
	IOS_Close(fd);
	return true;
}

static bool is_dir(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

/* luwii/ on the SD card if it is there, else on USB, else made on the SD
 * (with an empty roms/ folder, for the player to fill). */
/* Every card and drive with libfat's cache (4 pages of 64 sectors), then
 * the SD card again with FAT_CACHE_PAGES: 2 MB of MEM1. With 4 pages (128
 * KB), a folder of 700 games falls out of the cache at each file looked up
 * by name: measured on a Wii (#114), opening 706 zips took 11.8 s, 2.6 s
 * with 2 MB. Only the SD card: the cache is per device, and a USB drive
 * with 4 KB sectors would take 16 MB. */
static bool mount_cards(void)
{
	if (!fatInitDefault())
		return false;
	fatUnmount("sd");
	if (fatMount("sd", &__io_wiisd, 0, FAT_CACHE_PAGES, 64))
		return true;
	LW_LOGW(MOD, "the SD card's larger cache could not be set up: libfat's own");
	fatMountSimple("sd", &__io_wiisd); /* no card in the slot: fails, the USB drive stays */
	return true;
}

static const char *find_base(void)
{
	if (is_dir("sd:/luwii"))
		return "sd:/luwii";
	if (is_dir("usb:/luwii"))
		return "usb:/luwii";
	if (mkdir("sd:/luwii", 0777) == 0 || is_dir("sd:/luwii")) {
		mkdir("sd:/luwii/roms", 0777);
		return "sd:/luwii";
	}
	return NULL;
}

/* The first ROM in base/roms (one of the core's extensions, or a .zip
 * holding one: lw_cli_is_game_file), in
 * alphabetical order (case ignored): the game of a test run (--frames)
 * given none, as before the game list. Only base/roms, not the consoles'
 * folders (#113): the Dolphin cases and the benchmark put their game
 * there. */
static bool first_rom(const char *base, const char *extensions, char *out, size_t size)
{
	char dir[PATH_MAX_LEN], best[256] = "";
	DIR *d;
	struct dirent *e;

	snprintf(dir, sizeof dir, "%s/roms", base);
	d = opendir(dir);
	if (!d)
		return false;
	while ((e = readdir(d)) != NULL) {
		bool other;

		/* The name first: only a zip that would come first is read. */
		if (strlen(e->d_name) >= sizeof best || (best[0] && strcasecmp(e->d_name, best) >= 0) ||
		    !lw_cli_is_game_file(dir, e->d_name, extensions, &other))
			continue;
		strcpy(best, e->d_name);
	}
	closedir(d);
	if (!best[0])
		return false;
	return snprintf(out, size, "%s/%s", dir, best) < (int)size;
}

/* The "no game" screen's words: where the games go. Too long to say
 * whole: never a word cut in the middle. */
static void no_game_message(char *out, size_t size, const struct lw_wii_console *consoles, size_t n,
                            const char *extensions)
{
	char kinds[96];
	size_t used, i;
	int len;

	if (n == 1 && consoles[0].folder_set && !is_dir(consoles[0].folder)) {
		/* A program of one console has no consoles screen to say it. */
		if (snprintf(out, size, "No game found: cannot read %s (roms.%s in luwii/settings.cfg).",
		             consoles[0].folder, consoles[0].system) < (int)size)
			return;
		snprintf(out, size, "No game found: cannot read the folder of roms.%s in "
		         "luwii/settings.cfg.", consoles[0].system);
		return;
	}
	if (n == 1) {
		/* "put a .gb, .gbc, .dmg or .zip file in luwii/roms/gb." */
		if (lw_extensions_describe(extensions, kinds, sizeof kinds) &&
		    snprintf(out, size, "No game found: put a %s file in %s.", kinds,
		             consoles[0].shown) < (int)size)
			return;
		if (snprintf(out, size, "No game found: put a game in %s.", consoles[0].shown) <
		    (int)size)
			return;
	} else if (n > 1) {
		/* "put games in luwii/roms/gb or luwii/roms/nes." */
		len = snprintf(out, size, "No game found: put games in");
		for (i = 0; len > 0 && (size_t)len < size && i < n; i++) {
			used = (size_t)len;
			len = snprintf(out + used, size - used, "%s%s%s", i == 0 ? " " :
			               i + 1 == n ? " or " : ", ", consoles[i].shown, i + 1 == n ? "." : "");
			len = len < 0 ? -1 : (int)used + len;
		}
		if (len > 0 && (size_t)len < size)
			return;
	}
	snprintf(out, size, "No game found: put a game in luwii/roms.");
}

/* base/args.txt, whole, NUL-terminated, in a static buffer (the words
 * point into it); "" if there is none. NULL if it cannot be read. */
static char *read_args_file(const char *base)
{
	static char text[ARGS_MAX_BYTES + 1];
	char path[PATH_MAX_LEN];
	FILE *f;
	size_t n;

	snprintf(path, sizeof path, "%s/args.txt", base);
	f = fopen(path, "rb");
	if (!f)
		return errno == ENOENT ? text : NULL;
	n = fread(text, 1, ARGS_MAX_BYTES + 1, f);
	fclose(f);
	if (n > ARGS_MAX_BYTES) {
		LW_LOGE(MOD, "%s is longer than %d bytes", path, ARGS_MAX_BYTES);
		return NULL;
	}
	text[n] = '\0';
	LW_LOGI(MOD, "arguments from %s", path);
	return text;
}

/* --test-error-home: error screens wait even in test mode, and a test's
 * HOME closes them at this poll, held this many polls (as a real press:
 * still held when the list comes back). */
#define TEST_ERROR_HOME_POLL 30
#define TEST_ERROR_HOME_HOLD 10
static bool test_error_home;

/* An error the player must see: on the screen (and in the log), until HOME
 * or Reset, or ERROR_WAIT_MS. In test mode (wait false), only the log.
 * to_list: the game list comes back after it (HOME only: Reset ends
 * LuWii, so the screen does not offer it). */
static void show_error_then(bool wait, const char *what, bool to_list)
{
	uint32_t start = clock_ms();
	unsigned polls;
	const char *closed;

	LW_LOGE(MOD, "%s", what);
	if ((!wait && !test_error_home) || !video_ok) {
		snprintf(exit_note, sizeof exit_note, "after the error \"%s\" (%s)", what,
		         wait ? "no video to show it" : "test mode: no wait");
		return;
	}
	lw_wii_video_text();
	printf("LuWii\n\n%s\n\nSee luwii/luwii.log on the SD card.\n\n%s\n", what,
	       to_list ? "Press HOME to go back to the list." : "Press HOME (or Reset) to go back.");
	for (polls = 0; !reset_pressed && !power_pressed && clock_ms() - start < ERROR_WAIT_MS;
	     polls++) {
		if (test_error_home && polls == TEST_ERROR_HOME_POLL)
			lw_wii_input_test_home(TEST_ERROR_HOME_HOLD);
		lw_wii_input_poll(NULL);
		if (lw_wii_input_home())
			break;
		VIDEO_WaitVSync();
	}
	closed = quit_button();
	snprintf(exit_note, sizeof exit_note, "after the error \"%s\", closed by %s", what,
	         closed ? closed : "nobody: the message timed out");
	LW_LOGI(MOD, "error screen closed by %s", closed ? closed : "nobody: it timed out");
}

static void show_error(bool wait, const char *what)
{
	show_error_then(wait, what, false);
}

/* --bench (#18): the time the core's callbacks spend in our picture and
 * sound, taken out of its retro_run; the buttons from the script. */
static bool bench_on;
static u64 bench_video_ticks, bench_audio_ticks;
static unsigned long bench_frame;
static struct lw_bench_keys bench_keys;

static void on_video(void *user, const void *pixels, unsigned width, unsigned height,
                     size_t pitch, enum lw_pixel_format format)
{
	u64 from = bench_on ? gettime() : 0;

	lw_wii_video_frame(user, pixels, width, height, pitch, format);
	if (bench_on)
		bench_video_ticks += gettime() - from;
	if (pixels) {
		last.pixels = pixels;
		last.width = width;
		last.height = height;
		last.pitch = pitch;
		last.format = format;
		last.hashed = false;
	}
}

/* The platform's numbers for core/health.h. */
static void health_extra(struct lw_health_extra *x, bool ra_on)
{
	struct mallinfo mi = mallinfo();

	x->mem1_free_kb = (long)(((u32)SYS_GetArena1Hi() - (u32)SYS_GetArena1Lo()) / 1024);
	x->mem2_free_kb = (long)(((u32)SYS_GetArena2Hi() - (u32)SYS_GetArena2Lo()) / 1024);
	x->heap_used_kb = (long)(mi.uordblks / 1024);
	if (!ra_on || !lw_wii_ra_network_started()) /* none without an account (#80) */
		x->network = "off";
	else if (lw_cheevos_state() == LW_CHEEVOS_FAILED)
		x->network = "failed";
	else
		x->network = lw_cheevos_network_busy() ? "busy" : "idle";
	x->link_ms = lw_wii_input_link_ms();
}

/* The overlay's text to the screen (once a second, and when it is turned
 * on). */
static void show_health(const struct lw_health *h)
{
	const char *lines[LW_HEALTH_LINES];
	unsigned i;

	for (i = 0; i < h->count; i++)
		lines[i] = h->lines[i];
	lw_wii_video_panel(lines, h->count);
}

/* The memory the heap has not claimed yet (an upper bound on what is left:
 * memory freed back to the heap is not counted). */
static void log_memory(const char *when)
{
	LW_LOGI(MOD, "memory not yet claimed %s: MEM1 %u KB, MEM2 %u KB", when,
	        (unsigned)(((u32)SYS_GetArena1Hi() - (u32)SYS_GetArena1Lo()) / 1024),
	        (unsigned)(((u32)SYS_GetArena2Hi() - (u32)SYS_GetArena2Lo()) / 1024));
}

/* Makes path's folders that are missing, after its first skip characters
 * (a folder that exists already). */
static void make_folders(char *path, size_t skip)
{
	char *p;

	for (p = path + skip + 1; *p; p++) {
		if (*p != '/')
			continue;
		*p = '\0';
		mkdir(path, 0777);
		*p = '/';
	}
	mkdir(path, 0777);
}

/* The battery save (core/battery.h): main thread only. */
static struct lw_battery battery;
static bool save_thread = true; /* false: --test-save-no-thread */

/* The writer was started (or tried) for this game. */
static bool writer_tried;

/* After the game is loaded, before its first frame: fills its save RAM and
 * clock from the card, and starts the writer if it has either (else at the
 * game's first save state, #103: no idle thread for a game that never needs
 * one). false: out of memory. */
static bool battery_open(const char *save_dir, const char *rom)
{
	static const struct lw_battery_io io = { NULL, lw_wii_save_write, lw_wii_save_failures };
	size_t sizes[LW_BATTERY_KINDS];
	void *ram = lw_frontend_memory(RETRO_MEMORY_SAVE_RAM, &sizes[LW_BATTERY_SAVE_RAM]);
	void *rtc = lw_frontend_memory(RETRO_MEMORY_RTC, &sizes[LW_BATTERY_CLOCK]);

	writer_tried = sizes[LW_BATTERY_SAVE_RAM] || sizes[LW_BATTERY_CLOCK];
	if (writer_tried)
		lw_wii_save_writer_start(sizes, save_thread); /* else the writes happen here: logged */
	return lw_battery_open(&battery, &io, save_dir, rom, ram, sizes[LW_BATTERY_SAVE_RAM], rtc,
	                       sizes[LW_BATTERY_CLOCK], clock_ms());
}

/* When the game ends, before the core's game goes: what the game saved
 * since the last write goes to the card, waiting for the writer (at most SAVE_EXIT_WAIT_MS in
 * all), once more if a write failed. Then the writer ends. */
static bool battery_close(void)
{
	uint32_t start = clock_ms();
	unsigned failures = lw_battery_failures(&battery), round;
	bool handed = true;

	if (lw_battery_active(&battery)) {
		closing_step("the battery save");
		for (round = 0; round < 2; round++) {
			while (!(handed = lw_battery_flush(&battery, clock_ms())) &&
			       clock_ms() - start < SAVE_EXIT_WAIT_MS)
				usleep(1000);
			while (!lw_wii_save_writer_idle() && clock_ms() - start < SAVE_EXIT_WAIT_MS)
				usleep(1000);
			if (lw_battery_failures(&battery) == failures)
				break;
			failures = lw_battery_failures(&battery);
		}
		if (!handed)
			LW_LOGE(MOD, "the battery save's last changes could not be handed to the writer in "
			             "%u ms (it was busy with the card): they are lost",
			        (unsigned)(clock_ms() - start));
	}
	lw_battery_close(&battery);
	if (!lw_wii_save_writer_stop()) {
		LW_LOGE(MOD, "the battery save was still being written after %u ms: the card is stuck, "
		             "the last save may be lost",
		        (unsigned)(clock_ms() - start));
		return false; /* its thread still holds the writer: no next game */
	}
	return true;
}

/* Apart from usage_text, usage_tests and usage_screens, each kept under the 4095
 * characters C99 promises for a string: logged after them. */
static const char usage_bench[] =
	"for measuring:\n"
	"  --bench N           time N frames without waiting for the TV (at most 36000)\n"
	"                      and write the report to luwii/bench/ (#18, docs/benchmark.md);\n"
	"                      no achievements, no battery save read or written\n"
	"  --bench-keys KEYS   with --bench: buttons at fixed frames, e.g.\n"
	"                      120:start,300-420:right+b (up down left right a b x y\n"
	"                      l r l2 r2 start select; one frame number: held 6 frames)\n"
	;

static const char usage_text[] =
	"arguments (luwii/args.txt, meta.xml or wiiload):\n"
	"  [ROM]               the game (default: a list of the games in luwii/roms;\n"
	"                      with --frames, the first of them)\n"
	"  --option KEY=VAL    set a core option (repeatable)\n"
	"  --log-level SPEC    log detail, e.g. debug or warn,gx=debug\n"
	"  --core-debug        the core's debug lines too\n"
	"  --no-achievements   do not use luwii/retroachievements.cfg\n"
	"  --ra-host URL       RetroAchievements server, http:// only\n"
	"                      (default http://retroachievements.org)\n"
	"  --list-layout NAME  the game list's layout for this run: carousel, grid4,\n"
	"                      grid5, grid6 or list (list.layout in settings.cfg\n"
	"                      is not changed)\n"
	;

static const char usage_tests[] =
	"for tests:\n"
	"  --frames N          quit after N frames, logging the last frame's hash\n"
	"  --screenshot FILE   save the GPU framebuffer after the last frame (PPM),\n"
	"                      and what the TV got as FILE.tv.ppm\n"
	"  --test-net-stall MS the first name lookup hangs MS ms\n"
	"  --test-net-fail N   with --frames: the first N network bring-ups fail at\n"
	"                      once (-24, as a real Wii's), the next one is real\n"
	"  --test-retry-ms MS  with --frames: the first pause before a retry (the\n"
	"                      network, the login, the game's set) is MS ms\n"
	"  --overlay           start with the health overlay on (FPS, timings,\n"
	"                      memory, network; toggle in game: hold L + R, or\n"
	"                      A + B on the Wii Remote, for a second)\n"
	"  --test-power-cut    with --frames: turn the Wii off after the last frame,\n"
	"                      the log not closed (as a Wii forced off)\n"
	"  --test-slow-frame MS  with --frames: frame 60 takes MS ms longer (a\n"
	"                      missed refresh, logged with its parts)\n"
	"  --test-slow-card MS with --frames: each sync of the log, and each\n"
	"                      battery save write, takes MS ms longer (a slow card:\n"
	"                      the game must not wait)\n"
	"  --test-save-no-thread  with --frames: battery saves written by the\n"
	"                      game's thread (the negative control of the above)\n"
	"  --test-pad-dropout POLLS  with --frames: Wii Remote 1 unreadable for\n"
	"                      POLLS polls, once (a dropout line in the log)\n"
	"  --test-health-log MS  with --frames: the health line goes to the log\n"
	"                      every MS ms (at least 1000) instead of 5 minutes\n"
	"  --test-pad-disconnect  with --frames: the Wii closes Wii Remote 1's\n"
	"                      link, once (logged with its reason)\n"
	"  --test-crash        frame 60 of each game writes to address 0: a crash,\n"
	"                      its report in luwii/crash/ and its screen (#39; in\n"
	"                      Dolphin, with its MMU on); with --frames, then back\n"
	"                      to the loader by itself\n"
	"  --test-crash-shot FILE  with --test-crash: the crash screen's TV\n"
	"                      framebuffer (YUY2) to FILE, after the report\n"
	"  --test-null-read    with --frames: frame 60 reads address 0, for the\n"
	"                      Dolphin test's check of invalid accesses (on a real\n"
	"                      Wii, a crash)\n"
	"  --test-slow-set MS  with --frames: building the game's achievement set\n"
	"                      takes MS ms longer (a busy wait on its thread: the game\n"
	"                      must not wait)\n"
	"  --test-set-inline   with --frames: the achievement set is built on the\n"
	"                      game's thread (the negative control of the above)\n";

static const char usage_screens[] =
	"for tests of the screens:\n"
	"  --test-consoles KEYS  with --frames and no ROM: the consoles screen, with\n"
	"                      these buttons pressed in turn (as --test-list; scripts\n"
	"                      separated by |, one each time it shows); needed with\n"
	"                      --test-list when the program has more than one console\n"
	"  --test-consoles-shot FILE  with --test-consoles: its screen (PPM)\n"
	"  --test-list KEYS    with --frames and no ROM: the game list, with these\n"
	"                      buttons pressed in turn, e.g. down,a,a (up, down,\n"
	"                      left, right, a, b, home; a first held-a holds A from\n"
	"                      the start; A opens a game's details, A again plays)\n"
	"  --test-list-shot FILE  with --test-list: the list's screen (PPM)\n"
	"                      (several scripts separated by |: one each time the\n"
	"                      list shows, after a Quit game in the HOME menu, a\n"
	"                      game that could not be read, or HOME and a console)\n"
	"  --test-error-home   with --frames: error screens wait, as for a player,\n"
	"                      and a HOME held 10 polls closes them after 30\n"
	"  --test-menu KEYS    with --frames: HOME held at the first game's start\n"
	"                      (no menu), then pressed after its frame 30: the HOME\n"
	"                      menu, with these buttons pressed in turn (as\n"
	"                      --test-list, and b and home); scripts separated by\n"
	"                      '|' open the menu again, each 60 frames later\n"
	"  --test-menu-frame N with --test-menu: after frame N instead of 30\n"
	"  --test-menu-gap N   with --test-menu: each further script N frames later\n"
	"                      instead of 60\n"
	"  --test-menu-shot FILE  with --test-menu: the menu over the game (PPM), the\n"
	"                      first time; FILE-slot-N.ppm after each Save state\n"
	"  (--frames counts each game's frames; the run ends when a game reaches it)\n";

/* What main hands play_game: the arguments, and what lasts from game to
 * game. */
struct session {
	const char *base, *shot, *ra_host;
	/* The game's core's folders (luwii/saves/<console>/<core>, and states/
	 * the same), set as each game loads. */
	char save_dir[PATH_MAX_LEN], states_dir[PATH_MAX_LEN];
	const char *old_save_dir; /* luwii/saves: v0.1.0's, all cores' (#109) */
	int continue_slot; /* Last state in the game's details (#16): its slot, else -1 */
	const char *menu_keys, *menu_shot; /* --test-menu: the first game only */
	unsigned menu_scripts, menu_opens; /* its scripts ('|'), the menus opened so far */
	unsigned long max_frames, slow_ms, menu_frame, menu_gap;
	float aspect; /* the game's picture's shape on screen (the slot box's picture) */
	const char *rom; /* the game being played */
	void *data; /* the last game's ROM: freed after the core (rc_client hashed it) */
	size_t size;
	char hash_path[512]; /* the name achievements know it by (lw_cli_read_rom) */
	bool from_list; /* the game was picked in the list, which comes back after an error */
	/* The extensions a zip's game is looked for with: its console's, when
	 * picked in a list (a zip holding a GB and a NES game opens the one of
	 * the list it was picked in, #115), else every core's. */
	const char *extensions;
	struct lw_settings settings; /* settings.cfg */
	bool wait, use_ra, ra_tried, ra_on, power_cut, null_read, crash_test, overlay;
	struct lw_health *health_screen, *health_log;
};

enum played {
	PLAYED_DONE,  /* the program ends: --frames done, Reset or Power */
	PLAYED_QUIT,  /* "Quit game" in the HOME menu: back to the list */
	PLAYED_FAILED, /* shown with show_error */
	PLAYED_UNREADABLE /* the game could not be read (a damaged zip...): shown,
	                     and the list comes back if the game came from it */
};

/* What goes on in the HOME menu, with the game paused: the achievements'
 * timers (a failed unlock's retry) and the server's answers (a login's
 * too), the battery save, the log. */
static struct session *home_ss;

static void home_tick(void)
{
	if (home_ss->ra_on) {
		lw_cheevos_idle();
		lw_cheevos_poll();
	}
	lw_battery_tick(&battery, clock_ms());
	if (clock_ms() - log_sync_asked_ms >= LOG_SYNC_MS)
		log_sync(false);
}

static void home_account(struct lw_wii_account *a)
{
	a->available = home_ss->use_ra;
	a->on = home_ss->settings.achievements;
	a->started = home_ss->ra_on;
	a->online = lw_wii_ra_online();
	if (a->started)
		lw_cheevos_summary(&a->sum);
}

/* Starts the achievements (with the first game, or when turned on), and
 * loads the game's. */
static void start_achievements(struct session *ss)
{
	if (!ss->ra_tried) {
		ss->ra_tried = true;
		ss->ra_on = lw_wii_ra_start(ss->base, ss->ra_host);
	}
}

static bool home_set_achievements(bool on)
{
	struct session *ss = home_ss;
	bool saved;

	ss->settings.achievements = on;
	saved = lw_wii_settings_save(ss->base, &ss->settings);
	if (on && !ss->ra_tried) {
		start_achievements(ss);
		if (ss->ra_on && ss->data)
			lw_cheevos_load_game(ss->hash_path, ss->data, ss->size);
	} else if (ss->ra_on) {
		lw_cheevos_set_enabled(on);
	}
	return saved;
}

/* Save states (#103): written by the save writer (save_writer.c). */
static bool state_write(void *user, unsigned which, const char *path, const void *data,
                        size_t size)
{
	if (!writer_tried) { /* a game without a battery: its first save state */
		static const size_t none[LW_BATTERY_KINDS];

		writer_tried = true;
		lw_wii_save_writer_start(none, save_thread);
	}
	return lw_wii_save_write(user, which == LW_SAVESTATE_WRITE_STATE ? LW_WII_SAVE_STATE
	                                                                 : LW_WII_SAVE_PICTURE,
	                         path, data, size);
}

static bool state_done(void *user, unsigned which)
{
	(void)user;
	return lw_wii_save_slot_idle(which == LW_SAVESTATE_WRITE_STATE ? LW_WII_SAVE_STATE
	                                                                : LW_WII_SAVE_PICTURE);
}

static unsigned state_failures(void *user, unsigned which)
{
	(void)user;
	return lw_wii_save_slot_failures(which == LW_SAVESTATE_WRITE_STATE ? LW_WII_SAVE_STATE
	                                                                    : LW_WII_SAVE_PICTURE);
}

/* Save states (#103): the slot box's view of a slot. */
static void home_slot(unsigned slot, struct lw_menu_slot *out)
{
	struct lw_savestate_slot info;
	struct tm tm;

	lw_savestate_slot_info(slot, &info);
	memset(out, 0, sizeof *out);
	out->used = info.used;
	out->picture = info.picture;
	out->width = info.width;
	out->height = info.height;
	out->aspect = home_ss->aspect;
	/* The Wii's clock is local time, kept as if it were UTC (no time
	 * zone): its digits as they are. A month's name: no day/month order
	 * to guess. */
	if (info.used && gmtime_r(&info.saved, &tm))
		strftime(out->date, sizeof out->date, "Saved %d %b %Y %H:%M", &tm);
}

/* The game's last frame (the paused picture) is the state's picture. */
static enum lw_savestate_result home_save_state(unsigned slot)
{
	struct lw_savestate_frame frame = { last.pixels, last.width, last.height, last.pitch,
		                            last.format };

	/* The battery save's changes not yet handed over go to the save
	 * writer first, so they usually reach the card before the state (the
	 * details' Last state compares the two, #16; one that lands after it
	 * holds the state's save RAM, so it asks nothing for it). */
	(void)lw_battery_flush(&battery, clock_ms());
	return lw_savestate_save(slot, &frame);
}

static enum lw_savestate_result home_load_state(unsigned slot)
{
	return lw_savestate_load(slot, home_ss->ra_on && lw_cheevos_hardcore());
}

/* The HOME menu over the paused game. test: a --test-menu run (one script
 * per opening, while they last). */
static enum lw_wii_home open_menu(struct session *ss, const char *game, bool test)
{
	static const struct lw_wii_home_hooks hooks = { stop_requested,  home_tick,
		                                        home_account,    home_set_achievements,
		                                        home_slot,       home_save_state,
		                                        home_load_state };
	enum lw_wii_home chosen;

	home_ss = ss;
	chosen = lw_wii_home_menu(game, &hooks, test ? ss->menu_keys : NULL, ss->menu_opens,
	                          test && ss->menu_opens == 0 ? ss->menu_shot : NULL);
	if (test && ++ss->menu_opens >= ss->menu_scripts)
		ss->menu_keys = NULL;
	return chosen;
}

/* One game. After "Quit game", unloaded (the core and the achievements'
 * login stay for the next); otherwise the program ends, and main stops the
 * achievements (an unlock just earned sent with its game still loaded:
 * rc_client needs it) before the core and its game go. */
static enum played play_game(struct session *ss, const char *rom)
{
	struct lw_core_info info;
	struct lw_av_info av;
	struct lw_pace pace;
	struct lw_missed missed;
	unsigned long frame = 0, late = 0, refreshes = 0, skipped = 0;
	unsigned passed = 1;
	bool audio_ok = false, ra_on = false, home_held = true, quit_to_list = false;
	const char *name = strrchr(rom, '/') ? strrchr(rom, '/') + 1 : rom;
	struct lw_cli_rom game;
	char why[160], error[PATH_MAX_LEN + 2 + 160];
	void *data = NULL;
	size_t size = 0;
	u64 start, end = 0, pass_start, paused = 0;
	unsigned tested_homes = 0;
	enum played result = PLAYED_FAILED;

	memset(&last, 0, sizeof last);
	lw_missed_init(&missed);
	/* The overlay's numbers from this game on, not the list's time. */
	lw_health_init(ss->health_screen, ss->health_screen->period_ms);
	lw_health_init(ss->health_log, ss->health_log->period_ms);
	/* A zip's game comes out of it here (core/zip.h): the core, the
	 * battery save and the log name the zip; the achievements, the game. */
	if (!lw_cli_read_rom(rom, ss->extensions, &game, why, sizeof why)) {
		snprintf(error, sizeof error, "%s: %s", name, why);
		show_error_then(ss->wait, error, ss->from_list);
		return PLAYED_UNREADABLE;
	}
	data = game.data;
	size = game.size;
	if (!lw_frontend_load(rom, game.archive_file, data, size)) {
		show_error(ss->wait, "The game could not be loaded (see the log).");
		free(data);
		return PLAYED_FAILED;
	}
	ss->data = data;
	ss->rom = rom;
	ss->size = size;
	memcpy(ss->hash_path, game.hash_path, sizeof ss->hash_path);
	if (ss->from_list)
		lw_wii_list_remember(ss->base);
	lw_frontend_av_info(&av);
	lw_frontend_core_info(&info);
	lw_wii_crash_set_core(info.id);
	LW_LOGI(MOD, "%s %s: %s, %ux%u, %.4f fps, %.0f Hz", info.name, info.version, rom,
	        av.base_width, av.base_height, av.fps, av.sample_rate);
	/* The game's core's folders (#109, #115). */
	snprintf(ss->save_dir, sizeof ss->save_dir, "%s/saves/%s/%s", ss->base, info.system, info.id);
	snprintf(ss->states_dir, sizeof ss->states_dir, "%s/states/%s/%s", ss->base, info.system,
	         info.id);
	lw_wii_ra_follow_core(); /* the User-Agent names the game's core */
	if (!battery_open(info.adopts_old_saves ?
	                      lw_battery_adopt(ss->old_save_dir, ss->save_dir, rom) : ss->save_dir,
	                  rom)) {
		show_error(ss->wait, "Out of memory for the battery save (see the log).");
		goto out;
	}
	/* Save states (#103): the folder is made at the first save. */
	ss->aspect = av.aspect_ratio;
	{
		static const struct lw_savestate_io io = { NULL, state_write, state_done,
			                                   state_failures };

		(void)lw_savestate_open(ss->states_dir, strlen(ss->base), rom, &io);
	}
	/* Last state in the game's details (#16): its newest save state, before
	 * the first frame. The achievements' set loads after it, so they start
	 * from that moment (the state's progress is read only into a set
	 * already loaded, as Load state in the HOME menu). Said on screen:
	 * loaded, or why the game starts from its beginning instead. */
	if (ss->continue_slot >= 0) {
		unsigned slot = (unsigned)ss->continue_slot;
		enum lw_savestate_result r = lw_savestate_load(slot, lw_cheevos_hardcore());
		char said[64], text[128];

		lw_savestate_message(r, slot, said, sizeof said);
		snprintf(text, sizeof text, "last state: %s%s", said,
		         r == LW_SAVESTATE_LOADED ? "" : "; the game starts from its beginning");
		if (r == LW_SAVESTATE_LOADED)
			LW_LOGI(MOD, "%s", text);
		else
			LW_LOGW(MOD, "%s", text);
		/* As Load state's in the HOME menu (home.c). */
		lw_osd_push(r == LW_SAVESTATE_LOADED ? LW_OSD_INFO : LW_OSD_PROBLEM, "SAVE STATE", said,
		            NULL);
	}
	/* Logging in (with the first game, once: it lasts from game to game)
	 * and identifying the game happen on the network thread while the game
	 * runs; data stays loaded until the game goes. */
	if (ss->use_ra && ss->settings.achievements)
		start_achievements(ss);
	ra_on = ss->ra_on;
	if (ra_on) {
		lw_cheevos_load_game(ss->hash_path, data, size);
		lw_wii_ra_game_started();
	}
	if (!video_ok || !lw_wii_video_start(&av, lw_frontend_pixel_format()) ||
	    !lw_pace_init(&pace, av.fps, lw_wii_video_refresh_hz())) {
		show_error(ss->wait, "The video could not start (see the log).");
		goto out;
	}
	LW_LOGI(MOD, "pacing: %s", pace.locked ? "one frame per refresh, sound following"
	                                       : "the game's own speed, some frames not shown");
	audio_ok = lw_wii_audio_open(av.sample_rate);
	log_memory("with the game loaded");
	log_sync(false);

	/* Each pass of the loop is timed in parts, for core/missed.h: a pass
	 * that misses a refresh is logged with them. The count starts at a
	 * refresh: the time taken to start (the game loaded, the log synced)
	 * shows no game picture, so it is no stutter. */
	lw_wii_video_wait();
	start = pass_start = lap_mark = gettime();
	(void)take_card_us(); /* the writes until now are no pass's */
	if (ss->menu_keys) /* a HOME held as the game starts opens nothing */
		lw_wii_input_test_home(MENU_TEST_START_POLLS);
	while (!reset_pressed && !power_pressed) {
		unsigned n = lw_pace_frames(&pace, passed), k;

		lw_wii_input_set_network_busy(ra_on && lw_cheevos_network_busy());

		for (k = 0; k < n && !(ss->max_frames && frame == ss->max_frames); k++) {
			/* With the frame handed to the backend (the texture filled). */
			lw_frontend_run_frame();
			if (ss->slow_ms && frame + 1 == SLOW_FRAME)
				usleep((useconds_t)(ss->slow_ms * 1000));
			if (ss->crash_test && frame + 1 == SLOW_FRAME)
				lw_wii_crash_test();
			if (ss->null_read && frame + 1 == SLOW_FRAME) {
				/* Through a volatile address: the compiler may not turn a
				 * literal null read into a trap of its own. */
				volatile uintptr_t zero = 0;

				(void)*(volatile u32 *)zero;
			}
			lw_missed_add(&missed, LW_MISSED_CORE, lap_us());
			if (ra_on) {
				lw_cheevos_do_frame();
				lw_missed_add(&missed, LW_MISSED_ACHIEVEMENTS, lap_us());
			}
			frame++;
		}
		lw_missed_frames(&missed, k);
		skipped += n > 1 ? n - 1 : 0;
		/* HOME pressed (not held from before: at the start, or the HOME
		 * that closed the menu): the game pauses in the menu. */
		{
			bool home = lw_wii_input_home();

			if (home && !home_held) {
				u64 opened = gettime();
				enum lw_wii_home chosen;

				LW_LOGI(MOD, "HOME menu at frame %lu (%s)", frame, lw_wii_input_home_reason());
				chosen = open_menu(ss, name, ss->menu_keys != NULL);
				ra_on = ss->ra_on; /* turned on in the menu: started there */
				paused += gettime() - opened;
				home_held = lw_wii_input_home();
				(void)lw_wii_input_overlay_toggle(); /* L + R held in the menu: not for the game */
				lw_health_init(ss->health_screen, ss->health_screen->period_ms);
				if (chosen == LW_WII_HOME_QUIT) {
					quit_to_list = true;
					break;
				}
				if (chosen == LW_WII_HOME_STOP)
					break;
				if (chosen == LW_WII_HOME_LOADED)
					LW_LOGI(MOD, "state loaded at frame %lu", frame);
				if (chosen == LW_WII_HOME_RESET) {
					lw_frontend_reset();
					if (ra_on)
						lw_cheevos_reset();
					LW_LOGI(MOD, "game reset at frame %lu", frame);
				}
				/* The pass goes on from now: the menu's time is no stutter. */
				pass_start = lap_mark = gettime();
				(void)take_card_us();
			} else {
				home_held = home;
			}
			/* --test-menu: HOME pressed, as a player would, once per
			 * script, MENU_TEST_GAP (or --test-menu-gap) frames apart. */
			if (ss->menu_keys && tested_homes < ss->menu_scripts &&
			    tested_homes == ss->menu_opens &&
			    frame >= ss->menu_frame + (unsigned long)tested_homes * ss->menu_gap) {
				lw_wii_input_test_home(LW_TEST_KEYS_HOLD);
				tested_homes++;
			}
		}
		if (audio_ok)
			lw_wii_audio_update(&pace);
		lw_missed_add(&missed, LW_MISSED_SOUND, lap_us());
		if (lw_wii_video_osd(clock_ms()))
			lw_missed_mark(&missed, LW_MISSED_NEW_POPUP);
		{
			const char *by = lw_wii_input_overlay_toggle();
			uint32_t now = clock_ms();
			struct lw_health_extra extra;

			bool screen_due = lw_health_due(ss->health_screen, now);
			bool log_due = lw_health_due(ss->health_log, now);

			if (screen_due || log_due)
				health_extra(&extra, ra_on); /* once, for both */
			if (by) {
				ss->overlay = !ss->overlay;
				LW_LOGI(MOD, "health overlay %s (%s)", ss->overlay ? "on" : "off", by);
				if (!ss->overlay) {
					lw_wii_video_panel_hide();
				} else if (ss->health_screen->count) {
					show_health(ss->health_screen); /* the last second, at once */
					lw_missed_mark(&missed, LW_MISSED_OVERLAY);
				}
			}
			if (screen_due) {
				lw_health_update(ss->health_screen, now, &extra);
				if (ss->overlay) {
					show_health(ss->health_screen);
					lw_missed_mark(&missed, LW_MISSED_OVERLAY);
				}
			}
			if (log_due) {
				char line[512];

				lw_health_update(ss->health_log, now, &extra);
				lw_health_join(ss->health_log, line, sizeof line);
				LW_LOGI(MOD, "health over the last %lu s: %s",
				        (unsigned long)(ss->health_log->period_ms / 1000), line);
			}
		}
		lw_missed_add(&missed, LW_MISSED_POPUP, lap_us());
		lw_wii_video_draw();
		lw_missed_add(&missed, LW_MISSED_DRAW, lap_us());
		if (ss->max_frames && frame == ss->max_frames) {
			if (ss->power_cut) /* nothing closed, nothing more written */
				SYS_ResetSystem(SYS_POWEROFF, 0, 0);
			end = gettime(); /* the run, without the screenshots */
			snprintf(exit_note, sizeof exit_note, "--frames %lu done", ss->max_frames);
			lw_wii_audio_close(); /* its statistics, before the pause they make */
			if (last.pixels && !last.hashed) {
				last.hash = lw_frame_hash(last.pixels, last.width, last.height, last.pitch,
				                          last.format);
				last.hashed = true;
			}
			/* The same line as the headless runner prints, for tests/dolphin.py. */
			if (last.hashed)
				LW_LOGI(MOD, "frame %lu %016llx %ux%u %s", frame,
				        (unsigned long long)last.hash, last.width, last.height,
				        lw_pixel_format_name(last.format));
			else
				LW_LOGE(MOD, "no frame produced after %lu frames", frame);
			if (ss->shot && !lw_wii_video_screenshot(ss->shot)) {
				snprintf(exit_note, sizeof exit_note, "--frames %lu done, the screenshot failed",
				         ss->max_frames);
				goto out;
			}
			if (!last.hashed) {
				snprintf(exit_note, sizeof exit_note, "--frames %lu done, no frame produced",
				         ss->max_frames);
				goto out;
			}
			lw_wii_video_show();
			if (ss->shot) {
				char tv[PATH_MAX_LEN];

				snprintf(tv, sizeof tv, "%s.tv.ppm", ss->shot);
				if (!lw_wii_video_screenshot_tv(tv)) {
					snprintf(exit_note, sizeof exit_note,
					         "--frames %lu done, the TV screenshot failed", ss->max_frames);
					goto out;
				}
			}
			break;
		}
		lw_wii_video_copy();
		lw_missed_add(&missed, LW_MISSED_COPY, lap_us());
		if (ra_on && lw_cheevos_network_busy())
			lw_missed_mark(&missed, LW_MISSED_NETWORK);
		{
			uint32_t pass_us = (uint32_t)ticks_to_microsecs(lap_mark - pass_start);

			passed = lw_wii_video_wait();
			/* The next pass starts at the refresh: what follows is its
			 * time (its "log" part), the last one's line included. */
			pass_start = lap_mark = gettime();
			lw_missed_card(&missed, take_card_us());
			lw_health_pass(ss->health_screen, missed.part_us, missed.frames, passed, pass_us);
			lw_health_pass(ss->health_log, missed.part_us, missed.frames, passed, pass_us);
			lw_missed_end(&missed, passed, pass_us, clock_ms(), frame);
		}
		/* Right after the picture went out: the most time before the next. */
		if (clock_ms() - log_sync_asked_ms >= LOG_SYNC_MS)
			log_sync(false); /* asked of the writer: never waits for the card */
		lw_missed_add(&missed, LW_MISSED_LOG, lap_us());
		lw_battery_tick(&battery, clock_ms()); /* the writing is the save writer's */
		lw_missed_add(&missed, LW_MISSED_SAVE, lap_us());
		if (ra_on) {
			if (lw_cheevos_network_busy()) /* answered now: not busy at the end */
				lw_missed_mark(&missed, LW_MISSED_NETWORK);
			lw_cheevos_poll(); /* between frames: answers from the server */
		}
		lw_missed_add(&missed, LW_MISSED_SERVER, lap_us());
		refreshes += passed;
		late += passed > 1 ? passed - 1 : 0;
	}
	lw_missed_finish(&missed);
	{
		double secs = (double)ticks_to_microsecs((end ? end : gettime()) - start - paused) / 1e6;

		LW_LOGI(MOD, "%lu frames in %.2f s (%.2f fps; the core asks for %.2f); "
		             "%lu refreshes, %lu missed, %lu frames not shown; %.1f s in the HOME menu",
		        frame, secs, secs > 0 ? frame / secs : 0.0, av.fps, refreshes, late, skipped,
		        (double)ticks_to_microsecs(paused) / 1e6);
	}
	if (quit_to_list) {
		result = PLAYED_QUIT;
	} else {
		if (!exit_note[0] && quit_button())
			snprintf(exit_note, sizeof exit_note, "%s", quit_button());
		result = PLAYED_DONE;
	}
out:
	lw_missed_finish(&missed); /* if a --frames failure skipped it above */
	lw_savestate_close();
	/* Each step on the card before it runs: if one hangs, the log says
	 * which. The battery save first: the player's progress (written before
	 * a "Quit game" goes back to the list, too). */
	if (!battery_close() && result == PLAYED_QUIT) {
		snprintf(exit_note, sizeof exit_note,
		         "Quit game, but the battery save's writer is stuck in the card: the program "
		         "ends instead of going back to the list");
		result = PLAYED_DONE;
	}
	closing_step("the sound");
	lw_wii_audio_close();
	if (result != PLAYED_QUIT)
		return result; /* main stops the achievements, then the core */
	/* Before the core's game goes (rc_client reads its memory). An unlock's
	 * answer still on its way is kept until the next game (cheevos.c). */
	if (ss->ra_on) {
		closing_step("the game's achievements");
		lw_cheevos_unload_game();
	}
	closing_step("the game");
	lw_frontend_unload();
	lw_wii_crash_set_core(NULL);
	lw_wii_video_end_game();
	free(data);
	ss->data = NULL;
	return result;
}

/* --bench's sound: not played (at the bench's speed the ring of audio.c
 * would overflow, and the copy of the samples, dropped, would cost
 * nothing). Copied instead into a ring as audio.c's, in the same way
 * (interrupts off, as lw_wii_audio_push), emptied after each frame: the
 * copy a game makes at the TV's pace. */
#define BENCH_RING_FRAMES 4096 /* audio.c's RING_FRAMES */
static struct lw_audio_ring bench_ring;
static int16_t bench_ring_storage[BENCH_RING_FRAMES * 2];
static unsigned long bench_dropped;

static size_t bench_audio(void *user, const int16_t *frames, size_t count)
{
	u64 from = gettime();
	u32 level;
	size_t stored;

	(void)user;
	_CPU_ISR_Disable(level);
	stored = lw_audio_ring_push(&bench_ring, frames, count);
	_CPU_ISR_Restore(level);
	bench_audio_ticks += gettime() - from;
	bench_dropped += count - stored; /* more than a ring in one frame: none known */
	return count;
}

/* --bench: the controllers are not read; the script's buttons (none
 * without --bench-keys), so that runs repeat exactly. */
static void bench_poll(void *user)
{
	(void)user;
}

static int16_t bench_input(void *user, unsigned port, unsigned device, unsigned index, unsigned id)
{
	(void)user, (void)index;
	return lw_bench_keys_state(&bench_keys, bench_frame, port, device, id);
}

static uint32_t ticks_us(u64 ticks)
{
	u64 us = ticks_to_microsecs(ticks);

	return us > 0xffffffffull ? 0xffffffffu : (uint32_t)us;
}

/* The program's own size in MEM1, from the linker script's symbols (the
 * .dol holds the code and data; the bss is zeroed at start). */
extern char __sbss_start[], __bss_end[];
#define PROGRAM_BASE 0x80003f00u /* rvl.ld's .init */

/* The report in base/bench/, under the first free number. */
static bool bench_write(const char *base, const char *core, const char *game, const char *text,
                        char *path, size_t size)
{
	char dir[PATH_MAX_LEN], file[256];
	struct stat st;
	unsigned n;
	FILE *f;
	size_t len = strlen(text);
	bool ok;

	if ((size_t)snprintf(dir, sizeof dir, "%s/bench", base) >= sizeof dir)
		return false;
	mkdir(dir, 0777); /* there already: fine */
	for (n = 1; n < 10000; n++) {
		if (!lw_bench_file_name(core, game, n, file, sizeof file) ||
		    (size_t)snprintf(path, size, "%s/%s", dir, file) >= size)
			return false;
		if (stat(path, &st) != 0)
			break;
	}
	if (n == 10000)
		return false;
	f = fopen(path, "wb");
	if (!f)
		return false;
	ok = fwrite(text, 1, len, f) == len;
	return fclose(f) == 0 && ok;
}

/* --bench FRAMES (#18): the game without waiting for the TV, each frame
 * timed in parts, the report written to the card. No achievements, and no
 * battery save read or written (the player's saves stay as they are); the
 * picture goes out as on the TV, the sound into the ring as in a game. */
static enum played bench_game(struct session *ss, const char *rom, unsigned long frames,
                              const char *keys)
{
	static char text[4096];
	struct lw_core_info info;
	struct lw_av_info av;
	struct lw_bench bench;
	struct lw_bench_summary sum;
	struct lw_bench_info about;
	struct lw_cli_rom game;
	char why[160], error[PATH_MAX_LEN + 2 + 160], build[64], core[128], path[PATH_MAX_LEN];
	const char *name, *inner;
	unsigned long f;
	uint32_t budget_us;

	memset(&last, 0, sizeof last);
	memset(&about, 0, sizeof about);
	if (!lw_cli_read_rom(rom, lw_frontend_extensions(), &game, why, sizeof why)) {
		snprintf(error, sizeof error, "%s: %s", strrchr(rom, '/') ? strrchr(rom, '/') + 1 : rom,
		         why);
		show_error(ss->wait, error);
		return PLAYED_FAILED;
	}
	ss->data = game.data;
	ss->size = game.size;
	memcpy(ss->hash_path, game.hash_path, sizeof ss->hash_path);
	name = strrchr(ss->hash_path, '/');
	name = name ? name + 1 : ss->hash_path; /* "Game.zip#Game.gb" for a zip */
	/* Before the core has the game: the file's bytes as read. */
	about.game_crc32 = (uint32_t)crc32(0L, (const Bytef *)game.data, (uInt)game.size);
	if (!lw_frontend_load(rom, game.archive_file, game.data, game.size)) {
		show_error(ss->wait, "The game could not be loaded (see the log).");
		return PLAYED_FAILED;
	}
	lw_frontend_av_info(&av);
	lw_frontend_core_info(&info);
	LW_LOGI(MOD, "%s %s: %s, %ux%u, %.4f fps, %.0f Hz", info.name, info.version, rom,
	        av.base_width, av.base_height, av.fps, av.sample_rate);
	if (!video_ok || !lw_wii_video_start(&av, lw_frontend_pixel_format())) {
		show_error(ss->wait, "The video could not start (see the log).");
		return PLAYED_FAILED;
	}
	lw_audio_ring_init(&bench_ring, bench_ring_storage, BENCH_RING_FRAMES);
	bench_dropped = 0;
	log_memory("with the game loaded");
	about.mem1_free_kb = (long)(((u32)SYS_GetArena1Hi() - (u32)SYS_GetArena1Lo()) / 1024);
	about.mem2_free_kb = (long)(((u32)SYS_GetArena2Hi() - (u32)SYS_GetArena2Lo()) / 1024);
	/* After the memory is read: as a game, without the bench's times. */
	if (!lw_bench_init(&bench, frames)) {
		show_error(ss->wait, "Not enough memory for --bench's times.");
		return PLAYED_FAILED;
	}
	LW_LOGI(MOD, "bench: %lu frames without waiting for the TV%s%s; the sound copied, not played",
	        frames, keys ? ", buttons " : ", no buttons", keys ? keys : "");
	log_sync(false);

	lw_wii_video_wait(); /* from a refresh, as a game */
	bench_on = true;
	for (f = 0; f < frames && !reset_pressed && !power_pressed; f++) {
		uint32_t us[LW_BENCH_PARTS], video_us, audio_us, run_us;
		u64 t_run, t_ran, t_shown;

		bench_frame = f;
		bench_video_ticks = bench_audio_ticks = 0;
		t_run = gettime();
		lw_frontend_run_frame();
		t_ran = gettime();
		lw_wii_video_draw();
		lw_wii_video_copy(); /* no wait for the blank: the next frame at once */
		t_shown = gettime();
		video_us = ticks_us(bench_video_ticks);
		audio_us = ticks_us(bench_audio_ticks);
		run_us = ticks_us(t_ran - t_run);
		us[LW_BENCH_CORE] = run_us > video_us + audio_us ? run_us - video_us - audio_us : 0;
		us[LW_BENCH_PICTURE] = video_us + ticks_us(t_shown - t_ran);
		us[LW_BENCH_SOUND] = audio_us;
		us[LW_BENCH_PASS] = ticks_us(t_shown - t_run);
		lw_bench_add(&bench, us);
		lw_audio_ring_clear(&bench_ring); /* outside the times: the TV's pace */
	}
	bench_on = false;
	if (bench_dropped)
		LW_LOGW(MOD, "bench: %lu sound frames did not fit in one frame's ring: the sound's "
		             "time is short of a game's", bench_dropped);

	budget_us = (uint32_t)(1e6 / lw_wii_video_refresh_hz() + 0.5);
	lw_bench_summarize(&bench, budget_us, &sum);
	if (last.pixels) {
		about.frame_hash = lw_frame_hash(last.pixels, last.width, last.height, last.pitch,
		                                 last.format);
		about.frame_hashed = true;
		about.frame_width = last.width;
		about.frame_height = last.height;
		LW_LOGI(MOD, "frame %lu %016llx %ux%u %s", f, (unsigned long long)about.frame_hash,
		        last.width, last.height, lw_pixel_format_name(last.format));
	}
	snprintf(build, sizeof build, "%s (%s)", LW_VERSION, lw_build_id);
	snprintf(core, sizeof core, "%s %s", info.name ? info.name : "?",
	         info.version ? info.version : "?");
	about.build = build;
	about.platform = "wii";
	about.core = core;
	about.game = name;
	about.game_bytes = game.size;
	about.keys = keys;
	about.core_fps = av.fps;
	about.refresh_hz = lw_wii_video_refresh_hz();
	about.code_data_kb = (long)(((u32)__sbss_start - PROGRAM_BASE) / 1024);
	about.bss_kb = (long)(((u32)__bss_end - (u32)__sbss_start) / 1024);
	if (!lw_bench_report(&sum, &about, text, sizeof text))
		LW_LOGW(MOD, "bench: the report was cut short");
	lw_bench_free(&bench);
	LW_LOGI(MOD, "bench: %lu frames; pass average %lu us, median %lu, p99 %lu, worst %lu; "
	             "core average %lu us; %lu passes over %lu us",
	        (unsigned long)sum.frames, (unsigned long)sum.part[LW_BENCH_PASS].average,
	        (unsigned long)sum.part[LW_BENCH_PASS].median,
	        (unsigned long)sum.part[LW_BENCH_PASS].p99,
	        (unsigned long)sum.part[LW_BENCH_PASS].worst,
	        (unsigned long)sum.part[LW_BENCH_CORE].average, (unsigned long)sum.over_budget,
	        (unsigned long)budget_us);
	if (sum.frames < frames) {
		snprintf(exit_note, sizeof exit_note, "--bench stopped at frame %lu of %lu",
		         (unsigned long)sum.frames, frames);
		return PLAYED_DONE; /* stopped by Reset or Power: no report */
	}
	inner = strchr(name, '#'); /* a zip's game: named by the one inside */
	if (!bench_write(ss->base, info.name, inner ? inner + 1 : name, text, path, sizeof path)) {
		LW_LOGE(MOD, "bench: the report could not be written in %s/bench", ss->base);
		snprintf(exit_note, sizeof exit_note, "--bench %lu done, the report not written", frames);
		return PLAYED_FAILED;
	}
	LW_LOGI(MOD, "bench: report written to %s", path);
	snprintf(exit_note, sizeof exit_note, "--bench %lu done", frames);
	return PLAYED_DONE;
}

int main(int argc, char **argv)
{
	static struct lw_cli_options options;
	static char rom_path[PATH_MAX_LEN], system_dir[PATH_MAX_LEN], save_dir[PATH_MAX_LEN];
	static char old_save_dir[PATH_MAX_LEN];
	static char log_path[PATH_MAX_LEN];
	char *words[MAX_WORDS];
	size_t nwords = 0, file_words = 0, i;
	struct lw_frontend_config config;
	struct lw_platform platform;
	const char *extensions; /* every core's: what the program plays */
	/* "No game found: put games in luwii/roms/gb or luwii/roms/nes." (one
	 * console: "put a .gb, .gbc, .dmg or .zip file in luwii/roms/gb.") */
	static char no_game[160];
	/* The health overlay's text (each second) and the log's (#13). */
	static struct lw_health health_screen, health_log;
	static struct session ss;
	bool overlay = false;
	const char *base, *rom = NULL, *shot = NULL, *log_spec = NULL, *ra_host = NULL;
	const char *list_keys = NULL, *list_shot = NULL, *menu_keys = NULL, *menu_shot = NULL;
	const char *consoles_keys = NULL, *consoles_shot = NULL, *crash_shot = NULL;
	const char *layout_arg = NULL; /* --list-layout: this run's, never saved */
	struct lw_list_look list_look;
	/* The consoles screen's cards: the cores (#115), with their games'
	 * folders (#113). */
	struct lw_wii_console consoles[LW_CORES_MAX];
	static char rom_folders[LW_CORES_MAX][PATH_MAX_LEN], rom_shown[LW_CORES_MAX][PATH_MAX_LEN];
	static struct lw_settings settings;
	size_t n_consoles = 0, console = 0;
	bool at_consoles;
	unsigned long max_frames = 0, games = 0, menu_frame = MENU_TEST_FRAME, bench_frames = 0;
	unsigned long menu_gap = MENU_TEST_GAP;
	unsigned menu_scripts = 0;
	const char *bench_keys_spec = NULL;
	bool core_debug = false, wait = true, use_ra = true, from_list;
	bool power_cut = false, stall = false, needs_frames = false, null_read = false;
	bool crash_test = false;
	unsigned long slow_ms = 0, net_fails = 0, retry_ms = 0;
	char *args_text;
	int status = 1;

	t0 = gettime();
	lw_health_init(&health_screen, LW_HEALTH_OVERLAY_MS);
	lw_health_init(&health_log, LW_HEALTH_LOG_MS);
	video_ok = lw_wii_video_init();
	lw_wii_input_init(clock_ms);
	SYS_SetResetCallback(on_reset);
	SYS_SetPowerCallback(on_power);
	lw_wii_input_set_remote_power(on_remote_power);
	SYS_STDIO_Report(true); /* stdout and stderr to the debug UART too */
	lw_log_init(clock_ms, log_sink, NULL);
	/* Before any second thread: the log writer, the network worker. */
	lw_wii_log_lock_install();

	if (!video_ok)
		LW_LOGE(MOD, "no video mode: nothing can be shown");
	if (!mount_cards() || !(base = find_base())) {
		show_error(true, "No SD card or USB drive (with a luwii folder) found.");
		goto out_log;
	}
	{
		char err[PATH_MAX_LEN * 2 + 64];
		bool rotated = lw_log_rotate(base, "luwii", LOG_KEEP, err, sizeof err);

		/* Older logs move up first. If they could not, this run is added
		 * to luwii.log (the last run's log, the one most wanted), after a
		 * warning that waits in memory until the file is open. */
		if (!rotated)
			LW_LOGW(MOD, "older logs not moved up (%s): this run follows the last one in "
			             "luwii.log", err);
		snprintf(log_path, sizeof log_path, "%s/luwii.log", base);
		log_file = fopen(log_path, rotated ? "w" : "a");
	}
	LW_LOGI(MOD, "LuWii on %s; files in %s", running_on_dolphin() ? "Dolphin" : "a Wii", base);
	LW_LOGI(MOD, "started from %s",
	        argc > 0 && argv[0] && argv[0][0] ? argv[0] : "a loader that gave no path");
	log_memory("at start");

	/* Words from the loader, then from args.txt. */
	for (i = 1; argc > 0 && i < (size_t)argc && nwords < MAX_WORDS; i++)
		words[nwords++] = argv[i];
	log_words("loader arguments", words, nwords);
	if (argc > 0 && (size_t)argc - 1 > MAX_WORDS) {
		show_error(true, "Too many arguments from the loader.");
		goto out_log;
	}
	args_text = read_args_file(base);
	if (!args_text || !lw_args_split(args_text, words + nwords, MAX_WORDS - nwords, &file_words)) {
		show_error(true, "luwii/args.txt cannot be read (too long, too many words, or an "
		                 "unclosed quote).");
		goto out_log;
	}
	log_words("args.txt arguments", words + nwords, file_words);
	nwords += file_words;

	/* The test arguments first: they decide whether errors wait. */
	for (i = 0; i < nwords; i++)
		if (strcmp(words[i], "--frames") == 0 || strcmp(words[i], "--bench") == 0)
			wait = false;
	for (i = 0; i < nwords; i++) {
		const char *arg = words[i], *val = i + 1 < nwords ? words[i + 1] : NULL;

		if (strcmp(arg, "--core-debug") == 0) {
			core_debug = true;
			continue;
		} else if (strcmp(arg, "--no-achievements") == 0) {
			use_ra = false;
			continue;
		} else if (strcmp(arg, "--test-power-cut") == 0) {
			power_cut = true;
			continue;
		} else if (strcmp(arg, "--test-save-no-thread") == 0) {
			save_thread = false;
			needs_frames = true;
			continue;
		} else if (strcmp(arg, "--overlay") == 0) {
			overlay = true;
			continue;
		} else if (strcmp(arg, "--test-crash") == 0) {
			/* Without --frames too: on a Wii, the screen then waits for
			 * RESET or HOME. */
			crash_test = true;
			continue;
		} else if (strcmp(arg, "--test-null-read") == 0) {
			null_read = true;
			needs_frames = true;
			continue;
		} else if (strcmp(arg, "--test-set-inline") == 0) {
			lw_wii_ra_test_inline();
			needs_frames = true;
			continue;
		} else if (strcmp(arg, "--test-error-home") == 0) {
			test_error_home = true;
			needs_frames = true;
			continue;
		} else if (strcmp(arg, "--test-pad-disconnect") == 0) {
			lw_wii_input_test_disconnect();
			needs_frames = true;
			continue;
		} else if (arg[0] != '-') {
			if (rom) {
				show_error(wait, "More than one ROM given (in args.txt and by the loader?).");
				goto out_log;
			}
			rom = arg;
			continue;
		}
		if (!val) {
			LW_LOGE(MOD, "%s needs a value", arg);
			show_error(wait, "An argument is missing its value (see the log).");
			goto out_log;
		}
		i++;
		if (strcmp(arg, "--frames") == 0) {
			if (!lw_cli_parse_count(val, MAX_FRAMES, &max_frames) || max_frames == 0) {
				show_error(wait, "Bad --frames.");
				goto out_log;
			}
		} else if (strcmp(arg, "--bench") == 0) {
			if (!lw_cli_parse_count(val, LW_BENCH_MAX_FRAMES, &bench_frames) ||
			    bench_frames == 0) {
				show_error(wait, "Bad --bench (1 to 36000 frames).");
				goto out_log;
			}
		} else if (strcmp(arg, "--bench-keys") == 0) {
			if (!lw_bench_keys_parse(val, &bench_keys)) {
				show_error(wait, "Bad --bench-keys (see the usage in the log).");
				LW_LOGI(MOD, "%s", usage_bench);
				goto out_log;
			}
			bench_keys_spec = val;
		} else if (strcmp(arg, "--option") == 0) {
			if (!lw_cli_add_option(&options, val)) {
				show_error(wait, "Bad --option (see the log).");
				goto out_log;
			}
		} else if (strcmp(arg, "--log-level") == 0) {
			log_spec = val;
		} else if (strcmp(arg, "--screenshot") == 0) {
			shot = val;
		} else if (strcmp(arg, "--ra-host") == 0) {
			ra_host = val;
		} else if (strcmp(arg, "--test-list") == 0) {
			if (!lw_wii_list_test_valid(val)) {
				show_error(wait, "Bad --test-list.");
				goto out_log;
			}
			list_keys = val;
			needs_frames = true;
		} else if (strcmp(arg, "--test-list-shot") == 0) {
			list_shot = val;
		} else if (strcmp(arg, "--test-crash-shot") == 0) {
			crash_shot = val;
		} else if (strcmp(arg, "--test-consoles") == 0) {
			if (!lw_wii_list_test_valid(val)) {
				show_error(wait, "Bad --test-consoles.");
				goto out_log;
			}
			consoles_keys = val;
			needs_frames = true;
		} else if (strcmp(arg, "--test-consoles-shot") == 0) {
			consoles_shot = val;
		} else if (strcmp(arg, "--list-layout") == 0) {
			lw_list_look_defaults(&list_look);
			if (!val || !lw_list_look_set(&list_look, "list.layout", 11, val, strlen(val))) {
				show_error(wait, "Bad --list-layout (carousel, grid4, grid5, grid6 or list).");
				goto out_log;
			}
			layout_arg = val;
		} else if (strcmp(arg, "--test-scaler") == 0) {
			if (!lw_wii_video_set_scaler(val)) {
				show_error(wait, "Bad --test-scaler (nearest, linear or sharp).");
				goto out_log;
			}
		} else if (strcmp(arg, "--test-menu") == 0) {
			const char *bar;

			if (!lw_test_keys_valid(val)) {
				show_error(wait, "Bad --test-menu.");
				goto out_log;
			}
			menu_keys = val;
			for (menu_scripts = 1, bar = val; (bar = strchr(bar, '|')) != NULL; bar++)
				menu_scripts++;
			needs_frames = true;
		} else if (strcmp(arg, "--test-menu-shot") == 0) {
			menu_shot = val;
		} else if (strcmp(arg, "--test-menu-frame") == 0) {
			if (!lw_cli_parse_count(val, MAX_FRAMES, &menu_frame) || menu_frame == 0) {
				show_error(wait, "Bad --test-menu-frame.");
				goto out_log;
			}
		} else if (strcmp(arg, "--test-menu-gap") == 0) {
			if (!lw_cli_parse_count(val, MAX_FRAMES, &menu_gap) || menu_gap == 0) {
				show_error(wait, "Bad --test-menu-gap.");
				goto out_log;
			}
		} else if (strcmp(arg, "--test-net-stall") == 0) {
			unsigned long ms;

			if (!lw_cli_parse_count(val, MAX_STALL_MS, &ms)) {
				show_error(wait, "Bad --test-net-stall.");
				goto out_log;
			}
			lw_http_wii_test_stall((unsigned)ms);
			stall = true;
		} else if (strcmp(arg, "--test-net-fail") == 0) {
			if (!lw_cli_parse_count(val, MAX_TEST_NET_FAILS, &net_fails) || net_fails == 0) {
				show_error(wait, "Bad --test-net-fail.");
				goto out_log;
			}
			needs_frames = true;
		} else if (strcmp(arg, "--test-retry-ms") == 0) {
			if (!lw_cli_parse_count(val, MAX_STALL_MS, &retry_ms) || retry_ms == 0) {
				show_error(wait, "Bad --test-retry-ms.");
				goto out_log;
			}
			lw_cheevos_test_retry((unsigned)retry_ms);
			needs_frames = true;
		} else if (strcmp(arg, "--test-pad-dropout") == 0) {
			unsigned long polls;

			if (!lw_cli_parse_count(val, MAX_TEST_DROPOUT_POLLS, &polls) || polls == 0) {
				show_error(wait, "Bad --test-pad-dropout.");
				goto out_log;
			}
			lw_wii_input_test_dropout((unsigned)polls);
			needs_frames = true;
		} else if (strcmp(arg, "--test-health-log") == 0) {
			unsigned long ms;

			if (!lw_cli_parse_count(val, LW_HEALTH_LOG_MS, &ms) || ms < 1000) {
				show_error(wait, "Bad --test-health-log.");
				goto out_log;
			}
			health_log.period_ms = (uint32_t)ms;
			needs_frames = true;
		} else if (strcmp(arg, "--test-slow-card") == 0) {
			unsigned long ms;

			if (!lw_cli_parse_count(val, MAX_SLOW_CARD_MS, &ms) || ms == 0) {
				show_error(wait, "Bad --test-slow-card.");
				goto out_log;
			}
			slow_card_ms = (unsigned)ms;
			lw_wii_save_test_slow((unsigned)ms);
		} else if (strcmp(arg, "--test-slow-set") == 0) {
			unsigned long ms;

			if (!lw_cli_parse_count(val, MAX_SLOW_SET_MS, &ms) || ms == 0) {
				show_error(wait, "Bad --test-slow-set.");
				goto out_log;
			}
			lw_cheevos_test_slow_set((unsigned)ms);
			needs_frames = true;
		} else if (strcmp(arg, "--test-slow-frame") == 0) {
			if (!lw_cli_parse_count(val, MAX_SLOW_MS, &slow_ms) || slow_ms == 0) {
				show_error(wait, "Bad --test-slow-frame.");
				goto out_log;
			}
		} else {
			LW_LOGE(MOD, "unknown argument %s", arg);
			LW_LOGI(MOD, "%s", usage_text);
			LW_LOGI(MOD, "%s", usage_tests);
			LW_LOGI(MOD, "%s", usage_screens);
			LW_LOGI(MOD, "%s", usage_bench);
			show_error(wait, "Unknown argument (see the log).");
			goto out_log;
		}
	}
	if ((power_cut || stall || slow_ms || slow_card_ms || needs_frames) && !max_frames) {
		show_error(wait, "The --test-... arguments need --frames.");
		goto out_log;
	}
	if (net_fails || retry_ms)
		lw_http_wii_test_fail((unsigned)net_fails, (unsigned)retry_ms);
	if (shot && !max_frames) {
		show_error(wait, "--screenshot needs --frames.");
		goto out_log;
	}
	if (bench_frames && (max_frames || list_keys || menu_keys || overlay)) {
		show_error(wait, "--bench runs alone: no --frames, --test-list, --test-menu or --overlay.");
		goto out_log;
	}
	if (bench_keys_spec && !bench_frames) {
		show_error(wait, "--bench-keys needs --bench.");
		goto out_log;
	}
	if (bench_frames && use_ra) {
		LW_LOGI(MOD, "--bench: achievements off (the core's cost alone)");
		use_ra = false;
	}
	if (crash_shot && !crash_test) {
		show_error(wait, "--test-crash-shot needs --test-crash.");
		goto out_log;
	}
	if ((list_keys && rom) || (consoles_keys && rom) || (list_shot && !list_keys) ||
	    (consoles_shot && !consoles_keys) || (consoles_keys && !list_keys) ||
	    (menu_shot && !menu_keys)) {
		show_error(wait, "--test-list and --test-consoles need no ROM; --test-consoles needs "
		                 "--test-list; --test-list-shot needs --test-list, --test-consoles-shot "
		                 "--test-consoles and --test-menu-shot --test-menu.");
		goto out_log;
	}
	if (!lw_cli_set_log_levels(log_spec, core_debug)) {
		show_error(wait, "Bad --log-level (see the log).");
		goto out_log;
	}
	/* After the levels (log.h: set before a second thread starts); until
	 * now, this thread wrote the lines itself. */
	log_writer_start();
	/* From here, a crash leaves a report (#39); before, libogc's red
	 * screen. */
	lw_wii_crash_install(base, max_frames || bench_frames);
	lw_wii_crash_set_shot(crash_shot);
	snprintf(system_dir, sizeof system_dir, "%s/system", base);
	snprintf(old_save_dir, sizeof old_save_dir, "%s/saves", base);
	/* Each core's own folder in it (save_dir_per_core): made for every
	 * core once the cores are up, below. */
	snprintf(save_dir, sizeof save_dir, "%s/saves", base);
	mkdir(system_dir, 0777);
	memset(&config, 0, sizeof config);
	config.system_dir = system_dir;
	config.save_dir = save_dir;
	config.save_dir_per_core = true;
	config.options = options.settings;
	config.option_count = options.count;
	memset(&platform, 0, sizeof platform);
	platform.video = on_video;
	platform.audio = bench_frames ? bench_audio : lw_wii_audio_push;
	platform.input_poll = bench_frames ? bench_poll : lw_wii_input_poll;
	platform.input_state = bench_frames ? bench_input : lw_wii_input_state;
	if (!lw_frontend_init(&platform, &config)) {
		show_error(wait, "The emulator did not start (see the log).");
		goto out;
	}
	/* settings.cfg: the games' folders set by hand (#113), then the rest
	 * for the session (achievements). */
	lw_wii_settings_load(base, &settings);
	/* The game list's look: settings.cfg's, its layout replaced for this
	 * run by --list-layout (never written back). */
	list_look = settings.look;
	if (layout_arg) {
		lw_list_look_set(&list_look, "list.layout", 11, layout_arg, strlen(layout_arg));
		LW_LOGI(MOD, "the game list as %s for this run (--list-layout)", layout_arg);
	}
	/* Each core's saves folder, luwii/saves/<console>/<core> (#109, #115),
	 * before any of its games: what GET_SAVE_DIRECTORY answered. */
	for (i = 0; i < lw_frontend_core_count(); i++) {
		struct lw_core_info core;
		char dir[PATH_MAX_LEN];

		lw_frontend_core_info_of(i, &core);
		if (snprintf(dir, sizeof dir, "%s/saves/%s/%s", base, core.system, core.id) <
		    (int)sizeof dir)
			make_folders(dir, strlen(base));
		/* Its card on the consoles screen (#115), and its games' folder
		 * (#113): the one set in settings.cfg, else luwii/roms/<console>,
		 * made here for the player to see where its games go. */
		if (n_consoles < LW_CORES_MAX) {
			struct lw_wii_console *c = &consoles[n_consoles];
			const char *set = lw_settings_roms_folder(&settings, core.system);

			c->system = core.system;
			c->name = core.console;
			c->subtitle = core.console_subtitle;
			c->extensions = core.extensions;
			c->core_id = core.id;
			c->adopts_old_saves = core.adopts_old_saves;
			c->folder_set = set != NULL;
			if (set) {
				snprintf(rom_folders[n_consoles], sizeof rom_folders[0], "%s", set);
				snprintf(rom_shown[n_consoles], sizeof rom_shown[0], "%s", set);
			} else {
				snprintf(rom_folders[n_consoles], sizeof rom_folders[0], "%s/roms/%s", base,
				         core.system);
				snprintf(rom_shown[n_consoles], sizeof rom_shown[0], "luwii/roms/%s",
				         core.system);
				make_folders(rom_folders[n_consoles], strlen(base));
			}
			c->folder = rom_folders[n_consoles];
			c->shown = rom_shown[n_consoles];
			n_consoles++;
		}
	}
	/* A folder set for a console this program does not play ("roms.gbc"):
	 * never used, so said. */
	for (i = 0; i < settings.n_roms; i++) {
		char systems[LW_CORES_MAX * 16] = "";
		size_t k;

		for (k = 0; k < n_consoles && strcmp(consoles[k].system, settings.roms[i].system); k++)
			;
		if (k < n_consoles)
			continue;
		for (k = 0; k < n_consoles; k++)
			snprintf(systems + strlen(systems), sizeof systems - strlen(systems), "%s%s",
			         k ? ", " : "", consoles[k].system);
		LW_LOGW(MOD, "settings: roms.%s names no console of this program (%s)",
		        settings.roms[i].system, systems);
	}
	/* One console: no consoles screen, its list at once. */
	at_consoles = n_consoles > 1;
	if (at_consoles && list_keys && !consoles_keys) {
		show_error(wait, "--test-list needs --test-consoles: the consoles screen comes first.");
		goto out;
	}
	if (at_consoles)
		console = lw_wii_last_console(base, consoles, n_consoles);
	/* The games the list shows and the "no game" message follow the
	 * cores and their folders (#101, #115, #113). */
	extensions = lw_frontend_extensions();
	no_game_message(no_game, sizeof no_game, consoles, n_consoles, extensions);
	if (video_ok)
		lw_wii_home_prepare();

	memset(&ss, 0, sizeof ss);
	ss.continue_slot = -1;
	ss.base = base;
	ss.old_save_dir = old_save_dir;
	ss.shot = shot;
	ss.ra_host = ra_host;
	ss.menu_keys = menu_keys;
	ss.menu_scripts = menu_scripts;
	ss.menu_shot = menu_shot;
	ss.max_frames = max_frames;
	ss.menu_frame = menu_frame;
	ss.menu_gap = menu_gap;
	ss.slow_ms = slow_ms;
	ss.wait = wait;
	ss.use_ra = use_ra;
	ss.power_cut = power_cut;
	ss.null_read = null_read;
	ss.crash_test = crash_test;
	ss.overlay = overlay;
	ss.health_screen = &health_screen;
	ss.health_log = &health_log;
	ss.settings = settings;
	/* No game given: the list, for the player to pick one (a test run
	 * without --test-list has no one to pick: its first game). Again after
	 * each "Quit game". */
	from_list = !rom && (wait || list_keys);
	for (;;) {
		if (from_list && at_consoles) {
			switch (video_ok ? lw_wii_consoles(base, consoles, n_consoles, extensions, &console,
			                                   stop_requested, consoles_keys,
			                                   games ? NULL : consoles_shot)
			                 : LW_WII_LIST_FAILED) {
			case LW_WII_LIST_PICKED:
				break;
			case LW_WII_LIST_EMPTY:
				show_error(wait, no_game);
				goto out;
			case LW_WII_LIST_BACK:
			case LW_WII_LIST_QUIT:
				snprintf(exit_note, sizeof exit_note, "left the consoles screen, by %s",
				         quit_button() ? quit_button() : "nobody");
				status = 0;
				goto out;
			case LW_WII_LIST_FAILED:
				show_error(wait, "The consoles screen failed (see the log).");
				goto out;
			}
			at_consoles = false;
		}
		if (from_list) {
			switch (video_ok ? lw_wii_game_list(base, consoles, n_consoles, console, extensions,
			                                    &list_look, stop_requested, list_keys,
			                                    games ? NULL : list_shot, rom_path,
			                                    sizeof rom_path, &ss.continue_slot)
			                 : LW_WII_LIST_FAILED) {
			case LW_WII_LIST_PICKED:
				rom = rom_path;
				break;
			case LW_WII_LIST_EMPTY:
				/* The console's games went since its card was drawn:
				 * its card says so now. */
				if (n_consoles > 1) {
					at_consoles = true;
					continue;
				}
				show_error(wait, no_game);
				goto out;
			case LW_WII_LIST_BACK:
				/* HOME: back to the consoles, on this one (with one
				 * console, HOME leaves). */
				if (n_consoles > 1) {
					at_consoles = true;
					continue;
				}
				/* fall through */
			case LW_WII_LIST_QUIT:
				snprintf(exit_note, sizeof exit_note, "left the game list, by %s",
				         quit_button() ? quit_button() : "nobody");
				status = 0;
				goto out;
			case LW_WII_LIST_FAILED:
				show_error(wait, "The game list failed (see the log).");
				goto out;
			}
			/* A + B or L + R held in the list is not a request for the
			 * game's health overlay. */
			(void)lw_wii_input_overlay_toggle();
		} else if (!rom) {
			if (!first_rom(base, extensions, rom_path, sizeof rom_path)) {
				show_error(wait, no_game);
				goto out;
			}
			rom = rom_path;
		}
		games++;
		ss.from_list = from_list;
		if (!from_list)
			ss.continue_slot = -1; /* a game given in args.txt: from its beginning */
		ss.extensions = from_list ? consoles[console].extensions : extensions;
		if (bench_frames) {
			status = bench_game(&ss, rom, bench_frames, bench_keys_spec) == PLAYED_DONE ? 0 : 1;
			goto out;
		}
		switch (play_game(&ss, rom)) {
		case PLAYED_DONE:
			status = 0;
			goto out;
		case PLAYED_FAILED:
			goto out;
		case PLAYED_UNREADABLE:
			/* Picked in the list: the list again, to pick another
			 * (the core was never given the game). */
			if (from_list && !stop_requested()) {
				exit_note[0] = '\0'; /* not this error's, if a later game ends LuWii */
				continue;
			}
			goto out;
		case PLAYED_QUIT:
			break;
		}
		/* "Quit game": back to the list (also after a game given in
		 * args.txt or by wiiload), but a test run without --test-list has
		 * no one to pick a game. */
		if (!video_ok || (!wait && !list_keys)) {
			snprintf(exit_note, sizeof exit_note,
			         "Quit game in the HOME menu (no game list in a test run without "
			         "--test-list)");
			status = 0;
			goto out;
		}
		from_list = true;
		at_consoles = false;
		rom = NULL;
		/* The list of the game's console (a game given in args.txt
		 * included). */
		{
			struct lw_core_info played;

			lw_frontend_core_info(&played);
			for (i = 0; i < n_consoles; i++)
				if (strcmp(consoles[i].system, played.system) == 0)
					console = i;
		}
		log_memory("back at the game list");
	}
out:
	/* Waits up to 5 s for requests in flight, an unlock just earned above
	 * all, and 3 s for the network worker. */
	closing_step("achievements and the network");
	lw_wii_ra_stop(5000);
	closing_step("the core");
	lw_frontend_deinit();
	free(ss.data);
	log_memory("at exit");
out_log:
	lw_wii_input_report();
	LW_LOGI(MOD, "exit: %s%s", exit_note[0] ? exit_note : "unknown reason",
	        power_pressed ? "; turning the Wii off" : "; back to the loader");
	if (log_writer_stop()) {
		lw_log_lock();
		log_write_locked(false); /* fclose writes the size */
		if (log_file)
			fclose(log_file);
		log_file = NULL;
		lw_log_unlock();
	} /* else the writer is stuck in the card: its lines up to the last sync are there */
	if (power_pressed)
		SYS_ResetSystem(SYS_POWEROFF, 0, 0);
	return status;
}
