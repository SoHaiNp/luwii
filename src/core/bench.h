/* The benchmark bench (#18): what a core costs per frame on the console.
 * The platform runs the game without waiting for the TV and times each
 * frame in parts; this module keeps the times, works out the statistics,
 * reads the button script and writes the report. Pure C, unit tested
 * (tests/unit/test_bench.c).
 *
 *   lw_bench_init(&b, frames)
 *   each frame: lw_bench_add(&b, us)       (LW_BENCH_PARTS times, in us)
 *   lw_bench_summarize(&b, budget_us, &sum)  (sorts the times: once, at the end)
 *   lw_bench_report(&sum, &info, text, size)
 *   lw_bench_free(&b)
 */
#ifndef LUWII_CORE_BENCH_H
#define LUWII_CORE_BENCH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The parts of a frame. The pass is the whole: the core, the picture and
 * the sound together, with what the platform does around them. */
enum lw_bench_part {
	LW_BENCH_CORE,    /* retro_run, without our picture and sound callbacks */
	LW_BENCH_PICTURE, /* the frame to the texture, drawn and copied for the TV */
	LW_BENCH_SOUND,   /* the samples copied into a ring, as in a game */
	LW_BENCH_PASS,
	LW_BENCH_PARTS
};

/* Most frames in one run: 10 minutes of a 60 Hz game. */
#define LW_BENCH_MAX_FRAMES 36000ul

struct lw_bench {
	uint32_t *us[LW_BENCH_PARTS]; /* one time per frame, in microseconds */
	size_t n, cap;
};

struct lw_bench_stats {
	uint32_t average, median, p99, worst; /* microseconds */
};

struct lw_bench_summary {
	struct lw_bench_stats part[LW_BENCH_PARTS];
	size_t frames;
	uint32_t budget_us;   /* a pass's time at the TV's refresh rate */
	size_t over_budget;   /* passes longer than budget_us */
	uint64_t total_us;    /* every pass added up */
};

/* What the report says beside the numbers. Strings may be NULL ("unknown"). */
struct lw_bench_info {
	const char *build;        /* LuWii's version and commit */
	const char *platform;     /* "wii" */
	const char *core;         /* "Gambatte v0.5.0-netlink b14881d" */
	const char *game;         /* the file's name */
	size_t game_bytes;
	uint32_t game_crc32;      /* of the game's bytes, as the core gets them */
	const char *keys;         /* the button script, or NULL for none */
	double core_fps;
	double refresh_hz;
	bool frame_hashed;
	uint64_t frame_hash;      /* the last frame's (core/frame_hash.h) */
	unsigned frame_width, frame_height;
	long mem1_free_kb, mem2_free_kb; /* with the game loaded; < 0: unknown */
	long code_data_kb, bss_kb;       /* the program in memory; < 0: unknown */
};

/* false: no memory for frames (at most LW_BENCH_MAX_FRAMES, at least 1). */
bool lw_bench_init(struct lw_bench *b, size_t frames);
void lw_bench_free(struct lw_bench *b);
/* One frame's times; ignored past the frames given to lw_bench_init. */
void lw_bench_add(struct lw_bench *b, const uint32_t us[LW_BENCH_PARTS]);
/* Statistics over the frames added. Sorts each part's times (the frames'
 * order is lost): call once, after the last frame. */
void lw_bench_summarize(struct lw_bench *b, uint32_t budget_us, struct lw_bench_summary *out);

/* The report, a text file (core/bench.c gives its shape). Cut short (still
 * NUL-terminated) if out is too small: returns false then. */
bool lw_bench_report(const struct lw_bench_summary *s, const struct lw_bench_info *info,
                     char *out, size_t size);

/* The report's file name, "<core>-<game>-<n>.txt": the core's name in
 * lower case, letters and digits only ("gambatte"); the game's file name
 * (for a game in a zip, the one inside it) without its extension, with the characters a FAT card refuses (and
 * control characters) as '_'. false if out is too small. */
bool lw_bench_file_name(const char *core, const char *game, unsigned n, char *out, size_t size);

/* The button script: presses at fixed frames, so runs repeat exactly.
 * Comma-separated items "FRAME:BUTTONS" (held LW_BENCH_TAP_FRAMES frames)
 * or "FIRST-LAST:BUTTONS" (held from FIRST to LAST, both included), frames
 * counted from 0; BUTTONS joined by '+': up, down, left, right, a, b, x, y,
 * l, r, l2, r2, start, select. E.g. "120:start,300-420:right+b". */
#define LW_BENCH_TAP_FRAMES 6
#define LW_BENCH_KEYS_MAX 64
struct lw_bench_keys {
	struct {
		unsigned long first, last;
		unsigned buttons; /* bit n: RETRO_DEVICE_ID_JOYPAD_n */
	} press[LW_BENCH_KEYS_MAX];
	size_t n;
};

bool lw_bench_keys_parse(const char *spec, struct lw_bench_keys *out);
/* The buttons held at this frame (bit n: RETRO_DEVICE_ID_JOYPAD_n). */
unsigned lw_bench_keys_at(const struct lw_bench_keys *k, unsigned long frame);
/* The core's input_state for the script: player 1's RetroPad only, one
 * button or (RETRO_DEVICE_ID_JOYPAD_MASK) all of them; 0 for the rest. */
int16_t lw_bench_keys_state(const struct lw_bench_keys *k, unsigned long frame, unsigned port,
                            unsigned device, unsigned id);

#endif
