/* Shared log format for every platform:
 *
 *   [   123 ms] [mod ] L message
 *
 * L is I (info), W (warning) or E (error). The platform supplies the clock
 * and where finished lines go (stderr, the Wii console, a file...).
 *
 * Not thread-safe: lines are built in a static buffer. Log from the main
 * thread only, until a worker thread needs it.
 */
#ifndef LUWII_CORE_LOG_H
#define LUWII_CORE_LOG_H

#include <stdarg.h>
#include <stdint.h>

#if defined(__GNUC__)
#define LW_PRINTF(fmt_idx, args_idx) __attribute__((format(printf, fmt_idx, args_idx)))
#else
#define LW_PRINTF(fmt_idx, args_idx)
#endif

/* Milliseconds since some fixed start point (wraps after ~49 days). */
typedef uint32_t (*lw_clock_ms_fn)(void);
/* Receives one finished line, without a trailing newline. */
typedef void (*lw_log_sink_fn)(void *user, const char *line);

/* Both callbacks may be NULL: no clock prints 0 ms, no sink drops lines. */
void lw_log_init(lw_clock_ms_fn clock, lw_log_sink_fn sink, void *user);

void lw_log(const char *mod, char level, const char *fmt, ...) LW_PRINTF(3, 4);
void lw_vlog(const char *mod, char level, const char *fmt, va_list ap) LW_PRINTF(3, 0);

#define LW_LOGI(mod, ...) lw_log(mod, 'I', __VA_ARGS__)
#define LW_LOGW(mod, ...) lw_log(mod, 'W', __VA_ARGS__)
#define LW_LOGE(mod, ...) lw_log(mod, 'E', __VA_ARGS__)

#endif
