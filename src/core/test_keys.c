/* Scripted button presses for tests: see test_keys.h. */
#include "core/test_keys.h"

#include <string.h>

#include "core/nav.h"

static const struct {
	const char *word;
	unsigned button;
} words[] = {
	{ "up", LW_NAV_UP },       { "down", LW_NAV_DOWN }, { "left", LW_NAV_LEFT },
	{ "right", LW_NAV_RIGHT }, { "a", LW_NAV_PICK },    { "b", LW_NAV_BACK },
	{ "plus", LW_NAV_PLUS },   { "minus", LW_NAV_MINUS }, { "home", LW_TEST_KEY_HOME },
	{ "l", LW_NAV_L },         { "r", LW_NAV_R },         { "x", LW_NAV_X },
};

/* One script: [p, end). */
static bool parse_one(const char *p, const char *end, struct lw_test_keys *out)
{
	memset(out, 0, sizeof *out);
	while (p < end) {
		const char *comma = memchr(p, ',', (size_t)(end - p));
		size_t len = (size_t)((comma ? comma : end) - p), i;
		bool known = false;

		if (len == 0)
			return false;
		if (len == 6 && memcmp(p, "held-a", 6) == 0 && out->n == 0 && !out->held_a) {
			out->held_a = true;
			known = true;
		}
		for (i = 0; i < sizeof words / sizeof words[0] && !known; i++) {
			if (strlen(words[i].word) != len || memcmp(p, words[i].word, len) != 0)
				continue;
			if (out->n == LW_TEST_KEYS_MAX)
				return false;
			out->keys[out->n++] = words[i].button;
			known = true;
		}
		if (!known)
			return false;
		p += len;
		if (comma) {
			p++;
			if (p == end)
				return false; /* a trailing comma */
		}
	}
	return out->n > 0;
}

bool lw_test_keys_parse(const char *spec, unsigned which, struct lw_test_keys *out)
{
	const char *p = spec, *bar;

	if (!spec)
		return false;
	for (;;) {
		bar = strchr(p, '|');
		if (which == 0)
			return parse_one(p, bar ? bar : p + strlen(p), out);
		if (!bar)
			return false;
		p = bar + 1;
		which--;
	}
}

bool lw_test_keys_valid(const char *spec)
{
	struct lw_test_keys t;
	unsigned i, scripts = 1;
	const char *p;

	if (!spec || !*spec)
		return false;
	for (p = spec; *p; p++)
		scripts += *p == '|';
	for (i = 0; i < scripts; i++)
		if (!lw_test_keys_parse(spec, i, &t))
			return false;
	return true;
}

unsigned lw_test_keys_buttons(const struct lw_test_keys *t, unsigned refresh)
{
	unsigned step;

	if (refresh < LW_TEST_KEYS_START)
		return t->held_a && refresh < LW_TEST_KEYS_START - LW_TEST_KEYS_HOLD ? LW_NAV_PICK : 0;
	step = (refresh - LW_TEST_KEYS_START) / LW_TEST_KEYS_HOLD;
	if (step / 2 >= t->n || step % 2)
		return 0;
	return t->keys[step / 2];
}

unsigned lw_test_keys_pressed(const struct lw_test_keys *t, unsigned refresh)
{
	if (refresh < LW_TEST_KEYS_START || (refresh - LW_TEST_KEYS_START) % (2 * LW_TEST_KEYS_HOLD))
		return 0;
	return lw_test_keys_buttons(t, refresh);
}

unsigned lw_test_keys_end(const struct lw_test_keys *t)
{
	return LW_TEST_KEYS_START + (unsigned)t->n * 2 * LW_TEST_KEYS_HOLD;
}
