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

/*
 * Addresses: parsing, canonical form, resolving links against a page, and turning what was typed into an address.
 * Canonical form: lower case scheme and host, default port dropped, path percent encoded where it has to be, dot segments removed,
 * no fragment (a resolved link keeps its "#name" at the end).
 */

namespace web
{

const char* error_text(int code)
{
    switch (code)
    {
    case E_OK: return "Selesai";
    case E_URL: return "Alamat tidak valid";
    case E_SCHEME: return "Jenis alamat ini tidak didukung";
    case E_LONG: return "Alamat terlalu panjang";
    case E_NONET: return "Jaringan belum aktif";
    case E_RESOLVE: return "Nama situs tidak ditemukan";
    case E_CONNECT: return "Tidak bisa tersambung ke server";
    case E_TLS: return "Sambungan aman (TLS) gagal";
    case E_SEND: return "Gagal mengirim permintaan";
    case E_RECV: return "Koneksi terputus sebelum ada jawaban";
    case E_TIMEOUT: return "Server tidak menjawab (waktu habis)";
    case E_PROTO: return "Jawaban server bukan HTTP yang valid";
    case E_REDIRECT: return "Pengalihan terlalu banyak atau tidak valid";
    case E_CANCEL: return "Dibatalkan";
    case E_NOMEM: return "Memori tidak cukup";
    case E_ENCODING: return "Server mengirim data terkompresi (belum didukung)";
    case E_BIG: return "Header jawaban terlalu besar";
    default: return "Gagal";
    }
}

namespace
{
int slen(const char* s)
{
    int n = 0;
    while (s[n]) ++n;
    return n;
}

char lc(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
int is_alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
int is_digit(char c) { return c >= '0' && c <= '9'; }
int is_scheme_char(char c) { return is_alpha(c) || is_digit(c) || c == '+' || c == '-' || c == '.'; }

/* appends s at *n (capacity cap, zero terminated); 0 on success, -1 when it does not fit */
int app(char* dst, int* n, int cap, const char* s)
{
    while (*s)
    {
        if (*n + 1 >= cap) return -1;
        dst[(*n)++] = *s++;
    }
    dst[*n] = 0;
    return 0;
}

int app_c(char* dst, int* n, int cap, char c)
{
    if (*n + 1 >= cap) return -1;
    dst[(*n)++] = c;
    dst[*n] = 0;
    return 0;
}

int starts_ci(const char* s, const char* prefix)
{
    while (*prefix)
    {
        if (lc(*s) != *prefix) return 0;
        ++s;
        ++prefix;
    }
    return 1;
}

/* trims blanks at both ends and drops tabs / line breaks inside (what an address pasted from a document may carry) */
int clean(const char* in, char* out, int cap)
{
    int a = 0, b = slen(in);
    while (in[a] && (unsigned char)in[a] <= ' ') ++a;
    while (b > a && (unsigned char)in[b - 1] <= ' ') --b;
    int n = 0;
    for (int i = a; i < b; ++i)
    {
        char c = in[i];
        if (c == '\t' || c == '\n' || c == '\r') continue;
        if (n + 1 >= cap) return -1;
        out[n++] = c;
    }
    out[n] = 0;
    return n;
}

int must_encode(unsigned char c)
{
    return c <= 0x20 || c == 0x7F || c >= 0x80 || c == '"' || c == '<' || c == '>' || c == '`' || c == '{' || c == '}';
}

/* removes "." and ".." segments of the path part (before '?') in place */
void remove_dots(char* path)
{
    int qpos = 0;
    while (path[qpos] && path[qpos] != '?') ++qpos;
    char tail[URL_MAX];
    int tl = 0;
    for (int i = qpos; path[i] && tl < URL_MAX - 1; ++i) tail[tl++] = path[i];
    tail[tl] = 0;
    char out[URL_MAX];
    int on = 0;
    int need_slash = 0;
    int i = 0;
    while (i < qpos)
    {
        /* path[i] is the '/' in front of a segment */
        int s = i + 1;
        int e = s;
        while (e < qpos && path[e] != '/') ++e;
        int seglen = e - s;
        int last = e >= qpos;
        if (seglen == 1 && path[s] == '.')
        {
            if (last) need_slash = 1;
        }
        else if (seglen == 2 && path[s] == '.' && path[s + 1] == '.')
        {
            while (on > 0 && out[on - 1] != '/') --on;
            if (on > 0) --on;                       /* and the slash in front of the removed segment */
            if (last) need_slash = 1;
        }
        else
        {
            if (on + 1 + seglen >= URL_MAX) break;
            out[on++] = '/';
            for (int k = 0; k < seglen; ++k) out[on++] = path[s + k];
        }
        i = e;
    }
    if ((need_slash || on == 0) && (on == 0 || out[on - 1] != '/')) out[on++] = '/';
    out[on] = 0;
    int n = 0;
    for (int k = 0; out[k] && n < URL_MAX - 1; ++k) path[n++] = out[k];
    for (int k = 0; tail[k] && n < URL_MAX - 1; ++k) path[n++] = tail[k];
    path[n] = 0;
}

/* copies the path (starting at the first '/' or '?') of a cleaned address into u->path, encoded and normalised */
int set_path(Url* u, const char* p)
{
    static const char hex[] = "0123456789ABCDEF";
    int n = 0;
    if (*p == '?' || *p == 0)
    {
        u->path[n++] = '/';
    }
    int inquery = 0;
    for (; *p; ++p)
    {
        unsigned char c = (unsigned char)*p;
        if (c == '?') inquery = 1;
        if (c == '\\' && !inquery) c = '/';
        if (must_encode(c))
        {
            if (n + 3 >= URL_MAX) return E_LONG;
            u->path[n++] = '%';
            u->path[n++] = hex[c >> 4];
            u->path[n++] = hex[c & 15];
        }
        else
        {
            if (n + 1 >= URL_MAX) return E_LONG;
            u->path[n++] = (char)c;
        }
    }
    u->path[n] = 0;
    remove_dots(u->path);
    return 0;
}

int set_frag(Url* u, const char* f)
{
    static const char hex[] = "0123456789ABCDEF";
    int n = 0;
    for (; *f; ++f)
    {
        unsigned char c = (unsigned char)*f;
        if (must_encode(c))
        {
            if (n + 3 >= (int)sizeof(u->frag)) break;
            u->frag[n++] = '%';
            u->frag[n++] = hex[c >> 4];
            u->frag[n++] = hex[c & 15];
        }
        else
        {
            if (n + 1 >= (int)sizeof(u->frag)) break;
            u->frag[n++] = (char)c;
        }
    }
    u->frag[n] = 0;
    return 0;
}

int default_port(int scheme) { return scheme == SCH_HTTPS ? 443 : 80; }
}   // namespace

int host_is_ipv4(const char* host)
{
    int parts = 0, val = 0, digits = 0;
    for (const char* p = host;; ++p)
    {
        if (is_digit(*p))
        {
            val = val * 10 + (*p - '0');
            if (++digits > 3 || val > 255) return 0;
        }
        else if (*p == '.' || *p == 0)
        {
            if (!digits) return 0;
            ++parts;
            val = digits = 0;
            if (*p == 0) break;
        }
        else
            return 0;
    }
    return parts == 4;
}

int url_parse(const char* text, Url* u)
{
    char s[URL_MAX + 8];
    int n = clean(text, s, (int)sizeof(s));
    if (n < 0) return E_LONG;
    if (n == 0) return E_URL;
    u->scheme = SCH_NONE;
    u->host[0] = 0;
    u->port = 0;
    u->ipv6 = 0;
    u->path[0] = 0;
    u->frag[0] = 0;
    /* fragment */
    char* hash = 0;
    for (int i = 0; s[i]; ++i)
        if (s[i] == '#')
        {
            hash = s + i;
            break;
        }
    if (hash)
    {
        *hash = 0;
        set_frag(u, hash + 1);
    }
    /* scheme */
    int sl = 0;
    if (!is_alpha(s[0])) return E_URL;
    while (is_scheme_char(s[sl])) ++sl;
    if (s[sl] != ':') return E_URL;
    char scheme[12];
    if (sl >= (int)sizeof(scheme)) return E_SCHEME;
    for (int i = 0; i < sl; ++i) scheme[i] = lc(s[i]);
    scheme[sl] = 0;
    const char* rest = s + sl + 1;
    if (!slen(scheme)) return E_URL;
    if (scheme[0] == 'a' && scheme[1] == 'b' && slen(scheme) == 5 && starts_ci(scheme, "about"))
    {
        u->scheme = SCH_ABOUT;
        int k = 0;
        for (; rest[k]; ++k)
        {
            char c = lc(rest[k]);
            if (!(is_alpha(c) || is_digit(c) || c == '-') || k >= 31) return E_URL;
            u->path[k] = c;
        }
        u->path[k] = 0;
        if (k == 0) return E_URL;
        return 0;
    }
    int is_http = slen(scheme) == 4 && starts_ci(scheme, "http");
    int is_https = slen(scheme) == 5 && starts_ci(scheme, "https");
    int is_file = slen(scheme) == 4 && starts_ci(scheme, "file");
    if (!is_http && !is_https && !is_file) return E_SCHEME;
    if (is_file)
    {
        u->scheme = SCH_FILE;
        if (rest[0] == '/' && rest[1] == '/')
        {
            const char* a = rest + 2;
            int hl = 0;
            while (a[hl] && a[hl] != '/') ++hl;
            if (hl != 0 && !(hl == 9 && starts_ci(a, "localhost"))) return E_URL;
            rest = a + hl;
        }
        if (rest[0] != '/') return E_URL;
        int r = set_path(u, rest);
        return r;
    }
    u->scheme = is_https ? SCH_HTTPS : SCH_HTTP;
    if (!(rest[0] == '/' && rest[1] == '/'))
    {
        /* "http:/host" or "http:host": leniently the same as with the slashes */
        while (*rest == '/' || *rest == '\\') ++rest;
    }
    else
        rest += 2;
    while (*rest == '/' || *rest == '\\') ++rest;
    const char* a = rest;
    int alen = 0;
    while (a[alen] && a[alen] != '/' && a[alen] != '?' && a[alen] != '\\') ++alen;
    /* user:password@ is dropped */
    int at = -1;
    for (int i = 0; i < alen; ++i)
        if (a[i] == '@') at = i;
    if (at >= 0)
    {
        a += at + 1;
        alen -= at + 1;
    }
    if (alen <= 0) return E_URL;
    int hn = 0;
    int i = 0;
    if (a[0] == '[')
    {
        int close = -1;
        for (int k = 1; k < alen; ++k)
            if (a[k] == ']')
            {
                close = k;
                break;
            }
        if (close < 3) return E_URL;
        for (int k = 1; k < close; ++k)
        {
            char c = lc(a[k]);
            if (!(is_digit(c) || (c >= 'a' && c <= 'f') || c == ':' || c == '.')) return E_URL;
            if (hn + 1 >= HOST_MAX) return E_URL;
            u->host[hn++] = c;
        }
        u->host[hn] = 0;
        u->ipv6 = 1;
        i = close + 1;
    }
    else
    {
        while (i < alen && a[i] != ':')
        {
            char c = lc(a[i]);
            if (!(is_alpha(c) || is_digit(c) || c == '-' || c == '.' || c == '_' || c == '~' || c == '%')) return E_URL;
            if (hn + 1 >= HOST_MAX) return E_URL;
            u->host[hn++] = c;
            ++i;
        }
        u->host[hn] = 0;
    }
    if (hn == 0) return E_URL;
    int port = default_port(u->scheme);
    if (i < alen)
    {
        if (a[i] != ':') return E_URL;
        ++i;
        if (i < alen)
        {
            int v = 0;
            for (; i < alen; ++i)
            {
                if (!is_digit(a[i])) return E_URL;
                v = v * 10 + (a[i] - '0');
                if (v > 65535) return E_URL;
            }
            if (v == 0) return E_URL;
            port = v;
        }
    }
    u->port = port;
    const char* p = a + alen;
    return set_path(u, p);
}

int url_format(const Url* u, char* out, int cap)
{
    int n = 0;
    out[0] = 0;
    if (cap < 2) return E_LONG;
    if (u->scheme == SCH_ABOUT)
    {
        if (app(out, &n, cap, "about:") || app(out, &n, cap, u->path)) return E_LONG;
        return 0;
    }
    if (u->scheme == SCH_FILE)
    {
        if (app(out, &n, cap, "file://") || app(out, &n, cap, u->path)) return E_LONG;
        return 0;
    }
    if (u->scheme != SCH_HTTP && u->scheme != SCH_HTTPS) return E_URL;
    if (app(out, &n, cap, u->scheme == SCH_HTTPS ? "https://" : "http://")) return E_LONG;
    if (u->ipv6)
    {
        if (app(out, &n, cap, "[") || app(out, &n, cap, u->host) || app(out, &n, cap, "]")) return E_LONG;
    }
    else if (app(out, &n, cap, u->host))
        return E_LONG;
    if (u->port != default_port(u->scheme))
    {
        char t[8];
        int k = 0;
        char r[8];
        int v = u->port;
        if (v == 0) r[k++] = '0';
        while (v > 0)
        {
            r[k++] = (char)('0' + v % 10);
            v /= 10;
        }
        int m = 0;
        while (k > 0) t[m++] = r[--k];
        t[m] = 0;
        if (app(out, &n, cap, ":") || app(out, &n, cap, t)) return E_LONG;
    }
    if (app(out, &n, cap, u->path)) return E_LONG;
    return 0;
}

namespace
{
int format_with_frag(const Url* u, char* out, int cap)
{
    int r = url_format(u, out, cap);
    if (r) return r;
    if (u->frag[0])
    {
        int n = slen(out);
        if (app_c(out, &n, cap, '#') || app(out, &n, cap, u->frag)) return E_LONG;
    }
    return 0;
}

/* "scheme://host[:port]" of u (file: "file://") */
int origin(const Url* u, char* out, int cap)
{
    if (u->scheme == SCH_FILE)
    {
        int fn = 0;
        out[0] = 0;
        return app(out, &fn, cap, "file://") ? E_LONG : 0;
    }
    Url t = *u;
    t.path[0] = '/';
    t.path[1] = 0;
    t.frag[0] = 0;
    int r = url_format(&t, out, cap);
    if (r) return r;
    int n = slen(out);
    if (n > 0 && out[n - 1] == '/') out[n - 1] = 0;
    return 0;
}

int has_scheme(const char* s)
{
    if (!is_alpha(s[0])) return 0;
    int i = 0;
    while (is_scheme_char(s[i])) ++i;
    return s[i] == ':';
}
}   // namespace

int url_resolve(const char* base, const char* ref, char* out, int cap)
{
    char r[URL_MAX + 8];
    int rn = clean(ref, r, (int)sizeof(r));
    if (rn < 0) return E_LONG;
    Url b;
    int br = url_parse(base, &b);
    Url u;
    if (rn > 0 && has_scheme(r))
    {
        int e = url_parse(r, &u);
        if (e) return e;
        return format_with_frag(&u, out, cap);
    }
    if (br) return br;
    if (b.scheme == SCH_ABOUT) return rn == 0 ? format_with_frag(&b, out, cap) : E_URL;
    if (rn == 0)
    {
        b.frag[0] = 0;
        return format_with_frag(&b, out, cap);
    }
    if (r[0] == '#')
    {
        set_frag(&b, r + 1);
        return format_with_frag(&b, out, cap);
    }
    char o[URL_MAX + 64];
    int on = 0;
    o[0] = 0;
    if (r[0] == '/' && r[1] == '/')
    {
        if (app(o, &on, (int)sizeof(o), b.scheme == SCH_HTTPS ? "https:" : b.scheme == SCH_HTTP ? "http:" : "file:") ||
            app(o, &on, (int)sizeof(o), r))
            return E_LONG;
    }
    else
    {
        char org[URL_MAX];
        if (origin(&b, org, (int)sizeof(org))) return E_LONG;
        if (app(o, &on, (int)sizeof(o), org)) return E_LONG;
        if (r[0] == '/')
        {
            if (app(o, &on, (int)sizeof(o), r)) return E_LONG;
        }
        else if (r[0] == '?')
        {
            for (int i = 0; b.path[i] && b.path[i] != '?'; ++i)
                if (app_c(o, &on, (int)sizeof(o), b.path[i])) return E_LONG;
            if (app(o, &on, (int)sizeof(o), r)) return E_LONG;
        }
        else
        {
            int last = -1;
            for (int i = 0; b.path[i] && b.path[i] != '?'; ++i)
                if (b.path[i] == '/') last = i;
            for (int i = 0; i <= last; ++i)
                if (app_c(o, &on, (int)sizeof(o), b.path[i])) return E_LONG;
            if (last < 0 && app_c(o, &on, (int)sizeof(o), '/')) return E_LONG;
            if (app(o, &on, (int)sizeof(o), r)) return E_LONG;
        }
    }
    int e = url_parse(o, &u);
    if (e) return e;
    return format_with_frag(&u, out, cap);
}

int url_from_input(const char* typed, char* out, int cap)
{
    char s[URL_MAX + 8];
    int n = clean(typed, s, (int)sizeof(s));
    if (n < 0) return E_LONG;
    if (n == 0) return E_URL;
    for (int i = 0; s[i]; ++i)
        if (s[i] == ' ') return E_URL;
    if (starts_ci(s, "http://") || starts_ci(s, "https://") || starts_ci(s, "file:") || starts_ci(s, "about:"))
        return url_resolve("about:home", s, out, cap);
    if (s[0] == '/')
    {
        char t[URL_MAX + 16];
        int tn = 0;
        t[0] = 0;
        if (app(t, &tn, (int)sizeof(t), "file://") || app(t, &tn, (int)sizeof(t), s)) return E_LONG;
        return url_resolve("about:home", t, out, cap);
    }
    /* "word:" followed by something that is not a port number is a scheme this browser does not know */
    if (has_scheme(s))
    {
        int k = 0;
        while (s[k] != ':') ++k;
        if (!is_digit(s[k + 1])) return E_SCHEME;
    }
    /* a host name: pick http or https */
    int hl = 0;
    while (s[hl] && s[hl] != '/' && s[hl] != '?' && s[hl] != '#') ++hl;
    char host[HOST_MAX];
    int hn = 0, port = 0, dots = 0;
    int bracket = s[0] == '[';
    int i = 0;
    if (bracket)
    {
        while (i < hl && s[i] != ']') ++i;
        if (i < hl) ++i;
        hn = i < HOST_MAX - 1 ? i : HOST_MAX - 1;
        for (int k = 0; k < hn; ++k) host[k] = lc(s[k]);
    }
    else
    {
        while (i < hl && s[i] != ':')
        {
            if (hn < HOST_MAX - 1) host[hn++] = lc(s[i]);
            if (s[i] == '.') ++dots;
            ++i;
        }
    }
    host[hn] = 0;
    int has_port = 0;
    if (i < hl && s[i] == ':')
    {
        has_port = 1;
        for (int k = i + 1; k < hl; ++k)
            if (is_digit(s[k]) && port < 100000) port = port * 10 + (s[k] - '0');
    }
    int plain = bracket || host_is_ipv4(host) || dots == 0;
    if (!plain)
    {
        static const char* const local[] = {".local", ".lan", ".home", ".internal", ".localdomain", ".test"};
        for (unsigned k = 0; k < sizeof(local) / sizeof(local[0]); ++k)
        {
            int ll = slen(local[k]);
            if (hn >= ll)
            {
                int same = 1;
                for (int m = 0; m < ll; ++m)
                    if (host[hn - ll + m] != local[k][m]) same = 0;
                if (same) plain = 1;
            }
        }
    }
    if (has_port && port != 443) plain = 1;
    char t[URL_MAX + 16];
    int tn = 0;
    t[0] = 0;
    if (app(t, &tn, (int)sizeof(t), plain ? "http://" : "https://") || app(t, &tn, (int)sizeof(t), s)) return E_LONG;
    return url_resolve("about:home", t, out, cap);
}

const char* url_fragment(const char* url)
{
    for (; *url; ++url)
        if (*url == '#') return url + 1;
    return 0;
}

void url_strip_fragment(char* url)
{
    for (; *url; ++url)
        if (*url == '#')
        {
            *url = 0;
            return;
        }
}

int url_file_path(const char* path, char* out, int cap)
{
    int n = 0;
    for (const char* p = path; *p && *p != '?' && *p != '#'; ++p)
    {
        unsigned char c = (unsigned char)*p;
        if (c == '%' && p[1] && p[2])
        {
            int v = 0;
            for (int k = 1; k <= 2; ++k)
            {
                char h = lc(p[k]);
                int d = is_digit(h) ? h - '0' : (h >= 'a' && h <= 'f') ? h - 'a' + 10 : -1;
                if (d < 0)
                {
                    v = -1;
                    break;
                }
                v = v * 16 + d;
            }
            if (v >= 0)
            {
                if (v == 0) return -1;
                c = (unsigned char)v;
                p += 2;
            }
        }
        if (n + 1 >= cap) return -1;
        out[n++] = (char)c;
    }
    out[n] = 0;
    return n > 0 && out[0] == '/' ? 0 : -1;
}

}   // namespace web
