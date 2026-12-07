/* core/extensions (#101): the core's valid_extensions, the files that are
 * games, and the "no game" message. Run by `make test`. */
#include <stdio.h>
#include <string.h>

#include "core/extensions.h"

static int failures;

#define CHECK(cond)                                                          \
	do {                                                                 \
		if (!(cond)) {                                               \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
			        __LINE__, #cond);                            \
			failures++;                                          \
		}                                                            \
	} while (0)

static bool describes(const char *extensions, size_t size, const char *want, bool fits)
{
	char out[128];

	memset(out, 'x', sizeof out);
	if (lw_extensions_describe(extensions, out, size) != fits || strcmp(out, want) != 0) {
		fprintf(stderr, "  \"%s\" in %lu bytes: \"%s\"\n", extensions, (unsigned long)size, out);
		return false;
	}
	return true;
}

int main(void)
{
	/* Listed: whole names only, case ignored. */
	CHECK(lw_extension_listed("gb", 2, "gb|gbc|dmg"));
	CHECK(lw_extension_listed("GBC", 3, "gb|gbc|dmg"));
	CHECK(lw_extension_listed("dmg", 3, "gb|gbc|dmg"));
	CHECK(!lw_extension_listed("g", 1, "gb|gbc|dmg"));
	CHECK(!lw_extension_listed("gbcx", 4, "gb|gbc|dmg"));
	CHECK(!lw_extension_listed("gba", 3, "gb|gbc|dmg"));
	CHECK(!lw_extension_listed("", 0, "gb|gbc|dmg"));
	CHECK(!lw_extension_listed("gb", 2, ""));
	/* A part of ext, by its length: "gbc" cut to 2 is "gb". */
	CHECK(lw_extension_listed("gbc", 2, "gb"));

	/* Game files: the core's extensions or .zip; never hidden ones. */
	CHECK(lw_extension_game_file("Tetris.gb", "gb|gbc|dmg"));
	CHECK(lw_extension_game_file("Tetris.ZIP", "gb|gbc|dmg"));
	CHECK(lw_extension_game_file("Tetris.zip", ""));
	CHECK(lw_extension_game_file("Super Mario Bros. (World).nes", "nes|fds|unf|unif"));
	CHECK(!lw_extension_game_file("Super Mario Bros. (World).nes", "gb|gbc|dmg"));
	CHECK(!lw_extension_game_file("._Tetris.gb", "gb|gbc|dmg"));
	CHECK(!lw_extension_game_file(".gb", "gb|gbc|dmg"));
	CHECK(!lw_extension_game_file("Tetris", "gb|gbc|dmg"));
	CHECK(!lw_extension_game_file("Tetris.", "gb|gbc|dmg"));
	CHECK(!lw_extension_game_file("Tetris.gb.srm", "gb|gbc|dmg"));
	CHECK(!lw_extension_game_file("Tetris.7z", "gb|gbc|dmg"));

	/* The message: Gambatte's must stay the v0.1 text. */
	CHECK(describes("gb|gbc|dmg", 128, ".gb, .gbc, .dmg or .zip", true));
	CHECK(describes("nes|fds|unf|unif", 128, ".nes, .fds, .unf, .unif or .zip", true));
	CHECK(describes("a26", 128, ".a26 or .zip", true));
	CHECK(describes("", 128, ".zip", true));
	CHECK(describes("gb||gbc|", 128, ".gb, .gbc or .zip", true)); /* empty names skipped */
	CHECK(describes("zip|7z", 128, ".7z or .zip", true));          /* .zip once, last */
	CHECK(describes("ZIP", 128, ".zip", true));
	/* Cut short, still a string. ".gb, .gbc, .dmg or .zip" is 23 bytes. */
	CHECK(describes("gb|gbc|dmg", 24, ".gb, .gbc, .dmg or .zip", true));
	CHECK(describes("gb|gbc|dmg", 23, ".gb, .gbc, .dmg or .zi", false));
	CHECK(describes("gb|gbc|dmg", 5, ".gb,", false));
	CHECK(describes("gb|gbc|dmg", 1, "", false));
	{
		char out[4] = "abc";

		CHECK(!lw_extensions_describe("gb", out, 0) && strcmp(out, "abc") == 0);
	}

	if (failures) {
		fprintf(stderr, "test_extensions: %d failure(s)\n", failures);
		return 1;
	}
	printf("test_extensions: all checks passed\n");
	return 0;
}
