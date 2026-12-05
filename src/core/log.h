/* Shared log format for every platform:
 *
 *   [   123 ms] [mod ] L message
 *
 * L is E (error), W (warning), I (info) or D (debug), from most to least
 * important. A line is shown when its level is at or above the minimum for
 * its module: INFO unless lw_log_set_levels says otherwise. The platform
 * supplies the clock and where finished lines go (stderr, the Wii console,
 * a file...).
 *
 * The last LW_LOG_RECENT_LINES shown lines are also kept in memory, for a
 * crash report (lw_log_recent) or the health overlay (lw_log_recent_copy).
 *
 * Threads: lines are built in static buffers. Logging from more than one
 * thread needs a lock (lw_log_set_lock), installed before the second thread
 * starts. Levels are set before any thread starts, too. The lock is held
 * while a line is formatted and sent, so a thread may briefly wait for
 * another's line (debug output on a slow console, mostly).
 *
 * Never log a password or a token, at any level: redact first (http.h).
 */
#ifndef LUWII_CORE_LOG_H
#define LUWII_CORE_LOG_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(__GNUC__)
#define LW_PRINTF(fmt_idx, args_idx) __attribute__((format(printf, fmt_idx, args_idx)))
#else
#define LW_PRINTF(fmt_idx, args_idx)
#endif

#define LW_LOG_RECENT_LINES 64
#define LW_LOG_RECENT_WIDTH 256 /* longer lines are kept cut, whole in the sink */
#define LW_LOG_MODULE_RULES 8
#define LW_LOG_MODULE_MAX 16    /* module name, with its NUL */

/* Milliseconds since some fixed start point (wraps after ~49 days). */
typedef uint32_t (*lw_clock_ms_fn)(void);
/* Receives one finished line, without a trailing newline. */
typedef void (*lw_log_sink_fn)(void *user, const char *line);

/* Both callbacks may be NULL: no clock prints 0 ms, no sink drops lines
 * (they are still kept by lw_log_recent). Resets the levels to INFO and
 * forgets the recent lines; keeps the lock. */
void lw_log_init(lw_clock_ms_fn clock, lw_log_sink_fn sink, void *user);
/* The log's clock (the time its lines show; 0 without one), for timing
 * something in the same units. From any thread if the platform's clock
 * allows it (both do). */
uint32_t lw_log_now_ms(void);

/* Minimum levels, as text: a default level and/or MODULE=LEVEL rules,
 * separated by commas, in any case. Levels: error, warn, info, debug.
 *   "debug"              everything
 *   "warn,http=debug"    warnings and errors, but all of http
 *   "core=debug"         INFO, plus the core's debug lines
 * NULL or "" means INFO. Replaces the previous levels. false, changing
 * nothing, for an unknown level, a module name that is empty, too long or
 * not made of letters, digits and '_' (spaces included), a module given
 * twice, or more than LW_LOG_MODULE_RULES rules. */
bool lw_log_set_levels(const char *spec);

/* Adds a rule (or changes one): lines of mod down to level ('E', 'W', 'I'
 * or 'D', in either case). false if the level is unknown, the name invalid
 * (as above), or there is no room for another rule. */
bool lw_log_set_module_level(const char *mod, char level);

/* Would a line of this module and level be shown? A level letter that is
 * not E, W, I or D (in either case) is always shown. */
bool lw_log_enabled(const char *mod, char level);

/* lock and unlock wrap the building and sending of each line. NULL, NULL
 * removes the lock. */
void lw_log_set_lock(void (*lock)(void *user), void (*unlock)(void *user), void *user);
/* true once a lock is installed: code that may run on a second thread
 * logs only then (the HTTP worker, for one). */
bool lw_log_has_lock(void);
/* Take and release the installed lock (nothing without one): for a sink
 * that also does work outside lw_log (the Wii writes its buffered lines to
 * the SD card between frames). Never call lw_log while holding it. */
void lw_log_lock(void);
void lw_log_unlock(void);

/* Normal readers (the health overlay): copies up to max recent lines,
 * oldest first, into dst, under the lock. Returns how many. */
size_t lw_log_recent_copy(char (*dst)[LW_LOG_RECENT_WIDTH], size_t max);

/* For a crash handler only: how many recent lines are kept and line i,
 * oldest first (NULL past the end), read without the lock (a crashed
 * thread may hold it), so a line being written may show cut or doubled.
 * A crash handler must not log: the lock may never be released. */
size_t lw_log_recent_count(void);
const char *lw_log_recent(size_t i);

void lw_log(const char *mod, char level, const char *fmt, ...) LW_PRINTF(3, 4);
void lw_vlog(const char *mod, char level, const char *fmt, va_list ap) LW_PRINTF(3, 0);

#define LW_LOGE(mod, ...) lw_log(mod, 'E', __VA_ARGS__)
#define LW_LOGW(mod, ...) lw_log(mod, 'W', __VA_ARGS__)
#define LW_LOGI(mod, ...) lw_log(mod, 'I', __VA_ARGS__)
/* The format arguments are not even evaluated when debug is off for mod;
 * mod itself is evaluated once. */
#define LW_LOGD(mod, ...)                                      \
	do {                                                   \
		const char *lw_logd_mod_ = (mod);              \
		if (lw_log_enabled(lw_logd_mod_, 'D'))         \
			lw_log(lw_logd_mod_, 'D', __VA_ARGS__); \
	} while (0)

#endif
