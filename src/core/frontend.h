/* Minimal libretro frontend: drives the cores linked statically into the
 * same binary (every core that may share one program, #115; their
 * names prefixed at build, core/cores.h; see docs/architecture.md). Every
 * core is initialized at the start and stays so until the end; a game goes
 * to the core that takes its extension, and only one game is loaded at a
 * time.
 *
 * Platform independent: no libogc or SDL here. A platform backend fills in
 * struct lw_platform and receives video, audio and input requests through it.
 *
 * libretro callbacks carry no user pointer, so the frontend is a singleton;
 * only the main thread calls the cores, so the one being called is known
 * and the environment answers it.
 *
 * Lifecycle (main thread only):
 *
 *   lw_frontend_init(platform, config)    every core: declare options, apply
 *                                         overrides, retro_init
 *   lw_frontend_load(path, file, data, n) the game's core: retro_load_game
 *   lw_frontend_run_frame()               one retro_run, repeatedly
 *   lw_frontend_reset()                   retro_reset (the HOME menu's Reset)
 *   lw_frontend_state_save/load(...)      retro_serialize, retro_unserialize
 *   lw_frontend_unload()                  retro_unload_game
 *   lw_frontend_deinit()                  every core: retro_deinit
 *
 * init and load may allocate and log; run_frame does neither on its own
 * (whatever the core and the platform callbacks do is up to them).
 */
#ifndef LUWII_CORE_FRONTEND_H
#define LUWII_CORE_FRONTEND_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum lw_pixel_format {
	LW_PIXEL_0RGB1555, /* libretro's default until the core asks otherwise */
	LW_PIXEL_XRGB8888,
	LW_PIXEL_RGB565
};

struct lw_platform {
	void *user;
	/* One frame. pixels == NULL means "same frame as last time" (the core
	 * duplicates it). pitch is in bytes. */
	void (*video)(void *user, const void *pixels, unsigned width, unsigned height,
	              size_t pitch, enum lw_pixel_format format);
	/* Interleaved stereo frames (L, R, L, R...). Returns frames consumed. */
	size_t (*audio)(void *user, const int16_t *frames, size_t count);
	void (*input_poll)(void *user);
	int16_t (*input_state)(void *user, unsigned port, unsigned device,
	                       unsigned index, unsigned id);
};

/* A core option set by the frontend instead of its default. */
struct lw_option_setting {
	const char *key;
	const char *value;
};

/* The frontend keeps the pointers in this struct (not copies): the strings
 * must stay valid until lw_frontend_deinit. */
struct lw_frontend_config {
	const char *system_dir; /* BIOS and similar files; NULL = none */
	const char *save_dir;   /* NULL = none */
	/* true: each core gets save_dir/<system>/<id> (the Wii's
	 * luwii/saves/gb/gambatte, #109); false: save_dir itself. */
	bool save_dir_per_core;
	/* Applied before retro_init. An unknown key, or a value the core does
	 * not list for that key, makes lw_frontend_init fail: a typo must not
	 * silently fall back to the default. */
	const struct lw_option_setting *options;
	size_t option_count;
};

struct lw_av_info {
	unsigned base_width, base_height;
	unsigned max_width, max_height;
	float aspect_ratio;
	double fps;
	double sample_rate;
};

struct lw_core_info {
	const char *id;         /* the folder under cores/: "gambatte" */
	const char *system;     /* the console: "gb" (cores/<core>.mk's CORE_SYSTEM) */
	const char *console;    /* its name on screen: "Game Boy" (CORE_CONSOLE) */
	const char *console_subtitle; /* "Game Boy and Game Boy Color" */
	bool adopts_old_saves;  /* v0.1.0's saves are its (CORE_ADOPTS_OLD_SAVES) */
	const char *name;       /* e.g. "Gambatte" */
	const char *version;    /* e.g. "v0.5.0 b14881d" */
	const char *extensions; /* e.g. "gb|gbc|dmg" */
	bool need_fullpath;     /* true: load() needs a path, data may be NULL */
};

/* All functions log the reason when they return false. */
bool lw_frontend_init(const struct lw_platform *platform,
                      const struct lw_frontend_config *config);
/* The cores linked in, in their order (core/cores.h); any time. */
size_t lw_frontend_core_count(void);
void lw_frontend_core_info_of(size_t index, struct lw_core_info *out);
/* The current core: the loaded game's (or the last game's); before any
 * game, the first. */
void lw_frontend_core_info(struct lw_core_info *out);
/* Every core's extensions, "gb|gbc|dmg|nes|..." (after init): what the
 * program can play. */
const char *lw_frontend_extensions(void);
/* The core that takes a file of this name (its extension; for a game in a
 * zip, give the file's name inside), or -1; any time. */
int lw_frontend_core_for(const char *name);
/* The game goes to the core that takes its extension (archive_file's for a
 * zipped game; with a single core, to that core whatever its name).
 * path: the game's file (for a game in a zip, the zip), or NULL if the core
 * does not need it; archive_file: the game's name inside the zip, NULL for
 * a loose game. data is copied by the core or must stay valid until
 * unload, as the core requires. A core that takes its games in memory
 * through RETRO_ENVIRONMENT_SET_CONTENT_INFO_OVERRIDE (FCEUmm) gets them so,
 * and their names through GET_GAME_INFO_EXT (#107). */
bool lw_frontend_load(const char *path, const char *archive_file, const void *data, size_t size);
/* Valid after a successful load; the core may change it while running. */
void lw_frontend_av_info(struct lw_av_info *out);
/* The pixel format the core asked for. Cores set it while loading, so after
 * a successful load it is known before the first frame. */
enum lw_pixel_format lw_frontend_pixel_format(void);
void lw_frontend_run_frame(void);
/* The game restarts, as the console's reset button would: the battery save
 * and the cartridge's clock kept (Gambatte's own reset zeroes the clock). */
void lw_frontend_reset(void);
/* Save states (#103): the size of the core's state now (0: the core cannot
 * save one, or no game), and the state itself, written into or read from
 * exactly that many bytes (some cores refuse any other size). false
 * (logged) if the core cannot, or refuses it. */
size_t lw_frontend_state_size(void);
bool lw_frontend_state_save(void *data, size_t size);
bool lw_frontend_state_load(const void *data, size_t size);
/* Core memory (RETRO_MEMORY_SAVE_RAM, RETRO_MEMORY_SYSTEM_RAM, ...), for
 * rcheevos. NULL with *size 0 if the core does not expose it. */
void *lw_frontend_memory(unsigned id, size_t *size);
/* The memory map the core declared (RETRO_ENVIRONMENT_SET_MEMORY_MAPS), or
 * NULL. The descriptors' pointers belong to the core. */
struct retro_memory_map;
const struct retro_memory_map *lw_frontend_memory_map(void);
/* true if the core said it supports achievements (SET_SUPPORT_ACHIEVEMENTS). */
bool lw_frontend_core_supports_achievements(void);
/* For tests: from now on, answer neither SET_CONTENT_INFO_OVERRIDE nor
 * GET_GAME_INFO_EXT, as before #107 (the negative control of the zipped
 * NES game). Call before lw_frontend_init. */
void lw_frontend_test_no_game_info_ext(void);
void lw_frontend_unload(void);
void lw_frontend_deinit(void);

#endif
