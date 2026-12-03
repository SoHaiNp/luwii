#include "platform/wii/args.h"

static bool is_space(char c)
{
	return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

bool lw_args_split(char *text, char **words, size_t max, size_t *count)
{
	char *in = text;

	*count = 0;
	for (;;) {
		char *out;

		while (is_space(*in))
			in++;
		if (!*in)
			return true;
		if (*in == '#') {
			while (*in && *in != '\n')
				in++;
			continue;
		}
		if (*count == max)
			return false;
		/* Copy the word onto itself, dropping the quotes. */
		out = in;
		words[(*count)++] = out;
		while (*in && !is_space(*in)) {
			if (*in == '"') {
				in++;
				while (*in && *in != '"')
					*out++ = *in++;
				if (!*in)
					return false; /* unclosed quote */
				in++;
			} else {
				*out++ = *in++;
			}
		}
		if (*in)
			in++; /* past the space that ended the word */
		*out = '\0';
	}
}
