/* How the game list shows its games: see list_look.h. */
#include "core/list_look.h"

#include <string.h>

static const char *const layouts[LW_LAYOUT_COUNT] = { "carousel", "grid4", "grid5", "grid6",
	                                                  "list" };

void lw_list_look_defaults(struct lw_list_look *look)
{
	look->layout = LW_LAYOUT_CAROUSEL;
	look->names_each = true;
	look->no_cover_name = true;
	look->dim_others = true;
}

const char *lw_list_layout_name(enum lw_list_layout layout)
{
	return layout < LW_LAYOUT_COUNT ? layouts[layout] : layouts[0];
}

static bool is(const char *s, size_t n, const char *word)
{
	return n == strlen(word) && memcmp(s, word, n) == 0;
}

bool lw_list_look_set(struct lw_list_look *look, const char *key, size_t key_len,
                      const char *value, size_t value_len)
{
	int i;

	if (is(key, key_len, "list.layout")) {
		for (i = 0; i < LW_LAYOUT_COUNT; i++)
			if (is(value, value_len, layouts[i])) {
				look->layout = (enum lw_list_layout)i;
				return true;
			}
	} else if (is(key, key_len, "list.names")) {
		if (is(value, value_len, "each") || is(value, value_len, "selected")) {
			look->names_each = value[0] == 'e';
			return true;
		}
	} else if (is(key, key_len, "list.no_cover")) {
		if (is(value, value_len, "name") || is(value, value_len, "console")) {
			look->no_cover_name = value[0] == 'n';
			return true;
		}
	} else if (is(key, key_len, "list.highlight")) {
		if (is(value, value_len, "dim") || is(value, value_len, "frame")) {
			look->dim_others = value[0] == 'd';
			return true;
		}
	}
	return false;
}
