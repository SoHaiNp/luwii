/* LuWii's settings, kept on the card as luwii/settings.cfg (#80):
 *
 *   # LuWii settings
 *   achievements=on
 *
 * One "key=value" per line; unknown keys and lines are ignored (a newer
 * LuWii's file still loads), a missing key keeps its default. More keys
 * come with the settings screen (#36). Pure C, unit tested
 * (tests/unit/test_settings.c).
 */
#ifndef LUWII_CORE_SETTINGS_H
#define LUWII_CORE_SETTINGS_H

#include <stdbool.h>
#include <stddef.h>

#define LW_SETTINGS_FILE "settings.cfg"
#define LW_SETTINGS_TEXT_MAX 256 /* the longest file lw_settings_format writes */

struct lw_settings {
	bool achievements; /* RetroAchievements on (default) */
};

void lw_settings_defaults(struct lw_settings *s);

/* Reads text over s (its defaults first, by the caller). Returns how many
 * known keys were read; a value that is neither on nor off is skipped. */
unsigned lw_settings_parse(const char *text, struct lw_settings *s);

/* The file's text, NUL-terminated; its length, or 0 if it does not fit. */
size_t lw_settings_format(const struct lw_settings *s, char *buf, size_t cap);

#endif
