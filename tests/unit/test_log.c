/* Log levels, module rules, the recent-lines buffer and the lock. */
#include <stdio.h>
#include <string.h>

#include "core/log.h"

static int failures;

#define CHECK(cond)                                                      \
	do {                                                             \
		if (!(cond)) {                                           \
			fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
			failures++;                                      \
		}                                                        \
	} while (0)

static char last[1024];
static int lines;

static void sink(void *user, const char *line)
{
	(void)user;
	snprintf(last, sizeof last, "%s", line);
	lines++;
}

static uint32_t clock_ms(void)
{
	return 42;
}

/* How many lines one call printed. */
static int shown(const char *mod, char level)
{
	int before = lines;

	lw_log(mod, level, "x");
	return lines - before;
}

static void test_format(void)
{
	lw_log_init(clock_ms, sink, NULL);
	lw_log("http", 'I', "hello %d\n", 7);
	CHECK(strcmp(last, "[    42 ms] [http] I hello 7") == 0);
	LW_LOGD("http", "hidden");
	CHECK(strcmp(last, "[    42 ms] [http] I hello 7") == 0);
	CHECK(lw_log_set_levels("debug"));
	LW_LOGD("fe", "shown %s", "now");
	CHECK(strcmp(last, "[    42 ms] [fe  ] D shown now") == 0);
}

static void test_levels(void)
{
	lw_log_init(NULL, sink, NULL);
	/* Default: INFO. */
	CHECK(shown("a", 'E') && shown("a", 'W') && shown("a", 'I') && !shown("a", 'D'));
	/* An unknown letter is always shown, as before levels. */
	CHECK(shown("a", '?'));

	CHECK(lw_log_set_levels("warn"));
	CHECK(shown("a", 'E') && shown("a", 'W') && !shown("a", 'I') && !shown("a", 'D'));
	CHECK(lw_log_set_levels("ERROR"));
	CHECK(shown("a", 'E') && !shown("a", 'W'));

	/* Rules per module, in any case; the default for the rest. */
	CHECK(lw_log_set_levels("warn,HTTP=Debug,core=error"));
	CHECK(shown("http", 'D') && shown("Http", 'I'));
	CHECK(shown("core", 'E') && !shown("core", 'W'));
	CHECK(!shown("fe", 'I') && shown("fe", 'W'));
	/* A rule alone keeps INFO for the rest. */
	CHECK(lw_log_set_levels("core=debug"));
	CHECK(shown("core", 'D') && shown("fe", 'I') && !shown("fe", 'D'));
	CHECK(lw_log_set_levels("warning"));
	CHECK(!shown("fe", 'I'));
	CHECK(lw_log_set_levels(NULL) && shown("fe", 'I') && !shown("fe", 'D'));
	CHECK(lw_log_set_levels("") && shown("fe", 'I'));

	/* Malformed: refused, and the levels before stay. */
	CHECK(lw_log_set_levels("warn"));
	CHECK(!lw_log_set_levels("verbose"));
	CHECK(!lw_log_set_levels("warn,"));
	CHECK(!lw_log_set_levels(",warn"));
	CHECK(!lw_log_set_levels("warn,info"));
	CHECK(!lw_log_set_levels("=debug"));
	CHECK(!lw_log_set_levels("http="));
	CHECK(!lw_log_set_levels("http=loud"));
	CHECK(!lw_log_set_levels("http=debug,HTTP=info"));
	CHECK(!lw_log_set_levels("averyveryverylongmodule=debug"));
	/* Spaces and punctuation: refused, not a rule that never matches. */
	CHECK(!lw_log_set_levels("warn, http=debug"));
	CHECK(!lw_log_set_levels("warn,http =debug"));
	CHECK(!lw_log_set_levels("warn,http= debug"));
	CHECK(!lw_log_set_levels(" debug"));
	CHECK(!lw_log_set_levels("warn,ht-tp=debug"));
	CHECK(lw_log_set_levels("my_mod2=debug"));
	CHECK(!lw_log_set_levels("a=debug,b=debug,c=debug,d=debug,e=debug,f=debug,g=debug,h=debug,i=debug"));
	CHECK(lw_log_set_levels("a=debug,b=debug,c=debug,d=debug,e=debug,f=debug,g=debug,h=debug"));
	CHECK(lw_log_set_levels("warn"));
	CHECK(!shown("fe", 'I'));

	/* One rule more, or a changed one (--core-debug). */
	CHECK(lw_log_set_module_level("core", 'D') && shown("core", 'D') && !shown("fe", 'I'));
	CHECK(lw_log_set_module_level("CORE", 'E') && !shown("core", 'W'));
	CHECK(!lw_log_set_module_level("core", 'x'));
	CHECK(!lw_log_set_module_level("", 'D'));
	CHECK(!lw_log_set_module_level("co re", 'D'));
	/* Level letters in either case. */
	CHECK(lw_log_set_levels("info"));
	CHECK(!shown("fe", 'd') && shown("fe", 'i'));
	CHECK(lw_log_set_levels("warn"));
	CHECK(lw_log_enabled("core", 'E') && !lw_log_enabled("core", 'D'));
}

static int evaluated;

static int side_effect(void)
{
	return ++evaluated;
}

static void test_debug_is_free(void)
{
	lw_log_init(NULL, sink, NULL);
	evaluated = 0;
	LW_LOGD("fe", "%d", side_effect());
	CHECK(evaluated == 0);
	CHECK(lw_log_set_levels("fe=debug"));
	LW_LOGD("fe", "%d", side_effect());
	CHECK(evaluated == 1);
	/* The module expression once, on or off. */
	evaluated = 0;
	LW_LOGD(side_effect() ? "fe" : "x", "on");
	CHECK(evaluated == 1);
	LW_LOGD(side_effect() ? "off" : "x", "off");
	CHECK(evaluated == 2);
}

static void test_recent(void)
{
	char big[600];
	size_t i;
	int n;

	lw_log_init(NULL, NULL, NULL); /* no sink: still kept */
	CHECK(lw_log_recent_count() == 0 && lw_log_recent(0) == NULL);
	lw_log("a", 'I', "first");
	lw_log("a", 'D', "filtered out");
	CHECK(lw_log_recent_count() == 1);
	CHECK(strstr(lw_log_recent(0), "I first") != NULL);

	/* Wrap-around: the oldest go, order stays. */
	for (n = 0; n < LW_LOG_RECENT_LINES + 5; n++)
		lw_log("a", 'I', "line %d", n);
	CHECK(lw_log_recent_count() == LW_LOG_RECENT_LINES);
	CHECK(strstr(lw_log_recent(0), "line 5") != NULL);
	for (i = 0; i < LW_LOG_RECENT_LINES; i++) {
		char want[32];

		snprintf(want, sizeof want, "line %d", (int)i + 5);
		CHECK(strstr(lw_log_recent(i), want) != NULL);
	}
	CHECK(lw_log_recent(LW_LOG_RECENT_LINES) == NULL);

	/* A locked copy: the newest lines, oldest first. */
	{
		static char copy[LW_LOG_RECENT_LINES][LW_LOG_RECENT_WIDTH];

		CHECK(lw_log_recent_copy(copy, 3) == 3);
		CHECK(strstr(copy[0], "line 66") != NULL && strstr(copy[2], "line 68") != NULL);
		CHECK(lw_log_recent_copy(copy, LW_LOG_RECENT_LINES + 10) == LW_LOG_RECENT_LINES);
		CHECK(strstr(copy[0], "line 5") != NULL);
	}

	/* A long line: cut in memory, whole in the sink. */
	memset(big, 'z', sizeof big - 1);
	big[sizeof big - 1] = '\0';
	lw_log_init(NULL, sink, NULL);
	lw_log("a", 'I', "%s", big);
	CHECK(strlen(lw_log_recent(0)) == LW_LOG_RECENT_WIDTH - 1);
	CHECK(strlen(last) > LW_LOG_RECENT_WIDTH);
	lw_log_init(NULL, sink, NULL);
	CHECK(lw_log_recent_count() == 0);
}

static int locks, unlocks, held_while_sinking;
static int depth;

static void lock(void *user)
{
	(void)user;
	locks++;
	depth++;
}

static void unlock(void *user)
{
	(void)user;
	unlocks++;
	depth--;
}

static void sink_check_lock(void *user, const char *line)
{
	(void)user, (void)line;
	if (depth == 1)
		held_while_sinking++;
}

static void test_lock(void)
{
	static char copy[2][LW_LOG_RECENT_WIDTH];

	lw_log_init(NULL, sink_check_lock, NULL);
	CHECK(!lw_log_has_lock());
	lw_log_set_lock(lock, unlock, NULL);
	CHECK(lw_log_has_lock());
	lw_log("a", 'I', "one");
	lw_log("a", 'D', "filtered: no lock taken");
	lw_log("a", 'W', "two");
	CHECK(locks == 2 && unlocks == 2 && held_while_sinking == 2 && depth == 0);
	/* lw_log_init keeps the lock; NULL, NULL removes it. */
	lw_log_init(NULL, sink_check_lock, NULL);
	lw_log("a", 'I', "three");
	CHECK(locks == 3);
	CHECK(lw_log_recent_copy(copy, 2) == 1 && locks == 4 && unlocks == 4);
	locks = unlocks = 3;
	lw_log_set_lock(NULL, NULL, NULL);
	CHECK(!lw_log_has_lock());
	lw_log("a", 'I', "four");
	CHECK(locks == 3 && unlocks == 3);
}

int main(void)
{
	test_format();
	test_levels();
	test_debug_is_free();
	test_recent();
	test_lock();
	if (failures) {
		fprintf(stderr, "test_log: %d check(s) failed\n", failures);
		return 1;
	}
	printf("test_log: all checks passed\n");
	return 0;
}
