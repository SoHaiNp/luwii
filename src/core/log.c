#include "core/log.h"

#include <stdio.h>
#include <string.h>

static lw_clock_ms_fn log_clock;
static lw_log_sink_fn log_sink;
static void *log_user;

void lw_log_init(lw_clock_ms_fn clock, lw_log_sink_fn sink, void *user)
{
	log_clock = clock;
	log_sink = sink;
	log_user = user;
}

void lw_vlog(const char *mod, char level, const char *fmt, va_list ap)
{
	static char msg[512];
	static char line[576];
	size_t len;

	if (!log_sink)
		return;

	vsnprintf(msg, sizeof msg, fmt, ap);
	/* Callers (and libretro cores) often end messages with a newline. */
	len = strlen(msg);
	while (len > 0 && (msg[len - 1] == '\n' || msg[len - 1] == '\r'))
		msg[--len] = '\0';

	snprintf(line, sizeof line, "[%6lu ms] [%-4s] %c %s",
	         (unsigned long)(log_clock ? log_clock() : 0), mod, level, msg);
	log_sink(log_user, line);
}

void lw_log(const char *mod, char level, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	lw_vlog(mod, level, fmt, ap);
	va_end(ap);
}
