#include "core/frontend.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "core/log.h"
#include "libretro/libretro.h"

#define MOD "fe"
#define MOD_CORE "core"
#define MAX_MEMORY_DESCRIPTORS 64

/* One core option, as declared with RETRO_ENVIRONMENT_SET_VARIABLES
 * ("Description; default|other|..."). */
struct option {
	const char *key;
	const char *values; /* '\0'-separated list, ended by an empty string */
	const char *value;  /* current value: points into values */
};

static struct {
	bool initialized;
	bool loaded;
	struct lw_platform platform;
	struct lw_frontend_config config;
	enum lw_pixel_format pixel_format;
	struct retro_system_av_info av;
	bool supports_achievements;
	struct option *options;
	size_t option_count;
	char *option_strings; /* one allocation holding every key and value */
	bool options_failed;  /* SET_VARIABLES could not be stored */
	unsigned char unknown_logged[128]; /* environment commands logged once */
	/* The core's memory map (SET_MEMORY_MAPS), copied: the core may free
	 * its array after the call. */
	struct retro_memory_descriptor descriptors[MAX_MEMORY_DESCRIPTORS];
	struct retro_memory_map memory_map;
} fe;

/* ---- options ---------------------------------------------------------- */

static void free_options(void)
{
	free(fe.options);
	free(fe.option_strings);
	fe.options = NULL;
	fe.option_strings = NULL;
	fe.option_count = 0;
}

/* Copies the declared options: the core may free its array right after the
 * call (Gambatte does). */
static bool set_variables(const struct retro_variable *vars)
{
	size_t count = 0, bytes = 0, i;
	char *p;

	free_options();
	for (i = 0; vars[i].key; i++) {
		count++;
		bytes += strlen(vars[i].key) + 1;
		/* +1: the empty string that ends the list */
		bytes += (vars[i].value ? strlen(vars[i].value) : 0) + 2;
	}
	if (count == 0)
		return true;

	fe.options = calloc(count, sizeof *fe.options);
	fe.option_strings = malloc(bytes);
	if (!fe.options || !fe.option_strings) {
		LW_LOGE(MOD, "out of memory storing %u core options", (unsigned)count);
		free_options();
		fe.options_failed = true;
		return false;
	}

	p = fe.option_strings;
	for (i = 0; i < count; i++) {
		struct option *opt = &fe.options[fe.option_count];
		const char *list = vars[i].value ? strstr(vars[i].value, "; ") : NULL;
		size_t len;

		if (!list || list[2] == '\0') {
			LW_LOGW(MOD, "core option %s has no values, ignored", vars[i].key);
			continue;
		}
		list += 2;

		len = strlen(vars[i].key) + 1;
		memcpy(p, vars[i].key, len);
		opt->key = p;
		p += len;

		len = strlen(list) + 1;
		memcpy(p, list, len);
		opt->values = p;
		for (; *p; p++)
			if (*p == '|')
				*p = '\0';
		p++;       /* past the '\0' that ended the copy */
		*p++ = '\0'; /* empty string: end of the list */

		opt->value = opt->values; /* the first value is the default */
		fe.option_count++;
	}
	LW_LOGI(MOD, "core declared %u options", (unsigned)fe.option_count);
	return true;
}

static struct option *find_option(const char *key)
{
	size_t i;

	for (i = 0; i < fe.option_count; i++)
		if (strcmp(fe.options[i].key, key) == 0)
			return &fe.options[i];
	return NULL;
}

static bool apply_option_settings(void)
{
	size_t i;
	bool ok = true;

	if (fe.options_failed)
		return false;
	for (i = 0; i < fe.config.option_count; i++) {
		const struct lw_option_setting *set = &fe.config.options[i];
		struct option *opt = find_option(set->key);
		const char *v;

		if (!opt) {
			LW_LOGE(MOD, "unknown core option %s", set->key);
			ok = false;
			continue;
		}
		for (v = opt->values; *v; v += strlen(v) + 1)
			if (strcmp(v, set->value) == 0)
				break;
		if (!*v) {
			LW_LOGE(MOD, "core option %s has no value \"%s\"", set->key, set->value);
			ok = false;
			continue;
		}
		opt->value = v;
		LW_LOGI(MOD, "option %s = %s", opt->key, opt->value);
	}
	return ok;
}

/* ---- callbacks from the core ------------------------------------------ */

static void RETRO_CALLCONV core_log(enum retro_log_level level, const char *fmt, ...)
{
	va_list ap;
	char l;

	switch (level) {
	case RETRO_LOG_DEBUG:
		l = 'D';
		break;
	case RETRO_LOG_INFO:
		l = 'I';
		break;
	case RETRO_LOG_WARN:
		l = 'W';
		break;
	default:
		l = 'E';
		break;
	}
	va_start(ap, fmt);
	lw_vlog(MOD_CORE, l, fmt, ap);
	va_end(ap);
}

/* libretro: answer true even without a directory, with NULL. */
static bool get_directory(const char *dir, void *data)
{
	*(const char **)data = dir;
	return true;
}

static bool RETRO_CALLCONV environment(unsigned cmd, void *data)
{
	switch (cmd) {
	case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
		((struct retro_log_callback *)data)->log = core_log;
		return true;

	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
		switch (*(const enum retro_pixel_format *)data) {
		case RETRO_PIXEL_FORMAT_0RGB1555:
			fe.pixel_format = LW_PIXEL_0RGB1555;
			return true;
		case RETRO_PIXEL_FORMAT_XRGB8888:
			fe.pixel_format = LW_PIXEL_XRGB8888;
			return true;
		case RETRO_PIXEL_FORMAT_RGB565:
			fe.pixel_format = LW_PIXEL_RGB565;
			return true;
		default:
			return false;
		}

	/* Options: we only speak the original interface (SET_VARIABLES).
	 * Answering "unsupported" to GET_CORE_OPTIONS_VERSION makes cores
	 * fall back to it. */
	case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
		return false;
	case RETRO_ENVIRONMENT_SET_VARIABLES:
		return set_variables((const struct retro_variable *)data);
	case RETRO_ENVIRONMENT_GET_VARIABLE: {
		struct retro_variable *var = data;
		struct option *opt = var->key ? find_option(var->key) : NULL;

		var->value = opt ? opt->value : NULL;
		return opt != NULL;
	}
	case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
		/* Options only change before retro_init, for now. */
		*(bool *)data = false;
		return true;
	case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY:
		return true; /* no options menu to hide anything from */

	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
		return get_directory(fe.config.system_dir, data);
	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
		return get_directory(fe.config.save_dir, data);

	case RETRO_ENVIRONMENT_GET_CAN_DUPE:
		*(bool *)data = true;
		return true;

	case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
		fe.av = *(const struct retro_system_av_info *)data;
		return true;
	case RETRO_ENVIRONMENT_SET_GEOMETRY: {
		/* max_width/max_height are ignored by definition: the core may
		 * leave them 0, and platforms size their buffers from them. */
		const struct retro_game_geometry *g = data;

		fe.av.geometry.base_width = g->base_width;
		fe.av.geometry.base_height = g->base_height;
		fe.av.geometry.aspect_ratio = g->aspect_ratio;
		return true;
	}

	case RETRO_ENVIRONMENT_SET_MESSAGE:
		LW_LOGI(MOD_CORE, "message: %s", ((const struct retro_message *)data)->msg);
		return true;

	case RETRO_ENVIRONMENT_SET_SUPPORT_ACHIEVEMENTS:
		fe.supports_achievements = *(const bool *)data;
		return true;

	/* Accepted and ignored: hints that need no answer yet. */
	case RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL:
	case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
	case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
		return true;

	/* Kept for rcheevos: how the core's memory maps onto the system's
	 * address space. */
	case RETRO_ENVIRONMENT_SET_MEMORY_MAPS: {
		const struct retro_memory_map *map = data;
		unsigned n = map->num_descriptors;

		if (n > MAX_MEMORY_DESCRIPTORS) {
			LW_LOGW(MOD, "memory map: %u descriptors, keeping the first %d", n,
			        MAX_MEMORY_DESCRIPTORS);
			n = MAX_MEMORY_DESCRIPTORS;
		}
		memcpy(fe.descriptors, map->descriptors, n * sizeof *fe.descriptors);
		fe.memory_map.descriptors = fe.descriptors;
		fe.memory_map.num_descriptors = n;
		LW_LOGD(MOD, "memory map: %u descriptors", n);
		return true;
	}

	/* Not supported. The core falls back on its own: per-button input
	 * queries, no rumble, plain stdio, no fast-forward override,
	 * SET_MESSAGE instead of SET_MESSAGE_EXT, English. */
	case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
	case RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE:
	case RETRO_ENVIRONMENT_GET_VFS_INTERFACE:
	case RETRO_ENVIRONMENT_SET_FASTFORWARDING_OVERRIDE:
	case RETRO_ENVIRONMENT_GET_MESSAGE_INTERFACE_VERSION:
	case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_UPDATE_DISPLAY_CALLBACK:
	case RETRO_ENVIRONMENT_SET_VARIABLE:
	case RETRO_ENVIRONMENT_GET_LANGUAGE:
		LW_LOGD(MOD, "environment command %u: not supported, the core falls back", cmd);
		return false;

	default: {
		unsigned base = cmd & 0xFFFF; /* without the EXPERIMENTAL/PRIVATE flags */

		if (base < sizeof fe.unknown_logged && !fe.unknown_logged[base]) {
			fe.unknown_logged[base] = 1;
			LW_LOGW(MOD, "unsupported environment command %u", cmd);
		}
		return false;
	}
	}
}

static void RETRO_CALLCONV video_refresh(const void *data, unsigned width,
                                         unsigned height, size_t pitch)
{
	if (fe.platform.video)
		fe.platform.video(fe.platform.user, data, width, height, pitch, fe.pixel_format);
}

static size_t RETRO_CALLCONV audio_sample_batch(const int16_t *data, size_t frames)
{
	return fe.platform.audio ? fe.platform.audio(fe.platform.user, data, frames) : frames;
}

static void RETRO_CALLCONV audio_sample(int16_t left, int16_t right)
{
	int16_t frame[2];

	frame[0] = left;
	frame[1] = right;
	audio_sample_batch(frame, 1);
}

static void RETRO_CALLCONV input_poll(void)
{
	if (fe.platform.input_poll)
		fe.platform.input_poll(fe.platform.user);
}

static int16_t RETRO_CALLCONV input_state(unsigned port, unsigned device,
                                          unsigned index, unsigned id)
{
	return fe.platform.input_state
	           ? fe.platform.input_state(fe.platform.user, port, device, index, id)
	           : 0;
}

/* ---- lifecycle -------------------------------------------------------- */

bool lw_frontend_init(const struct lw_platform *platform,
                      const struct lw_frontend_config *config)
{
	static const struct lw_frontend_config no_config;
	struct lw_core_info info;

	if (fe.initialized) {
		LW_LOGE(MOD, "already initialized");
		return false;
	}
	if (retro_api_version() != RETRO_API_VERSION) {
		LW_LOGE(MOD, "core API version %u, frontend expects %u",
		        retro_api_version(), (unsigned)RETRO_API_VERSION);
		return false;
	}

	memset(&fe, 0, sizeof fe);
	fe.platform = *platform;
	fe.config = config ? *config : no_config;
	fe.pixel_format = LW_PIXEL_0RGB1555;

	lw_frontend_core_info(&info);
	LW_LOGI(MOD, "core %s %s", info.name, info.version);

	/* Cores declare their options here. */
	retro_set_environment(environment);
	if (!apply_option_settings()) {
		free_options();
		return false;
	}
	retro_set_video_refresh(video_refresh);
	retro_set_audio_sample(audio_sample);
	retro_set_audio_sample_batch(audio_sample_batch);
	retro_set_input_poll(input_poll);
	retro_set_input_state(input_state);
	retro_init();
	fe.initialized = true;
	return true;
}

void lw_frontend_core_info(struct lw_core_info *out)
{
	struct retro_system_info info;

	memset(&info, 0, sizeof info);
	retro_get_system_info(&info);
	out->name = info.library_name ? info.library_name : "?";
	out->version = info.library_version ? info.library_version : "?";
	out->extensions = info.valid_extensions ? info.valid_extensions : "";
	out->need_fullpath = info.need_fullpath;
}

bool lw_frontend_load(const char *path, const void *data, size_t size)
{
	struct retro_game_info game;
	struct lw_core_info info;

	if (!fe.initialized || fe.loaded) {
		LW_LOGE(MOD, fe.loaded ? "content already loaded" : "not initialized");
		return false;
	}
	lw_frontend_core_info(&info);
	if (info.need_fullpath && !path) {
		LW_LOGE(MOD, "core needs a file path");
		return false;
	}
	if (!info.need_fullpath && !data) {
		LW_LOGE(MOD, "core needs the content in memory");
		return false;
	}

	memset(&game, 0, sizeof game);
	game.path = path;
	game.data = data;
	game.size = size;
	if (!retro_load_game(&game)) {
		LW_LOGE(MOD, "core refused the content%s%s", path ? ": " : "", path ? path : "");
		return false;
	}
	retro_get_system_av_info(&fe.av);
	retro_set_controller_port_device(0, RETRO_DEVICE_JOYPAD);
	fe.loaded = true;
	LW_LOGI(MOD, "loaded %s: %ux%u (max %ux%u), %.4f fps, %.0f Hz",
	        path ? path : "(memory)", fe.av.geometry.base_width,
	        fe.av.geometry.base_height, fe.av.geometry.max_width,
	        fe.av.geometry.max_height, fe.av.timing.fps, fe.av.timing.sample_rate);
	return true;
}

void lw_frontend_av_info(struct lw_av_info *out)
{
	out->base_width = fe.av.geometry.base_width;
	out->base_height = fe.av.geometry.base_height;
	out->max_width = fe.av.geometry.max_width;
	out->max_height = fe.av.geometry.max_height;
	out->aspect_ratio = fe.av.geometry.aspect_ratio;
	out->fps = fe.av.timing.fps;
	out->sample_rate = fe.av.timing.sample_rate;
}

enum lw_pixel_format lw_frontend_pixel_format(void)
{
	return fe.pixel_format;
}

void lw_frontend_run_frame(void)
{
	if (fe.loaded)
		retro_run();
}

void *lw_frontend_memory(unsigned id, size_t *size)
{
	void *mem = fe.loaded ? retro_get_memory_data(id) : NULL;

	*size = mem ? retro_get_memory_size(id) : 0;
	return mem;
}

bool lw_frontend_core_supports_achievements(void)
{
	return fe.supports_achievements;
}

const struct retro_memory_map *lw_frontend_memory_map(void)
{
	return fe.memory_map.num_descriptors ? &fe.memory_map : NULL;
}

/* The cartridge's clock (RETRO_MEMORY_RTC) is kept across a reset, as a
 * real cartridge's battery keeps it: Gambatte's retro_reset starts it over
 * from zero (setInitState sets its base to now), which set a game's clock
 * back by everything it had counted (Pokemon Gold on a real Wii, #80). The
 * core's RTC memory is its live clock base, so writing it back is enough. */
#define RTC_KEEP_MAX 64

void lw_frontend_reset(void)
{
	unsigned char rtc[RTC_KEEP_MAX];
	void *live;
	size_t size;

	if (!fe.loaded)
		return;
	live = retro_get_memory_data(RETRO_MEMORY_RTC);
	size = retro_get_memory_size(RETRO_MEMORY_RTC);
	if (!live || size > sizeof rtc)
		size = 0;
	if (size)
		memcpy(rtc, live, size);
	retro_reset();
	live = retro_get_memory_data(RETRO_MEMORY_RTC);
	if (size && live && retro_get_memory_size(RETRO_MEMORY_RTC) == size &&
	    memcmp(live, rtc, size) != 0) {
		memcpy(live, rtc, size);
		LW_LOGI(MOD, "the cartridge's clock kept across the reset");
	}
}

void lw_frontend_unload(void)
{
	if (!fe.loaded)
		return;
	retro_unload_game();
	fe.loaded = false;
	fe.memory_map.num_descriptors = 0; /* the next game's core sets its own */
}

void lw_frontend_deinit(void)
{
	if (!fe.initialized)
		return;
	lw_frontend_unload();
	retro_deinit();
	free_options();
	memset(&fe, 0, sizeof fe);
}
