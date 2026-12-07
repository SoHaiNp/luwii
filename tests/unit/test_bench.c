/* core/bench (#18): the statistics, the report, its file name and the
 * button script. Run by `make test`. */
#include <stdio.h>
#include <string.h>

#include "core/bench.h"
#include "libretro/libretro.h"

static int failures;

#define CHECK(cond)                                                          \
	do {                                                                 \
		if (!(cond)) {                                               \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
			        __LINE__, #cond);                            \
			failures++;                                          \
		}                                                            \
	} while (0)

#define BIT(id) (1u << RETRO_DEVICE_ID_JOYPAD_##id)

static void add(struct lw_bench *b, uint32_t core, uint32_t picture, uint32_t sound, uint32_t pass)
{
	uint32_t us[LW_BENCH_PARTS];

	us[LW_BENCH_CORE] = core;
	us[LW_BENCH_PICTURE] = picture;
	us[LW_BENCH_SOUND] = sound;
	us[LW_BENCH_PASS] = pass;
	lw_bench_add(b, us);
}

static void test_stats(void)
{
	struct lw_bench b;
	struct lw_bench_summary s;
	uint32_t i;

	CHECK(!lw_bench_init(&b, 0));
	CHECK(!lw_bench_init(&b, LW_BENCH_MAX_FRAMES + 1));

	/* 100 frames, passes 1..100 ms given in reverse: the order must not
	 * matter. Two over a 98.5 ms budget. */
	CHECK(lw_bench_init(&b, 100));
	for (i = 100; i >= 1; i--)
		add(&b, i * 10, i * 20, i * 30, i * 1000);
	add(&b, 1, 1, 1, 999999); /* past the frames asked for: ignored */
	lw_bench_summarize(&b, 98500, &s);
	CHECK(s.frames == 100);
	CHECK(s.over_budget == 2);
	CHECK(s.total_us == 5050000);
	CHECK(s.part[LW_BENCH_PASS].average == 50500);
	CHECK(s.part[LW_BENCH_PASS].median == 50000); /* nearest rank: the 50th */
	CHECK(s.part[LW_BENCH_PASS].p99 == 99000);    /* the 99th */
	CHECK(s.part[LW_BENCH_PASS].worst == 100000);
	CHECK(s.part[LW_BENCH_CORE].worst == 1000 && s.part[LW_BENCH_SOUND].median == 1500);
	lw_bench_free(&b);

	/* One frame: every statistic is that frame. */
	CHECK(lw_bench_init(&b, 5));
	add(&b, 7, 8, 9, 16684);
	lw_bench_summarize(&b, 16683, &s);
	CHECK(s.frames == 1 && s.over_budget == 1 && s.part[LW_BENCH_PASS].median == 16684 &&
	      s.part[LW_BENCH_PASS].p99 == 16684 && s.part[LW_BENCH_CORE].average == 7);
	lw_bench_free(&b);

	/* A pass exactly on the budget is not over it. */
	CHECK(lw_bench_init(&b, 1));
	add(&b, 1, 1, 1, 16683);
	lw_bench_summarize(&b, 16683, &s);
	CHECK(s.over_budget == 0);
	lw_bench_free(&b);

	/* None. */
	CHECK(lw_bench_init(&b, 3));
	lw_bench_summarize(&b, 16683, &s);
	CHECK(s.frames == 0 && s.part[LW_BENCH_PASS].worst == 0);
	lw_bench_free(&b);
}

static void test_report(void)
{
	struct lw_bench b;
	struct lw_bench_summary s;
	struct lw_bench_info info;
	char text[2048], small[64];

	CHECK(lw_bench_init(&b, 3));
	add(&b, 2104, 900, 120, 3300);
	add(&b, 2090, 910, 110, 3200);
	add(&b, 3120, 950, 130, 17000);
	lw_bench_summarize(&b, 16683, &s);
	memset(&info, 0, sizeof info);
	info.build = "0.1.0 (6cc438a400b2)";
	info.platform = "wii";
	info.core = "Gambatte v0.5.0-netlink b14881d";
	info.game = "Castlevania II.gb";
	info.game_bytes = 262144;
	info.game_crc32 = 0x0123abcdu;
	info.core_fps = 59.7275;
	info.refresh_hz = 59.94;
	info.frame_hashed = true;
	info.frame_hash = 0x8d352053735161cbull;
	info.frame_width = 160;
	info.frame_height = 144;
	info.mem1_free_kb = 16164;
	info.mem2_free_kb = 55001;
	info.code_data_kb = 1890;
	info.bss_kb = -1; /* unknown: no line */
	CHECK(lw_bench_report(&s, &info, text, sizeof text));
	CHECK(strstr(text, "build: 0.1.0 (6cc438a400b2)\n") != NULL);
	CHECK(strstr(text, "core: Gambatte v0.5.0-netlink b14881d\n") != NULL);
	CHECK(strstr(text, "game crc32: 0123abcd\n") != NULL);
	CHECK(strstr(text, "input: none\n") != NULL);
	CHECK(strstr(text, "frames: 3\n") != NULL);
	CHECK(strstr(text, "budget: 16.683 ms\n") != NULL);
	CHECK(strstr(text, "passes over budget: 1\n") != NULL);
	CHECK(strstr(text, "total: 0.023 s\n") != NULL); /* 23.5 ms */
	CHECK(strstr(text, "last frame: 8d352053735161cb 160x144\n") != NULL);
	CHECK(strstr(text, "mem1 free: 16164 KB\n") != NULL);
	CHECK(strstr(text, "program code and data: 1890 KB\n") != NULL);
	CHECK(strstr(text, "program bss") == NULL);
	CHECK(strstr(text, "pass         7.833     3.300    17.000    17.000\n") != NULL);
	CHECK(strstr(text, "core         2.438     2.104     3.120     3.120\n") != NULL);

	info.keys = "120:start";
	info.build = NULL;
	info.frame_hashed = false;
	CHECK(lw_bench_report(&s, &info, text, sizeof text));
	CHECK(strstr(text, "input: 120:start\n") != NULL && strstr(text, "build: unknown\n") != NULL &&
	      strstr(text, "last frame: none\n") != NULL);

	/* Too small: cut, still a string, and said so. */
	memset(small, 'x', sizeof small);
	CHECK(!lw_bench_report(&s, &info, small, sizeof small));
	CHECK(memchr(small, '\0', sizeof small) != NULL);
	CHECK(strncmp(small, "LuWii benchmark", 15) == 0);
	lw_bench_free(&b);
}

static void test_file_name(void)
{
	char out[160];

	CHECK(lw_bench_file_name("Gambatte", "Castlevania II - Belmont's Revenge (USA, Europe).gb", 1,
	                         out, sizeof out) &&
	      strcmp(out, "gambatte-Castlevania II - Belmont's Revenge (USA, Europe)-1.txt") == 0);
	CHECK(lw_bench_file_name("FCEUmm", "Akumajou Densetsu (Japan).nes", 12, out, sizeof out) &&
	      strcmp(out, "fceumm-Akumajou Densetsu (Japan)-12.txt") == 0);
	/* Characters a FAT card refuses, and no extension. */
	CHECK(lw_bench_file_name("Snes9x 2010", "a:b*c?\"d<e>f|g\\h", 3, out, sizeof out) &&
	      strcmp(out, "snes9x2010-a_b_c__d_e_f_g_h-3.txt") == 0);
	/* Nothing usable: placeholders. */
	CHECK(lw_bench_file_name("---", ".gb", 1, out, sizeof out) &&
	      strcmp(out, "core-.gb-1.txt") == 0);
	CHECK(lw_bench_file_name(NULL, ".", 1, out, sizeof out) && strcmp(out, "core-.-1.txt") == 0);
	CHECK(lw_bench_file_name("x", "", 1, out, sizeof out) && strcmp(out, "x-game-1.txt") == 0);
	CHECK(!lw_bench_file_name("gambatte", "a.gb", 1, out, 8));
}

static void test_keys(void)
{
	struct lw_bench_keys k;

	CHECK(lw_bench_keys_parse("120:start,300-420:right+b,500:a", &k) && k.n == 3);
	CHECK(lw_bench_keys_at(&k, 119) == 0);
	CHECK(lw_bench_keys_at(&k, 120) == BIT(START));
	CHECK(lw_bench_keys_at(&k, 120 + LW_BENCH_TAP_FRAMES - 1) == BIT(START));
	CHECK(lw_bench_keys_at(&k, 120 + LW_BENCH_TAP_FRAMES) == 0);
	CHECK(lw_bench_keys_at(&k, 300) == (BIT(RIGHT) | BIT(B)));
	CHECK(lw_bench_keys_at(&k, 420) == (BIT(RIGHT) | BIT(B)));
	CHECK(lw_bench_keys_at(&k, 421) == 0);
	CHECK(lw_bench_keys_at(&k, 502) == BIT(A));
	/* Overlapping presses add up. */
	CHECK(lw_bench_keys_parse("0-10:left,5:select+l2+r2+x+y+l+r+up+down", &k));
	CHECK(lw_bench_keys_at(&k, 5) == (BIT(LEFT) | BIT(SELECT) | BIT(L2) | BIT(R2) | BIT(X) |
	                                  BIT(Y) | BIT(L) | BIT(R) | BIT(UP) | BIT(DOWN)));
	CHECK(lw_bench_keys_parse("7-7:a", &k) && lw_bench_keys_at(&k, 7) == BIT(A) &&
	      lw_bench_keys_at(&k, 8) == 0);

	/* What the core reads: player 1's RetroPad, a button or the mask. */
	CHECK(lw_bench_keys_parse("10-20:start+b", &k));
	CHECK(lw_bench_keys_state(&k, 15, 0, RETRO_DEVICE_JOYPAD, RETRO_DEVICE_ID_JOYPAD_START) == 1);
	CHECK(lw_bench_keys_state(&k, 15, 0, RETRO_DEVICE_JOYPAD, RETRO_DEVICE_ID_JOYPAD_B) == 1);
	CHECK(lw_bench_keys_state(&k, 15, 0, RETRO_DEVICE_JOYPAD, RETRO_DEVICE_ID_JOYPAD_A) == 0);
	CHECK(lw_bench_keys_state(&k, 9, 0, RETRO_DEVICE_JOYPAD, RETRO_DEVICE_ID_JOYPAD_START) == 0);
	CHECK(lw_bench_keys_state(&k, 15, 0, RETRO_DEVICE_JOYPAD, RETRO_DEVICE_ID_JOYPAD_MASK) ==
	      (int16_t)(BIT(START) | BIT(B)));
	CHECK(lw_bench_keys_state(&k, 15, 1, RETRO_DEVICE_JOYPAD, RETRO_DEVICE_ID_JOYPAD_START) == 0);
	CHECK(lw_bench_keys_state(&k, 15, 0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_ID_JOYPAD_START) == 0);
	CHECK(lw_bench_keys_state(&k, 15, 0, RETRO_DEVICE_JOYPAD, 99) == 0);
	/* A subclass of the RetroPad is still the RetroPad. */
	CHECK(lw_bench_keys_state(&k, 15, 0, RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_JOYPAD, 1),
	                          RETRO_DEVICE_ID_JOYPAD_B) == 1);

	/* Refused. */
	CHECK(!lw_bench_keys_parse(NULL, &k));
	CHECK(!lw_bench_keys_parse("", &k));
	CHECK(!lw_bench_keys_parse("start", &k));       /* no frame */
	CHECK(!lw_bench_keys_parse("120start", &k));    /* no ':' */
	CHECK(!lw_bench_keys_parse("120:", &k));        /* no button */
	CHECK(!lw_bench_keys_parse("120:jump", &k));    /* unknown */
	CHECK(!lw_bench_keys_parse("120:a+", &k));      /* a trailing '+' */
	CHECK(!lw_bench_keys_parse("120:a,", &k));      /* a trailing comma */
	CHECK(!lw_bench_keys_parse("120:a,,1:b", &k));  /* an empty item */
	CHECK(!lw_bench_keys_parse("20-10:a", &k));     /* backwards */
	CHECK(!lw_bench_keys_parse("-10:a", &k));
	CHECK(!lw_bench_keys_parse("1-:a", &k));
	CHECK(!lw_bench_keys_parse("99999999999:a", &k)); /* too large */
	CHECK(!lw_bench_keys_parse("1:A", &k));         /* lower case only */
	{
		char spec[LW_BENCH_KEYS_MAX * 6 + 16] = "";
		size_t i;

		for (i = 0; i <= LW_BENCH_KEYS_MAX; i++)
			strcat(spec, i ? ",1:a" : "1:a");
		CHECK(!lw_bench_keys_parse(spec, &k)); /* one too many */
		spec[strlen(spec) - 4] = '\0';
		CHECK(lw_bench_keys_parse(spec, &k) && k.n == LW_BENCH_KEYS_MAX);
	}
}

int main(void)
{
	test_stats();
	test_report();
	test_file_name();
	test_keys();
	if (failures) {
		fprintf(stderr, "test_bench: %d failure(s)\n", failures);
		return 1;
	}
	printf("test_bench: all checks passed\n");
	return 0;
}
