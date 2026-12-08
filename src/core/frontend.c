#include "core/frontend.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/cores.h"
#include "core/extensions.h"
#include "core/log.h"
#include "libretro/libretro.h"

#define MOD "fe"
#define MOD_CORE "core"
#define MAX_MEMORY_DESCRIPTORS 64
#define MAX_CONTENT_OVERRIDES 8

/* One entry of RETRO_ENVIRONMENT_SET_CONTENT_INFO_OVERRIDE, copied: how the
 * core takes games with these extensions ("fds|nes|unf|unif"). */
struct content_override {
	char extensions[64];
	bool need_fullpath;
	bool persistent_data;
};

/* One core option, as declared with RETRO_ENVIRONMENT_SET_VARIABLES
 * ("Description; default|other|..."). */
struct option {
	const char *key;
	const char *values; /* '\0'-separated list, ended by an empty string */
	const char *value;  /* current value: points into values */
};

/* Each core's own state (#115): what it declared and what it was told.
 * Every core of the program is initialized at the start and stays so, so
 * none is ever initialized twice (cores keep state in globals that
 * retro_deinit does not always reset). */
struct core {
	const struct lw_core_api *api;
	bool initialized;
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
	/* SET_CONTENT_INFO_OVERRIDE (#107). */
	struct content_override overrides[MAX_CONTENT_OVERRIDES];
	size_t override_count;
	char save_dir[512]; /* GET_SAVE_DIRECTORY's answer */
};

static struct {
	bool initialized;
	bool loaded;
	struct lw_platform platform;
	struct lw_frontend_config config;
	struct core cores[LW_CORES_MAX];
	size_t count;
	/* The core being called (the environment's answers are its), and
	 * after a load, the game's. */
	struct core *cur;
	char extensions[256]; /* every core's, "gb|gbc|dmg|nes|..." */
	/* The game's extended info, answered to GET_GAME_INFO_EXT while
	 * retro_load_game runs. */
	bool loading;
	struct retro_game_info_ext info_ext;
	char ext_dir[512], ext_name[512], ext_ext[16];
} fe;

/* lw_frontend_test_no_game_info_ext: outside fe, which init clears. */
static bool test_no_game_info_ext;

static int strncasecmp_ascii(const char *a, const char *b, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++) {
		int ca = tolower((unsigned char)a[i]), cb = tolower((unsigned char)b[i]);

		if (ca != cb || !ca)
			return ca - cb;
	}
	return 0;
}

/* The file name of a path, and its extension in lower case (without the
 * dot; "" if none) into ext. */
static const char *base_name(const char *path)
{
	const char *slash = strrchr(path, '/');

	return slash ? slash + 1 : path;
}

static void lower_ext(const char *name, char *ext, size_t size)
{
	const char *dot = strrchr(name, '.');
	size_t i = 0;

	if (dot && dot != name)
		for (dot++; *dot && i + 1 < size; dot++)
			ext[i++] = (char)tolower((unsigned char)*dot);
	ext[i] = '\0';
}

/* ---- options ---------------------------------------------------------- */

static void free_options(struct core *c)
{
	free(c->options);
	free(c->option_strings);
	c->options = NULL;
	c->option_strings = NULL;
	c->option_count = 0;
}

/* Copies the declared options: the core may free its array right after the
 * call (Gambatte does). */
static bool set_variables(const struct retro_variable *vars)
{
	size_t count = 0, bytes = 0, i;
	char *p;

	free_options(fe.cur);
	for (i = 0; vars[i].key; i++) {
		count++;
		bytes += strlen(vars[i].key) + 1;
		/* +1: the empty string that ends the list */
		bytes += (vars[i].value ? strlen(vars[i].value) : 0) + 2;
	}
	if (count == 0)
		return true;

	fe.cur->options = calloc(count, sizeof *fe.cur->options);
	fe.cur->option_strings = malloc(bytes);
	if (!fe.cur->options || !fe.cur->option_strings) {
		LW_LOGE(MOD, "out of memory storing %u core options", (unsigned)count);
		free_options(fe.cur);
		fe.cur->options_failed = true;
		return false;
	}

	p = fe.cur->option_strings;
	for (i = 0; i < count; i++) {
		struct option *opt = &fe.cur->options[fe.cur->option_count];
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
		fe.cur->option_count++;
	}
	LW_LOGI(MOD, "%s declared %u options", fe.cur->api->id, (unsigned)fe.cur->option_count);
	return true;
}

static struct option *find_option(struct core *c, const char *key)
{
	size_t i;

	for (i = 0; i < c->option_count; i++)
		if (strcmp(c->options[i].key, key) == 0)
			return &c->options[i];
	return NULL;
}

/* Each setting goes to the core that declared its key (two cores never
 * share one: their keys carry the core's name, "gambatte_...",
 * "fceumm_..."; were one declared twice, the first core would take it). */
static bool apply_option_settings(void)
{
	size_t i, k;
	bool ok = true;

	for (k = 0; k < fe.count; k++)
		if (fe.cores[k].options_failed)
			return false;
	for (i = 0; i < fe.config.option_count; i++) {
		const struct lw_option_setting *set = &fe.config.options[i];
		struct option *opt = NULL;
		const char *v;

		for (k = 0; k < fe.count && !opt; k++)
			opt = find_option(&fe.cores[k], set->key);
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

/* Copies the core's per-extension loading rules (the array may be freed
 * after the call). NULL only asks whether the command is supported. All or
 * nothing: a list that does not fit is refused, and the core then loads as
 * its need_fullpath says (a rule dropped silently would hand it a game in
 * the wrong form). */
static bool set_content_overrides(const struct retro_system_content_info_override *o)
{
	size_t i;

	if (!o)
		return true;
	fe.cur->override_count = 0;
	for (i = 0; o[i].extensions; i++) {
		struct content_override *c;
		size_t n = strlen(o[i].extensions);

		if (i == MAX_CONTENT_OVERRIDES || n >= sizeof c->extensions) {
			LW_LOGW(MOD, "content overrides refused: %s (more than %d, or a list over %u "
			        "characters)", o[i].extensions, MAX_CONTENT_OVERRIDES,
			        (unsigned)sizeof c->extensions - 1);
			fe.cur->override_count = 0;
			return false;
		}
		c = &fe.cur->overrides[fe.cur->override_count++];
		memcpy(c->extensions, o[i].extensions, n + 1);
		c->need_fullpath = o[i].need_fullpath;
		c->persistent_data = o[i].persistent_data;
	}
	LW_LOGD(MOD, "%u content overrides", (unsigned)fe.cur->override_count);
	return true;
}

/* The override whose list ("fds|nes|unf|unif") holds ext (lower case), or
 * NULL. */
static const struct content_override *override_for(const char *ext)
{
	size_t i, n = strlen(ext);

	for (i = 0; n && i < fe.cur->override_count; i++) {
		const char *p = fe.cur->overrides[i].extensions;

		while (*p) {
			size_t len = strcspn(p, "|");

			if (len == n && strncasecmp_ascii(p, ext, n) == 0)
				return &fe.cur->overrides[i];
			p += len;
			if (*p == '|')
				p++;
		}
	}
	return NULL;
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
			fe.cur->pixel_format = LW_PIXEL_0RGB1555;
			return true;
		case RETRO_PIXEL_FORMAT_XRGB8888:
			fe.cur->pixel_format = LW_PIXEL_XRGB8888;
			return true;
		case RETRO_PIXEL_FORMAT_RGB565:
			fe.cur->pixel_format = LW_PIXEL_RGB565;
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
		struct option *opt = var->key ? find_option(fe.cur, var->key) : NULL;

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
		return get_directory(fe.cur->save_dir[0] ? fe.cur->save_dir : fe.config.save_dir, data);

	case RETRO_ENVIRONMENT_GET_CAN_DUPE:
		*(bool *)data = true;
		return true;

	case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
		fe.cur->av = *(const struct retro_system_av_info *)data;
		return true;
	case RETRO_ENVIRONMENT_SET_GEOMETRY: {
		/* max_width/max_height are ignored by definition: the core may
		 * leave them 0, and platforms size their buffers from them. */
		const struct retro_game_geometry *g = data;

		fe.cur->av.geometry.base_width = g->base_width;
		fe.cur->av.geometry.base_height = g->base_height;
		fe.cur->av.geometry.aspect_ratio = g->aspect_ratio;
		return true;
	}

	case RETRO_ENVIRONMENT_SET_MESSAGE:
		LW_LOGI(MOD_CORE, "message: %s", ((const struct retro_message *)data)->msg);
		return true;

	case RETRO_ENVIRONMENT_SET_SUPPORT_ACHIEVEMENTS:
		fe.cur->supports_achievements = *(const bool *)data;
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
		memcpy(fe.cur->descriptors, map->descriptors, n * sizeof *fe.cur->descriptors);
		fe.cur->memory_map.descriptors = fe.cur->descriptors;
		fe.cur->memory_map.num_descriptors = n;
		LW_LOGD(MOD, "memory map: %u descriptors", n);
		return true;
	}

	/* How the core takes games, per extension (#107): FCEUmm declares
	 * need_fullpath but takes its games in memory this way. */
	case RETRO_ENVIRONMENT_SET_CONTENT_INFO_OVERRIDE:
		if (test_no_game_info_ext)
			return false;
		return set_content_overrides(data);

	/* The game's names and buffer, only while retro_load_game runs. */
	case RETRO_ENVIRONMENT_GET_GAME_INFO_EXT:
		if (!fe.loading || !data || test_no_game_info_ext)
			return false;
		*(const struct retro_game_info_ext **)data = &fe.info_ext;
		return true;

	/* Not supported. The core falls back on its own: per-button input
	 * queries, no rumble, plain stdio, no fast-forward override,
	 * SET_MESSAGE instead of SET_MESSAGE_EXT, English, its own sample
	 * rate (the platform resamples), its own framebuffer. */
	case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
	case RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE:
	case RETRO_ENVIRONMENT_GET_VFS_INTERFACE:
	case RETRO_ENVIRONMENT_SET_FASTFORWARDING_OVERRIDE:
	case RETRO_ENVIRONMENT_GET_MESSAGE_INTERFACE_VERSION:
	case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_UPDATE_DISPLAY_CALLBACK:
	case RETRO_ENVIRONMENT_SET_VARIABLE:
	case RETRO_ENVIRONMENT_GET_LANGUAGE:
	case RETRO_ENVIRONMENT_GET_TARGET_SAMPLE_RATE:
	case RETRO_ENVIRONMENT_GET_CURRENT_SOFTWARE_FRAMEBUFFER:
		LW_LOGD(MOD, "environment command %u: not supported, the core falls back", cmd);
		return false;

	default: {
		unsigned base = cmd & 0xFFFF; /* without the EXPERIMENTAL/PRIVATE flags */

		if (base < sizeof fe.cur->unknown_logged && !fe.cur->unknown_logged[base]) {
			fe.cur->unknown_logged[base] = 1;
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
		fe.platform.video(fe.platform.user, data, width, height, pitch, fe.cur->pixel_format);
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

static void fill_info(const struct core *c, struct lw_core_info *out)
{
	struct retro_system_info info;

	memset(&info, 0, sizeof info);
	c->api->get_system_info(&info);
	out->id = c->api->id;
	out->system = c->api->system;
	out->console = c->api->console;
	out->console_subtitle = c->api->console_subtitle;
	out->adopts_old_saves = c->api->adopts_old_saves;
	out->name = info.library_name ? info.library_name : "?";
	out->version = info.library_version ? info.library_version : "?";
	out->extensions = info.valid_extensions ? info.valid_extensions : "";
	out->need_fullpath = info.need_fullpath;
}

static void deinit_cores(void)
{
	size_t k;

	for (k = 0; k < fe.count; k++) {
		fe.cur = &fe.cores[k];
		if (fe.cur->initialized)
			fe.cur->api->deinit();
		free_options(fe.cur);
	}
}

bool lw_frontend_init(const struct lw_platform *platform,
                      const struct lw_frontend_config *config)
{
	static const struct lw_frontend_config no_config;
	struct lw_core_info info;
	size_t k, used = 0;

	if (fe.initialized) {
		LW_LOGE(MOD, "already initialized");
		return false;
	}
	if (lw_core_count == 0 || lw_core_count > LW_CORES_MAX) {
		LW_LOGE(MOD, "%u cores linked: 1 to %d expected", (unsigned)lw_core_count, LW_CORES_MAX);
		return false;
	}
	memset(&fe, 0, sizeof fe);
	fe.platform = *platform;
	fe.config = config ? *config : no_config;
	fe.count = lw_core_count;
	for (k = 0; k < fe.count; k++) {
		struct core *c = &fe.cores[k];
		size_t n;

		c->api = &lw_cores[k];
		c->pixel_format = LW_PIXEL_0RGB1555;
		if (c->api->api_version() != RETRO_API_VERSION) {
			LW_LOGE(MOD, "core %s: API version %u, frontend expects %u", c->api->id,
			        c->api->api_version(), (unsigned)RETRO_API_VERSION);
			goto fail;
		}
		fill_info(c, &info);
		LW_LOGI(MOD, "core %s %s (%s: %s)", info.name, info.version, info.system,
		        info.extensions);
		/* Every core's extensions, for the list and the messages. */
		n = strlen(info.extensions);
		if (n && used + (used ? 1 : 0) + n >= sizeof fe.extensions) {
			LW_LOGE(MOD, "the cores' extensions do not fit in %u characters",
			        (unsigned)sizeof fe.extensions - 1);
			goto fail;
		}
		if (n) {
			if (used)
				fe.extensions[used++] = '|';
			memcpy(fe.extensions + used, info.extensions, n + 1);
			used += n;
		}
		/* Its saves' folder, when each core has its own (the Wii's
		 * luwii/saves/<console>/<core>, #109). */
		if (fe.config.save_dir && fe.config.save_dir_per_core &&
		    snprintf(c->save_dir, sizeof c->save_dir, "%s/%s/%s", fe.config.save_dir,
		             info.system, info.id) >= (int)sizeof c->save_dir) {
			LW_LOGE(MOD, "the saves folder's path is too long: %s", fe.config.save_dir);
			goto fail;
		}
		/* Cores declare their options here. */
		fe.cur = c;
		c->api->set_environment(environment);
	}
	if (!apply_option_settings())
		goto fail;
	for (k = 0; k < fe.count; k++) {
		fe.cur = &fe.cores[k];
		fe.cur->api->set_video_refresh(video_refresh);
		fe.cur->api->set_audio_sample(audio_sample);
		fe.cur->api->set_audio_sample_batch(audio_sample_batch);
		fe.cur->api->set_input_poll(input_poll);
		fe.cur->api->set_input_state(input_state);
		fe.cur->api->init();
		fe.cur->initialized = true;
	}
	fe.cur = &fe.cores[0];
	fe.initialized = true;
	return true;

fail:
	/* No core was initialized yet: only the options some declared. */
	deinit_cores();
	memset(&fe, 0, sizeof fe);
	return false;
}

size_t lw_frontend_core_count(void)
{
	return fe.initialized ? fe.count : lw_core_count;
}

void lw_frontend_core_info_of(size_t index, struct lw_core_info *out)
{
	struct core c;

	memset(out, 0, sizeof *out);
	if (index >= lw_core_count)
		return;
	if (fe.initialized) {
		fill_info(&fe.cores[index], out);
		return;
	}
	/* Before init (retro_get_system_info may be called at any time). */
	memset(&c, 0, sizeof c);
	c.api = &lw_cores[index];
	fill_info(&c, out);
}

void lw_frontend_core_info(struct lw_core_info *out)
{
	if (fe.cur)
		fill_info(fe.cur, out);
	else
		lw_frontend_core_info_of(0, out);
}

const char *lw_frontend_extensions(void)
{
	return fe.extensions;
}

int lw_frontend_core_for(const char *name)
{
	const char *base = name ? base_name(name) : "", *dot = strrchr(base, '.');
	size_t k;

	if (!dot || dot == base || !dot[1])
		return -1;
	for (k = 0; k < lw_core_count; k++) {
		struct lw_core_info info;

		lw_frontend_core_info_of(k, &info);
		if (lw_extension_listed(dot + 1, strlen(dot + 1), info.extensions))
			return (int)k;
	}
	return -1;
}

/* The extended info for GET_GAME_INFO_EXT: names from the path (the zip's
 * for a zipped game, as RetroArch names them), the extension of the game
 * itself. false if a name does not fit. */
static bool fill_info_ext(const char *path, const char *archive_file, const void *data,
                          size_t size, bool persistent)
{
	const char *base = base_name(path);
	const char *dot;
	size_t dir_len = (size_t)(base - path), name_len;

	memset(&fe.info_ext, 0, sizeof fe.info_ext);
	/* The folder without its last '/' ("." for a bare file name). */
	if (dir_len > 1)
		dir_len--;
	if (dir_len >= sizeof fe.ext_dir)
		return false;
	if (dir_len) {
		memcpy(fe.ext_dir, path, dir_len);
	} else {
		fe.ext_dir[0] = '.';
		dir_len = 1;
	}
	fe.ext_dir[dir_len] = '\0';
	dot = strrchr(base, '.');
	name_len = dot && dot != base ? (size_t)(dot - base) : strlen(base);
	if (name_len >= sizeof fe.ext_name)
		return false;
	memcpy(fe.ext_name, base, name_len);
	fe.ext_name[name_len] = '\0';
	lower_ext(archive_file ? archive_file : base, fe.ext_ext, sizeof fe.ext_ext);

	fe.info_ext.full_path = archive_file ? NULL : path;
	fe.info_ext.archive_path = archive_file ? path : NULL;
	fe.info_ext.archive_file = archive_file;
	fe.info_ext.dir = fe.ext_dir;
	fe.info_ext.name = fe.ext_name;
	fe.info_ext.ext = fe.ext_ext;
	fe.info_ext.data = data;
	fe.info_ext.size = data ? size : 0;
	fe.info_ext.file_in_archive = archive_file != NULL;
	fe.info_ext.persistent_data = data && persistent;
	return true;
}

bool lw_frontend_load(const char *path, const char *archive_file, const void *data, size_t size)
{
	struct retro_game_info game;
	struct lw_core_info info;
	const struct content_override *o;
	char ext[16];
	bool need_fullpath, have_ext, ok;

	int core;

	if (!fe.initialized || fe.loaded) {
		LW_LOGE(MOD, fe.loaded ? "content already loaded" : "not initialized");
		return false;
	}
	/* The core that takes the game's extension (the file in the zip's,
	 * for a zipped game). */
	core = lw_frontend_core_for(archive_file ? archive_file : path);
	if (core < 0 && fe.count == 1)
		core = 0;
	if (core < 0) {
		LW_LOGE(MOD, "no core takes %s", archive_file ? archive_file : path ? path : "the game");
		return false;
	}
	fe.cur = &fe.cores[core];
	lw_frontend_core_info(&info);
	lower_ext(archive_file ? archive_file : (path ? base_name(path) : ""), ext, sizeof ext);
	o = override_for(ext);
	need_fullpath = o ? o->need_fullpath : info.need_fullpath;
	if (need_fullpath && (!path || archive_file)) {
		LW_LOGE(MOD, archive_file ? "core needs a file path: a game in a zip cannot be given"
		                          : "core needs a file path");
		return false;
	}
	if (!need_fullpath && !data) {
		LW_LOGE(MOD, "core needs the content in memory");
		return false;
	}
	/* GET_GAME_INFO_EXT's answer. A core that asked for this extension in
	 * memory relies on it; any other loads without it (it gets false). */
	have_ext = path && fill_info_ext(path, archive_file, need_fullpath ? NULL : data, size,
	                                 o && o->persistent_data);
	if (path && !have_ext) {
		if (o) {
			LW_LOGE(MOD, "the game's path is too long: %s", path);
			return false;
		}
		LW_LOGD(MOD, "the game's path is too long for GET_GAME_INFO_EXT: %s", path);
	}
	if (have_ext)
		LW_LOGD(MOD, "game info: dir \"%s\", name \"%s\", ext \"%s\"%s", fe.ext_dir,
		        fe.ext_name, fe.ext_ext, archive_file ? " (in a zip)" : "");

	memset(&game, 0, sizeof game);
	game.path = path;
	game.data = data;
	game.size = size;
	fe.loading = have_ext;
	ok = fe.cur->api->load_game(&game);
	fe.loading = false;
	if (!ok) {
		LW_LOGE(MOD, "core refused the content%s%s", path ? ": " : "", path ? path : "");
		return false;
	}
	fe.cur->api->get_system_av_info(&fe.cur->av);
	fe.cur->api->set_controller_port_device(0, RETRO_DEVICE_JOYPAD);
	fe.loaded = true;
	LW_LOGI(MOD, "loaded %s with %s: %ux%u (max %ux%u), %.4f fps, %.0f Hz",
	        path ? path : "(memory)", fe.cur->api->id, fe.cur->av.geometry.base_width,
	        fe.cur->av.geometry.base_height, fe.cur->av.geometry.max_width,
	        fe.cur->av.geometry.max_height, fe.cur->av.timing.fps, fe.cur->av.timing.sample_rate);
	return true;
}

void lw_frontend_av_info(struct lw_av_info *out)
{
	if (!fe.cur) {
		memset(out, 0, sizeof *out);
		return;
	}
	out->base_width = fe.cur->av.geometry.base_width;
	out->base_height = fe.cur->av.geometry.base_height;
	out->max_width = fe.cur->av.geometry.max_width;
	out->max_height = fe.cur->av.geometry.max_height;
	out->aspect_ratio = fe.cur->av.geometry.aspect_ratio;
	out->fps = fe.cur->av.timing.fps;
	out->sample_rate = fe.cur->av.timing.sample_rate;
}

enum lw_pixel_format lw_frontend_pixel_format(void)
{
	return fe.cur ? fe.cur->pixel_format : LW_PIXEL_0RGB1555;
}

void lw_frontend_run_frame(void)
{
	if (fe.loaded)
		fe.cur->api->run();
}

void *lw_frontend_memory(unsigned id, size_t *size)
{
	void *mem = fe.loaded ? fe.cur->api->get_memory_data(id) : NULL;

	*size = mem ? fe.cur->api->get_memory_size(id) : 0;
	return mem;
}

bool lw_frontend_core_supports_achievements(void)
{
	return fe.cur && fe.cur->supports_achievements;
}

const struct retro_memory_map *lw_frontend_memory_map(void)
{
	return fe.cur && fe.cur->memory_map.num_descriptors ? &fe.cur->memory_map : NULL;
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
	live = fe.cur->api->get_memory_data(RETRO_MEMORY_RTC);
	size = fe.cur->api->get_memory_size(RETRO_MEMORY_RTC);
	if (!live || size > sizeof rtc)
		size = 0;
	if (size)
		memcpy(rtc, live, size);
	fe.cur->api->reset();
	live = fe.cur->api->get_memory_data(RETRO_MEMORY_RTC);
	if (size && live && fe.cur->api->get_memory_size(RETRO_MEMORY_RTC) == size &&
	    memcmp(live, rtc, size) != 0) {
		memcpy(live, rtc, size);
		LW_LOGI(MOD, "the cartridge's clock kept across the reset");
	}
}

size_t lw_frontend_state_size(void)
{
	return fe.loaded ? fe.cur->api->serialize_size() : 0;
}

bool lw_frontend_state_save(void *data, size_t size)
{
	if (!fe.loaded || !size || !fe.cur->api->serialize(data, size)) {
		LW_LOGE(MOD, "the core could not save its state (%lu bytes)", (unsigned long)size);
		return false;
	}
	return true;
}

bool lw_frontend_state_load(const void *data, size_t size)
{
	if (!fe.loaded || !size || !fe.cur->api->unserialize(data, size)) {
		LW_LOGE(MOD, "the core refused the state (%lu bytes; it asks for %lu)",
		        (unsigned long)size, (unsigned long)(fe.loaded ? fe.cur->api->serialize_size() : 0));
		return false;
	}
	return true;
}

void lw_frontend_test_no_game_info_ext(void)
{
	test_no_game_info_ext = true;
}

void lw_frontend_unload(void)
{
	if (!fe.loaded)
		return;
	fe.cur->api->unload_game();
	fe.loaded = false;
	fe.cur->memory_map.num_descriptors = 0; /* the next game's core sets its own */
}

void lw_frontend_deinit(void)
{
	if (!fe.initialized)
		return;
	lw_frontend_unload();
	deinit_cores();
	memset(&fe, 0, sizeof fe);
}
