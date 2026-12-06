/* core/settings: luwii/settings.cfg. */
#include <stdio.h>
#include <string.h>

#include "core/settings.h"

static int failures;

#define CHECK(cond)                                                          \
	do {                                                                 \
		if (!(cond)) {                                               \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
			        __LINE__, #cond);                            \
			failures++;                                          \
		}                                                            \
	} while (0)

int main(void)
{
	struct lw_settings s;
	char buf[LW_SETTINGS_TEXT_MAX];

	lw_settings_defaults(&s);
	CHECK(s.achievements);
	CHECK(lw_settings_parse("# LuWii settings\nachievements=off\n", &s) == 1 && !s.achievements);
	CHECK(lw_settings_parse("achievements=on\r\n", &s) == 1 && s.achievements);
	/* Unknown keys and values, and lines without a key, are skipped. */
	lw_settings_defaults(&s);
	CHECK(lw_settings_parse("theme=castlevania\nachievements=maybe\nachievements=\n"
	                        "achievementsX=off\njunk\n", &s) == 0 && s.achievements);
	CHECK(lw_settings_parse("", &s) == 0 && s.achievements);
	/* The last valid line wins. */
	CHECK(lw_settings_parse("achievements=off\nachievements=on", &s) == 2 && s.achievements);
	/* Written, then read back. */
	s.achievements = false;
	CHECK(lw_settings_format(&s, buf, sizeof buf) == strlen(buf) && strlen(buf) > 0);
	CHECK(strcmp(buf, "# LuWii settings\nachievements=off\n") == 0);
	lw_settings_defaults(&s);
	CHECK(lw_settings_parse(buf, &s) == 1 && !s.achievements);
	CHECK(lw_settings_format(&s, buf, 8) == 0 && buf[0] == '\0');

	if (failures) {
		fprintf(stderr, "test_settings: %d failure(s)\n", failures);
		return 1;
	}
	printf("test_settings: all checks passed\n");
	return 0;
}
