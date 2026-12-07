/* The core's file extensions (#101): see extensions.h. */
#include "core/extensions.h"

#include <stdio.h>
#include <string.h>

static char lower(char c)
{
	return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

bool lw_extension_listed(const char *ext, size_t len, const char *extensions)
{
	const char *p = extensions;

	while (*p) {
		const char *bar = strchr(p, '|');
		size_t n = bar ? (size_t)(bar - p) : strlen(p);
		size_t i;

		if (n == len) {
			for (i = 0; i < n && lower(p[i]) == lower(ext[i]); i++)
				;
			if (i == n)
				return true;
		}
		if (!bar)
			break;
		p = bar + 1;
	}
	return false;
}

bool lw_extension_game_file(const char *name, const char *extensions)
{
	const char *dot = strrchr(name, '.');

	if (name[0] == '.' || !dot)
		return false;
	return lw_extension_listed(dot + 1, strlen(dot + 1), extensions) ||
	       lw_extension_listed(dot + 1, strlen(dot + 1), "zip");
}

/* Appends text to out (used bytes in *n); false once it no longer fits. */
static bool append(char *out, size_t size, size_t *n, const char *text, size_t len)
{
	if (*n + len >= size) {
		size_t room = size - 1 - *n;

		memcpy(out + *n, text, room);
		*n += room;
		out[*n] = '\0';
		return false;
	}
	memcpy(out + *n, text, len);
	*n += len;
	out[*n] = '\0';
	return true;
}

bool lw_extensions_describe(const char *extensions, char *out, size_t size)
{
	const char *p = extensions;
	size_t n = 0;
	bool any = false;

	if (size == 0)
		return false;
	out[0] = '\0';
	while (*p) {
		const char *bar = strchr(p, '|');
		size_t len = bar ? (size_t)(bar - p) : strlen(p);

		/* .zip comes last, once, even if the core lists it. */
		if (len > 0 && !lw_extension_listed(p, len, "zip")) {
			if ((any && !append(out, size, &n, ", ", 2)) || !append(out, size, &n, ".", 1) ||
			    !append(out, size, &n, p, len))
				return false;
			any = true;
		}
		if (!bar)
			break;
		p = bar + 1;
	}
	if (any && !append(out, size, &n, " or ", 4))
		return false;
	return append(out, size, &n, ".zip", 4);
}
