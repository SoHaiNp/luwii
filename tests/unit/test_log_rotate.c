/* Unit tests for src/platform/wii/log_rotate.c (pure C, so they run on
 * Linux, in a temporary folder). Run by `make test`. */
#define _DEFAULT_SOURCE /* mkdtemp */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "platform/wii/log_rotate.h"

static int failures;
static char dir[64];

#define CHECK(cond)                                                          \
	do {                                                                 \
		if (!(cond)) {                                               \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
			        __LINE__, #cond);                            \
			failures++;                                          \
		}                                                            \
	} while (0)

static void path(char *out, const char *name)
{
	snprintf(out, 128, "%s/%s", dir, name);
}

static void put(const char *name, const char *text)
{
	char p[128];
	FILE *f;

	path(p, name);
	f = fopen(p, "w");
	if (!f) {
		perror(p);
		exit(1);
	}
	fputs(text, f);
	fclose(f);
}

/* The file's text, or "" if it is missing. */
static const char *get(const char *name)
{
	static char text[64];
	char p[128];
	size_t n;
	FILE *f;

	path(p, name);
	text[0] = '\0';
	f = fopen(p, "r");
	if (!f)
		return text;
	n = fread(text, 1, sizeof text - 1, f);
	text[n] = '\0';
	fclose(f);
	return text;
}

static bool there(const char *name)
{
	char p[128];
	struct stat st;

	path(p, name);
	return stat(p, &st) == 0;
}

static void clear(void)
{
	static const char *names[] = { "luwii.log", "luwii.1.log", "luwii.2.log", "luwii.3.log",
		                       "luwii.4.log", "luwii.5.log", "other.log" };
	char p[128];
	size_t i;

	for (i = 0; i < sizeof names / sizeof names[0]; i++) {
		path(p, names[i]);
		remove(p);
	}
}

static void test_empty(void)
{
	char err[256];

	clear();
	CHECK(lw_log_rotate(dir, "luwii", 5, err, sizeof err));
	CHECK(err[0] == '\0');
	CHECK(!there("luwii.log") && !there("luwii.1.log"));
}

static void test_first_rotation(void)
{
	char err[256];

	clear();
	put("luwii.log", "run 1");
	CHECK(lw_log_rotate(dir, "luwii", 5, err, sizeof err));
	CHECK(!there("luwii.log"));
	CHECK(strcmp(get("luwii.1.log"), "run 1") == 0);
}

/* A full set: everything moves up one, the oldest goes, nothing past it. */
static void test_full(void)
{
	char err[256];

	clear();
	put("luwii.log", "run 5");
	put("luwii.1.log", "run 4");
	put("luwii.2.log", "run 3");
	put("luwii.3.log", "run 2");
	put("luwii.4.log", "run 1");
	put("other.log", "not ours");
	CHECK(lw_log_rotate(dir, "luwii", 5, err, sizeof err));
	CHECK(!there("luwii.log"));
	CHECK(strcmp(get("luwii.1.log"), "run 5") == 0);
	CHECK(strcmp(get("luwii.2.log"), "run 4") == 0);
	CHECK(strcmp(get("luwii.3.log"), "run 3") == 0);
	CHECK(strcmp(get("luwii.4.log"), "run 2") == 0);
	CHECK(!there("luwii.5.log"));
	CHECK(strcmp(get("other.log"), "not ours") == 0);
}

/* Six runs in a row: the last five stay. */
static void test_runs(void)
{
	char err[256], text[16];
	int run;

	clear();
	for (run = 1; run <= 6; run++) {
		CHECK(lw_log_rotate(dir, "luwii", 5, err, sizeof err));
		snprintf(text, sizeof text, "run %d", run);
		put("luwii.log", text);
	}
	CHECK(strcmp(get("luwii.log"), "run 6") == 0);
	CHECK(strcmp(get("luwii.1.log"), "run 5") == 0);
	CHECK(strcmp(get("luwii.4.log"), "run 2") == 0);
	CHECK(!there("luwii.5.log"));
}

/* A gap (luwii.1.log deleted by hand): the rest still moves, none lost. */
static void test_gap(void)
{
	char err[256];

	clear();
	put("luwii.log", "run 3");
	put("luwii.2.log", "run 1");
	CHECK(lw_log_rotate(dir, "luwii", 5, err, sizeof err));
	CHECK(strcmp(get("luwii.1.log"), "run 3") == 0);
	CHECK(!there("luwii.2.log"));
	CHECK(strcmp(get("luwii.3.log"), "run 1") == 0);
}

static void test_keep_small(void)
{
	char err[256];

	clear();
	put("luwii.log", "only");
	CHECK(lw_log_rotate(dir, "luwii", 1, err, sizeof err));
	CHECK(strcmp(get("luwii.log"), "only") == 0);
	CHECK(lw_log_rotate(dir, "luwii", 2, err, sizeof err));
	CHECK(strcmp(get("luwii.1.log"), "only") == 0);
	put("luwii.log", "next");
	CHECK(lw_log_rotate(dir, "luwii", 2, err, sizeof err));
	CHECK(strcmp(get("luwii.1.log"), "next") == 0);
	CHECK(!there("luwii.2.log"));
}

/* A folder that cannot be written: false, a reason, the files untouched. */
static void test_read_only(void)
{
	char err[256];

	clear();
	put("luwii.log", "keep me");
	if (chmod(dir, 0500) != 0) {
		perror("chmod");
		failures++;
		return;
	}
	if (access(dir, W_OK) == 0) { /* root: permissions do not stop it */
		chmod(dir, 0700);
		fprintf(stderr, "test_log_rotate: read-only case skipped (running as root)\n");
		return;
	}
	CHECK(!lw_log_rotate(dir, "luwii", 5, err, sizeof err));
	CHECK(strstr(err, "cannot rename") != NULL);
	CHECK(strcmp(get("luwii.log"), "keep me") == 0);
	chmod(dir, 0700);
}

static void test_too_long(void)
{
	char long_dir[600], err[256];

	memset(long_dir, 'a', sizeof long_dir - 1);
	long_dir[sizeof long_dir - 1] = '\0';
	CHECK(!lw_log_rotate(long_dir, "luwii", 5, err, sizeof err));
	CHECK(strstr(err, "too long") != NULL);
}

int main(void)
{
	snprintf(dir, sizeof dir, "/tmp/test_log_rotate.XXXXXX");
	if (!mkdtemp(dir)) {
		perror("mkdtemp");
		return 1;
	}
	test_empty();
	test_first_rotation();
	test_full();
	test_runs();
	test_gap();
	test_keep_small();
	test_read_only();
	test_too_long();
	clear();
	rmdir(dir);
	if (failures) {
		fprintf(stderr, "test_log_rotate: %d failure(s)\n", failures);
		return 1;
	}
	printf("test_log_rotate: all checks passed\n");
	return 0;
}
