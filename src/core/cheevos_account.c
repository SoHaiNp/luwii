#include "core/cheevos_account.h"

#include <stdio.h>
#include <string.h>

/* Copies the value of the first "key=value" line; the line ends at '\n' or
 * '\r'. */
static bool value_of(const char *text, const char *key, char *out, size_t cap)
{
	size_t klen = strlen(key), n;
	const char *line = text;

	while (line && *line) {
		if (strncmp(line, key, klen) == 0 && line[klen] == '=') {
			const char *v = line + klen + 1;

			n = strcspn(v, "\r\n");
			if (n == 0 || n >= cap)
				return false;
			memcpy(out, v, n);
			out[n] = '\0';
			return true;
		}
		line = strchr(line, '\n');
		if (line)
			line++;
	}
	return false;
}

bool lw_cheevos_parse_account(const char *text, char *user, size_t user_cap, char *token,
                              size_t token_cap)
{
	if (value_of(text, "user", user, user_cap) && value_of(text, "token", token, token_cap))
		return true;
	if (user_cap)
		lw_cheevos_wipe(user, user_cap);
	if (token_cap)
		lw_cheevos_wipe(token, token_cap);
	return false;
}

size_t lw_cheevos_format_account(char *buf, size_t cap, const char *user, const char *token)
{
	int n;

	if (!cap)
		return 0;
	buf[0] = '\0';
	if (!*user || !*token || strpbrk(user, "\r\n") || strpbrk(token, "\r\n"))
		return 0;
	n = snprintf(buf, cap,
	             "# LuWii: RetroAchievements login. Keep it private; delete it to log out.\n"
	             "user=%s\ntoken=%s\n",
	             user, token);
	if (n < 0 || (size_t)n >= cap) {
		lw_cheevos_wipe(buf, cap);
		return 0;
	}
	return (size_t)n;
}

void lw_cheevos_wipe(void *p, size_t n)
{
	volatile unsigned char *q = p;

	while (n--)
		*q++ = 0;
}
