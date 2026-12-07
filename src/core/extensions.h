/* The file extensions a core takes (#101), as libretro gives them in
 * retro_system_info.valid_extensions: "gb|gbc|dmg", without dots, case
 * ignored. The game list, the zip reader and the "no game" messages all
 * follow the core's list, so a new core needs no change here. */
#ifndef LW_CORE_EXTENSIONS_H
#define LW_CORE_EXTENSIONS_H

#include <stdbool.h>
#include <stddef.h>

/* ext (len bytes, no dot) is one of extensions, case ignored. */
bool lw_extension_listed(const char *ext, size_t len, const char *extensions);

/* name's extension (after its last '.', not a leading one) is one of
 * extensions, or "zip" (a game inside a zip, #81). Hidden names (a leading
 * '.', as macOS's "._" files) never are. */
bool lw_extension_game_file(const char *name, const char *extensions);

/* For messages: ".gb, .gbc, .dmg or .zip" (the core's extensions, then
 * .zip, once even if the core lists it). Cut short (still NUL-terminated)
 * if out is too small; returns false then. An empty list gives ".zip". */
bool lw_extensions_describe(const char *extensions, char *out, size_t size);

#endif
