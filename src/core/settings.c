/* LuWii's settings: see settings.h. */
#include "core/settings.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

void lw_settings_defaults(struct lw_settings *s)
{
	memset(s, 0, sizeof *s);
	s->achievements = true;
	lw_list_look_defaults(&s->look);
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

static bool blank(char c)
{
	return c == ' ' || c == '\t';
}

/* "roms.<system>=<path>" in [line, line + n), blanks around the key, the
 * '=' and the path allowed, the system in any case (kept in small
 * letters): s's folder for that system set (or, empty, back to the
 * default). false if the line is not one that can be taken. */
static bool roms_line(const char *line, size_t n, struct lw_settings *s)
{
	static const char key[] = "roms.";
	const char *end = line + n, *sys, *sys_end, *path, *eq;
	char system[LW_SETTINGS_SYSTEM_MAX + 1];
	size_t sys_len, path_len, i;

	while (line < end && blank(*line))
		line++;
	if ((size_t)(end - line) < sizeof key - 1 || strncasecmp(line, key, sizeof key - 1) != 0)
		return false;
	sys = line + sizeof key - 1;
	eq = memchr(sys, '=', (size_t)(end - sys));
	if (!eq)
		return false;
	for (sys_end = eq; sys_end > sys && blank(sys_end[-1]); sys_end--)
		;
	sys_len = (size_t)(sys_end - sys);
	if (sys_len == 0 || sys_len > LW_SETTINGS_SYSTEM_MAX)
		return false;
	for (i = 0; i < sys_len; i++) {
		char c = (char)tolower((unsigned char)sys[i]);

		if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')))
			return false;
		system[i] = c;
	}
	system[sys_len] = '\0';
	for (path = eq + 1; path < end && blank(*path); path++)
		;
	path_len = (size_t)(end - path);
	while (path_len && blank(path[path_len - 1]))
		path_len--;
	/* "sd:/roms/nes/" as "sd:/roms/nes"; a device's root ("sd:/") kept. */
	while (path_len > 1 && path[path_len - 1] == '/' && path[path_len - 2] != ':')
		path_len--;
	if (path_len > LW_SETTINGS_PATH_MAX)
		return false;
	for (i = 0; i < s->n_roms; i++)
		if (strcmp(s->roms[i].system, system) == 0)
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
		memcpy(s->roms[i].system, system, sys_len + 1);
	}
	memcpy(s->roms[i].path, path, path_len);
	s->roms[i].path[path_len] = '\0';
	return true;
}

/* "list.<option>=<value>" in [line, line + n), blanks around the key,
 * the '=' and the value allowed: set in s->look if known. */
static bool look_line(const char *line, size_t n, struct lw_settings *s)
{
	const char *end = line + n, *key, *key_end, *eq, *value, *value_end;

	while (line < end && blank(*line))
		line++;
	if ((size_t)(end - line) < 5 || memcmp(line, "list.", 5) != 0)
		return false;
	key = line;
	eq = memchr(key, '=', (size_t)(end - key));
	if (!eq)
		return false;
	for (key_end = eq; key_end > key && blank(key_end[-1]); key_end--)
		;
	for (value = eq + 1; value < end && blank(*value); value++)
		;
	for (value_end = end; value_end > value && blank(value_end[-1]); value_end--)
		;
	return lw_list_look_set(&s->look, key, (size_t)(key_end - key), value,
	                        (size_t)(value_end - value));
}

/* Whether [line, line + n) starts with "roms." (blanks first, any case):
 * a line meant for a folder, counted when it cannot be taken. */
static bool roms_like(const char *line, size_t n)
{
	while (n && blank(*line)) {
		line++;
		n--;
	}
	return n >= 5 && strncasecmp(line, "roms.", 5) == 0;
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
		} else if (roms_line(line, n, s) || look_line(line, n, s)) {
			known++;
		} else if (roms_like(line, n)) {
			s->roms_skipped++;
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
	int n = snprintf(buf, cap,
	                 "# LuWii settings\nachievements=%s\nlist.layout=%s\nlist.names=%s\n"
	                 "list.no_cover=%s\nlist.highlight=%s\n",
	                 s->achievements ? "on" : "off", lw_list_layout_name(s->look.layout),
	                 s->look.names_each ? "each" : "selected",
	                 s->look.no_cover_name ? "name" : "console",
	                 s->look.dim_others ? "dim" : "frame");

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
