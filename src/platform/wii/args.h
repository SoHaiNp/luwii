/* Arguments for the Wii program, which has no command line of its own: they
 * come from the loader (the Homebrew Channel's meta.xml, wiiload) and from
 * a text file on the SD card, luwii/args.txt, split here into words.
 *
 * The file: words separated by spaces, tabs or new lines; "double quotes"
 * keep spaces inside one word (a ROM name with spaces); a # at the start of
 * a word starts a comment that runs to the end of the line. No escapes: a
 * word cannot hold a double quote.
 *
 * Pure C, no libogc: unit tested on Linux (tests/unit/test_args.c).
 */
#ifndef LUWII_PLATFORM_WII_ARGS_H
#define LUWII_PLATFORM_WII_ARGS_H

#include <stdbool.h>
#include <stddef.h>

/* Splits text in place (NUL-terminates each word inside it) and stores up
 * to max word pointers in words. *count gets how many. false if there are
 * more than max words or a quote is not closed (words is then unusable). */
bool lw_args_split(char *text, char **words, size_t max, size_t *count);

#endif
