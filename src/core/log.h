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
 * crash report or the health overlay (lw_log_recent).
 *
 * Threads: lines are built in static buffers. Logging from more than one
 * thread needs a lock (lw_log_set_lock), installed before the second thread
 * starts. Levels are set before any thread starts, too.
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
#define LW_LOG_RECENT_WIDTH 200 /* longer lines are kept cut, whole in the sink */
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

/* Minimum levels, as text: a default level and/or MODULE=LEVEL rules,
 * separated by commas, in any case. Levels: error, warn, info, debug.
 *   "debug"              everything
 *   "warn,http=debug"    warnings and errors, but all of http
 *   "core=debug"         INFO, plus the core's debug lines
 * NULL or "" means INFO. Replaces the previous levels. false, changing
 * nothing, for an unknown level, an empty or too long module name, a module
 * given twice, or more than LW_LOG_MODULE_RULES rules. */
bool lw_log_set_levels(const char *spec);

/* Adds a rule (or changes one): lines of mod down to level ('E', 'W', 'I'
 * or 'D'). false if the level is unknown, the name empty or too long, or
 * there is no room for another rule. */
bool lw_log_set_module_level(const char *mod, char level);

/* Would a line of this module and level be shown? */
bool lw_log_enabled(const char *mod, char level);

/* lock and unlock wrap the building and sending of each line. NULL, NULL
 * removes the lock. */
void lw_log_set_lock(void (*lock)(void *user), void (*unlock)(void *user), void *user);

/* How many recent lines are kept (at most LW_LOG_RECENT_LINES), and line i,
 * oldest first (NULL past the end). Reads plain memory, without the lock:
 * usable from a crash handler, where a line being written may show cut. */
size_t lw_log_recent_count(void);
const char *lw_log_recent(size_t i);

void lw_log(const char *mod, char level, const char *fmt, ...) LW_PRINTF(3, 4);
void lw_vlog(const char *mod, char level, const char *fmt, va_list ap) LW_PRINTF(3, 0);

#define LW_LOGE(mod, ...) lw_log(mod, 'E', __VA_ARGS__)
#define LW_LOGW(mod, ...) lw_log(mod, 'W', __VA_ARGS__)
#define LW_LOGI(mod, ...) lw_log(mod, 'I', __VA_ARGS__)
/* The arguments are not even evaluated when debug is off for mod. */
#define LW_LOGD(mod, ...)                              \
	do {                                           \
		if (lw_log_enabled(mod, 'D'))          \
			lw_log(mod, 'D', __VA_ARGS__); \
	} while (0)

#endif
