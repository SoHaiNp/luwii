/* LuWii's settings, kept on the card as luwii/settings.cfg (#80):
 *
 *   # LuWii settings
 *   achievements=on
 *   roms.nes=usb:/roms/nes
 *
 * One "key=value" per line; unknown keys and lines are ignored (a newer
 * LuWii's file still loads), a missing key keeps its default. More keys
 * come with the settings screen (#36). Pure C, unit tested
 * (tests/unit/test_settings.c).
 *
 * roms.<console> (#113): the folder of that console's games (its
 * CORE_SYSTEM, "gb" or "nes"), in place of luwii/roms/<console>: a
 * collection that lives elsewhere, used where it is. A whole path, device
 * included ("sd:/roms/nes", "usb:/games/nes"); blanks around the key, the
 * '=' and the path and a trailing '/' are dropped, the console's name may
 * be in any case, an empty value means the default. Written by hand for now: the file is
 * written again when a setting changes on the Wii, with every key this
 * module knows (roms.* included) and nothing else.
 *
 * list.layout, list.names, list.no_cover, list.highlight (#16): how the
 * game list shows its games, core/list_look.h (blanks around the '=' and
 * the value allowed; an unknown value is skipped). Written by hand until
 * the settings screen (#129); always written back, so that the player
 * sees them in the file.
 */
#ifndef LUWII_CORE_SETTINGS_H
#define LUWII_CORE_SETTINGS_H

#include <stdbool.h>
#include <stddef.h>

#include "core/list_look.h"

#define LW_SETTINGS_FILE "settings.cfg"
#define LW_SETTINGS_ROMS_MAX 8     /* consoles with a folder of their own (core/cores.h's LW_CORES_MAX) */
#define LW_SETTINGS_SYSTEM_MAX 15  /* "nes": letters and digits */
#define LW_SETTINGS_PATH_MAX 255   /* bytes of a folder's path */
/* The longest file lw_settings_format writes. */
#define LW_SETTINGS_TEXT_MAX                                                                 \
	(64 + 96 + LW_SETTINGS_ROMS_MAX * (sizeof "roms.=\n" - 1 + LW_SETTINGS_SYSTEM_MAX +           \
	                              LW_SETTINGS_PATH_MAX))

struct lw_settings_roms {
	char system[LW_SETTINGS_SYSTEM_MAX + 1];
	char path[LW_SETTINGS_PATH_MAX + 1];
};

struct lw_settings {
	bool achievements; /* RetroAchievements on (default) */
	struct lw_list_look look; /* the game list's (#16) */
	/* The consoles whose games are in a folder of their own (#113), in
	 * the file's order; none by default. */
	struct lw_settings_roms roms[LW_SETTINGS_ROMS_MAX];
	size_t n_roms;
	/* roms.* lines that could not be taken (a bad console name, a path
	 * over LW_SETTINGS_PATH_MAX bytes, more than LW_SETTINGS_ROMS_MAX
	 * consoles): for the log; never written. */
	unsigned roms_skipped;
};

void lw_settings_defaults(struct lw_settings *s);

/* Reads text over s (its defaults first, by the caller). Returns how many
 * known keys were read; a value that is neither on nor off is skipped. */
unsigned lw_settings_parse(const char *text, struct lw_settings *s);

/* The folder set for that console's games (roms.<system>), or NULL: the
 * default, luwii/roms/<system>. */
const char *lw_settings_roms_folder(const struct lw_settings *s, const char *system);

/* The file's text, NUL-terminated; its length, or 0 if it does not fit. */
size_t lw_settings_format(const struct lw_settings *s, char *buf, size_t cap);

#endif
