#include "core/log.h"

#include <stdio.h>
#include <string.h>

/* Numbers that grow with detail: a line is shown when its rank is at most
 * the minimum's. */
enum { RANK_ERROR, RANK_WARN, RANK_INFO, RANK_DEBUG, RANK_UNKNOWN };

struct rule {
	char mod[LW_LOG_MODULE_MAX];
	int rank;
};

struct levels {
	int base;
	size_t count;
	struct rule rules[LW_LOG_MODULE_RULES];
};

static lw_clock_ms_fn log_clock;
static lw_log_sink_fn log_sink;
static void *log_user;
static void (*log_lock)(void *user);
static void (*log_unlock)(void *user);
static void *log_lock_user;

static struct levels levels = { RANK_INFO, 0, { { "", 0 } } };

static char recent[LW_LOG_RECENT_LINES][LW_LOG_RECENT_WIDTH];
static size_t recent_next;  /* where the next line goes */
static size_t recent_count;

static int rank_of(char level)
{
	switch (level) {
	case 'E':
	case 'e':
		return RANK_ERROR;
	case 'W':
	case 'w':
		return RANK_WARN;
	case 'I':
	case 'i':
		return RANK_INFO;
	case 'D':
	case 'd':
		return RANK_DEBUG;
	default:
		return RANK_UNKNOWN;
	}
}

static char lower(char c)
{
	return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

/* Case-insensitive compare of s[0..len) with the NUL-terminated word. */
static bool same_word(const char *s, size_t len, const char *word)
{
	size_t i;

	for (i = 0; i < len; i++)
		if (!word[i] || lower(s[i]) != lower(word[i]))
			return false;
	return word[len] == '\0';
}

static int rank_of_name(const char *s, size_t len)
{
	if (same_word(s, len, "error"))
		return RANK_ERROR;
	if (same_word(s, len, "warn") || same_word(s, len, "warning"))
		return RANK_WARN;
	if (same_word(s, len, "info"))
		return RANK_INFO;
	if (same_word(s, len, "debug"))
		return RANK_DEBUG;
	return RANK_UNKNOWN;
}

static struct rule *find_rule(struct levels *l, const char *mod, size_t len)
{
	size_t i;

	for (i = 0; i < l->count; i++)
		if (same_word(mod, len, l->rules[i].mod))
			return &l->rules[i];
	return NULL;
}

/* Letters, digits and '_': a space or a typo in punctuation is refused
 * instead of making a rule that never matches. */
static bool valid_name(const char *s, size_t len)
{
	size_t i;

	if (len == 0 || len >= LW_LOG_MODULE_MAX)
		return false;
	for (i = 0; i < len; i++) {
		char c = lower(s[i]);

		if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'))
			return false;
	}
	return true;
}

static bool add_rule(struct levels *l, const char *mod, size_t len, int rank, bool replace)
{
	struct rule *r;

	if (!valid_name(mod, len) || rank == RANK_UNKNOWN)
		return false;
	r = find_rule(l, mod, len);
	if (r && !replace)
		return false;
	if (!r) {
		if (l->count == LW_LOG_MODULE_RULES)
			return false;
		r = &l->rules[l->count++];
		memcpy(r->mod, mod, len);
		r->mod[len] = '\0';
	}
	r->rank = rank;
	return true;
}

void lw_log_init(lw_clock_ms_fn clock, lw_log_sink_fn sink, void *user)
{
	log_clock = clock;
	log_sink = sink;
	log_user = user;
	levels.base = RANK_INFO;
	levels.count = 0;
	recent_next = recent_count = 0;
}

uint32_t lw_log_now_ms(void)
{
	return log_clock ? log_clock() : 0;
}

bool lw_log_set_levels(const char *spec)
{
	struct levels l;
	bool have_base = false;
	const char *item, *end, *eq;

	memset(&l, 0, sizeof l);
	l.base = RANK_INFO;
	if (spec && *spec) {
		for (item = spec;; item = end + 1) {
			end = strchr(item, ',');
			if (!end)
				end = item + strlen(item);
			eq = memchr(item, '=', (size_t)(end - item));
			if (!eq) {
				if (have_base)
					return false;
				l.base = rank_of_name(item, (size_t)(end - item));
				if (l.base == RANK_UNKNOWN)
					return false;
				have_base = true;
			} else if (!add_rule(&l, item, (size_t)(eq - item),
			                     rank_of_name(eq + 1, (size_t)(end - eq - 1)), false)) {
				return false;
			}
			if (!*end)
				break;
		}
	}
	levels = l;
	return true;
}

bool lw_log_set_module_level(const char *mod, char level)
{
	return add_rule(&levels, mod, strlen(mod), rank_of(level), true);
}

bool lw_log_enabled(const char *mod, char level)
{
	const struct rule *r = find_rule(&levels, mod, strlen(mod));
	int rank = rank_of(level);

	/* An unknown level letter is shown, as before levels existed. */
	return rank == RANK_UNKNOWN || rank <= (r ? r->rank : levels.base);
}

void lw_log_set_lock(void (*lock)(void *user), void (*unlock)(void *user), void *user)
{
	log_lock = lock && unlock ? lock : NULL;
	log_unlock = lock && unlock ? unlock : NULL;
	log_lock_user = user;
}

bool lw_log_has_lock(void)
{
	return log_lock != NULL;
}

void lw_log_lock(void)
{
	if (log_lock)
		log_lock(log_lock_user);
}

void lw_log_unlock(void)
{
	if (log_unlock)
		log_unlock(log_lock_user);
}

size_t lw_log_recent_copy(char (*dst)[LW_LOG_RECENT_WIDTH], size_t max)
{
	size_t i, n;

	if (log_lock)
		log_lock(log_lock_user);
	n = recent_count < max ? recent_count : max;
	/* The newest n lines, oldest first. */
	for (i = 0; i < n; i++)
		memcpy(dst[i], lw_log_recent(recent_count - n + i), LW_LOG_RECENT_WIDTH);
	if (log_unlock)
		log_unlock(log_lock_user);
	return n;
}

size_t lw_log_recent_count(void)
{
	return recent_count;
}

const char *lw_log_recent(size_t i)
{
	if (i >= recent_count)
		return NULL;
	return recent[(recent_next + LW_LOG_RECENT_LINES - recent_count + i) % LW_LOG_RECENT_LINES];
}

static void keep_recent(const char *line)
{
	size_t len = strlen(line);

	if (len >= LW_LOG_RECENT_WIDTH)
		len = LW_LOG_RECENT_WIDTH - 1;
	memcpy(recent[recent_next], line, len);
	recent[recent_next][len] = '\0';
	recent_next = (recent_next + 1) % LW_LOG_RECENT_LINES;
	if (recent_count < LW_LOG_RECENT_LINES)
		recent_count++;
}

void lw_vlog(const char *mod, char level, const char *fmt, va_list ap)
{
	static char msg[512];
	static char line[576];
	size_t len;

	if (!lw_log_enabled(mod, level))
		return;
	if (log_lock)
		log_lock(log_lock_user);

	vsnprintf(msg, sizeof msg, fmt, ap);
	/* Callers (and libretro cores) often end messages with a newline. */
	len = strlen(msg);
	while (len > 0 && (msg[len - 1] == '\n' || msg[len - 1] == '\r'))
		msg[--len] = '\0';

	snprintf(line, sizeof line, "[%6lu ms] [%-4s] %c %s",
	         (unsigned long)(log_clock ? log_clock() : 0), mod, level, msg);
	keep_recent(line);
	if (log_sink)
		log_sink(log_user, line);

	if (log_unlock)
		log_unlock(log_lock_user);
}

void lw_log(const char *mod, char level, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	lw_vlog(mod, level, fmt, ap);
	va_end(ap);
}
