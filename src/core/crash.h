/* A crash report (#39): what the program knew when it stopped, as text
 * for a file or stderr, and the screen the Wii shows.
 *
 * Pure C, and safe where a crash is handled: no allocation, no stdio, no
 * lock. The log's recent lines are read with lw_log_recent (log.h), so a
 * thread that crashed holding the log's lock does not stop the report.
 * Never put a password, a token or game data in it: the report holds the
 * CPU's registers (4 or 8 bytes each, of whatever the code was handling),
 * the return addresses of the stack (never its memory), the version and
 * the log's recent lines. Those never hold a secret, but do name the
 * RetroAchievements user and the games played. */
#ifndef LUWII_CORE_CRASH_H
#define LUWII_CORE_CRASH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LW_CRASH_STACK_MAX 16
#define LW_CRASH_REGS_MAX 48
/* The report's text: the header, the registers and 64 log lines of at most
 * 256 bytes (LW_LOG_RECENT_*). */
#define LW_CRASH_REPORT_MAX 20480

/* The crash screen: 640x480, its lines at most 70 characters. */
#define LW_CRASH_SCREEN_W 640
#define LW_CRASH_SCREEN_H 480
#define LW_CRASH_LINE_MAX 70
#define LW_CRASH_TECH_LINES 4

struct lw_crash_reg {
	const char *name;
	uint64_t value;
};

struct lw_crash {
	const char *platform; /* "wii", "linux" */
	const char *version;  /* LW_VERSION */
	const char *build;    /* the commit (Wii) or the GNU build id (PC); "" if none */
	const char *core;     /* the core of the game running; "" if none */
	const char *what;     /* "DSI (a bad memory access)" */
	const char *thread;   /* "the game's"; "" if not known */
	unsigned digits;      /* hex digits of an address: 8 or 16 */
	bool has_address;     /* the memory address the CPU could not reach */
	uint64_t address;
	uint64_t pc;          /* the instruction that failed */
	bool has_base;        /* where the program was loaded (a PC's PIE) */
	uint64_t base;
	/* Return addresses, innermost first, the pc not included. */
	size_t n_stack;
	uint64_t stack[LW_CRASH_STACK_MAX];
	size_t n_regs;
	struct lw_crash_reg regs[LW_CRASH_REGS_MAX];
};

/* Writes the report into out (size > 0), always NUL-terminated, cut if it
 * does not fit. Returns its length. */
size_t lw_crash_report(char *out, size_t size, const struct lw_crash *c);

/* Appends "name value" to c's registers (ignored past LW_CRASH_REGS_MAX). */
void lw_crash_add_reg(struct lw_crash *c, const char *name, uint64_t value);

enum lw_crash_saved {
	LW_CRASH_SAVING,    /* the report is being written */
	LW_CRASH_SAVED,     /* written: the screen names the file */
	LW_CRASH_NOT_SAVED  /* not written: the screen asks for a picture */
};

struct lw_crash_screen {
	enum lw_crash_saved saved;
	bool home; /* HOME works too (not with the CPU's interrupts off) */
	bool usb;  /* the report goes to a USB drive, not the SD card */
	char path[LW_CRASH_LINE_MAX + 1]; /* "luwii/crash/3.txt" */
	char tech[LW_CRASH_TECH_LINES][LW_CRASH_LINE_MAX + 1];
};

/* The screen's technical lines from c, the report's path as the player
 * sees it (cut to fit), SAVING, HOME on, the SD card. */
void lw_crash_screen_init(struct lw_crash_screen *s, const struct lw_crash *c, const char *path);

/* Row y (0 to LW_CRASH_SCREEN_H - 1) of the screen, as LW_CRASH_SCREEN_W
 * ARGB8888 pixels: drawn a row at a time, so the Wii needs no buffer but
 * the TV's own. */
void lw_crash_screen_row(const struct lw_crash_screen *s, int y, uint32_t *row);

#endif
