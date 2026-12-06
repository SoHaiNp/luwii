/* HTTP/1.1 over plain TCP: the parts that do no I/O. URL parsing, the
 * request text, an incremental response parser and redaction of credentials
 * for logs. http_client.h sends and receives through the platform's sockets;
 * http_queue.h runs the requests outside the frame path.
 *
 * No TLS: the Wii has no practical TLS stack. The RetroAchievements server
 * answered plain HTTP when tried by hand in 2026-11 (RetroArch's Wii build
 * uses http:// too); nothing in this repository tests that yet. Only
 * "http://" URLs are accepted.
 */
#ifndef LUWII_CORE_HTTP_H
#define LUWII_CORE_HTTP_H

#include <stdbool.h>
#include <stddef.h>

/* The largest read ever asked of the socket layer. Larger reads fail on the
 * Wii (RetroArch issue 16184: "Load failed (-32)"). */
#define LW_HTTP_RECV_CHUNK (48u * 1024u)

#define LW_HTTP_HOST_MAX 256
#define LW_HTTP_PATH_MAX 1024
#define LW_HTTP_LINE_MAX 1024 /* status line, one header or one chunk-size line */

struct lw_http_url {
	char host[LW_HTTP_HOST_MAX]; /* a name or an IPv4 address */
	unsigned port;               /* 80 unless the URL gives one */
	char path[LW_HTTP_PATH_MAX]; /* with the query; "/" if the URL has none */
};

/* "http://host[:port][/path][?query]". false for any other scheme
 * (https included), user info ("user@"), IPv6 literals, an empty host, a
 * port outside 1..65535, a fragment, spaces or control characters, or
 * parts too long for struct lw_http_url. */
bool lw_http_parse_url(const char *url, struct lw_http_url *out);

/* Writes the request: GET when body is NULL, POST otherwise (with
 * Content-Type and Content-Length; content_type NULL means
 * application/x-www-form-urlencoded). Always "Connection: close".
 *
 * Returns the full length of the request (headers and body), as snprintf
 * does: the request is complete only if that is less than cap; buf may be
 * NULL when cap is 0. The text is NUL-terminated when cap > 0. Returns 0 if
 * user_agent is empty or a header value holds a control character (CR or LF
 * would let a value inject headers). */
size_t lw_http_format_request(char *buf, size_t cap, const struct lw_http_url *url,
                              const char *user_agent, const char *content_type,
                              const char *body, size_t body_len);

enum lw_http_parse {
	LW_HTTP_PARSE_MORE, /* give it more bytes */
	LW_HTTP_PARSE_DONE, /* status and body complete */
	LW_HTTP_PARSE_ERROR /* malformed or too large: see error */
};

/* Response parser. Bodies delimited by Content-Length, by chunked transfer
 * coding or by the end of the connection. 1xx responses are skipped; 204
 * and 304 have no body. Any transfer coding other than "chunked" is an
 * error (the request never asks for compression). */
struct lw_http_parser {
	int status;        /* e.g. 200, once the status line is read */
	char *body;        /* malloc'd and NUL-terminated (also when empty) once
	                    * DONE; lw_http_parser_free frees it unless the
	                    * caller takes it (and sets this to NULL) */
	size_t body_len;
	const char *error; /* static text, set with LW_HTTP_PARSE_ERROR */

	/* Private. */
	size_t max_body;
	size_t body_cap;
	int state;
	unsigned headers;
	bool chunked, have_length;
	unsigned long long length; /* Content-Length, or what is left of a chunk */
	size_t line_len;
	char line[LW_HTTP_LINE_MAX];
};

/* max_body: the largest body accepted (larger is an error). */
void lw_http_parser_init(struct lw_http_parser *p, size_t max_body);
/* Bytes as they arrive, in pieces of any size. Bytes after the end of the
 * response are ignored. */
enum lw_http_parse lw_http_parser_feed(struct lw_http_parser *p, const char *data, size_t len);
/* The peer closed the connection: DONE if the response was complete (or
 * its body runs to the end of the connection), ERROR otherwise. */
enum lw_http_parse lw_http_parser_end(struct lw_http_parser *p);
void lw_http_parser_free(struct lw_http_parser *p);

/* Copies in[0..len) to out for a log line, with the values of credentials
 * replaced by "[redacted]":
 *   - form fields (body or query) p, t, password, token, in any case, as
 *     rcheevos sends them ("u=name&p=secret" -> "u=name&p=[redacted]");
 *   - JSON string members "Token" and "Password", in any case, as the
 *     server answers a login.
 * out is always NUL-terminated (when cap > 0) and cut to fit; a value is
 * never cut in a way that leaves part of a secret. Returns the length
 * written. */
size_t lw_http_redact(char *out, size_t cap, const char *in, size_t len);

/* n bytes of p set to 0, in a way the compiler keeps: for memory that held
 * a request (its password or token) before it is freed or reused. */
void lw_http_wipe(void *p, size_t n);

#endif
