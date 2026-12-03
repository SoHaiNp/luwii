/* Unit tests for src/core/http.c: URLs, the request text, the response
 * parser (every case is fed in pieces of every size, so a field split
 * across two reads is covered) and log redaction. Run by `make test`. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/http.h"

static int failures;

#define CHECK(cond)                                                          \
	do {                                                                 \
		if (!(cond)) {                                               \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
			        __LINE__, #cond);                            \
			failures++;                                          \
		}                                                            \
	} while (0)

/* ---- URLs ---------------------------------------------------------------- */

static void test_url(void)
{
	struct lw_http_url u;
	char long_host[400], long_path[1200];

	CHECK(lw_http_parse_url("http://retroachievements.org/dorequest.php", &u));
	CHECK(strcmp(u.host, "retroachievements.org") == 0);
	CHECK(u.port == 80);
	CHECK(strcmp(u.path, "/dorequest.php") == 0);

	CHECK(lw_http_parse_url("HTTP://Example.com:8080?x=1&y=2", &u));
	CHECK(strcmp(u.host, "Example.com") == 0);
	CHECK(u.port == 8080);
	CHECK(strcmp(u.path, "/?x=1&y=2") == 0);

	CHECK(lw_http_parse_url("http://127.0.0.1", &u));
	CHECK(strcmp(u.host, "127.0.0.1") == 0 && strcmp(u.path, "/") == 0);

	CHECK(lw_http_parse_url("http://a-b_c.example:65535/p?q", &u));
	CHECK(u.port == 65535);

	CHECK(!lw_http_parse_url(NULL, &u));
	CHECK(!lw_http_parse_url("", &u));
	CHECK(!lw_http_parse_url("https://retroachievements.org/", &u));
	CHECK(!lw_http_parse_url("ftp://example.com/", &u));
	CHECK(!lw_http_parse_url("http://", &u));
	CHECK(!lw_http_parse_url("http:///path", &u));
	CHECK(!lw_http_parse_url("http://user:pw@example.com/", &u));
	CHECK(!lw_http_parse_url("http://[::1]/", &u));
	CHECK(!lw_http_parse_url("http://example.com:0/", &u));
	CHECK(!lw_http_parse_url("http://example.com:65536/", &u));
	CHECK(!lw_http_parse_url("http://example.com:/", &u));
	CHECK(!lw_http_parse_url("http://example.com:80x/", &u));
	CHECK(!lw_http_parse_url("http://example.com/a b", &u));
	CHECK(!lw_http_parse_url("http://example.com/a#frag", &u));
	CHECK(!lw_http_parse_url("http://example.com/\r\nX-Evil: 1", &u));
	CHECK(!lw_http_parse_url("http://exa%6dple.com/", &u));

	memset(long_host, 'a', sizeof long_host);
	memcpy(long_host, "http://", 7);
	long_host[sizeof long_host - 1] = '\0';
	CHECK(!lw_http_parse_url(long_host, &u));

	memset(long_path, 'a', sizeof long_path);
	memcpy(long_path, "http://h/", 9);
	long_path[sizeof long_path - 1] = '\0';
	CHECK(!lw_http_parse_url(long_path, &u));
}

/* ---- request text -------------------------------------------------------- */

static void test_request(void)
{
	struct lw_http_url u;
	char buf[512];
	size_t n;
	static const char get[] =
		"GET /dorequest.php HTTP/1.1\r\nHost: retroachievements.org\r\n"
		"User-Agent: LuWii/0 (test)\r\nAccept: */*\r\nConnection: close\r\n\r\n";
	static const char post[] =
		"POST /x?y HTTP/1.1\r\nHost: h:8080\r\nUser-Agent: UA\r\nAccept: */*\r\n"
		"Connection: close\r\nContent-Type: application/x-www-form-urlencoded\r\n"
		"Content-Length: 5\r\n\r\nr=a&b";
	static const char binary_body[] = { 'a', '\0', 'b' };

	CHECK(lw_http_parse_url("http://retroachievements.org/dorequest.php", &u));
	n = lw_http_format_request(buf, sizeof buf, &u, "LuWii/0 (test)", NULL, NULL, 0);
	CHECK(n == strlen(get) && strcmp(buf, get) == 0);
	/* Size query, then truncation: snprintf rules. */
	CHECK(lw_http_format_request(NULL, 0, &u, "LuWii/0 (test)", NULL, NULL, 0) == n);
	CHECK(lw_http_format_request(buf, 10, &u, "LuWii/0 (test)", NULL, NULL, 0) == n);
	CHECK(strlen(buf) == 9 && memcmp(buf, get, 9) == 0);

	CHECK(lw_http_parse_url("http://h:8080/x?y", &u));
	n = lw_http_format_request(buf, sizeof buf, &u, "UA", NULL, "r=a&b", 5);
	CHECK(n == strlen(post) && strcmp(buf, post) == 0);

	/* The body is copied byte for byte, NUL included. */
	n = lw_http_format_request(buf, sizeof buf, &u, "UA", "application/octet-stream",
	                           binary_body, sizeof binary_body);
	CHECK(n > 3 && memcmp(buf + n - 3, binary_body, 3) == 0);
	CHECK(strstr(buf, "Content-Type: application/octet-stream\r\nContent-Length: 3\r\n") != NULL);

	/* A header value must not be able to add headers. */
	CHECK(lw_http_format_request(buf, sizeof buf, &u, "UA\r\nX-Evil: 1", NULL, NULL, 0) == 0);
	CHECK(lw_http_format_request(buf, sizeof buf, &u, "", NULL, NULL, 0) == 0);
	CHECK(lw_http_format_request(buf, sizeof buf, &u, "UA", "text/plain\n", "x", 1) == 0);
}

/* ---- response parser ----------------------------------------------------- */

/* Feeds text in pieces of `step` bytes, then reports the end of the
 * connection if the parser still wants more (when close is true). */
static enum lw_http_parse parse(struct lw_http_parser *p, const char *text, size_t len,
                                size_t step, size_t max_body, int close)
{
	enum lw_http_parse r = LW_HTTP_PARSE_MORE;
	size_t i, n;

	lw_http_parser_init(p, max_body);
	for (i = 0; i < len && r == LW_HTTP_PARSE_MORE; i += n) {
		n = len - i < step ? len - i : step;
		r = lw_http_parser_feed(p, text + i, n);
	}
	if (r == LW_HTTP_PARSE_MORE && close)
		r = lw_http_parser_end(p);
	return r;
}

/* Every piece size gives the same status and body. */
static int parses_to(const char *text, size_t max_body, int close, int status, const char *body)
{
	struct lw_http_parser p;
	size_t len = strlen(text), step;
	int ok = 1;

	for (step = 1; step <= len; step++) {
		enum lw_http_parse r = parse(&p, text, len, step, max_body, close);

		if (r != LW_HTTP_PARSE_DONE || p.status != status || !p.body ||
		    p.body_len != strlen(body) || strcmp(p.body, body) != 0) {
			fprintf(stderr, "  piece size %lu: result %d, status %d, body \"%s\"\n",
			        (unsigned long)step, (int)r, p.status, p.body ? p.body : "(null)");
			ok = 0;
		}
		lw_http_parser_free(&p);
		if (!ok)
			break;
	}
	return ok;
}

/* Every piece size fails; *error gets the message. */
static int fails_with(const char *text, size_t max_body, int close, const char *error)
{
	struct lw_http_parser p;
	size_t len = strlen(text), step;
	int ok = 1;

	for (step = 1; step <= len; step++) {
		enum lw_http_parse r = parse(&p, text, len, step, max_body, close);

		if (r != LW_HTTP_PARSE_ERROR || !p.error || strcmp(p.error, error) != 0) {
			fprintf(stderr, "  piece size %lu: result %d, error \"%s\"\n",
			        (unsigned long)step, (int)r, p.error ? p.error : "(none)");
			ok = 0;
		}
		lw_http_parser_free(&p);
		if (!ok)
			break;
	}
	return ok;
}

static void test_parser_ok(void)
{
	char big[4000];
	size_t i;

	/* Content-Length, and bytes after the response are ignored. */
	CHECK(parses_to("HTTP/1.1 200 OK\r\nContent-Length: 11\r\nX-A: b\r\n\r\nhello worldEXTRA",
	                100, 0, 200, "hello world"));
	/* Same Content-Length twice is fine; header names ignore case. */
	CHECK(parses_to("HTTP/1.1 200 OK\r\ncontent-length: 2\r\nCONTENT-LENGTH:2  \r\n\r\nok",
	                100, 0, 200, "ok"));
	/* Chunked, with a chunk extension, a one-byte chunk and a trailer. */
	CHECK(parses_to("HTTP/1.1 200 OK\r\nTransfer-Encoding: Chunked\r\n\r\n"
	                "5;ext=1\r\nhello\r\n1\r\n \r\n5\r\nworld\r\n0\r\nX-T: 1\r\n\r\n",
	                100, 0, 200, "hello world"));
	/* Chunk sizes in hex, either case. */
	CHECK(parses_to("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
	                "A\r\n0123456789\r\nb\r\nabcdefghijk\r\n0\r\n\r\n",
	                100, 0, 200, "0123456789abcdefghijk"));
	/* Body until the connection closes. */
	CHECK(parses_to("HTTP/1.0 200 OK\r\nServer: x\r\n\r\nabc", 100, 1, 200, "abc"));
	/* 1xx skipped; a 404 is still a response. */
	CHECK(parses_to("HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 404 Not Found\r\n"
	                "Content-Length: 3\r\n\r\nnop", 100, 0, 404, "nop"));
	/* No body. */
	CHECK(parses_to("HTTP/1.1 204 No Content\r\n\r\n", 100, 0, 204, ""));
	CHECK(parses_to("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n", 100, 0, 200, ""));
	/* Bare LF line ends; status line without a reason. */
	CHECK(parses_to("HTTP/1.1 200\nContent-Length: 2\n\nok", 100, 0, 200, "ok"));
	/* Transfer-Encoding wins over Content-Length (RFC 7230, 3.3.3). */
	CHECK(parses_to("HTTP/1.1 200 OK\r\nContent-Length: 99\r\nTransfer-Encoding: chunked\r\n\r\n"
	                "2\r\nok\r\n0\r\n\r\n", 100, 0, 200, "ok"));
	/* Exactly at the size limit. */
	CHECK(parses_to("HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nabcd", 4, 0, 200, "abcd"));

	/* A body bigger than the first buffer the parser allocates. */
	memcpy(big, "HTTP/1.0 200 OK\r\n\r\n", 19);
	for (i = 19; i < sizeof big - 1; i++)
		big[i] = (char)('a' + i % 26);
	big[sizeof big - 1] = '\0';
	CHECK(parses_to(big, sizeof big, 1, 200, big + 19));
}

static void test_parser_errors(void)
{
	char long_line[1300];

	CHECK(fails_with("HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nabcde", 4, 0, "response too large"));
	CHECK(fails_with("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3\r\nabc\r\n3\r\ndef\r\n0\r\n\r\n",
	                 5, 0, "response too large"));
	CHECK(fails_with("HTTP/1.0 200 OK\r\n\r\nabcde", 4, 1, "response too large"));
	CHECK(fails_with("HTTP/1.1 200 OK\r\nContent-Length: 2\r\nContent-Length: 3\r\n\r\nabc",
	                 100, 0, "conflicting Content-Length"));
	CHECK(fails_with("HTTP/1.1 200 OK\r\nContent-Length: 1a\r\n\r\n", 100, 0, "bad Content-Length"));
	CHECK(fails_with("HTTP/1.1 200 OK\r\nContent-Length: -1\r\n\r\n", 100, 0, "bad Content-Length"));
	CHECK(fails_with("HTTP/1.1 200 OK\r\nContent-Length:\r\n\r\n", 100, 0, "bad Content-Length"));
	CHECK(fails_with("HTTP/1.1 200 OK\r\nContent-Length: 99999999999999999999\r\n\r\n", 100, 0,
	                 "bad Content-Length"));
	CHECK(fails_with("HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip, chunked\r\n\r\n", 100, 0,
	                 "unsupported Transfer-Encoding"));
	CHECK(fails_with("HTTP/2 200\r\n\r\n", 100, 0, "malformed status line"));
	CHECK(fails_with("HTTX/1.1 200 OK\r\n\r\n", 100, 0, "malformed status line"));
	CHECK(fails_with("HTTP/1.1 20\r\n\r\n", 100, 0, "malformed status line"));
	CHECK(fails_with("HTTP/1.1 099 Odd\r\n\r\n", 100, 0, "malformed status line"));
	CHECK(fails_with("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n", 100, 0, "bad chunk size"));
	CHECK(fails_with("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhelloX\r\n", 100, 0,
	                 "bad chunk end"));
	CHECK(fails_with("HTTP/1.1 200 OK\r\nNo-Colon\r\n\r\n", 100, 0, "malformed header line"));
	CHECK(fails_with("HTTP/1.1 200 OK\r\nBad Name: x\r\n\r\n", 100, 0, "malformed header line"));
	CHECK(fails_with("HTTP/1.1 200 OK\r\nA: b\r\n  folded\r\n\r\n", 100, 0, "folded header line"));
	/* The connection ends too soon. */
	CHECK(fails_with("HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\nhello", 100, 1,
	                 "connection closed before the response ended"));
	CHECK(fails_with("HTTP/1.1 200 OK\r\nContent-Le", 100, 1,
	                 "connection closed before the response ended"));
	CHECK(fails_with("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhel", 100, 1,
	                 "connection closed before the response ended"));

	{
		struct lw_http_parser p;
		static const char huge_chunk[] =
			"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n10000000000000005\r\nhello\r\n0\r\n\r\n";

		/* A chunk size that would wrap around 64 bits must not pass for 5,
		 * even with no practical size limit. */
		lw_http_parser_init(&p, (size_t)-1);
		CHECK(lw_http_parser_feed(&p, huge_chunk, strlen(huge_chunk)) == LW_HTTP_PARSE_ERROR);
		CHECK(p.error && strcmp(p.error, "response too large") == 0);
		lw_http_parser_free(&p);

		lw_http_parser_init(&p, 100);
		CHECK(lw_http_parser_end(&p) == LW_HTTP_PARSE_ERROR);
		CHECK(p.error && strcmp(p.error, "connection closed without a response") == 0);
		lw_http_parser_free(&p);

		/* A NUL byte inside a header line. */
		lw_http_parser_init(&p, 100);
		CHECK(lw_http_parser_feed(&p, "HTTP/1.1 200 OK\r\nA: \0b\r\n", 25) == LW_HTTP_PARSE_ERROR);
		lw_http_parser_free(&p);
	}

	memcpy(long_line, "HTTP/1.1 200 OK\r\nX: ", 20);
	memset(long_line + 20, 'x', sizeof long_line - 20);
	long_line[sizeof long_line - 1] = '\0';
	CHECK(fails_with(long_line, 100, 0, "header line too long"));
}

/* ---- redaction ----------------------------------------------------------- */

/* Redacts `in` and compares with `want`; also checks `secret` is gone. */
static int redacts_to(const char *in, const char *want, const char *secret)
{
	char out[512];
	size_t n = lw_http_redact(out, sizeof out, in, strlen(in));

	if (n != strlen(out) || strcmp(out, want) != 0 || (secret && strstr(out, secret))) {
		fprintf(stderr, "  redact(\"%s\") = \"%s\"\n", in, out);
		return 0;
	}
	return 1;
}

static void test_redact(void)
{
	char out[64];
	size_t cap;
	static const char long_secret[] = "u=Luiz&p=supersecretvalue&x=1";

	CHECK(redacts_to("r=login2&u=Luiz&p=hunter2", "r=login2&u=Luiz&p=[redacted]", "hunter2"));
	CHECK(redacts_to("t=abc123&u=x", "t=[redacted]&u=x", "abc123"));
	CHECK(redacts_to("Password=x1x&TOKEN=y2y&k=v", "Password=[redacted]&TOKEN=[redacted]&k=v", "x1x"));
	CHECK(redacts_to("/dorequest.php?r=login&t=abc", "/dorequest.php?r=login&t=[redacted]", "abc"));
	CHECK(redacts_to("p=", "p=[redacted]", NULL));
	/* Only those exact names: these are not secrets. */
	CHECK(redacts_to("pt=1&tp=2&up=3&passwords=4", "pt=1&tp=2&up=3&passwords=4", NULL));
	/* JSON, as the login answer. */
	CHECK(redacts_to("{\"Success\":true,\"User\":\"Luiz\",\"Token\":\"abc\\\"def\",\"Score\":5}",
	                 "{\"Success\":true,\"User\":\"Luiz\",\"Token\":\"[redacted]\",\"Score\":5}", "def"));
	CHECK(redacts_to("{ \"token\" : \"s3cr3t\" }", "{ \"token\" : \"[redacted]\" }", "s3cr3t"));
	CHECK(redacts_to("{\"password\":\"s3cr3t\"}", "{\"password\":\"[redacted]\"}", "s3cr3t"));
	/* "token" as a value is not a key. */
	CHECK(redacts_to("{\"a\":\"token\",\"b\":1}", "{\"a\":\"token\",\"b\":1}", NULL));
	/* A string that never ends: nothing after the key is copied. */
	CHECK(redacts_to("\"Token\":\"abcdef", "\"Token\":\"[redacted]", "abc"));

	/* Cut to fit: always NUL-terminated, never part of the secret. */
	for (cap = 1; cap <= sizeof out; cap++) {
		size_t n = lw_http_redact(out, cap, long_secret, strlen(long_secret));

		CHECK(n == strlen(out) && n < cap);
		CHECK(strstr(out, "super") == NULL && strstr(out, "secret") == NULL);
	}
	/* Negative controls: the checker itself reports a secret left in the
	 * output, and a wrong expectation. */
	fprintf(stderr, "  (two expected reports follow: negative controls)\n");
	CHECK(!redacts_to("x=hunter2", "x=hunter2", "hunter2"));
	CHECK(!redacts_to("p=hunter2", "p=hunter2", NULL));
}

int main(void)
{
	test_url();
	test_request();
	test_parser_ok();
	test_parser_errors();
	test_redact();
	if (failures) {
		fprintf(stderr, "test_http: %d check(s) failed\n", failures);
		return 1;
	}
	printf("test_http: all checks passed\n");
	return 0;
}
