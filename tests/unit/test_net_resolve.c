/* core/net_resolve: IPv4 literals without DNS, retried lookups within the
 * timeout, several addresses, stop. */
#include <stdio.h>
#include <string.h>

#include "core/log.h"
#include "core/net_resolve.h"

static int failures;

#define CHECK(cond)                                                          \
	do {                                                                 \
		if (!(cond)) {                                               \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
			        __LINE__, #cond);                            \
			failures++;                                          \
		}                                                            \
	} while (0)

/* A fake console: the first fail_first lookups fail with -125; each one
 * takes lookup_ms; a name has n_addrs addresses (10.0.0.1, 10.0.0.2...). */
struct fake {
	int fail_first, lookups, sleeps, stop_after_sleeps, n_addrs;
	uint32_t now, lookup_ms;
	char last_host[64];
};

static int fake_lookup(void *user, const char *host, uint32_t *addrs, int max)
{
	struct fake *f = user;
	int i;

	f->lookups++;
	f->now += f->lookup_ms;
	snprintf(f->last_host, sizeof f->last_host, "%s", host);
	if (f->lookups <= f->fail_first)
		return -125;
	for (i = 0; i < f->n_addrs && i < max; i++)
		addrs[i] = 0x0A000001u + (uint32_t)i;
	return f->n_addrs;
}

static void fake_sleep(void *user, unsigned ms)
{
	struct fake *f = user;

	f->sleeps++;
	f->now += ms;
}

static uint32_t fake_clock(void *user)
{
	return ((struct fake *)user)->now;
}

static bool fake_stop(void *user)
{
	struct fake *f = user;

	return f->stop_after_sleeps >= 0 && f->sleeps >= f->stop_after_sleeps;
}

static uint32_t log_clock(void)
{
	return 0;
}

static void quiet(void *user, const char *line)
{
	(void)user, (void)line;
}

#define LONG_TIMEOUT 60000u

static void reset(struct fake *f)
{
	memset(f, 0, sizeof *f);
	f->stop_after_sleeps = -1;
	f->n_addrs = 1;
}

static int resolve_within(struct fake *f, const char *host, uint32_t *addrs, int max,
                          unsigned timeout_ms)
{
	struct lw_resolver r = { f, fake_lookup, fake_sleep, fake_clock };

	return lw_resolve(&r, host, addrs, max, timeout_ms, fake_stop, f);
}

static int resolve(struct fake *f, const char *host, uint32_t *addr)
{
	return resolve_within(f, host, addr, 1, LONG_TIMEOUT);
}

static void test_parse(void)
{
	static const char *const bad[] = {
		"", "1.2.3", "1.2.3.4.5", "256.1.1.1", "1.2.3.256", "01.2.3.4", "1.2.3.04", "1..2.3",
		"1.2.3.4 ", " 1.2.3.4", "a.b.c.d", "1.2.3.-4", "1.2.3.4.", "1234.1.1.1", "localhost",
		"retroachievements.org"
	};
	uint32_t a = 0;
	size_t i;

	CHECK(lw_parse_ipv4("192.0.2.56", &a) && a == 0xC0000238u);
	CHECK(lw_parse_ipv4("0.0.0.0", &a) && a == 0);
	CHECK(lw_parse_ipv4("255.255.255.255", &a) && a == 0xFFFFFFFFu);
	CHECK(lw_parse_ipv4("10.0.0.0", &a) && a == 0x0A000000u);
	for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
		a = 7;
		CHECK(!lw_parse_ipv4(bad[i], &a) && a == 7);
	}
}

int main(void)
{
	struct fake f;
	uint32_t addr, addrs[LW_RESOLVE_MAX_ADDRS];

	lw_log_init(log_clock, quiet, NULL);
	lw_log_set_levels("debug");
	test_parse();

	/* A literal: no lookup at all. */
	reset(&f);
	CHECK(resolve(&f, "127.0.0.1", &addr) == 1 && addr == 0x7F000001u && f.lookups == 0);

	/* The console's first lookup fails: the second, 500 ms later, works. */
	reset(&f);
	f.fail_first = 1;
	CHECK(resolve(&f, "retroachievements.org", &addr) == 1 && addr == 0x0A000001u);
	CHECK(f.lookups == 2 && f.sleeps == 1 && f.now == LW_RESOLVE_WAIT_MS);
	CHECK(strcmp(f.last_host, "retroachievements.org") == 0);

	/* Works on the last try; never sleeps after it. */
	reset(&f);
	f.fail_first = LW_RESOLVE_TRIES - 1;
	CHECK(resolve(&f, "example.org", &addr) == 1 && f.lookups == LW_RESOLVE_TRIES);
	CHECK(f.sleeps == LW_RESOLVE_TRIES - 1);

	/* Always fails: LW_RESOLVE_TRIES lookups, the error returned. */
	reset(&f);
	f.fail_first = 1000;
	CHECK(resolve(&f, "example.org", &addr) == -125 && f.lookups == LW_RESOLVE_TRIES);
	CHECK(f.sleeps == LW_RESOLVE_TRIES - 1);

	/* The timeout bounds the retries: with 1200 ms, lookups at 0, 500 and
	 * 1000 ms, then no wait that would end past 1200 ms. */
	reset(&f);
	f.fail_first = 1000;
	CHECK(resolve_within(&f, "example.org", &addr, 1, 1200) == -125 && f.lookups == 3);
	CHECK(f.now <= 1200);
	/* Slow lookups (800 ms each) count too: 0-800, wait to 1300, 1300-2100. */
	reset(&f);
	f.fail_first = 1000;
	f.lookup_ms = 800;
	CHECK(resolve_within(&f, "example.org", &addr, 1, 2000) == -125 && f.lookups == 2);

	/* Several addresses: all of them, at most max. */
	reset(&f);
	f.n_addrs = 3;
	CHECK(resolve_within(&f, "example.org", addrs, LW_RESOLVE_MAX_ADDRS, LONG_TIMEOUT) == 3);
	CHECK(addrs[0] == 0x0A000001u && addrs[1] == 0x0A000002u && addrs[2] == 0x0A000003u);
	reset(&f);
	f.n_addrs = 3;
	CHECK(resolve_within(&f, "example.org", addrs, 2, LONG_TIMEOUT) == 2);
	/* A lookup with no address is a failure (retried), not a success. */
	reset(&f);
	f.n_addrs = 0;
	CHECK(resolve_within(&f, "example.org", addrs, 2, 1200) < 0 && f.lookups == 3);

	/* Stop: no more lookups once it says so. */
	reset(&f);
	f.fail_first = 1000;
	f.stop_after_sleeps = 2;
	CHECK(resolve(&f, "example.org", &addr) == -125 && f.lookups == 3 && f.sleeps == 2);

	/* Empty host, or no room: no lookup. */
	reset(&f);
	CHECK(resolve(&f, "", &addr) == -1 && f.lookups == 0);
	CHECK(resolve_within(&f, "example.org", addrs, 0, LONG_TIMEOUT) == -1 && f.lookups == 0);

	if (failures) {
		printf("FAIL net_resolve: %d checks failed\n", failures);
		return 1;
	}
	printf("PASS net_resolve\n");
	return 0;
}
