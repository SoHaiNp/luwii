/* core/settings: luwii/settings.cfg. */
#include <stdio.h>
#include <string.h>

#include "core/settings.h"

static int failures;

/* The list's options as written by default (#16). */
#define LOOK "list.layout=carousel\nlist.names=each\nlist.no_cover=name\nlist.highlight=dim\n"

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
	CHECK(strcmp(buf, "# LuWii settings\nachievements=off\n" LOOK) == 0);
	lw_settings_defaults(&s);
	CHECK(lw_settings_parse(buf, &s) == 5 && !s.achievements);
	CHECK(lw_settings_format(&s, buf, 8) == 0 && buf[0] == '\0');

	/* A console's games folder (#113): roms.<system>, a trailing '/' and
	 * blanks dropped, a device's root kept, the last line wins, empty =
	 * the default again. */
	lw_settings_defaults(&s);
	CHECK(s.n_roms == 0 && lw_settings_roms_folder(&s, "nes") == NULL);
	CHECK(lw_settings_parse("roms.nes=usb:/roms/nes/ \r\nroms.gb=sd:/\nroms.gb=sd:/gb//\n",
	                        &s) == 3);
	CHECK(s.n_roms == 2);
	CHECK(strcmp(lw_settings_roms_folder(&s, "nes"), "usb:/roms/nes") == 0);
	CHECK(strcmp(lw_settings_roms_folder(&s, "gb"), "sd:/gb") == 0);
	CHECK(lw_settings_roms_folder(&s, "gba") == NULL && lw_settings_roms_folder(&s, NULL) == NULL);
	CHECK(lw_settings_parse("roms.gb=\n", &s) == 1 && s.n_roms == 1 &&
	      lw_settings_roms_folder(&s, "gb") == NULL &&
	      strcmp(lw_settings_roms_folder(&s, "nes"), "usb:/roms/nes") == 0);
	lw_settings_defaults(&s);
	CHECK(lw_settings_parse("roms.sd:/x\nroms.=sd:/x\nroms.n-s=sd:/x\n"
	                        "roms.abcdefghijklmnop=sd:/x\nroms.\nromsnes=sd:/x\n", &s) == 0 &&
	      s.n_roms == 0 && s.roms_skipped == 5); /* romsnes is no roms. line: not counted */
	/* Blanks around the key, the '=' and the path; the name in any case. */
	lw_settings_defaults(&s);
	CHECK(lw_settings_parse("  roms.NES = usb:/roms/nes \r\nROMS.Gb\t=\tsd:/gb\n", &s) == 2 &&
	      s.roms_skipped == 0);
	CHECK(strcmp(lw_settings_roms_folder(&s, "nes"), "usb:/roms/nes") == 0 &&
	      strcmp(lw_settings_roms_folder(&s, "gb"), "sd:/gb") == 0 &&
	      strcmp(s.roms[0].system, "nes") == 0);
	lw_settings_defaults(&s);
	{
		/* "roms.nes=" then a path of exactly LW_SETTINGS_PATH_MAX bytes:
		 * kept; one byte more: skipped. */
		char line[LW_SETTINGS_PATH_MAX + 64];
		int n = snprintf(line, sizeof line, "roms.nes=sd:/");

		memset(line + n, 'a', LW_SETTINGS_PATH_MAX - 4);
		line[n + LW_SETTINGS_PATH_MAX - 4] = '\0';
		CHECK(lw_settings_parse(line, &s) == 1);
		CHECK(strlen(lw_settings_roms_folder(&s, "nes")) == LW_SETTINGS_PATH_MAX);
		n = snprintf(line, sizeof line, "roms.gb=sd:/");
		memset(line + n, 'b', LW_SETTINGS_PATH_MAX - 3);
		line[n + LW_SETTINGS_PATH_MAX - 3] = '\0';
		CHECK(lw_settings_parse(line, &s) == 0 && s.n_roms == 1 && s.roms_skipped == 1);
	}
	/* At most LW_SETTINGS_ROMS_MAX consoles: the rest skipped. */
	lw_settings_defaults(&s);
	{
		char text[1024] = "";
		int i;

		for (i = 0; i < LW_SETTINGS_ROMS_MAX + 2; i++)
			snprintf(text + strlen(text), sizeof text - strlen(text), "roms.c%d=sd:/%d\n", i, i);
		CHECK(lw_settings_parse(text, &s) == LW_SETTINGS_ROMS_MAX &&
		      s.n_roms == LW_SETTINGS_ROMS_MAX && s.roms_skipped == 2);
	}
	/* Written with the rest, and read back the same: a setting changed on
	 * the Wii (achievements) keeps the folders written by hand. */
	CHECK(lw_settings_format(&s, buf, sizeof buf) == strlen(buf));
	{
		struct lw_settings back;

		lw_settings_defaults(&back);
		CHECK(lw_settings_parse(buf, &back) == 5 + LW_SETTINGS_ROMS_MAX);
		CHECK(back.n_roms == s.n_roms && memcmp(back.roms, s.roms, sizeof s.roms) == 0);
	}
	lw_settings_defaults(&s);
	lw_settings_parse("achievements=off\nroms.nes=usb:/roms/nes\n", &s);
	CHECK(lw_settings_format(&s, buf, sizeof buf) > 0 &&
	      strcmp(buf, "# LuWii settings\nachievements=off\n" LOOK "roms.nes=usb:/roms/nes\n") == 0);
	CHECK(lw_settings_format(&s, buf, sizeof "# LuWii settings\nachievements=off\n" LOOK + 5) ==
	              0 &&
	      buf[0] == '\0'); /* the roms line cut */

	/* How the game list shows its games (#16): list.*, blanks allowed,
	 * unknown values skipped, every value read and written back. */
	lw_settings_defaults(&s);
	CHECK(s.look.layout == LW_LAYOUT_CAROUSEL && s.look.names_each && s.look.no_cover_name &&
	      s.look.dim_others);
	CHECK(lw_settings_parse("list.layout = grid6 \r\nlist.names=selected\n"
	                        "  list.no_cover=console\nlist.highlight=frame\n", &s) == 4);
	CHECK(s.look.layout == LW_LAYOUT_GRID6 && !s.look.names_each && !s.look.no_cover_name &&
	      !s.look.dim_others);
	CHECK(lw_settings_parse("list.layout=grid7\nlist.layout=\nlist.names=all\nlist.colour=red\n"
	                        "list.layout\nList.layout=list\nlist.highlight=DIM\n", &s) == 0);
	CHECK(s.look.layout == LW_LAYOUT_GRID6 && !s.look.dim_others);
	{
		static const char *const layouts[] = { "carousel", "grid4", "grid5", "grid6", "list" };
		struct lw_settings back;
		char line[40];
		int i;

		for (i = 0; i < LW_LAYOUT_COUNT; i++) {
			snprintf(line, sizeof line, "list.layout=%s\n", layouts[i]);
			CHECK(lw_settings_parse(line, &s) == 1 && s.look.layout == (enum lw_list_layout)i);
			CHECK(strcmp(lw_list_layout_name(s.look.layout), layouts[i]) == 0);
			CHECK(lw_settings_format(&s, buf, sizeof buf) > 0 && strstr(buf, line));
			lw_settings_defaults(&back);
			CHECK(lw_settings_parse(buf, &back) == 5 &&
			      memcmp(&back.look, &s.look, sizeof s.look) == 0);
		}
	}
	/* The longest file fits LW_SETTINGS_TEXT_MAX. */
	lw_settings_defaults(&s);
	{
		size_t i;

		s.achievements = false;
		s.look.names_each = s.look.no_cover_name = s.look.dim_others = false; /* the longest words */
		s.n_roms = LW_SETTINGS_ROMS_MAX;
		for (i = 0; i < LW_SETTINGS_ROMS_MAX; i++) {
			memset(s.roms[i].system, 'z', LW_SETTINGS_SYSTEM_MAX);
			s.roms[i].system[LW_SETTINGS_SYSTEM_MAX] = '\0';
			memset(s.roms[i].path, 'p', LW_SETTINGS_PATH_MAX);
			s.roms[i].path[LW_SETTINGS_PATH_MAX] = '\0';
		}
		CHECK(lw_settings_format(&s, buf, sizeof buf) > 0);
	}

	if (failures) {
		fprintf(stderr, "test_settings: %d failure(s)\n", failures);
		return 1;
	}
	printf("test_settings: all checks passed\n");
	return 0;
}
