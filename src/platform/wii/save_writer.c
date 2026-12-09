/* The battery save's writer (#30): a thread below the main thread, so that
 * the game never waits for the card (a real card at times takes ~130 ms per
 * sync, #73; a save write syncs three times, see core/save_file.h). Save
 * states (#103) are written by it too, so that the HOME menu keeps reading
 * the controllers (a Wii Remote's reports queue up meanwhile) and drawing.
 *
 * One slot per kind of save (core/battery.h's slots), its buffer made at
 * start (the game's frames never allocate): the main thread copies the
 * bytes into a free slot and wakes the writer; the writer takes the slot,
 * writes it with lw_save_file_write outside the lock, and frees it. A slot
 * still being written refuses a new write, which core/battery tries again a
 * second later.
 *
 * Without the thread (it could not start, or the log has no lock for a
 * second thread), lw_wii_save_write writes at once, on the main thread.
 */
/* usleep with -std=c99 (newlib). */
#define _DEFAULT_SOURCE
#include "platform/wii/wii.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

#include <gccore.h>
#include <ogc/cond.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/mutex.h>

#include "core/battery.h"
#include "core/save_file.h"

#define MOD "save"
#define WRITER_PRIORITY 40 /* as the log's: below the main thread (64) and the network (48) */
#define WRITER_NO_TIMESLICE 0x80
#define WRITER_STACK (32 * 1024)
#define LOG_SLOW_MS 50 /* a write this slow is logged */

enum slot_state { SLOT_FREE, SLOT_PENDING, SLOT_WRITING };

static struct {
	enum slot_state state;
	unsigned char *buf;
	size_t capacity, size;
	char path[LW_SAVE_PATH_MAX];
	bool remove;          /* delete path instead of writing it */
	unsigned failures;
} slots[LW_WII_SAVE_SLOTS];

static mutex_t lock;
static cond_t wake;
static lwp_t writer;
static bool started, quit;
static unsigned failures;
static u64 card_ticks;    /* time spent writing, since lw_wii_save_take_card_us */
static unsigned slow_ms;  /* --test-slow-card: each write takes this much longer */

static bool write_now(unsigned k)
{
	u64 began = gettime();
	bool ok;
	unsigned ms;

	if (slow_ms)
		usleep(slow_ms * 1000);
	if (slots[k].remove) {
		struct stat st;

		char tmp[LW_SAVE_PATH_MAX + 4];

		/* A .tmp left by a write that stopped goes too: save_file.c would
		 * put it back in place. */
		snprintf(tmp, sizeof tmp, "%s.tmp", slots[k].path);
		if (stat(tmp, &st) == 0)
			(void)remove(tmp);
		ok = stat(slots[k].path, &st) != 0 || remove(slots[k].path) == 0;
		if (!ok)
			LW_LOGE(MOD, "cannot delete %s", slots[k].path);
		else
			LW_LOGD(MOD, "%s deleted (or not there)", slots[k].path);
		if (started)
			LWP_MutexLock(lock);
		card_ticks += gettime() - began;
		if (!ok) {
			if (k < LW_BATTERY_KINDS)
				failures++; /* the battery's io: not a save state's */
			slots[k].failures++;
		}
		if (started)
			LWP_MutexUnlock(lock);
		return ok;
	}
	ok = lw_save_file_write(slots[k].path, slots[k].buf, slots[k].size);
	ms = (unsigned)ticks_to_millisecs(gettime() - began);
	if (ok)
		LW_LOGI(MOD, "wrote %s (%lu bytes) in %u ms%s", slots[k].path,
		        (unsigned long)slots[k].size, ms, started ? ", on the save writer thread" : "");
	else if (ms >= LOG_SLOW_MS)
		LW_LOGI(MOD, "the failed write of %s took %u ms", slots[k].path, ms);
	if (started)
		LWP_MutexLock(lock);
	card_ticks += gettime() - began;
	if (!ok) {
		failures++;
		slots[k].failures++;
	}
	if (started)
		LWP_MutexUnlock(lock);
	return ok;
}

static void *writer_main(void *arg)
{
	(void)arg;
	LWP_MutexLock(lock);
	for (;;) {
		unsigned k;

		/* The lowest slot first: a state's old picture is deleted before
		 * the state is written (wii.h). */
		for (k = 0; k < LW_WII_SAVE_SLOTS && slots[k].state != SLOT_PENDING; k++)
			;
		if (k == LW_WII_SAVE_SLOTS) {
			if (quit)
				break;
			LWP_CondWait(wake, lock);
			continue;
		}
		slots[k].state = SLOT_WRITING;
		LWP_MutexUnlock(lock);
		write_now(k);
		LWP_MutexLock(lock);
		slots[k].state = SLOT_FREE;
	}
	LWP_MutexUnlock(lock);
	return NULL;
}

bool lw_wii_save_writer_start(const size_t sizes[LW_BATTERY_KINDS], bool thread)
{
	unsigned k;

	quit = false;
	failures = 0;
	card_ticks = 0;
	for (k = 0; k < LW_BATTERY_KINDS; k++) {
		if (!sizes[k] || slots[k].capacity >= sizes[k])
			continue;
		free(slots[k].buf);
		slots[k].buf = malloc(sizes[k]);
		slots[k].capacity = slots[k].buf ? sizes[k] : 0;
		/* else made at the first write, logged if that fails too */
	}
	if (!thread) {
		LW_LOGW(MOD, "the save writer is off (--test-save-no-thread): the game waits for the "
		             "card when it saves");
		return false;
	}
	if (!lw_log_has_lock()) {
		LW_LOGW(MOD, "no log lock for a second thread: the game will wait for the card when it "
		             "saves");
		return false;
	}
	if (LWP_MutexInit(&lock, false) < 0)
		goto fail;
	if (LWP_CondInit(&wake) < 0) {
		LWP_MutexDestroy(lock);
		goto fail;
	}
	if (LWP_CreateThread(&writer, writer_main, NULL, NULL, WRITER_STACK,
	                     WRITER_PRIORITY | WRITER_NO_TIMESLICE) < 0) {
		LWP_CondDestroy(wake);
		LWP_MutexDestroy(lock);
		goto fail;
	}
	lw_wii_crash_thread(writer, "save writer");
	started = true;
	return true;
fail:
	LW_LOGW(MOD, "the save writer could not start: the game will wait for the card when it saves");
	return false;
}

bool lw_wii_save_write(void *user, unsigned slot, const char *path, const void *data,
                       size_t size)
{
	bool ok = false;

	(void)user;
	if (slot >= LW_WII_SAVE_SLOTS || strlen(path) >= sizeof slots[slot].path) {
		/* Never happens (core/battery checks): counted as a failed write. */
		LW_LOGE(MOD, "cannot write %s: slot %u, or the path is too long", path, slot);
		if (started)
			LWP_MutexLock(lock);
		failures++;
		if (started)
			LWP_MutexUnlock(lock);
		return true;
	}
	if (started)
		LWP_MutexLock(lock);
	if (slots[slot].state == SLOT_FREE && !data) {
		strcpy(slots[slot].path, path);
		slots[slot].remove = true;
		slots[slot].state = SLOT_PENDING;
		ok = true;
	} else if (slots[slot].state == SLOT_FREE) {
		slots[slot].remove = false;
		if (size > slots[slot].capacity) {
			unsigned char *buf = realloc(slots[slot].buf, size);

			if (buf) {
				slots[slot].buf = buf;
				slots[slot].capacity = size;
			}
		}
		if (size <= slots[slot].capacity) {
			memcpy(slots[slot].buf, data, size);
			slots[slot].size = size;
			strcpy(slots[slot].path, path);
			slots[slot].state = SLOT_PENDING;
			ok = true;
		} else {
			LW_LOGE(MOD, "out of memory to write %s (%lu bytes)", path, (unsigned long)size);
			if (slot < LW_BATTERY_KINDS)
				failures++;
			slots[slot].failures++;
			ok = true; /* counted as a failed write: tried again later */
		}
	}
	if (started) {
		if (slots[slot].state == SLOT_PENDING)
			LWP_CondSignal(wake);
		LWP_MutexUnlock(lock);
	} else if (slots[slot].state == SLOT_PENDING) {
		write_now(slot);
		slots[slot].state = SLOT_FREE;
	}
	return ok;
}

unsigned lw_wii_save_failures(void *user)
{
	unsigned n;

	(void)user;
	if (started)
		LWP_MutexLock(lock);
	n = failures;
	if (started)
		LWP_MutexUnlock(lock);
	return n;
}

bool lw_wii_save_writer_idle(void)
{
	bool idle = true;
	unsigned k;

	if (!started)
		return true;
	LWP_MutexLock(lock);
	for (k = 0; k < LW_WII_SAVE_SLOTS; k++)
		idle = idle && slots[k].state == SLOT_FREE;
	LWP_MutexUnlock(lock);
	return idle;
}

bool lw_wii_save_slot_idle(unsigned slot)
{
	bool idle;

	if (!started || slot >= LW_WII_SAVE_SLOTS)
		return true;
	LWP_MutexLock(lock);
	idle = slots[slot].state == SLOT_FREE;
	LWP_MutexUnlock(lock);
	return idle;
}

unsigned lw_wii_save_slot_failures(unsigned slot)
{
	unsigned n;

	if (slot >= LW_WII_SAVE_SLOTS)
		return 0;
	if (started)
		LWP_MutexLock(lock);
	n = slots[slot].failures;
	if (started)
		LWP_MutexUnlock(lock);
	return n;
}

bool lw_wii_save_writer_stop(void)
{
	unsigned k;

	if (started) {
		if (!lw_wii_save_writer_idle())
			return false; /* stuck in the card: the thread and its buffers are left */
		LWP_MutexLock(lock);
		quit = true;
		LWP_CondSignal(wake);
		LWP_MutexUnlock(lock);
		LWP_JoinThread(writer, NULL);
		LWP_CondDestroy(wake);
		LWP_MutexDestroy(lock);
		started = false;
	}
	for (k = 0; k < LW_WII_SAVE_SLOTS; k++) {
		free(slots[k].buf);
		memset(&slots[k], 0, sizeof slots[k]);
	}
	return true;
}

uint32_t lw_wii_save_take_card_us(void)
{
	u64 ticks;

	if (started)
		LWP_MutexLock(lock);
	ticks = card_ticks;
	card_ticks = 0;
	if (started)
		LWP_MutexUnlock(lock);
	return (uint32_t)ticks_to_microsecs(ticks);
}

void lw_wii_save_test_slow(unsigned ms)
{
	slow_ms = ms;
}
