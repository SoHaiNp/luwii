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

static bool system_char(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

/* "roms.<system>=<path>" in [line, line + n): s's folder for that system
 * set (or, empty, back to the default). false if the line is not one. */
static bool roms_line(const char *line, size_t n, struct lw_settings *s)
{
	static const char key[] = "roms.";
	const char *sys = line + sizeof key - 1, *eq = memchr(line, '=', n), *path;
	size_t sys_len, path_len, i;

	if (n <= sizeof key - 1 || memcmp(line, key, sizeof key - 1) != 0 || !eq)
		return false;
	sys_len = (size_t)(eq - sys);
	if (sys_len == 0 || sys_len > LW_SETTINGS_SYSTEM_MAX)
		return false;
	for (i = 0; i < sys_len; i++)
		if (!system_char(sys[i]))
			return false;
	path = eq + 1;
	path_len = n - (size_t)(path - line);
	while (path_len && (path[path_len - 1] == ' ' || path[path_len - 1] == '\t'))
		path_len--;
	/* "sd:/roms/nes/" as "sd:/roms/nes"; a device's root ("sd:/") kept. */
	while (path_len > 1 && path[path_len - 1] == '/' && path[path_len - 2] != ':')
		path_len--;
	if (path_len > LW_SETTINGS_PATH_MAX || memchr(path, '\0', path_len))
		return false;
	for (i = 0; i < s->n_roms; i++)
		if (strlen(s->roms[i].system) == sys_len && memcmp(s->roms[i].system, sys, sys_len) == 0)
			break;
	if (path_len == 0) { /* the default again */
		if (i < s->n_roms) {
			memmove(&s->roms[i], &s->roms[i + 1], (s->n_roms - i - 1) * sizeof s->roms[0]);
			s->n_roms--;
		}
		return true;
	}
	if (i == s->n_roms) {
		if (s->n_roms == LW_SETTINGS_ROMS_MAX)
			return false;
		s->n_roms++;
		memcpy(s->roms[i].system, sys, sys_len);
		s->roms[i].system[sys_len] = '\0';
	}
	memcpy(s->roms[i].path, path, path_len);
	s->roms[i].path[path_len] = '\0';
	return true;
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
		} else if (roms_line(line, n, s)) {
			known++;
		}
		line = strchr(line, '\n');
		if (line)
			line++;
	}
	return known;
}

const char *lw_settings_roms_folder(const struct lw_settings *s, const char *system)
{
	size_t i;

	for (i = 0; system && i < s->n_roms; i++)
		if (strcmp(s->roms[i].system, system) == 0)
			return s->roms[i].path;
	return NULL;
}

size_t lw_settings_format(const struct lw_settings *s, char *buf, size_t cap)
{
	size_t used, i;
	int n = snprintf(buf, cap, "# LuWii settings\nachievements=%s\n",
	                 s->achievements ? "on" : "off");

	if (n < 0 || (size_t)n >= cap)
		goto too_long;
	used = (size_t)n;
	for (i = 0; i < s->n_roms && i < LW_SETTINGS_ROMS_MAX; i++) {
		n = snprintf(buf + used, cap - used, "roms.%s=%s\n", s->roms[i].system, s->roms[i].path);
		if (n < 0 || (size_t)n >= cap - used)
			goto too_long;
		used += (size_t)n;
	}
	return used;
too_long:
	if (cap)
		buf[0] = '\0';
	return 0;
}
