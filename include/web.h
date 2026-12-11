/*
 * MIT License
 *
 * Copyright (c) 2026 Rio okta kusuma
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files, to deal in the Software
 * without restriction, including without limitation the rights to use, copy,
 * modify, merge, publish, distribute, sublicense, and/or sell copies of the
 * Software, and to permit persons to whom the Software is furnished to do so,
 * subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#ifndef RIOOS_WEB_H
#define RIOOS_WEB_H

#include "types.h"

/*
 * The web engine of the Browser app (gui/apps/browser.cpp): URLs, a small HTTP/1.1 client and an HTML reader that lays a page out
 * as styled lines of text. Plain portable C++17 without any kernel dependency except gui::plat_alloc / plat_free (gui/platform.h),
 * so everything here is exercised off target by tests/web_host_test.cpp.
 *
 * What it is: text, headings, paragraphs, lists, quotes, preformatted blocks, rules, links, simple tables (cells in a row run on
 * one line), image alt text. What it is not: no CSS, no scripts, no images, no forms, no cookies, no frames.
 */

namespace web {

/* ---- errors (fetch results, parser results) ---------------------------------------------------------------------------------- */
enum
{
    E_OK = 0,
    E_URL = -1,             /* the address can not be read */
    E_SCHEME = -2,          /* a scheme this browser does not open (mailto:, ftp:, ...) */
    E_LONG = -3,            /* the address is too long */
    E_NONET = -4,           /* the network is not up */
    E_RESOLVE = -5,         /* the name does not resolve */
    E_CONNECT = -6,         /* TCP connection refused / timed out */
    E_TLS = -7,             /* TLS handshake or certificate check failed */
    E_SEND = -8,
    E_RECV = -9,            /* the connection broke before a response arrived */
    E_TIMEOUT = -10,        /* the server stopped answering */
    E_PROTO = -11,          /* the answer is not HTTP */
    E_REDIRECT = -12,       /* too many redirects, or a redirect to nowhere */
    E_CANCEL = -13,         /* the user stopped it */
    E_NOMEM = -14,
    E_ENCODING = -15,       /* Content-Encoding / Transfer-Encoding this client can not undo */
    E_BIG = -16             /* header block too large */
};
const char* error_text(int code);                       /* a short Indonesian sentence */

/* ---- URL ---------------------------------------------------------------------------------------------------------------------- */
enum { URL_MAX = 1024, HOST_MAX = 128 };
enum { SCH_NONE = 0, SCH_HTTP, SCH_HTTPS, SCH_FILE, SCH_ABOUT };

struct Url
{
    int scheme;             /* SCH_* */
    char host[HOST_MAX];    /* lower case; an IPv6 literal without the brackets; empty for file: and about: */
    int port;               /* http / https: the port in use (80 / 443 by default) */
    int ipv6;               /* host is an IPv6 literal */
    char path[URL_MAX];     /* http / https / file: "/..." with the query, percent encoded; about: the page name ("home") */
    char frag[96];          /* the part after '#' (without it) */
};

/* 0 on success, E_URL, E_SCHEME, E_LONG. The scheme must be http, https, file or about. */
int url_parse(const char* text, Url* out);
/* "scheme://host[:port]path" (the fragment is not part of it); "about:name"; "file://path". E_LONG when it does not fit */
int url_format(const Url* u, char* out, int cap);
/* the address `ref` (a link) points to when it stands on page `base`: absolute (scheme://...), //host/path, /path, ?query, #fragment,
   relative path with . and .. segments. The result is canonical and keeps a fragment as "#name". 0, E_URL, E_SCHEME, E_LONG */
int url_resolve(const char* base, const char* ref, char* out, int cap);
/* what was typed in the address bar: a full address, "/path" (a local file), or a host name ("example.com", "10.0.2.2:8080/x") that
   gets http:// (IP addresses, localhost, names without a dot, local names, an explicit port other than 443) or https:// */
int url_from_input(const char* typed, char* out, int cap);
/* the fragment of a canonical address: the text after '#', or 0 */
const char* url_fragment(const char* url);
/* cuts "#..." off */
void url_strip_fragment(char* url);
/* undoes %XX in a path (the query is cut off first) for the file system; 0 on success, -1 when it does not fit or holds a NUL */
int url_file_path(const char* path, char* out, int cap);
/* a host that is an IPv4 dotted quad */
int host_is_ipv4(const char* host);

/* ---- HTTP ----------------------------------------------------------------------------------------------------------------------- */
struct HttpHead
{
    int status;                         /* 200 */
    char reason[40];
    long long content_length;           /* -1 when not given */
    int chunked;
    int close;                          /* Connection: close */
    int encoded;                        /* Content-Encoding or Transfer-Encoding other than identity / chunked */
    char location[URL_MAX];
    char ctype[64];                     /* media type without parameters, lower case */
    char charset[24];                   /* lower case */
};

enum { HP_E_BAD = -1, HP_E_BIG = -2, HP_E_TRUNC = -3, HP_E_NOHEAD = -4 };
/* body bytes go here; a non-zero return stops the parser ("enough") */
typedef int (*HttpSink)(void* ctx, const uint8_t* data, int n);

struct HttpParser
{
    int state;
    int head_done;                      /* the header block of the final response is complete (head is valid) */
    HttpHead head;
    char line[2048];
    int llen, overflow;
    int hdr_bytes, hdr_lines;
    long long remain;
    long long body_bytes;               /* bytes handed to the sink */
};
void http_parser_init(HttpParser* p);
/* feed bytes as they arrive (any split). 0: need more, 1: the message is complete, 2: the sink asked to stop, < 0: HP_E_* */
int http_parser_feed(HttpParser* p, const uint8_t* data, int n, HttpSink sink, void* ctx);
/* the connection closed: 1 when that completes the message (body until close, or already complete), < 0 HP_E_TRUNC / HP_E_NOHEAD */
int http_parser_eof(HttpParser* p);
/* GET request for u (http / https), HTTP/1.1, Connection: close; length or -1 when it does not fit */
int http_build_request(const Url* u, char* out, int cap);

/* ---- fetching a page (redirects, limits, cancel) over a transport the platform supplies ----------------------------------- */
enum { PH_IDLE = 0, PH_RESOLVE, PH_CONNECT, PH_TLS, PH_SEND, PH_WAIT, PH_BODY };
enum { RECV_TIMEOUT = -110 };

struct Transport
{
    void* ctx;
    /* DNS + TCP (+ TLS when tls): 0 or a negative E_* code; `msg` may be set to a short detail (copied into FetchResult::message) */
    int (*connect)(void* ctx, const char* host, int port, int tls, int ipv6, char* msg, int msg_cap);
    int (*send)(void* ctx, const uint8_t* data, int n);                    /* n, or negative */
    int (*recv)(void* ctx, uint8_t* buf, int cap, int timeout_ms);         /* > 0 bytes, 0 closed, RECV_TIMEOUT, other negative: broken */
    void (*close)(void* ctx);
    int (*cancelled)(void* ctx);                                           /* non-zero: give up */
    uint32_t (*now)(void* ctx);                                            /* ms, monotonic */
    void (*progress)(void* ctx, int phase, long long bytes);               /* may be 0 */
};
struct FetchLimits
{
    int max_body;                       /* bytes kept (the rest is dropped and `truncated` is set) */
    int max_redirects;
    int idle_ms;                        /* no byte for this long: E_TIMEOUT */
    int total_ms;                       /* the whole page may take at most this long */
};
struct FetchResult
{
    int error;                          /* E_OK or E_* */
    char message[96];                   /* detail of the failure */
    int status;                         /* HTTP status of the answer shown */
    char url[URL_MAX];                  /* the final address (after redirects) */
    char ctype[64];
    char charset[24];
    uint8_t* body;                      /* plat_alloc'ed, one spare byte after body_len; 0 when empty */
    int body_len;
    int truncated;                      /* the body was longer than max_body */
    int incomplete;                     /* the connection ended before the announced end */
    int redirects;
};
int fetch(const char* url, Transport* t, const FetchLimits* lim, FetchResult* out);    /* returns out->error */
void fetch_result_free(FetchResult* r);

/* ---- documents ------------------------------------------------------------------------------------------------------------------ */
enum { WS_BODY = 0, WS_BOLD, WS_H1, WS_H2, WS_H3, WS_MONO, WS_SMALL, WS_COUNT };      /* text styles; the app maps them to fonts */
enum { RF_LINK = 1, RF_MUTED = 2 };                                                    /* run flags */
enum { LN_TEXT = 0, LN_RULE = 1 };

struct Run
{
    int x, w;               /* Q6 px from the left of the page */
    int off;                /* text in the pool (zero terminated) */
    uint16_t len;
    uint8_t style, flags;
    int dy;                 /* Q6: where the run's line box starts inside the line */
    int link;               /* index in the link table, -1 none */
};
struct Line
{
    int y, h;               /* Q6 */
    int first, count;       /* runs */
    uint8_t kind;           /* LN_* */
    uint8_t quote;          /* block quote depth */
    uint16_t pad;
    int x0, x1;             /* LN_RULE: extent */
};

/* How the page is measured and when to give the CPU back. All sizes Q6 (1/64 pixel). */
struct LayoutEnv
{
    void* ctx;
    int width;                                                              /* page width */
    int margin;                                                             /* left and right margin */
    int (*measure)(void* ctx, int style, const char* s, int len);           /* width of the UTF-8 text */
    void (*metrics)(void* ctx, int style, int* line_h, int* baseline);      /* line box height and baseline offset of a style */
    uint32_t (*now)(void* ctx);                                             /* ms; 0: doc_step never yields */
};

struct Doc;
Doc* doc_new(const LayoutEnv* env);
void doc_free(Doc* d);
/* The data is borrowed: it has to stay valid until doc_free. `charset` (lower case, may be 0) comes from the HTTP header; `base` is the
   address of the page (links are resolved against it). */
void doc_begin_html(Doc* d, const uint8_t* data, int len, const char* charset, const char* base);
void doc_begin_text(Doc* d, const uint8_t* data, int len, const char* charset);
/* lays out for at most budget_ms (0: until done); 1 when the whole input has been laid out */
int doc_step(Doc* d, uint32_t budget_ms);
int doc_done(const Doc* d);
int doc_failed(const Doc* d);                      /* ran out of memory or hit a size limit: what is there is shown */
int doc_limit_hit(const Doc* d);                   /* the page was cut because it is too long */
const char* doc_title(const Doc* d);
int doc_height(const Doc* d);                      /* Q6, of what has been laid out so far */
int doc_line_count(const Doc* d);
const Line* doc_line(const Doc* d, int i);
const Run* doc_run(const Doc* d, int i);
const char* doc_text(const Doc* d, int off);
int doc_first_line_at(const Doc* d, int y);        /* first line whose bottom is below y (== line count when none) */
int doc_link_count(const Doc* d);
const char* doc_link_url(const Doc* d, int i);
/* the link under (x, y) (Q6 page coordinates); `tol` widens the hit box (Q6) */
int doc_hit(const Doc* d, int x, int y, int tol);
int doc_anchor(const Doc* d, const char* name, int* y);   /* 1 and the y of #name */
const char* doc_refresh_url(const Doc* d, int* delay_s);  /* <meta http-equiv=refresh>: resolved address or 0 */

/* characters (web_chars.cpp) */
/* a code point as the fonts can show it: bytes written to out (<= 8), 0 = nothing to show, -1 = not available */
int char_map(unsigned cp, char* out);
unsigned entity_lookup(const char* name, int len);   /* 0 when unknown */
unsigned cp1252_to_unicode(unsigned char b);
/* next code point of UTF-8 (invalid bytes give U+FFFD and advance by one) */
unsigned utf8_decode(const uint8_t** p, const uint8_t* end);
int utf8_valid(const uint8_t* s, int n);
int is_space_cp(unsigned cp);

}   /* namespace web */

#endif
