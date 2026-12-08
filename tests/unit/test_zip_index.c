/* core/zip_index.c (#114): the index of what each zip holds, kept on the
 * card. Run by `make test`. */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/zip_index.h"

static int failures;

#define CHECK(cond)                                                          \
	do {                                                                 \
		if (!(cond)) {                                               \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
			        __LINE__, #cond);                            \
			failures++;                                          \
		}                                                            \
	} while (0)

static struct lw_zip_kinds kinds(const char *exts, bool unknown)
{
	struct lw_zip_kinds k;

	snprintf(k.exts, sizeof k.exts, "%s", exts);
	k.unknown = unknown;
	return k;
}

static bool found(struct lw_zip_index *ix, const char *name, unsigned long long size,
                  long long time, const char *exts, bool unknown)
{
	struct lw_zip_kinds k;

	return lw_zip_index_find(ix, name, size, time, &k) && strcmp(k.exts, exts) == 0 &&
	       k.unknown == unknown;
}

int main(void)
{
	struct lw_zip_index *ix = lw_zip_index_new(), *back;
	struct lw_zip_kinds k = kinds("nes", false), gb = kinds("gb|txt", false),
	                    none = kinds("", false), odd = kinds("", true);
	char *text;
	size_t len, i;

	CHECK(ix);
	lw_zip_index_begin(ix);
	CHECK(!lw_zip_index_changed(ix));
	CHECK(!lw_zip_index_find(ix, "Kirby.zip", 10, 1, &k));
	CHECK(lw_zip_index_put(ix, "Kirby.zip", 131072, 1765000000, &k));
	CHECK(lw_zip_index_put(ix, "Pokemon Gold (USA, Europe).zip", 1048576, -5, &gb));
	CHECK(lw_zip_index_put(ix, "Readme.zip", 120, 0, &none));
	CHECK(lw_zip_index_put(ix, "Long names.zip", 999, 7, &odd));
	/* A line break would split the line: not kept. */
	CHECK(!lw_zip_index_put(ix, "Two\nlines.zip", 1, 1, &k));
	CHECK(!lw_zip_index_put(ix, "", 1, 1, &k));
	CHECK(lw_zip_index_changed(ix) && lw_zip_index_count(ix) == 4);

	text = lw_zip_index_text(ix, &len);
	CHECK(text && strlen(text) == len);
	CHECK(text && strstr(text, "luwii zip index 1\n") == text);
	CHECK(text && strstr(text, "131072 1765000000 - nes Kirby.zip\n"));
	CHECK(text && strstr(text, "1048576 -5 - gb|txt Pokemon Gold (USA, Europe).zip\n"));
	CHECK(text && strstr(text, "120 0 - - Readme.zip\n"));
	CHECK(text && strstr(text, "999 7 ? - Long names.zip\n"));

	/* Read back: every zip, at the same size and time only. */
	back = lw_zip_index_new();
	CHECK(back && lw_zip_index_parse(back, text, len) == 4);
	lw_zip_index_begin(back);
	CHECK(found(back, "Kirby.zip", 131072, 1765000000, "nes", false));
	CHECK(found(back, "Pokemon Gold (USA, Europe).zip", 1048576, -5, "gb|txt", false));
	CHECK(found(back, "Readme.zip", 120, 0, "", false));
	CHECK(!found(back, "Long names.zip", 999, 8, "", true)); /* another time */
	CHECK(!found(back, "Long names.zip", 998, 7, "", true)); /* another size */
	CHECK(!found(back, "kirby.zip", 131072, 1765000000, "nes", false)); /* names exact */
	/* Long names.zip not found again: gone, so the file changes. */
	CHECK(lw_zip_index_changed(back) && lw_zip_index_count(back) == 3);
	free(text);
	text = lw_zip_index_text(back, &len);
	CHECK(text && !strstr(text, "Long names.zip") && strstr(text, "Kirby.zip"));
	free(text);
	/* All found, nothing put: nothing to write. */
	lw_zip_index_begin(back);
	CHECK(found(back, "Kirby.zip", 131072, 1765000000, "nes", false));
	CHECK(found(back, "Readme.zip", 120, 0, "", false));
	CHECK(found(back, "Pokemon Gold (USA, Europe).zip", 1048576, -5, "gb|txt", false));
	CHECK(found(back, "Long names.zip", 999, 7, "", true));
	CHECK(!lw_zip_index_changed(back));
	/* A zip changed: put again, replaced. */
	CHECK(lw_zip_index_put(back, "Kirby.zip", 131073, 1765000001, &gb));
	CHECK(found(back, "Kirby.zip", 131073, 1765000001, "gb|txt", false));
	CHECK(lw_zip_index_changed(back) && lw_zip_index_count(back) == 4);
	lw_zip_index_free(back);

	/* Lines that do not hold up are skipped, the rest taken. */
	{
		static const char bad[] =
			"luwii zip index 1\n"
			"10 20 - nes Good.zip\n"
			"x 20 - nes Bad size.zip\n"
			"10 2x - nes Bad time.zip\n"
			"10 20 + nes Bad flag.zip\n"
			"10 20 - NES Upper.zip\n"
			"10 20 - n|es| Empty kind.zip\n"
			"10 20 - toolongext Long kind.zip\n"
			"10 20 - nes\n"
			"10 20 -\n"
			"\n"
			"11 21 ? - With  two spaces.zip\n"
			"12 22 - gb Cut short.zip";

		back = lw_zip_index_new();
		CHECK(back && lw_zip_index_parse(back, bad, sizeof bad - 1) == 2);
		lw_zip_index_begin(back);
		CHECK(found(back, "Good.zip", 10, 20, "nes", false));
		CHECK(found(back, "With  two spaces.zip", 11, 21, "", true));
		CHECK(!found(back, "Cut short.zip", 12, 22, "gb", false));
		lw_zip_index_free(back);
		back = lw_zip_index_new();
		CHECK(lw_zip_index_parse(back, "luwii zip index 2\n10 20 - nes A.zip\n", 36) == 0);
		CHECK(lw_zip_index_parse(back, "", 0) == 0);
		/* A name twice: one zip, the last line's. */
		{
			static const char twice[] = "luwii zip index 1\n"
			                            "10 20 - nes Twice.zip\n"
			                            "11 21 - gb Twice.zip\n";

			CHECK(lw_zip_index_parse(back, twice, sizeof twice - 1) == 1);
			lw_zip_index_begin(back);
			CHECK(found(back, "Twice.zip", 11, 21, "gb", false));
			CHECK(!found(back, "Twice.zip", 10, 20, "nes", false));
		}
		lw_zip_index_free(back);
	}

	/* Many zips: the table grows, and stops at LW_ZIP_INDEX_MAX. */
	lw_zip_index_begin(ix);
	for (i = 0; i < LW_ZIP_INDEX_MAX + 10; i++) {
		char name[32];
		bool kept;

		snprintf(name, sizeof name, "zz-%05lu.zip", (unsigned long)i);
		kept = lw_zip_index_put(ix, name, i, (long long)i, &k);
		CHECK(kept == (i < LW_ZIP_INDEX_MAX - 4));
	}
	CHECK(found(ix, "zz-00000.zip", 0, 0, "nes", false));
	CHECK(found(ix, "zz-08000.zip", 8000, 8000, "nes", false));
	CHECK(found(ix, "Kirby.zip", 131072, 1765000000, "nes", false));
	lw_zip_index_free(ix);

	if (failures) {
		fprintf(stderr, "test_zip_index: %d failure(s)\n", failures);
		return 1;
	}
	printf("test_zip_index: all checks passed\n");
	return 0;
}
