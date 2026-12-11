/* Unit tests for lw_savestate_find (src/core/savestate.c, #16): a game's
 * save states read from its folder alone, for the game list's details,
 * and the slot lw_savestate_open starts on (the one Last state loads) the
 * same. Run by `make test`. The core's and the achievements' functions
 * savestate.c calls when saving and loading are stubs: only the folder is
 * read here. */
#define _POSIX_C_SOURCE 200809L
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <utime.h>

#include "core/cheevos.h"
#include "core/frontend.h"
#include "core/osd.h"
#include "core/savestate.h"

static int failures;

#define CHECK(cond)                                                          \
	do {                                                                 \
		if (!(cond)) {                                               \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
			        __LINE__, #cond);                            \
			failures++;                                          \
		}                                                            \
	} while (0)

/* Stubs: never called by what is tested. */
size_t lw_frontend_state_size(void) { return 0; }
bool lw_frontend_state_save(void *data, size_t size) { (void)data; (void)size; return false; }
bool lw_frontend_state_load(const void *data, size_t size) { (void)data; (void)size; return false; }
size_t lw_cheevos_progress_size(void) { return 0; }
bool lw_cheevos_progress_save(void *data, size_t size) { (void)data; (void)size; return false; }
void lw_cheevos_progress_load(const void *data, size_t size) { (void)data; (void)size; }
void lw_osd_push(enum lw_osd_kind kind, const char *heading, const char *text, const char *tail)
{
	(void)kind; (void)heading; (void)text; (void)tail;
}

static char dir[256];

/* dir/name, written, its time set to when. */
static void file_at(const char *name, time_t when)
{
	char path[512];
	struct utimbuf t = { when, when };
	FILE *f;

	snprintf(path, sizeof path, "%s/%s", dir, name);
	f = fopen(path, "wb");
	CHECK(f != NULL);
	if (f) {
		fputs("state", f);
		fclose(f);
	}
	CHECK(utime(path, &t) == 0);
}

/* What lw_savestate_open starts on, for the same game. */
static unsigned opened_on(const char *game)
{
	unsigned current;

	CHECK(lw_savestate_open(dir, 0, game, NULL));
	current = lw_savestate_current();
	lw_savestate_close();
	return current;
}

int main(void)
{
	char sub[512];
	unsigned newest = 99, found;

	snprintf(dir, sizeof dir, "/tmp/luwii-test-savestate-find-XXXXXX");
	if (!mkdtemp(dir)) {
		perror("mkdtemp");
		return 1;
	}

	/* No state: nothing, slot 1 to start on. */
	{
		time_t when = 7;

		CHECK(lw_savestate_find(dir, "sd:/luwii/roms/Game.zip", &newest, &when) == 0 &&
		      newest == 0 && when == 0);
	}
	CHECK(opened_on("sd:/luwii/roms/Game.zip") == 0);

	/* Slots 1, 3 and 5 at different times; the newest is slot 3's .tmp
	 * alone (a write stopped before its rename): found, and the one to
	 * start on. A folder named as a slot is no state; another game's
	 * states, and an 11th slot, are not this game's. Named after the zip
	 * (the game's file without its extension). */
	file_at("Game.state1", 1000);
	file_at("Game.state3.tmp", 3000);
	file_at("Game.state5", 2000);
	file_at("Game.state11", 9000);
	file_at("Other.state2", 9000);
	file_at("Game.state6.png", 9000);
	snprintf(sub, sizeof sub, "%s/Game.state7", dir);
	CHECK(mkdir(sub, 0777) == 0);
	{
		time_t when = 0;

		found = lw_savestate_find(dir, "sd:/luwii/roms/Game.zip", &newest, &when);
		CHECK(found == (1u << 0 | 1u << 2 | 1u << 4));
		CHECK(newest == 2 && when == 3000);
	}
	CHECK(opened_on("sd:/luwii/roms/Game.zip") == 2);
	/* The newest by time, not the highest slot: slot 5 made newer. */
	file_at("Game.state5", 4000);
	CHECK(lw_savestate_find(dir, "Game.zip", &newest, NULL) == 0x15u && newest == 4);
	CHECK(opened_on("Game.zip") == 4);
	/* A tie: the first slot of the newest time, as before. */
	file_at("Game.state1", 4000);
	CHECK(lw_savestate_find(dir, "Game.zip", &newest, NULL) == 0x15u && newest == 0);
	CHECK(opened_on("Game.zip") == 0);
	/* Both the file and its .tmp: one slot, the file's time. */
	file_at("Game.state3", 500);
	CHECK(lw_savestate_find(dir, "Game.zip", &newest, NULL) == 0x15u && newest == 0);
	/* Slot 10, the longest name. */
	file_at("Game.state10", 8000);
	CHECK(lw_savestate_find(dir, "Game.zip", &newest, NULL) == (0x15u | 1u << 9) && newest == 9);
	CHECK(opened_on("Game.zip") == 9);
	/* A folder that is not there: nothing. */
	CHECK(lw_savestate_find("/tmp/luwii-no-such-folder/x", "Game.zip", &newest, NULL) == 0 &&
	      newest == 0);

	{
		char cmd[600];

		snprintf(cmd, sizeof cmd, "rm -rf '%s'", dir);
		if (system(cmd) != 0)
			fprintf(stderr, "could not remove %s\n", dir);
	}
	if (failures) {
		fprintf(stderr, "test_savestate_find: %d failure(s)\n", failures);
		return 1;
	}
	printf("test_savestate_find: all checks passed\n");
	return 0;
}
