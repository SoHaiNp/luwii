/*
 * M0 spike: diagnostic "hello" for LuWii.
 *
 * Exercises the logging and debugging path the hub will use:
 *   - log lines with time, module and level, written to three sinks:
 *     screen, UART (OSREPORT in Dolphin) and a file on the SD card;
 *   - Dolphin vs. real Wii detection (/dev/dolphin);
 *   - free memory in the MEM1 and MEM2 arenas;
 *   - network: if_config and DNS lookup of retroachievements.org, timed.
 *
 * Exits by itself after AUTO_EXIT_SECONDS, or on HOME.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

#include <gccore.h>
#include <network.h>
#include <fat.h>
#include <wiiuse/wpad.h>
#include <ogc/libversion.h>
#include <ogc/lwp_watchdog.h>

#define AUTO_EXIT_SECONDS 20
#define LOG_DIR  "sd:/luwii"
#define LOG_PATH LOG_DIR "/m0-hello.log"
#define DNS_HOST "retroachievements.org"

static void *xfb = NULL;
static GXRModeObj *rmode = NULL;
static FILE *log_file = NULL;
static u64 t0;

static unsigned elapsed_ms(void)
{
	return (unsigned)ticks_to_millisecs(gettime() - t0);
}

/* One log line, "[   123 ms] [mod] I message", to all three sinks. */
static void logf_(const char *mod, char level, const char *fmt, ...)
{
	char msg[256];
	char line[320];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(msg, sizeof msg, fmt, ap);
	va_end(ap);
	snprintf(line, sizeof line, "[%6u ms] [%-4s] %c %s", elapsed_ms(), mod, level, msg);

	printf("%s\n", line);          /* screen (libogc console) */
	SYS_Report("%s\n", line);      /* UART: OSREPORT in Dolphin */
	if (log_file) {
		fprintf(log_file, "%s\n", line);
		fflush(log_file);
	}
}

#define LOGI(mod, ...) logf_(mod, 'I', __VA_ARGS__)
#define LOGW(mod, ...) logf_(mod, 'W', __VA_ARGS__)
#define LOGE(mod, ...) logf_(mod, 'E', __VA_ARGS__)

static int running_on_dolphin(void)
{
	s32 fd = IOS_Open("/dev/dolphin", IPC_OPEN_NONE);
	if (fd >= 0) {
		IOS_Close(fd);
		return 1;
	}
	return 0;
}

static void video_init(void)
{
	VIDEO_Init();
	rmode = VIDEO_GetPreferredMode(NULL);
	xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
	console_init(xfb, 20, 20, rmode->fbWidth, rmode->xfbHeight,
	             rmode->fbWidth * VI_DISPLAY_PIX_SZ);
	VIDEO_Configure(rmode);
	VIDEO_SetNextFramebuffer(xfb);
	VIDEO_SetBlack(false);
	VIDEO_Flush();
	VIDEO_WaitVSync();
	if (rmode->viTVMode & VI_NON_INTERLACE)
		VIDEO_WaitVSync();
	printf("\x1b[2;0H");
}

static void log_memory(void)
{
	u32 a1 = (u32)SYS_GetArena1Hi() - (u32)SYS_GetArena1Lo();
	u32 a2 = (u32)SYS_GetArena2Hi() - (u32)SYS_GetArena2Lo();
	LOGI("mem", "arena1 (MEM1) free: %u KB  [%p..%p]", a1 / 1024,
	     SYS_GetArena1Lo(), SYS_GetArena1Hi());
	LOGI("mem", "arena2 (MEM2) free: %u KB  [%p..%p]", a2 / 1024,
	     SYS_GetArena2Lo(), SYS_GetArena2Hi());
}

static void test_network(void)
{
	char ip[16] = {0};
	unsigned t;
	s32 ret;
	int attempt;

	t = elapsed_ms();
	ret = if_config(ip, NULL, NULL, true, 20);
	LOGI("net", "if_config ret=%d ip=%s (%u ms)", (int)ret, ip, elapsed_ms() - t);
	if (ret < 0) {
		LOGE("net", "network unavailable");
		return;
	}

	/* First lookup right after the network comes up: on real hardware this
	 * is the one that fails in RetroArch. Measure it; retry a few times. */
	for (attempt = 1; attempt <= 3; attempt++) {
		struct hostent *he;
		t = elapsed_ms();
		he = net_gethostbyname(DNS_HOST);
		if (he && he->h_addr_list && he->h_addr_list[0]) {
			struct in_addr a;
			memcpy(&a, he->h_addr_list[0], sizeof a);
			LOGI("dns", "attempt %d: %s -> %s (%u ms)", attempt, DNS_HOST,
			     inet_ntoa(a), elapsed_ms() - t);
			return;
		}
		LOGW("dns", "attempt %d: %s failed (%u ms)", attempt, DNS_HOST,
		     elapsed_ms() - t);
		usleep(500 * 1000);
	}
	LOGE("dns", "DNS failed after 3 attempts");
}

int main(int argc, char **argv)
{
	int i;

	t0 = gettime();
	video_init();
	WPAD_Init();
	SYS_STDIO_Report(false); /* stderr to the UART; stdout stays on screen */

	if (fatInitDefault()) {
		mkdir(LOG_DIR, 0777);
		log_file = fopen(LOG_PATH, "w");
	}

	LOGI("boot", "LuWii - spike M0 (libogc %d.%d.%d)",
	     _V_MAJOR_, _V_MINOR_, _V_PATCH_);
	LOGI("boot", "environment: %s", running_on_dolphin() ? "Dolphin" : "real Wii");
	LOGI("boot", "argc=%d argv[0]=%s", argc, argc > 0 && argv[0] ? argv[0] : "(none)");
	LOGI("sd", "SD: %s", log_file ? "ok, logging to " LOG_PATH : "unavailable");
	log_memory();
	test_network();
	log_memory();
	LOGI("boot", "done; exiting in %d s (or press HOME)", AUTO_EXIT_SECONDS);

	for (i = 0; i < AUTO_EXIT_SECONDS * 60; i++) {
		WPAD_ScanPads();
		if (WPAD_ButtonsDown(0) & WPAD_BUTTON_HOME)
			break;
		VIDEO_WaitVSync();
	}

	LOGI("boot", "exiting");
	if (log_file)
		fclose(log_file);
	return 0;
}
