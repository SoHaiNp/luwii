/* The RetroAchievements account file, shared by the PC and the Wii:
 *
 *   # a comment
 *   user=LuWiiDev
 *   token=...
 *
 * The username and the login token, never the password. The PC writes it
 * after --ra-login (platform/common/ra_account.c); the Wii reads the same
 * file copied to luwii/retroachievements.cfg on its SD card, or writes it
 * after a login on its own keyboard (#80).
 *
 * Pure C, unit tested (tests/unit/test_cheevos_account.c). Never log the
 * token or the text it came from.
 */
#ifndef LUWII_CORE_CHEEVOS_ACCOUNT_H
#define LUWII_CORE_CHEEVOS_ACCOUNT_H

#include <stdbool.h>
#include <stddef.h>

#define LW_CHEEVOS_ACCOUNT_FILE "retroachievements.cfg"
#define LW_CHEEVOS_USER_MAX 64
#define LW_CHEEVOS_TOKEN_MAX 128

/* Copies the user= and token= values out of text (lines end with "\n" or
 * "\r\n"; the first line of each key counts). false if either is missing,
 * empty or does not fit (user_cap, token_cap include the NUL); the outputs
 * are then emptied. */
bool lw_cheevos_parse_account(const char *text, char *user, size_t user_cap, char *token,
                              size_t token_cap);

/* The file's text for user and token, NUL-terminated: its length, or 0 if
 * it does not fit or either is empty or holds a line break. Wipe buf after
 * use. */
size_t lw_cheevos_format_account(char *buf, size_t cap, const char *user, const char *token);

/* Overwrites n bytes with zeros in a way the compiler keeps (for secrets). */
void lw_cheevos_wipe(void *p, size_t n);

#endif
