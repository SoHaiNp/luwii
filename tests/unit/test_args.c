/* Unit tests for src/platform/wii/args.c (pure C, so they run on Linux).
 * Run by `make test`. */
#include <stdio.h>
#include <string.h>

#include "platform/wii/args.h"

static int failures;

#define CHECK(cond)                                                          \
	do {                                                                 \
		if (!(cond)) {                                               \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
			        __LINE__, #cond);                            \
			failures++;                                          \
		}                                                            \
	} while (0)

static void test_words(void)
{
	char text[] = "  --frames 300\n\t--log-level  warn,gx=debug\r\n"
	              "# a comment line with \"quotes\"\n"
	              "\"sd:/luwii/roms/Castlevania II.gb\" # the game\n"
	              "a\"b c\"d \"\" end#not-a-comment";
	char *w[16];
	size_t n;

	CHECK(lw_args_split(text, w, 16, &n));
	CHECK(n == 8);
	if (n != 8)
		return;
	CHECK(strcmp(w[0], "--frames") == 0);
	CHECK(strcmp(w[1], "300") == 0);
	CHECK(strcmp(w[2], "--log-level") == 0);
	CHECK(strcmp(w[3], "warn,gx=debug") == 0);
	CHECK(strcmp(w[4], "sd:/luwii/roms/Castlevania II.gb") == 0);
	CHECK(strcmp(w[5], "ab cd") == 0);
	CHECK(strcmp(w[6], "") == 0);
	CHECK(strcmp(w[7], "end#not-a-comment") == 0);
}

static void test_empty(void)
{
	char a[] = "", b[] = " \n\t# only a comment", c[] = "#";
	char *w[2];
	size_t n = 99;

	CHECK(lw_args_split(a, w, 2, &n) && n == 0);
	CHECK(lw_args_split(b, w, 2, &n) && n == 0);
	CHECK(lw_args_split(c, w, 2, &n) && n == 0);
	CHECK(lw_args_split(b, w, 0, &n) && n == 0); /* nothing to store */
}

static void test_errors(void)
{
	char many[] = "one two three", quote[] = "fine \"not closed";
	char exact[] = "one two";
	char *w[2];
	size_t n;

	CHECK(!lw_args_split(many, w, 2, &n));
	CHECK(!lw_args_split(quote, w, 2, &n));
	CHECK(lw_args_split(exact, w, 2, &n) && n == 2);
}

int main(void)
{
	test_words();
	test_empty();
	test_errors();
	if (failures) {
		printf("FAIL args: %d checks failed\n", failures);
		return 1;
	}
	printf("PASS args\n");
	return 0;
}
