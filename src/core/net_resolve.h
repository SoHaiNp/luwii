/* Name resolution with the Wii's lessons (from the RetroArch investigation,
 * #12): right after the network comes up, the console's first DNS lookups
 * fail (errno -125, for ~100 ms); a second try 500 ms later works. So:
 *
 *   - an IPv4 literal ("192.0.2.56") is used as is, without DNS;
 *   - a name is looked up up to LW_RESOLVE_TRIES times, LW_RESOLVE_WAIT_MS
 *     apart, but never waiting past timeout_ms after the first lookup (a
 *     name that does not exist costs at most that, not 10 tries), and
 *     giving up early when stop says so.
 *
 * Each lookup is logged (debug), with the time since the first; a name
 * that needed more than one try is logged at info level, so the real
 * console's behaviour shows in its log. The platform supplies the lookup
 * itself (net_gethostbyname on the Wii). Pure logic: unit tested
 * (tests/unit/test_net_resolve.c).
 */
#ifndef LUWII_CORE_NET_RESOLVE_H
#define LUWII_CORE_NET_RESOLVE_H

#include <stdbool.h>
#include <stdint.h>

#define LW_RESOLVE_TRIES 10
#define LW_RESOLVE_WAIT_MS 500

#define LW_RESOLVE_MAX_ADDRS 4

struct lw_resolver {
	void *user;
	/* One lookup of host: the number of addresses written to addrs (1 to
	 * max; IPv4, a.b.c.d as (a << 24) | ...), or a negative error code.
	 * May block. */
	int (*lookup)(void *user, const char *host, uint32_t *addrs, int max);
	void (*sleep_ms)(void *user, unsigned ms);
	uint32_t (*clock_ms)(void *user);
};

/* A dotted-quad IPv4 literal, strictly: four decimal numbers 0-255, no
 * leading zeros (so "010" is not read as octal), nothing else. */
bool lw_parse_ipv4(const char *s, uint32_t *addr);

/* The number of addresses in addrs (1 to max, max >= 1), or the last
 * lookup's error code (negative); -1 for an empty host. stop (may be NULL)
 * is checked before each wait. */
int lw_resolve(const struct lw_resolver *r, const char *host, uint32_t *addrs, int max,
               unsigned timeout_ms, bool (*stop)(void *stop_user), void *stop_user);

#endif
