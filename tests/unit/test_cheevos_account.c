/* core/cheevos_account: the account file's user= and token= lines. */
#include <stdio.h>
#include <string.h>

#include "core/cheevos_account.h"

static int failures;

#define CHECK(cond)                                                          \
	do {                                                                 \
		if (!(cond)) {                                               \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
			        __LINE__, #cond);                            \
			failures++;                                          \
		}                                                            \
	} while (0)

static char user[LW_CHEEVOS_USER_MAX], token[LW_CHEEVOS_TOKEN_MAX];

static int parse(const char *text)
{
	memset(user, 'x', sizeof user);
	memset(token, 'x', sizeof token);
	return lw_cheevos_parse_account(text, user, sizeof user, token, sizeof token);
}

static int all_zero(const char *p, size_t n)
{
	while (n--)
		if (*p++)
			return 0;
	return 1;
}

int main(void)
{
	char long_token[LW_CHEEVOS_TOKEN_MAX + 16];

	/* As the PC writes it. */
	CHECK(parse("# LuWii: RetroAchievements login. Keep it private; delete it to log out.\n"
	            "user=tester\ntoken=fake-token-456\n"));
	CHECK(strcmp(user, "tester") == 0 && strcmp(token, "fake-token-456") == 0);
	/* Windows line ends (a file edited on another computer), either order,
	 * no final line end. */
	CHECK(parse("token=abc\r\nuser=tester\r\n") && strcmp(token, "abc") == 0 &&
	      strcmp(user, "tester") == 0);
	CHECK(parse("user=tester\ntoken=abc") && strcmp(token, "abc") == 0);
	/* The first line of a key counts; "username=" is not "user=". */
	CHECK(parse("username=other\nuser=tester\ntoken=a\ntoken=b\n") && strcmp(user, "tester") == 0 &&
	      strcmp(token, "a") == 0);
	/* Missing, empty, indented or too long: refused, outputs emptied. */
	CHECK(!parse("user=tester\n") && all_zero(user, sizeof user) && all_zero(token, sizeof token));
	CHECK(!parse("token=abc\n"));
	CHECK(!parse("user=\ntoken=abc\n"));
	CHECK(!parse("user=tester\ntoken=\n"));
	CHECK(!parse(" user=tester\ntoken=abc\n"));
	CHECK(!parse(""));
	memset(long_token, 'a', sizeof long_token);
	memcpy(long_token, "user=t\ntoken=", 13);
	long_token[sizeof long_token - 1] = '\0';
	CHECK(!parse(long_token) && all_zero(token, sizeof token));

	if (failures) {
		printf("FAIL cheevos_account: %d checks failed\n", failures);
		return 1;
	}
	printf("PASS cheevos_account\n");
	return 0;
}
