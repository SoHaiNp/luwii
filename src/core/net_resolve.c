#include "core/net_resolve.h"

#include "core/log.h"

#define MOD "net"

bool lw_parse_ipv4(const char *s, uint32_t *addr)
{
	uint32_t value = 0;
	int part;

	for (part = 0; part < 4; part++) {
		unsigned n = 0, digits = 0;

		if (part > 0 && *s++ != '.')
			return false;
		if (s[0] == '0' && s[1] >= '0' && s[1] <= '9')
			return false; /* leading zero */
		while (*s >= '0' && *s <= '9' && digits < 4) {
			n = n * 10 + (unsigned)(*s++ - '0');
			digits++;
		}
		if (digits == 0 || digits > 3 || n > 255)
			return false;
		value = (value << 8) | n;
	}
	if (*s)
		return false;
	*addr = value;
	return true;
}

int lw_resolve(const struct lw_resolver *r, const char *host, uint32_t *addrs, int max,
               unsigned timeout_ms, bool (*stop)(void *stop_user), void *stop_user)
{
	uint32_t start, spent;
	int tries, n = -1;

	if (!host || !*host || max < 1)
		return -1;
	if (lw_parse_ipv4(host, &addrs[0]))
		return 1;
	start = r->clock_ms(r->user);
	for (tries = 1; tries <= LW_RESOLVE_TRIES; tries++) {
		n = r->lookup(r->user, host, addrs, max);
		spent = r->clock_ms(r->user) - start;
		if (n > 0) {
			if (n > max)
				n = max;
			if (tries > 1)
				LW_LOGI(MOD, "%s resolved on try %d, %lu ms after the first (%d address%s)", host,
				        tries, (unsigned long)spent, n, n == 1 ? "" : "es");
			else
				LW_LOGD(MOD, "%s resolved (%lu ms, %d address%s)", host, (unsigned long)spent, n,
				        n == 1 ? "" : "es");
			return n;
		}
		if (n == 0)
			n = -1;
		LW_LOGD(MOD, "%s: lookup %d failed (%d), %lu ms after the first", host, tries, n,
		        (unsigned long)spent);
		if (tries == LW_RESOLVE_TRIES || spent + LW_RESOLVE_WAIT_MS > timeout_ms ||
		    (stop && stop(stop_user)))
			break;
		r->sleep_ms(r->user, LW_RESOLVE_WAIT_MS);
	}
	return n;
}
