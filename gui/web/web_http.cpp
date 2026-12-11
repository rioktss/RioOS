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
#include "web.h"
#include "gui/platform.h"

/*
 * HTTP/1.1 client side: an incremental response parser (any split of the byte stream, Content-Length, chunked, body until close),
 * the request, and fetch() which ties both to a transport and follows redirects.
 */

namespace web
{

namespace
{
enum
{
    S_STATUS = 0,
    S_HEADERS,
    S_BODY_LEN,
    S_BODY_CLOSE,
    S_CHUNK_SIZE,
    S_CHUNK_DATA,
    S_CHUNK_CRLF,
    S_TRAILER,
    S_DONE,
    S_ERROR
};

enum { HEAD_LIMIT = 65536, LINE_LIMIT = 200 };
const long long MAX_LEN = 1LL << 40;

char lc(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
int is_digit(char c) { return c >= '0' && c <= '9'; }
int slen(const char* s)
{
    int n = 0;
    while (s[n]) ++n;
    return n;
}

void clear_head(HttpHead* h)
{
    h->status = 0;
    h->reason[0] = 0;
    h->content_length = -1;
    h->chunked = 0;
    h->close = 0;
    h->encoded = 0;
    h->location[0] = 0;
    h->ctype[0] = 0;
    h->charset[0] = 0;
}

/* appends bytes of the stream to p->line up to the next '\n'; 1 when a whole line is there (CR removed, zero terminated) */
int read_line(HttpParser* p, const uint8_t* d, int n, int* pos, int counted)
{
    while (*pos < n)
    {
        uint8_t c = d[(*pos)++];
        if (counted) ++p->hdr_bytes;
        if (c == '\n')
        {
            if (p->llen > 0 && p->line[p->llen - 1] == '\r') --p->llen;
            p->line[p->llen] = 0;
            p->llen = 0;
            return 1;
        }
        if (p->llen < (int)sizeof(p->line) - 1) p->line[p->llen++] = (char)c;
        else p->overflow = 1;
    }
    return 0;
}

/* counts the tokens of the comma separated list `v` that are neither `a` nor `b` (case-insensitive); *found_a tells whether `a` was there */
int count_tokens(const char* v, const char* a, const char* b, int* found_a)
{
    int others = 0;
    if (found_a) *found_a = 0;
    const char* p = v;
    while (*p)
    {
        while (*p == ' ' || *p == '\t' || *p == ',') ++p;
        const char* s = p;
        while (*p && *p != ',' && *p != ' ' && *p != '\t' && *p != ';') ++p;
        int len = (int)(p - s);
        while (*p && *p != ',') ++p;
        if (len == 0) continue;
        int is_a = len == slen(a), is_b = len == slen(b);
        for (int i = 0; i < len; ++i)
        {
            if (is_a && lc(s[i]) != a[i]) is_a = 0;
            if (is_b && lc(s[i]) != b[i]) is_b = 0;
        }
        if (is_a && found_a) *found_a = 1;
        if (!is_a && !is_b) ++others;
    }
    return others;
}

int name_is(const char* name, const char* lit)
{
    int i = 0;
    for (; lit[i]; ++i)
        if (name[i] != lit[i]) return 0;
    return name[i] == 0;
}

void parse_header(HttpParser* p)
{
    char* l = p->line;
    if (l[0] == ' ' || l[0] == '\t') return;                  /* folded continuation: nothing of it matters here */
    int c = 0;
    while (l[c] && l[c] != ':') ++c;
    if (!l[c] || c == 0 || c > 40) return;
    char name[48];
    for (int i = 0; i < c; ++i) name[i] = lc(l[i]);
    name[c] = 0;
    char* v = l + c + 1;
    while (*v == ' ' || *v == '\t') ++v;
    int vl = slen(v);
    while (vl > 0 && (v[vl - 1] == ' ' || v[vl - 1] == '\t')) v[--vl] = 0;
    HttpHead* h = &p->head;
    if (name_is(name, "content-length"))
    {
        if (!is_digit(v[0])) return;
        long long x = 0;
        for (int i = 0; v[i]; ++i)
        {
            if (!is_digit(v[i])) return;
            x = x * 10 + (v[i] - '0');
            if (x > MAX_LEN) x = MAX_LEN;
        }
        h->content_length = x;
    }
    else if (name_is(name, "transfer-encoding"))
    {
        int chunked = 0;
        if (count_tokens(v, "chunked", "identity", &chunked) > 0) h->encoded = 1;
        if (chunked) h->chunked = 1;
    }
    else if (name_is(name, "content-encoding"))
    {
        if (count_tokens(v, "identity", "identity", 0) > 0) h->encoded = 1;
    }
    else if (name_is(name, "location"))
    {
        int n = 0;
        for (; v[n] && n < URL_MAX - 1; ++n) h->location[n] = v[n];
        h->location[n] = 0;
    }
    else if (name_is(name, "content-type"))
    {
        int n = 0;
        int i = 0;
        while (v[i] == ' ') ++i;
        for (; v[i] && v[i] != ';' && n < (int)sizeof(h->ctype) - 1; ++i) h->ctype[n++] = lc(v[i]);
        while (n > 0 && h->ctype[n - 1] == ' ') --n;
        h->ctype[n] = 0;
        for (; v[i]; ++i)
        {
            if (v[i] != ';') continue;
            int k = i + 1;
            while (v[k] == ' ') ++k;
            const char* key = "charset=";
            int m = 0;
            while (key[m] && lc(v[k + m]) == key[m]) ++m;
            if (key[m]) continue;
            k += m;
            if (v[k] == '"' || v[k] == '\'') ++k;
            int cn = 0;
            while (v[k] && v[k] != ';' && v[k] != '"' && v[k] != '\'' && v[k] != ' ' && cn < (int)sizeof(h->charset) - 1) h->charset[cn++] = lc(v[k++]);
            h->charset[cn] = 0;
            break;
        }
    }
    else if (name_is(name, "connection"))
    {
        int found = 0;
        count_tokens(v, "close", "close", &found);
        if (found) h->close = 1;
    }
}

int parse_status(HttpParser* p)
{
    const char* l = p->line;
    const char* pre = "HTTP/1.";
    for (int i = 0; pre[i]; ++i)
        if (l[i] != pre[i]) return HP_E_BAD;
    if (l[7] != '0' && l[7] != '1') return HP_E_BAD;
    if (l[8] != ' ') return HP_E_BAD;
    int code = 0;
    for (int i = 9; i < 12; ++i)
    {
        if (!is_digit(l[i])) return HP_E_BAD;
        code = code * 10 + (l[i] - '0');
    }
    if (code < 100) return HP_E_BAD;
    if (l[12] != 0 && l[12] != ' ') return HP_E_BAD;
    p->head.status = code;
    int n = 0;
    const char* r = l[12] == ' ' ? l + 13 : l + 12;
    for (; r[n] && n < (int)sizeof(p->head.reason) - 1; ++n) p->head.reason[n] = r[n];
    p->head.reason[n] = 0;
    return 0;
}

int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c = lc(c);
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}
}   // namespace

void http_parser_init(HttpParser* p)
{
    p->state = S_STATUS;
    p->head_done = 0;
    clear_head(&p->head);
    p->line[0] = 0;
    p->llen = 0;
    p->overflow = 0;
    p->hdr_bytes = 0;
    p->hdr_lines = 0;
    p->remain = 0;
    p->body_bytes = 0;
}

static int fail(HttpParser* p, int code)
{
    p->state = S_ERROR;
    p->remain = code;
    return code;
}

int http_parser_feed(HttpParser* p, const uint8_t* data, int n, HttpSink sink, void* ctx)
{
    int pos = 0;
    for (;;)
    {
        switch (p->state)
        {
        case S_DONE: return 1;
        case S_ERROR: return (int)p->remain;
        case S_STATUS:
        case S_HEADERS:
        case S_CHUNK_SIZE:
        case S_CHUNK_CRLF:
        case S_TRAILER:
        {
            if (pos >= n) return 0;
            int counted = p->state == S_STATUS || p->state == S_HEADERS || p->state == S_TRAILER;
            if (!read_line(p, data, n, &pos, counted))
            {
                if (counted && p->hdr_bytes > HEAD_LIMIT) return fail(p, HP_E_BIG);
                return 0;
            }
            if (counted && p->hdr_bytes > HEAD_LIMIT) return fail(p, HP_E_BIG);
            p->overflow = 0;
            const char* l = p->line;
            if (p->state == S_STATUS)
            {
                if (l[0] == 0) break;                          /* stray blank line before the status line */
                int r = parse_status(p);
                if (r) return fail(p, r);
                p->state = S_HEADERS;
                p->hdr_lines = 0;
            }
            else if (p->state == S_HEADERS)
            {
                if (l[0] != 0)
                {
                    if (++p->hdr_lines > LINE_LIMIT) return fail(p, HP_E_BIG);
                    parse_header(p);
                    break;
                }
                int st = p->head.status;
                if (st >= 100 && st < 200 && st != 101)
                {
                    clear_head(&p->head);                      /* 100 Continue and friends: the real answer follows */
                    p->state = S_STATUS;
                    break;
                }
                p->head_done = 1;
                if (st == 204 || st == 304 || st == 101) p->state = S_DONE;
                else if (p->head.chunked) p->state = S_CHUNK_SIZE;
                else if (p->head.content_length >= 0)
                {
                    p->remain = p->head.content_length;
                    p->state = p->remain == 0 ? S_DONE : S_BODY_LEN;
                }
                else p->state = S_BODY_CLOSE;
            }
            else if (p->state == S_CHUNK_SIZE)
            {
                long long size = 0;
                int digits = 0;
                int i = 0;
                while (l[i] == ' ' || l[i] == '\t') ++i;
                for (; hexval(l[i]) >= 0; ++i)
                {
                    size = size * 16 + hexval(l[i]);
                    if (++digits > 12) return fail(p, HP_E_BAD);
                }
                if (digits == 0) return fail(p, HP_E_BAD);
                if (l[i] != 0 && l[i] != ';' && l[i] != ' ' && l[i] != '\t') return fail(p, HP_E_BAD);
                if (size == 0) p->state = S_TRAILER;
                else
                {
                    p->remain = size;
                    p->state = S_CHUNK_DATA;
                }
            }
            else if (p->state == S_CHUNK_CRLF)
            {
                if (l[0] != 0) return fail(p, HP_E_BAD);
                p->state = S_CHUNK_SIZE;
            }
            else /* S_TRAILER */
            {
                if (l[0] == 0) p->state = S_DONE;
                else if (++p->hdr_lines > LINE_LIMIT * 2) return fail(p, HP_E_BIG);
            }
            break;
        }
        case S_BODY_LEN:
        case S_CHUNK_DATA:
        {
            if (pos >= n) return 0;
            long long avail = n - pos;
            int take = (int)(avail < p->remain ? avail : p->remain);
            int stop = sink ? sink(ctx, data + pos, take) : 0;
            pos += take;
            p->remain -= take;
            p->body_bytes += take;
            if (p->remain == 0) p->state = p->state == S_BODY_LEN ? S_DONE : S_CHUNK_CRLF;
            if (stop) return 2;
            break;
        }
        case S_BODY_CLOSE:
        {
            if (pos >= n) return 0;
            int take = n - pos;
            int stop = sink ? sink(ctx, data + pos, take) : 0;
            p->body_bytes += take;
            pos = n;
            return stop ? 2 : 0;
        }
        default: return fail(p, HP_E_BAD);
        }
    }
}

int http_parser_eof(HttpParser* p)
{
    switch (p->state)
    {
    case S_DONE:
    case S_BODY_CLOSE: return 1;
    case S_ERROR: return (int)p->remain;
    case S_STATUS: return HP_E_NOHEAD;
    case S_HEADERS: return HP_E_NOHEAD;
    default: return HP_E_TRUNC;
    }
}

int http_build_request(const Url* u, char* out, int cap)
{
    int n = 0;
    auto add = [&](const char* s) -> int {
        while (*s)
        {
            if (n + 1 >= cap) return -1;
            out[n++] = *s++;
        }
        out[n] = 0;
        return 0;
    };
    if (add("GET ") || add(u->path[0] ? u->path : "/") || add(" HTTP/1.1\r\nHost: ")) return -1;
    if (u->ipv6)
    {
        if (add("[") || add(u->host) || add("]")) return -1;
    }
    else if (add(u->host))
        return -1;
    int def = u->scheme == SCH_HTTPS ? 443 : 80;
    if (u->port != def)
    {
        char t[8];
        int k = 0;
        char r[8];
        int v = u->port;
        while (v > 0)
        {
            r[k++] = (char)('0' + v % 10);
            v /= 10;
        }
        int m = 0;
        while (k > 0) t[m++] = r[--k];
        t[m] = 0;
        if (add(":") || add(t)) return -1;
    }
    if (add("\r\nUser-Agent: Mozilla/5.0 (RioOS; aarch64) Browser/1.20\r\n"
            "Accept: text/html,text/plain;q=0.9,*/*;q=0.5\r\n"
            "Accept-Language: id,en;q=0.8\r\n"
            "Accept-Encoding: identity\r\n"
            "Connection: close\r\n\r\n"))
        return -1;
    return n;
}

/* ---- fetch ------------------------------------------------------------------------------------------------------------------ */
namespace
{
struct Body
{
    uint8_t* buf;
    int len, cap, max;
    int truncated, nomem, discard;
};

int body_sink(void* c, const uint8_t* d, int n)
{
    Body* b = (Body*)c;
    if (b->discard) return 0;
    int room = b->max - b->len;
    int take = n < room ? n : room;
    if (take > 0)
    {
        if (b->len + take + 1 > b->cap)
        {
            int nc = b->cap ? b->cap : 8192;
            while (nc < b->len + take + 1) nc *= 2;
            if (nc > b->max + 1) nc = b->max + 1;
            uint8_t* nb = (uint8_t*)gui::plat_alloc((unsigned long)nc);
            if (!nb)
            {
                b->nomem = 1;
                return 1;
            }
            for (int i = 0; i < b->len; ++i) nb[i] = b->buf[i];
            if (b->buf) gui::plat_free(b->buf);
            b->buf = nb;
            b->cap = nc;
        }
        for (int i = 0; i < take; ++i) b->buf[b->len + i] = d[i];
        b->len += take;
        b->buf[b->len] = 0;
    }
    if (take < n)
    {
        b->truncated = 1;
        return 1;
    }
    return 0;
}

void set_msg(FetchResult* r, const char* m)
{
    int i = 0;
    for (; m[i] && i < (int)sizeof(r->message) - 1; ++i) r->message[i] = m[i];
    r->message[i] = 0;
}

int is_redirect(int st) { return st == 301 || st == 302 || st == 303 || st == 307 || st == 308; }
}   // namespace

void fetch_result_free(FetchResult* r)
{
    if (r->body) gui::plat_free(r->body);
    r->body = 0;
    r->body_len = 0;
}

int fetch(const char* url, Transport* t, const FetchLimits* lim, FetchResult* r)
{
    r->error = 0;
    r->message[0] = 0;
    r->status = 0;
    r->url[0] = 0;
    r->ctype[0] = 0;
    r->charset[0] = 0;
    r->body = 0;
    r->body_len = 0;
    r->truncated = 0;
    r->incomplete = 0;
    r->redirects = 0;

    Url u;
    int e = url_parse(url, &u);
    if (e) return r->error = e;
    if (u.scheme != SCH_HTTP && u.scheme != SCH_HTTPS) return r->error = E_SCHEME;
    char cur[URL_MAX];
    if ((e = url_format(&u, cur, (int)sizeof(cur)))) return r->error = e;

    uint32_t t0 = t->now ? t->now(t->ctx) : 0;
    HttpParser* p = (HttpParser*)gui::plat_alloc(sizeof(HttpParser));
    if (!p) return r->error = E_NOMEM;
    Body body = {0, 0, 0, lim->max_body, 0, 0, 0};
    char req[URL_MAX + 512];
    uint8_t chunk[4096];

    for (int hop = 0;; ++hop)
    {
        if (t->cancelled && t->cancelled(t->ctx)) { r->error = E_CANCEL; break; }
        if (body.buf) gui::plat_free(body.buf);
        body.buf = 0;
        body.len = body.cap = body.truncated = body.nomem = body.discard = 0;
        if (t->progress) t->progress(t->ctx, PH_CONNECT, 0);
        int rc = t->connect(t->ctx, u.host, u.port, u.scheme == SCH_HTTPS, u.ipv6, r->message, (int)sizeof(r->message));
        if (rc < 0) { r->error = rc; break; }
        int rl = http_build_request(&u, req, (int)sizeof(req));
        if (rl < 0) { t->close(t->ctx); r->error = E_LONG; break; }
        if (t->progress) t->progress(t->ctx, PH_SEND, 0);
        if (t->send(t->ctx, (const uint8_t*)req, rl) < 0)
        {
            t->close(t->ctx);
            r->error = t->cancelled && t->cancelled(t->ctx) ? E_CANCEL : E_SEND;
            break;
        }
        http_parser_init(p);
        if (t->progress) t->progress(t->ctx, PH_WAIT, 0);
        int idle = 0, follow = 0, done = 0, err = 0;
        long long got = 0;
        int checked = 0;
        while (!done && !err)
        {
            if (t->cancelled && t->cancelled(t->ctx)) { err = E_CANCEL; break; }
            if (t->now && lim->total_ms > 0 && (int)(t->now(t->ctx) - t0) > lim->total_ms)
            {
                if (p->head_done && body.len > 0) r->incomplete = 1;
                else err = E_TIMEOUT;
                break;
            }
            int n = t->recv(t->ctx, chunk, (int)sizeof(chunk), 250);
            if (n > 0)
            {
                idle = 0;
                got += n;
                int hr = http_parser_feed(p, chunk, n, body_sink, &body);
                if (p->head_done && !checked)
                {
                    checked = 1;
                    if (is_redirect(p->head.status) && p->head.location[0])
                    {
                        follow = 1;
                        body.discard = 1;
                    }
                    else if (p->head.encoded)
                    {
                        err = E_ENCODING;
                        break;
                    }
                }
                if (t->progress) t->progress(t->ctx, p->head_done ? PH_BODY : PH_WAIT, got);
                if (hr < 0)
                {
                    err = hr == HP_E_BIG ? E_BIG : E_PROTO;
                    break;
                }
                if (body.nomem)
                {
                    err = E_NOMEM;
                    break;
                }
                if (hr == 1 || hr == 2) done = 1;
                if (follow && p->head_done) done = 1;
            }
            else if (n == 0)
            {
                int hr = http_parser_eof(p);
                if (hr == 1) done = 1;
                else if (p->head_done)
                {
                    if (follow) done = 1;
                    else
                    {
                        r->incomplete = 1;
                        done = 1;
                    }
                }
                else err = E_RECV;
                done = 1;
            }
            else if (n == RECV_TIMEOUT)
            {
                idle += 250;
                if (idle >= lim->idle_ms)
                {
                    if (p->head_done && (body.len > 0 || follow))
                    {
                        if (!follow) r->incomplete = 1;
                        done = 1;
                    }
                    else err = E_TIMEOUT;
                    break;
                }
            }
            else
            {
                if (t->cancelled && t->cancelled(t->ctx)) err = E_CANCEL;
                else if (p->head_done && (body.len > 0 || follow))
                {
                    if (!follow) r->incomplete = 1;
                    done = 1;
                }
                else err = E_RECV;
                break;
            }
        }
        t->close(t->ctx);
        if (err) { r->error = err; break; }
        if (follow)
        {
            if (hop >= lim->max_redirects) { r->error = E_REDIRECT; set_msg(r, "terlalu banyak pengalihan"); break; }
            char next[URL_MAX];
            int rr = url_resolve(cur, p->head.location, next, (int)sizeof(next));
            if (rr) { r->error = E_REDIRECT; set_msg(r, "alamat tujuan pengalihan tidak valid"); break; }
            url_strip_fragment(next);
            Url nu;
            if (url_parse(next, &nu) || (nu.scheme != SCH_HTTP && nu.scheme != SCH_HTTPS))
            {
                r->error = E_REDIRECT;
                set_msg(r, "pengalihan ke jenis alamat yang tidak didukung");
                break;
            }
            u = nu;
            if (url_format(&u, cur, (int)sizeof(cur))) { r->error = E_REDIRECT; break; }
            ++r->redirects;
            continue;
        }
        r->status = p->head.status;
        int i = 0;
        for (; p->head.ctype[i] && i < (int)sizeof(r->ctype) - 1; ++i) r->ctype[i] = p->head.ctype[i];
        r->ctype[i] = 0;
        for (i = 0; p->head.charset[i] && i < (int)sizeof(r->charset) - 1; ++i) r->charset[i] = p->head.charset[i];
        r->charset[i] = 0;
        r->truncated = body.truncated;
        break;
    }
    int k = 0;
    for (; cur[k] && k < URL_MAX - 1; ++k) r->url[k] = cur[k];
    r->url[k] = 0;
    if (r->error)
    {
        if (body.buf) gui::plat_free(body.buf);
        body.buf = 0;
        body.len = 0;
    }
    r->body = body.buf;
    r->body_len = body.len;
    gui::plat_free(p);
    return r->error;
}

}   // namespace web
