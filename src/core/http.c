#include "core/http.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- small helpers (no strings.h: it is not C99) ------------------------- */

static int lower(int c)
{
	return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
}

/* a[0..alen) equals the lowercase word b, ignoring case. */
static bool word_is(const char *a, size_t alen, const char *b)
{
	size_t i;

	if (strlen(b) != alen)
		return false;
	for (i = 0; i < alen; i++)
		if (lower((unsigned char)a[i]) != b[i])
			return false;
	return true;
}

static bool is_ctl(int c)
{
	return (c >= 0 && c < 0x20) || c == 0x7f;
}

static bool has_ctl(const char *s)
{
	for (; *s; s++)
		if (is_ctl((unsigned char)*s))
			return true;
	return false;
}

static bool is_digit(int c)
{
	return c >= '0' && c <= '9';
}

/* ---- URL ----------------------------------------------------------------- */

static bool host_char(int c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || is_digit(c) ||
	       c == '-' || c == '.' || c == '_';
}

bool lw_http_parse_url(const char *url, struct lw_http_url *out)
{
	const char *p, *host, *path;
	size_t host_len, path_len;
	unsigned long port = 80;

	if (!url || !out || strlen(url) < 7 || !word_is(url, 7, "http://"))
		return false;
	for (p = url; *p; p++)
		if (is_ctl((unsigned char)*p) || *p == ' ' || *p == '#')
			return false;

	host = url + 7;
	for (p = host; host_char((unsigned char)*p); p++)
		;
	host_len = (size_t)(p - host);
	if (host_len == 0 || host_len >= LW_HTTP_HOST_MAX)
		return false;

	if (*p == ':') {
		p++;
		if (!is_digit((unsigned char)*p))
			return false;
		port = 0;
		while (is_digit((unsigned char)*p)) {
			port = port * 10 + (unsigned long)(*p - '0');
			if (port > 65535)
				return false;
			p++;
		}
		if (port == 0)
			return false;
	}
	/* Anything else here ('@', '[', '%'...) is a form we do not accept. */
	if (*p != '\0' && *p != '/' && *p != '?')
		return false;

	path = p;
	path_len = strlen(path) + (*path == '/' ? 0 : 1); /* "/" added when missing */
	if (path_len >= LW_HTTP_PATH_MAX)
		return false;

	memcpy(out->host, host, host_len);
	out->host[host_len] = '\0';
	out->port = (unsigned)port;
	if (*path == '/') {
		strcpy(out->path, path);
	} else {
		out->path[0] = '/';
		strcpy(out->path + 1, path);
	}
	return true;
}

/* ---- request ------------------------------------------------------------- */

struct writer {
	char *buf;
	size_t cap, len;
};

static void put(struct writer *w, const char *s, size_t n)
{
	if (w->len < w->cap) {
		size_t room = w->cap - w->len;
		memcpy(w->buf + w->len, s, n < room ? n : room);
	}
	w->len += n;
}

static void put_str(struct writer *w, const char *s)
{
	put(w, s, strlen(s));
}

size_t lw_http_format_request(char *buf, size_t cap, const struct lw_http_url *url,
                              const char *user_agent, const char *content_type,
                              const char *body, size_t body_len)
{
	struct writer w;
	char num[32];

	if (!content_type)
		content_type = "application/x-www-form-urlencoded";
	if (!url || !user_agent || !*user_agent || has_ctl(user_agent) ||
	    has_ctl(content_type) || has_ctl(url->host) || has_ctl(url->path) ||
	    strchr(url->path, ' ') || url->path[0] != '/' || !url->host[0])
		return 0;

	w.buf = buf;
	w.cap = buf ? cap : 0;
	w.len = 0;

	put_str(&w, body ? "POST " : "GET ");
	put_str(&w, url->path);
	put_str(&w, " HTTP/1.1\r\nHost: ");
	put_str(&w, url->host);
	if (url->port != 80) {
		snprintf(num, sizeof num, ":%u", url->port);
		put_str(&w, num);
	}
	put_str(&w, "\r\nUser-Agent: ");
	put_str(&w, user_agent);
	put_str(&w, "\r\nAccept: */*\r\nConnection: close\r\n");
	if (body) {
		put_str(&w, "Content-Type: ");
		put_str(&w, content_type);
		snprintf(num, sizeof num, "\r\nContent-Length: %llu\r\n", (unsigned long long)body_len);
		put_str(&w, num);
	}
	put_str(&w, "\r\n");
	if (body)
		put(&w, body, body_len);

	if (w.cap > 0)
		w.buf[w.len < w.cap ? w.len : w.cap - 1] = '\0';
	return w.len;
}

/* ---- response parser ----------------------------------------------------- */

enum {
	ST_STATUS,      /* waiting for the status line */
	ST_HEADERS,
	ST_BODY_LENGTH, /* Content-Length bytes */
	ST_BODY_CLOSE,  /* until the connection closes */
	ST_CHUNK_SIZE,
	ST_CHUNK_DATA,
	ST_CHUNK_END,   /* the CRLF after a chunk's data */
	ST_TRAILERS,
	ST_DONE,
	ST_ERROR
};

#define MAX_HEADERS 100

void lw_http_parser_init(struct lw_http_parser *p, size_t max_body)
{
	memset(p, 0, sizeof *p);
	/* Room for the NUL and for doubling without overflow. */
	p->max_body = max_body < SIZE_MAX / 4 ? max_body : SIZE_MAX / 4;
	p->state = ST_STATUS;
}

void lw_http_parser_free(struct lw_http_parser *p)
{
	free(p->body);
	p->body = NULL;
	p->body_len = p->body_cap = 0;
}

static enum lw_http_parse fail(struct lw_http_parser *p, const char *msg)
{
	p->state = ST_ERROR;
	p->error = msg;
	return LW_HTTP_PARSE_ERROR;
}

static bool reserve(struct lw_http_parser *p, size_t need)
{
	size_t cap;
	char *grown;

	if (need <= p->body_cap)
		return true;
	cap = p->body_cap ? p->body_cap : 1024;
	while (cap < need)
		cap *= 2;
	if (cap > p->max_body + 1)
		cap = p->max_body + 1;
	grown = realloc(p->body, cap);
	if (!grown) {
		fail(p, "out of memory");
		return false;
	}
	p->body = grown;
	p->body_cap = cap;
	return true;
}

static bool append(struct lw_http_parser *p, const char *data, size_t n)
{
	if (n > p->max_body - p->body_len) {
		fail(p, "response too large");
		return false;
	}
	if (!reserve(p, p->body_len + n + 1))
		return false;
	memcpy(p->body + p->body_len, data, n);
	p->body_len += n;
	p->body[p->body_len] = '\0';
	return true;
}

static enum lw_http_parse finish(struct lw_http_parser *p)
{
	if (!reserve(p, p->body_len + 1))
		return LW_HTTP_PARSE_ERROR;
	p->body[p->body_len] = '\0';
	p->state = ST_DONE;
	return LW_HTTP_PARSE_DONE;
}

static enum lw_http_parse status_line(struct lw_http_parser *p)
{
	const char *l = p->line;

	/* "HTTP/1.x NNN[ reason]" */
	if (strncmp(l, "HTTP/1.", 7) != 0 || !is_digit((unsigned char)l[7]) || l[8] != ' ' ||
	    !is_digit((unsigned char)l[9]) || !is_digit((unsigned char)l[10]) ||
	    !is_digit((unsigned char)l[11]) || (l[12] != '\0' && l[12] != ' '))
		return fail(p, "malformed status line");
	p->status = (l[9] - '0') * 100 + (l[10] - '0') * 10 + (l[11] - '0');
	if (p->status < 100)
		return fail(p, "malformed status line");
	p->headers = 0;
	p->chunked = p->have_length = false;
	p->length = 0;
	p->state = ST_HEADERS;
	return LW_HTTP_PARSE_MORE;
}

static enum lw_http_parse end_of_headers(struct lw_http_parser *p)
{
	if (p->status < 200) { /* 1xx: the real response follows */
		p->state = ST_STATUS;
		return LW_HTTP_PARSE_MORE;
	}
	if (p->status == 204 || p->status == 304)
		return finish(p);
	if (p->chunked) {
		p->state = ST_CHUNK_SIZE;
		return LW_HTTP_PARSE_MORE;
	}
	if (p->have_length) {
		if (p->length > p->max_body)
			return fail(p, "response too large");
		if (p->length == 0)
			return finish(p);
		/* Grow as the body arrives: a header alone must not reserve
		 * megabytes. */
		if (!reserve(p, (size_t)(p->length < 65536 ? p->length + 1 : 65536)))
			return LW_HTTP_PARSE_ERROR;
		p->state = ST_BODY_LENGTH;
		return LW_HTTP_PARSE_MORE;
	}
	p->state = ST_BODY_CLOSE;
	return LW_HTTP_PARSE_MORE;
}

static enum lw_http_parse header_line(struct lw_http_parser *p)
{
	char *l = p->line, *colon, *value, *end;
	size_t name_len, i;
	unsigned long long n;

	if (p->line_len == 0)
		return end_of_headers(p);
	if (++p->headers > MAX_HEADERS)
		return fail(p, "too many headers");
	if (l[0] == ' ' || l[0] == '\t')
		return fail(p, "folded header line");
	colon = strchr(l, ':');
	if (!colon || colon == l)
		return fail(p, "malformed header line");
	name_len = (size_t)(colon - l);
	for (i = 0; i < name_len; i++)
		if (l[i] == ' ' || l[i] == '\t')
			return fail(p, "malformed header line");

	value = colon + 1;
	while (*value == ' ' || *value == '\t')
		value++;
	end = value + strlen(value);
	while (end > value && (end[-1] == ' ' || end[-1] == '\t'))
		*--end = '\0';

	if (word_is(l, name_len, "content-length")) {
		if (!*value || strlen(value) > 19)
			return fail(p, "bad Content-Length");
		for (n = 0; *value; value++) {
			if (!is_digit((unsigned char)*value))
				return fail(p, "bad Content-Length");
			n = n * 10 + (unsigned long long)(*value - '0');
		}
		if (p->have_length && n != p->length)
			return fail(p, "conflicting Content-Length");
		p->have_length = true;
		p->length = n;
	} else if (word_is(l, name_len, "transfer-encoding")) {
		if (!word_is(value, strlen(value), "chunked"))
			return fail(p, "unsupported Transfer-Encoding");
		p->chunked = true;
	}
	return LW_HTTP_PARSE_MORE;
}

static int hex_value(int c)
{
	if (is_digit(c))
		return c - '0';
	c = lower(c);
	return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

static enum lw_http_parse chunk_size_line(struct lw_http_parser *p)
{
	const char *l = p->line;
	unsigned long long n = 0;
	size_t digits = 0;
	int h;

	while ((h = hex_value((unsigned char)*l)) >= 0) {
		if (n > p->max_body / 16) /* n * 16 would exceed the limit (or overflow) */
			return fail(p, "response too large");
		n = n * 16 + (unsigned long long)h;
		digits++;
		l++;
	}
	while (*l == ' ' || *l == '\t')
		l++;
	if (digits == 0 || (*l != '\0' && *l != ';')) /* ";..." is a chunk extension */
		return fail(p, "bad chunk size");
	if (n == 0) {
		p->state = ST_TRAILERS;
		return LW_HTTP_PARSE_MORE;
	}
	if (n > p->max_body - p->body_len)
		return fail(p, "response too large");
	p->length = n;
	p->state = ST_CHUNK_DATA;
	return LW_HTTP_PARSE_MORE;
}

static enum lw_http_parse on_line(struct lw_http_parser *p)
{
	switch (p->state) {
	case ST_STATUS:
		return status_line(p);
	case ST_HEADERS:
		return header_line(p);
	case ST_CHUNK_SIZE:
		return chunk_size_line(p);
	case ST_CHUNK_END:
		if (p->line_len != 0)
			return fail(p, "bad chunk end");
		p->state = ST_CHUNK_SIZE;
		return LW_HTTP_PARSE_MORE;
	case ST_TRAILERS:
		if (p->line_len == 0)
			return finish(p);
		if (++p->headers > MAX_HEADERS)
			return fail(p, "too many headers");
		return LW_HTTP_PARSE_MORE;
	default:
		return fail(p, "internal parser error");
	}
}

enum lw_http_parse lw_http_parser_feed(struct lw_http_parser *p, const char *data, size_t len)
{
	size_t i = 0, n;
	enum lw_http_parse r;

	while (i < len) {
		switch (p->state) {
		case ST_DONE:
			return LW_HTTP_PARSE_DONE; /* the rest is not ours */
		case ST_ERROR:
			return LW_HTTP_PARSE_ERROR;
		case ST_BODY_LENGTH:
		case ST_CHUNK_DATA:
			n = len - i < p->length ? len - i : (size_t)p->length;
			if (!append(p, data + i, n))
				return LW_HTTP_PARSE_ERROR;
			i += n;
			p->length -= n;
			if (p->length == 0) {
				if (p->state == ST_BODY_LENGTH)
					return finish(p);
				p->state = ST_CHUNK_END;
			}
			break;
		case ST_BODY_CLOSE:
			if (!append(p, data + i, len - i))
				return LW_HTTP_PARSE_ERROR;
			i = len;
			break;
		default: { /* line states */
			char c = data[i++];

			if (c == '\n') {
				if (p->line_len > 0 && p->line[p->line_len - 1] == '\r')
					p->line_len--;
				p->line[p->line_len] = '\0';
				r = on_line(p);
				p->line_len = 0;
				if (r != LW_HTTP_PARSE_MORE)
					return r;
			} else if (c == '\0') {
				return fail(p, "NUL byte in a header");
			} else if (p->line_len >= LW_HTTP_LINE_MAX - 1) {
				return fail(p, "header line too long");
			} else {
				p->line[p->line_len++] = c;
			}
			break;
		}
		}
	}
	if (p->state == ST_DONE)
		return LW_HTTP_PARSE_DONE;
	return p->state == ST_ERROR ? LW_HTTP_PARSE_ERROR : LW_HTTP_PARSE_MORE;
}

enum lw_http_parse lw_http_parser_end(struct lw_http_parser *p)
{
	switch (p->state) {
	case ST_DONE:
		return LW_HTTP_PARSE_DONE;
	case ST_ERROR:
		return LW_HTTP_PARSE_ERROR;
	case ST_BODY_CLOSE:
		return finish(p);
	case ST_STATUS:
		if (p->status == 0 && p->line_len == 0)
			return fail(p, "connection closed without a response");
		/* fall through */
	default:
		return fail(p, "connection closed before the response ended");
	}
}

/* ---- redaction ----------------------------------------------------------- */

static const char *const FORM_SECRETS[] = { "p", "t", "password", "token" };
static const char *const JSON_SECRETS[] = { "token", "password" };
#define REDACTED "[redacted]"

static bool is_secret(const char *s, size_t n, const char *const *list, size_t count)
{
	size_t i;

	for (i = 0; i < count; i++)
		if (word_is(s, n, list[i]))
			return true;
	return false;
}

/* Copies what fits (keeping room for the NUL); false if something was cut. */
static bool emit(char *out, size_t cap, size_t *o, const char *s, size_t n)
{
	size_t room = cap - 1 - *o;
	bool all = n <= room;

	if (!all)
		n = room;
	memcpy(out + *o, s, n);
	*o += n;
	return all;
}

static size_t skip_spaces(const char *in, size_t i, size_t len)
{
	while (i < len && (in[i] == ' ' || in[i] == '\t' || in[i] == '\r' || in[i] == '\n'))
		i++;
	return i;
}

size_t lw_http_redact(char *out, size_t cap, const char *in, size_t len)
{
	size_t i = 0, o = 0, k, v;

	if (cap == 0)
		return 0;
	while (i < len) {
		/* A form field starts the text or follows '&' or '?'. */
		if (i == 0 || in[i - 1] == '&' || in[i - 1] == '?') {
			for (k = i; k < len && in[k] != '=' && in[k] != '&'; k++)
				;
			if (k < len && in[k] == '=' &&
			    is_secret(in + i, k - i, FORM_SECRETS, sizeof FORM_SECRETS / sizeof *FORM_SECRETS)) {
				if (!emit(out, cap, &o, in + i, k + 1 - i) ||
				    !emit(out, cap, &o, REDACTED, strlen(REDACTED)))
					break;
				for (i = k + 1; i < len && in[i] != '&'; i++)
					;
				continue;
			}
		}
		/* A JSON member: "key" : "value". */
		if (in[i] == '"') {
			for (k = i + 1; k < len && in[k] != '"'; k++)
				;
			if (k < len &&
			    is_secret(in + i + 1, k - i - 1, JSON_SECRETS, sizeof JSON_SECRETS / sizeof *JSON_SECRETS)) {
				v = skip_spaces(in, k + 1, len);
				if (v < len && in[v] == ':') {
					v = skip_spaces(in, v + 1, len);
					if (v < len && in[v] == '"') {
						if (!emit(out, cap, &o, in + i, v + 1 - i) ||
						    !emit(out, cap, &o, REDACTED, strlen(REDACTED)))
							break;
						for (v++; v < len && in[v] != '"'; v++)
							if (in[v] == '\\' && v + 1 < len)
								v++;
						if (v < len && !emit(out, cap, &o, "\"", 1))
							break;
						i = v < len ? v + 1 : len;
						continue;
					}
				}
			}
		}
		if (!emit(out, cap, &o, in + i, 1))
			break;
		i++;
	}
	out[o] = '\0';
	return o;
}

void lw_http_wipe(void *p, size_t n)
{
	volatile unsigned char *q = p;

	while (n--)
		*q++ = 0;
}
