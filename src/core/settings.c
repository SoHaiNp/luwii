/* LuWii's settings: see settings.h. */
#include "core/settings.h"

#include <stdio.h>
#include <string.h>

void lw_settings_defaults(struct lw_settings *s)
{
	memset(s, 0, sizeof *s);
	s->achievements = true;
}

/* "on" or "off" in [v, v + n): 1, 0, or -1 for anything else. */
static int on_off(const char *v, size_t n)
{
	if (n == 2 && memcmp(v, "on", 2) == 0)
		return 1;
	if (n == 3 && memcmp(v, "off", 3) == 0)
		return 0;
	return -1;
}

unsigned lw_settings_parse(const char *text, struct lw_settings *s)
{
	static const char key[] = "achievements=";
	unsigned known = 0;
	const char *line = text;

	while (line && *line) {
		size_t n = strcspn(line, "\r\n");

		if (n > sizeof key - 1 && memcmp(line, key, sizeof key - 1) == 0) {
			int v = on_off(line + sizeof key - 1, n - (sizeof key - 1));

			if (v >= 0) {
				s->achievements = v;
				known++;
			}
		}
		line = strchr(line, '\n');
		if (line)
			line++;
	}
	return known;
}

size_t lw_settings_format(const struct lw_settings *s, char *buf, size_t cap)
{
	int n = snprintf(buf, cap, "# LuWii settings\nachievements=%s\n",
	                 s->achievements ? "on" : "off");

	if (n < 0 || (size_t)n >= cap) {
		if (cap)
			buf[0] = '\0';
		return 0;
	}
	return (size_t)n;
}
