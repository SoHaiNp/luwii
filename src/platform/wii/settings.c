/* LuWii's settings on the card, base/settings.cfg (core/settings.h): read
 * at start, written when one changes (the HOME menu, #80). Written as
 * core/save_file.h writes saves (a temporary file, then the swap); a
 * temporary file alone (a power cut between the delete and the rename) is
 * whole and read instead.
 */
#include "platform/wii/wii.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "core/log.h"
#include "core/save_file.h"
#include "core/settings.h"

#define MOD "wii"
#define PATH_LEN 512

static FILE *open_settings(const char *base, char *path, size_t cap)
{
	FILE *f;

	snprintf(path, cap, "%s/" LW_SETTINGS_FILE, base);
	f = fopen(path, "rb");
	if (!f && errno == ENOENT) {
		size_t n = strlen(path);

		if (n + 4 < cap) {
			memcpy(path + n, ".tmp", 5);
			f = fopen(path, "rb");
			if (!f)
				path[n] = '\0';
		}
	}
	return f;
}

void lw_wii_settings_load(const char *base, struct lw_settings *s)
{
	static char text[LW_SETTINGS_TEXT_MAX * 2]; /* room for comments written by hand */
	char path[PATH_LEN];
	FILE *f;
	size_t n, i;

	lw_settings_defaults(s);
	f = open_settings(base, path, sizeof path);
	if (!f) {
		if (errno != ENOENT)
			LW_LOGW(MOD, "cannot read %s: %s; the defaults", path, strerror(errno));
		return;
	}
	n = fread(text, 1, sizeof text - 1, f);
	fclose(f);
	text[n] = '\0';
	lw_settings_parse(text, s);
	LW_LOGI(MOD, "settings from %s: achievements %s", path, s->achievements ? "on" : "off");
	LW_LOGI(MOD, "settings: the game list as %s, names %s, a game without a cover with %s, "
	        "the others %s", lw_list_layout_name(s->look.layout),
	        s->look.names_each ? "under each cover" : "of the selected game only",
	        s->look.no_cover_name ? "its name" : "the console's", s->look.dim_others ? "dimmed" : "not dimmed");
	for (i = 0; i < s->n_roms; i++)
		LW_LOGI(MOD, "settings: the %s games in %s", s->roms[i].system, s->roms[i].path);
	if (s->roms_skipped)
		LW_LOGW(MOD, "%s: %u roms. line%s not taken (write roms.<console>=<folder>, the folder "
		        "a whole path of at most %d bytes, at most %d consoles)", path, s->roms_skipped,
		        s->roms_skipped == 1 ? "" : "s", LW_SETTINGS_PATH_MAX, LW_SETTINGS_ROMS_MAX);
	if (n == sizeof text - 1)
		LW_LOGW(MOD, "%s is longer than %lu bytes: the rest is not read", path,
		        (unsigned long)(sizeof text - 1));
}

bool lw_wii_settings_save(const char *base, const struct lw_settings *s)
{
	static char text[LW_SETTINGS_TEXT_MAX];
	char path[PATH_LEN];
	size_t n = lw_settings_format(s, text, sizeof text);

	snprintf(path, sizeof path, "%s/" LW_SETTINGS_FILE, base);
	if (!n || !lw_save_file_write(path, text, n))
		return false;
	LW_LOGI(MOD, "settings saved: achievements %s", s->achievements ? "on" : "off");
	return true;
}
