/* Name resolution with the Wii's lessons (from the RetroArch investigation,
 * #12): right after the network comes up, the console's first DNS lookups
 * fail (errno -125, for ~100 ms); a second try 500 ms later works. So:
 *
 *   - an IPv4 literal ("192.168.1.56") is used as is, without DNS;
 *   - a name is looked up up to LW_RESOLVE_TRIES times, LW_RESOLVE_WAIT_MS
 *     apart, giving up early when stop says so.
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

struct lw_resolver {
	void *user;
	/* One lookup of host: 0 and *addr (IPv4, a.b.c.d as (a << 24) | ...),
	 * or a negative error code. May block. */
	int (*lookup)(void *user, const char *host, uint32_t *addr);
	void (*sleep_ms)(void *user, unsigned ms);
	uint32_t (*clock_ms)(void *user);
};

/* A dotted-quad IPv4 literal, strictly: four decimal numbers 0-255, no
 * leading zeros (so "010" is not read as octal), nothing else. */
bool lw_parse_ipv4(const char *s, uint32_t *addr);

/* 0 and *addr, or the last lookup's error code (negative); -1 for an empty
 * host. stop (may be NULL) is checked before each wait. */
int lw_resolve(const struct lw_resolver *r, const char *host, uint32_t *addr,
               bool (*stop)(void *stop_user), void *stop_user);

#endif
