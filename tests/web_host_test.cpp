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

/*
 * Host test of the web engine (the gui/web sources): addresses, characters, the HTTP parser (every split of a response), fetch() against a
 * scripted transport (redirects, errors, limits, cancel, allocation failures) and the HTML reader (layout expectations, resumable
 * stepping, garbage and limits). Built with sanitizers when the toolchain has them.
 */

#include "web.h"
#include "gui/platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

#define CHECK(c)                                                                                   \
    do                                                                                             \
    {                                                                                              \
        if (!(c))                                                                                  \
        {                                                                                          \
            printf("FAIL line %d: %s\n", __LINE__, #c);                                            \
            ++g_failed;                                                                            \
        }                                                                                          \
        ++g_checks;                                                                                \
    } while (0)
#define CHECK_STR(a, b)                                                                            \
    do                                                                                             \
    {                                                                                              \
        std::string _a = (a), _b = (b);                                                            \
        if (_a != _b)                                                                              \
        {                                                                                          \
            printf("FAIL line %d: %s\n   got:  [%s]\n   want: [%s]\n", __LINE__, #a, _a.c_str(), _b.c_str()); \
            ++g_failed;                                                                            \
        }                                                                                          \
        ++g_checks;                                                                                \
    } while (0)

static int g_failed = 0, g_checks = 0;

/* ---- the platform the engine needs: memory with a leak count and failure injection ---- */
static long g_live = 0;
static long g_allocs = 0;
static long g_fail_after = -1;      /* >= 0: the allocation after that many succeeds fail */

namespace gui
{
void* plat_alloc(unsigned long bytes)
{
    if (g_fail_after >= 0 && g_allocs >= g_fail_after) return 0;
    ++g_allocs;
    void* p = calloc(1, bytes ? bytes : 1);
    if (p) ++g_live;
    return p;
}
void plat_free(void* p)
{
    if (!p) return;
    --g_live;
    free(p);
}
}   // namespace gui

using namespace web;

/* ---- addresses ---- */
static void R(const char* base, const char* ref, const char* want)
{
    char o[2048];
    int r = url_resolve(base, ref, o, sizeof o);
    if (r || strcmp(o, want))
    {
        printf("FAIL resolve(%s, %s) -> %d '%s' want '%s'\n", base, ref, r, o, want);
        ++g_failed;
    }
    ++g_checks;
}
static void RE(const char* base, const char* ref, int err)
{
    char o[2048];
    int r = url_resolve(base, ref, o, sizeof o);
    if (r != err)
    {
        printf("FAIL resolve(%s, %s) -> %d want error %d\n", base, ref, r, err);
        ++g_failed;
    }
    ++g_checks;
}
static void I(const char* in, const char* want)
{
    char o[2048];
    int r = url_from_input(in, o, sizeof o);
    if (r || strcmp(o, want))
    {
        printf("FAIL input(%s) -> %d '%s' want '%s'\n", in, r, o, want);
        ++g_failed;
    }
    ++g_checks;
}
static void IE(const char* in, int err)
{
    char o[2048];
    int r = url_from_input(in, o, sizeof o);
    if (r != err)
    {
        printf("FAIL input(%s) -> %d want error %d\n", in, r, err);
        ++g_failed;
    }
    ++g_checks;
}

static void test_urls()
{
    R("http://a.com/x/y.html", "z.html", "http://a.com/x/z.html");
    R("http://a.com/x/y.html", "../z", "http://a.com/z");
    R("http://a.com/x/y.html", "../../../z", "http://a.com/z");
    R("http://a.com/x/y.html", "/q?a=1", "http://a.com/q?a=1");
    R("http://a.com/x/y.html?k=2", "?m=3", "http://a.com/x/y.html?m=3");
    R("http://a.com/x/y.html", "#top", "http://a.com/x/y.html#top");
    R("http://a.com/x/y.html#old", "#new", "http://a.com/x/y.html#new");
    R("http://a.com/x/y.html", "", "http://a.com/x/y.html");
    R("http://a.com/x/y.html", "//b.org/p", "http://b.org/p");
    R("https://a.com/x/", "./", "https://a.com/x/");
    R("https://a.com/x/y/", "../../..", "https://a.com/");
    R("https://a.com/a/b/c", "..", "https://a.com/a/");
    R("https://a.com/a/b/c", ".", "https://a.com/a/b/");
    R("https://a.com/a/b/c", "./d/./e/../f", "https://a.com/a/b/d/f");
    R("https://a.com:8443/a", "b c", "https://a.com:8443/b%20c");
    R("https://a.com", "x", "https://a.com/x");
    R("http://A.COM:80/p", "http://B.com:81/", "http://b.com:81/");
    R("http://a.com/", "https://a.com:443/", "https://a.com/");
    R("file:///home/a.html", "b.txt", "file:///home/b.txt");
    R("file:///home/a.html", "/etc/x", "file:///etc/x");
    R("http://a.com/a/b", "http://x.com/%41", "http://x.com/%41");
    R("http://[::1]:8080/a", "/b", "http://[::1]:8080/b");
    R("http://u:p@a.com/", "/x", "http://a.com/x");
    R("http://a.com/a", "x?y=1&z=2#f", "http://a.com/x?y=1&z=2#f");
    R("http://a.com/a", "\xC3\xA9", "http://a.com/%C3%A9");
    R("http://a.com/a/b", "c\\d", "http://a.com/a/c/d");
    R("http://a.com/a", "  \t x \n", "http://a.com/x");
    R("about:home", "http://a.com", "http://a.com/");
    RE("http://a.com/", "mailto:x@y", E_SCHEME);
    RE("http://a.com/", "javascript:void(0)", E_SCHEME);
    RE("http://a.com/", "ftp://x/", E_SCHEME);
    RE("about:home", "relative", E_URL);
    RE("http://a.com/", "http://", E_URL);
    RE("http://a.com/", "http://a b/", E_URL);
    RE("http://a.com/", "http://a.com:99999/", E_URL);
    RE("http://a.com/", "http://a.com:0/", E_URL);
    RE("http://a.com/", "http://a.com:x/", E_URL);
    RE("http://a.com/", "http://[::1/", E_URL);
    RE("http://a.com/", "http://\xC3\xA9.com/", E_URL);
    char big[3000];
    memset(big, 'a', sizeof big - 1);
    big[sizeof big - 1] = 0;
    RE("http://a.com/", big, E_LONG);
    char tiny[8];
    CHECK(url_resolve("http://a.com/", "/long/long/long", tiny, sizeof tiny) == E_LONG);

    I("example.com", "https://example.com/");
    I("example.com/a%20b", "https://example.com/a%20b");
    I("10.0.2.2:8080/x", "http://10.0.2.2:8080/x");
    I("10.0.2.2", "http://10.0.2.2/");
    I("localhost", "http://localhost/");
    I("localhost:3000/a?b", "http://localhost:3000/a?b");
    I("example.com:443", "https://example.com/");
    I("example.com:8080", "http://example.com:8080/");
    I("router.local", "http://router.local/");
    I("/etc/motd", "file:///etc/motd");
    I("about:home", "about:home");
    I("ABOUT:Help", "about:help");
    I("HTTP://EXAMPLE.com/A", "http://example.com/A");
    I("a.b.c/d?e#f", "https://a.b.c/d?e#f");
    I("[::1]:8080/x", "http://[::1]:8080/x");
    I("file:///a/b", "file:///a/b");
    IE("foo bar", E_URL);
    IE("", E_URL);
    IE("   ", E_URL);
    IE("ftp://x.org", E_SCHEME);
    IE("javascript:alert(1)", E_SCHEME);
    IE("mailto:a@b.c", E_SCHEME);

    Url u;
    CHECK(url_parse("http://Host.Example:8080/a/../b?x#y", &u) == 0);
    CHECK(u.scheme == SCH_HTTP && !strcmp(u.host, "host.example") && u.port == 8080 && !strcmp(u.path, "/b?x") && !strcmp(u.frag, "y"));
    CHECK(url_parse("https://a.com", &u) == 0 && u.port == 443 && !strcmp(u.path, "/"));
    CHECK(url_parse("https://a.com?q=1", &u) == 0 && !strcmp(u.path, "/?q=1"));
    CHECK(url_parse("file://localhost/etc/x", &u) == 0 && !strcmp(u.path, "/etc/x"));
    CHECK(url_parse("file://other/etc/x", &u) == E_URL);
    CHECK(url_parse("about:", &u) == E_URL);
    CHECK(url_parse("about:a_b", &u) == E_URL);
    CHECK(url_parse("noscheme", &u) == E_URL);
    CHECK(url_parse("1http://x", &u) == E_URL);
    char o[256];
    CHECK(url_parse("http://a.com:8080/p", &u) == 0 && url_format(&u, o, sizeof o) == 0 && !strcmp(o, "http://a.com:8080/p"));
    CHECK(url_parse("http://[2001:db8::1]/p", &u) == 0 && u.ipv6 && !strcmp(u.host, "2001:db8::1"));
    CHECK(url_format(&u, o, sizeof o) == 0 && !strcmp(o, "http://[2001:db8::1]/p"));
    CHECK(url_format(&u, o, 10) == E_LONG);
    CHECK(host_is_ipv4("1.2.3.4") && !host_is_ipv4("1.2.3") && !host_is_ipv4("1.2.3.256") && !host_is_ipv4("a.b.c.d") && !host_is_ipv4("1..2.3"));
    CHECK(!strcmp(url_fragment("http://a/b#c"), "c") && url_fragment("http://a/b") == 0);
    char fr[64];
    strcpy(fr, "http://a/b#c");
    url_strip_fragment(fr);
    CHECK(!strcmp(fr, "http://a/b"));
    char fp[64];
    CHECK(url_file_path("/home/a%20b.txt?x", fp, sizeof fp) == 0 && !strcmp(fp, "/home/a b.txt"));
    CHECK(url_file_path("/a%00b", fp, sizeof fp) == -1);
    CHECK(url_file_path("/a%zz", fp, sizeof fp) == 0 && !strcmp(fp, "/a%zz"));
    CHECK(url_file_path("/abcdef", fp, 4) == -1);
    CHECK(url_file_path("relative", fp, sizeof fp) == -1);
    for (int e = 0; e >= -16; --e) CHECK(error_text(e)[0] != 0);
}

/* ---- characters ---- */
static std::string mapped(unsigned cp)
{
    char b[8];
    int k = char_map(cp, b);
    if (k < 0) return "<unsupported>";
    return std::string(b, (size_t)k);
}

static void test_chars()
{
    CHECK_STR(mapped('A'), "A");
    CHECK_STR(mapped(0xE9), "e");
    CHECK_STR(mapped(0xC9), "E");
    CHECK_STR(mapped(0xDF), "ss");
    CHECK_STR(mapped(0xC6), "AE");
    CHECK_STR(mapped(0xFC), "u");
    CHECK_STR(mapped(0x141), "L");
    CHECK_STR(mapped(0x15F), "s");
    CHECK_STR(mapped(0xA0), " ");
    CHECK_STR(mapped(0xAD), "");
    CHECK_STR(mapped(0x200B), "");
    CHECK_STR(mapped(0xD7), "\xC3\x97");
    CHECK_STR(mapped(0x2022), "\xE2\x80\xA2");
    CHECK_STR(mapped(0x2019), "\xE2\x80\x99");
    CHECK_STR(mapped(0x2018), "'");
    CHECK_STR(mapped(0x201C), "\"");
    CHECK_STR(mapped(0xA9), "(c)");
    CHECK_STR(mapped(0x20AC), "EUR");
    CHECK_STR(mapped(0x2122), "(TM)");
    CHECK_STR(mapped(0x4E2D), "<unsupported>");
    CHECK_STR(mapped(0x1F600), "<unsupported>");
    CHECK_STR(mapped(0xFFFD), "<unsupported>");
    CHECK_STR(mapped(7), "");
    CHECK_STR(mapped(0x85), "");
    for (unsigned cp = 0; cp < 0x3000; ++cp)
    {
        char b[8];
        int k = char_map(cp, b);
        CHECK(k <= 8);
        if (k > 0)
            for (int i = 0; i < k; ++i)
                if ((unsigned char)b[i] < 0x20 || (unsigned char)b[i] == 0x7F) CHECK(0);
    }
    CHECK(entity_lookup("amp", 3) == '&' && entity_lookup("lt", 2) == '<' && entity_lookup("nbsp", 4) == 0xA0);
    CHECK(entity_lookup("eacute", 6) == 0xE9 && entity_lookup("Uuml", 4) == 0xDC && entity_lookup("yuml", 4) == 0xFF);
    CHECK(entity_lookup("hellip", 6) == 0x2026 && entity_lookup("euro", 4) == 0x20AC && entity_lookup("copy", 4) == 0xA9);
    CHECK(entity_lookup("nosuch", 6) == 0 && entity_lookup("", 0) == 0 && entity_lookup("amp", 2) == 0);
    CHECK(entity_lookup("averyveryverylongname", 21) == 0);
    /* every Latin-1 entity maps to its code point */
    CHECK(entity_lookup("iexcl", 5) == 0xA1 && entity_lookup("thorn", 5) == 0xFE && entity_lookup("divide", 6) == 0xF7);
    CHECK(cp1252_to_unicode(0x80) == 0x20AC && cp1252_to_unicode(0x93) == 0x201C && cp1252_to_unicode(0x41) == 0x41 && cp1252_to_unicode(0xE9) == 0xE9);

    const uint8_t u1[] = {0xC3, 0xA9, 'x', 0xE2, 0x82, 0xAC, 0xF0, 0x9F, 0x98, 0x80};
    const uint8_t* p = u1;
    const uint8_t* e = u1 + sizeof u1;
    CHECK(utf8_decode(&p, e) == 0xE9 && utf8_decode(&p, e) == 'x' && utf8_decode(&p, e) == 0x20AC && utf8_decode(&p, e) == 0x1F600 && p == e);
    const uint8_t bad[] = {0xC0, 0x80, 0xE0, 0x80, 0x80, 0xED, 0xA0, 0x80, 0xF5, 0x80, 0x80, 0x80, 0xC3, 0xFF, 0xE2, 0x82};
    p = bad;
    e = bad + sizeof bad;
    int n = 0;
    while (p < e)
    {
        const uint8_t* before = p;
        utf8_decode(&p, e);
        CHECK(p > before);
        ++n;
    }
    CHECK(n > 0);
    CHECK(utf8_valid((const uint8_t*)"abc", 3) && utf8_valid(u1, sizeof u1) && !utf8_valid(bad, sizeof bad));
    CHECK(utf8_valid((const uint8_t*)"", 0));
    CHECK(is_space_cp(' ') && is_space_cp('\n') && is_space_cp(0x3000) && !is_space_cp(0xA0) && !is_space_cp('a'));
}

/* ---- HTTP parser ---- */
static uint32_t g_seed = 12345;
static uint32_t rnd()
{
    g_seed = g_seed * 1664525u + 1013904223u;
    return g_seed >> 8;
}

struct Cap
{
    std::string body;
    int stop_after;
};
static int cap_sink(void* c, const uint8_t* d, int n)
{
    Cap* k = (Cap*)c;
    k->body.append((const char*)d, (size_t)n);
    return k->stop_after >= 0 && (int)k->body.size() >= k->stop_after;
}

/* feeds `data` in pieces (chunk > 0: that size; 0: random sizes); returns the result of the last feed that did not say "need more" */
static int feed_all(HttpParser& p, const std::string& data, int chunk, Cap& cap)
{
    size_t pos = 0;
    int last = 0;
    while (pos < data.size())
    {
        size_t n = chunk > 0 ? (size_t)chunk : 1 + rnd() % 23;
        if (pos + n > data.size()) n = data.size() - pos;
        last = http_parser_feed(&p, (const uint8_t*)data.data() + pos, (int)n, cap_sink, &cap);
        pos += n;
        if (last != 0) return last;
    }
    return last;
}

static void parse_case(const char* name, const std::string& resp, int expect_feed, const char* expect_body, long long want_status = 200)
{
    for (int mode = 0; mode < 40; ++mode)
    {
        int chunk = mode < 20 ? mode + 1 : 0;
        if (mode >= 20) g_seed = 777u + (uint32_t)mode;
        HttpParser* p = (HttpParser*)calloc(1, sizeof(HttpParser));
        http_parser_init(p);
        Cap cap = {"", -1};
        int r = feed_all(*p, resp, chunk, cap);
        int fin = r;
        if (r == 0) fin = http_parser_eof(p);
        if (fin != expect_feed || cap.body != expect_body || (want_status && p->head.status != want_status))
        {
            printf("FAIL parse '%s' mode %d: result %d (want %d) body [%s] status %d\n", name, mode, fin, expect_feed, cap.body.c_str(), p->head.status);
            ++g_failed;
        }
        ++g_checks;
        free(p);
    }
}

static void test_http_parser()
{
    parse_case("length", "HTTP/1.1 200 OK\r\nContent-Length: 5\r\nContent-Type: text/HTML; charset=\"UTF-8\"\r\n\r\nhello", 1, "hello");
    parse_case("length extra", "HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nabcdef", 1, "abc");
    parse_case("zero length", "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n", 1, "");
    parse_case("bare lf", "HTTP/1.0 200 OK\nContent-Length: 2\n\nhi", 1, "hi");
    parse_case("chunked", "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5;ext=1\r\nhello\r\n6\r\n world\r\n0\r\nX-T: 1\r\n\r\n", 1, "hello world");
    parse_case("chunked wins", "HTTP/1.1 200 OK\r\nContent-Length: 99\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nok\r\n0\r\n\r\n", 1, "ok");
    parse_case("until close", "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\nstream of bytes", 1, "stream of bytes");
    parse_case("100 continue", "HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok", 1, "ok");
    parse_case("204", "HTTP/1.1 204 No Content\r\nContent-Length: 5\r\n\r\nhello", 1, "", 204);
    parse_case("304", "HTTP/1.1 304 Not Modified\r\n\r\n", 1, "", 304);
    parse_case("404 body", "HTTP/1.1 404 Not Found\r\nContent-Length: 9\r\n\r\nnot found", 1, "not found", 404);
    parse_case("leading blank line", "\r\nHTTP/1.1 200 OK\r\nContent-Length: 1\r\n\r\nx", 1, "x");
    parse_case("fold", "HTTP/1.1 200 OK\r\nX-A: one\r\n two\r\nContent-Length: 1\r\n\r\nx", 1, "x");
    parse_case("no reason", "HTTP/1.1 200\r\nContent-Length: 1\r\n\r\nx", 1, "x");
    parse_case("garbage", "this is not http\r\n\r\n", HP_E_BAD, "", 0);
    parse_case("short code", "HTTP/1.1 20 OK\r\n\r\n", HP_E_BAD, "", 0);
    parse_case("http 2", "HTTP/2 200 OK\r\n\r\n", HP_E_BAD, "", 0);
    parse_case("bad chunk size", "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n", HP_E_BAD, "", 200);
    parse_case("bad chunk end", "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nokXX\r\n0\r\n\r\n", HP_E_BAD, "ok", 200);
    parse_case("huge chunk size", "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n123456789012345\r\n", HP_E_BAD, "", 200);
    parse_case("truncated length", "HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\nhello", HP_E_TRUNC, "hello");
    parse_case("truncated chunk", "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhel", HP_E_TRUNC, "hel");
    parse_case("truncated trailer", "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n0\r\nX: 1", HP_E_TRUNC, "");
    parse_case("no head", "HTTP/1.1 200 OK\r\nContent-Le", HP_E_NOHEAD, "", 0);
    parse_case("empty", "", HP_E_NOHEAD, "", 0);

    /* "ff" announces 255 bytes that never come */
    parse_case("chunk cut", "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nA\r\n0123456789\r\nff\r\n", HP_E_TRUNC, "0123456789");

    /* header limits */
    {
        std::string big = "HTTP/1.1 200 OK\r\n";
        for (int i = 0; i < 400; ++i) big += "X-H" + std::to_string(i) + ": v\r\n";
        big += "\r\n";
        HttpParser* p = (HttpParser*)calloc(1, sizeof(HttpParser));
        http_parser_init(p);
        Cap cap = {"", -1};
        CHECK(feed_all(*p, big, 0, cap) == HP_E_BIG);
        CHECK(http_parser_feed(p, (const uint8_t*)"x", 1, cap_sink, &cap) == HP_E_BIG);          /* stays failed */
        free(p);
        std::string wide = "HTTP/1.1 200 OK\r\nX-Big: " + std::string(100000, 'a') + "\r\n\r\n";
        p = (HttpParser*)calloc(1, sizeof(HttpParser));
        http_parser_init(p);
        CHECK(feed_all(*p, wide, 4096, cap) == HP_E_BIG);
        free(p);
        std::string longline = "HTTP/1.1 200 OK\r\nCookie: " + std::string(5000, 'c') + "\r\nContent-Length: 2\r\n\r\nok";
        parse_case("long line", longline, 1, "ok");
    }
    /* header values */
    {
        HttpParser* p = (HttpParser*)calloc(1, sizeof(HttpParser));
        http_parser_init(p);
        Cap cap = {"", -1};
        std::string h = "HTTP/1.1 301 Moved\r\nLOCATION:   /new/place \r\nContent-Type: Text/Plain ;Charset=ISO-8859-1\r\nConnection: keep-alive, Close\r\n"
                        "Content-Encoding: gzip\r\nContent-Length: 0\r\n\r\n";
        CHECK(feed_all(*p, h, 0, cap) == 1);
        CHECK(!strcmp(p->head.location, "/new/place") && !strcmp(p->head.ctype, "text/plain") && !strcmp(p->head.charset, "iso-8859-1"));
        CHECK(p->head.close == 1 && p->head.encoded == 1 && p->head.status == 301 && !strcmp(p->head.reason, "Moved"));
        CHECK(p->head_done);
        free(p);
        p = (HttpParser*)calloc(1, sizeof(HttpParser));
        http_parser_init(p);
        std::string h2 = "HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip, chunked\r\nContent-Encoding: identity\r\n\r\n0\r\n\r\n";
        CHECK(feed_all(*p, h2, 3, cap) == 1);
        CHECK(p->head.chunked == 1 && p->head.encoded == 1);
        free(p);
        p = (HttpParser*)calloc(1, sizeof(HttpParser));
        http_parser_init(p);
        std::string h3 = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nContent-Encoding: identity\r\nContent-Length: 999999999999999999999999999\r\n\r\n0\r\n\r\n";
        CHECK(feed_all(*p, h3, 0, cap) == 1);
        CHECK(p->head.chunked == 1 && p->head.encoded == 0 && p->head.content_length > 0);
        free(p);
        p = (HttpParser*)calloc(1, sizeof(HttpParser));
        http_parser_init(p);
        std::string h4 = "HTTP/1.1 302 Found\r\nLocation: " + std::string(3000, 'l') + "\r\nContent-Length: 0\r\n\r\n";
        CHECK(feed_all(*p, h4, 0, cap) == 1);
        CHECK((int)strlen(p->head.location) == URL_MAX - 1);
        free(p);
    }
    /* the sink can stop the parser */
    {
        HttpParser* p = (HttpParser*)calloc(1, sizeof(HttpParser));
        http_parser_init(p);
        Cap cap = {"", 4};
        CHECK(feed_all(*p, "HTTP/1.1 200 OK\r\nContent-Length: 20\r\n\r\n0123456789", 5, cap) == 2);
        CHECK(cap.body.size() >= 4);
        free(p);
        p = (HttpParser*)calloc(1, sizeof(HttpParser));
        http_parser_init(p);
        Cap cap2 = {"", 4};
        CHECK(feed_all(*p, "HTTP/1.1 200 OK\r\n\r\n0123456789", 5, cap2) == 2);
        free(p);
    }
    /* requests */
    Url u;
    char req[2048];
    CHECK(url_parse("http://example.com/a?b=1", &u) == 0);
    int n = http_build_request(&u, req, sizeof req);
    CHECK(n > 0 && n == (int)strlen(req));
    CHECK(strncmp(req, "GET /a?b=1 HTTP/1.1\r\nHost: example.com\r\n", 40) == 0);
    CHECK(strstr(req, "Connection: close\r\n") && strstr(req, "Accept-Encoding: identity\r\n") && strstr(req, "User-Agent:") && !strncmp(req + n - 4, "\r\n\r\n", 4));
    CHECK(url_parse("https://h.org:8443", &u) == 0);
    n = http_build_request(&u, req, sizeof req);
    CHECK(n > 0 && strstr(req, "GET / HTTP/1.1\r\nHost: h.org:8443\r\n"));
    CHECK(url_parse("http://[::1]:80/x", &u) == 0);
    n = http_build_request(&u, req, sizeof req);
    CHECK(n > 0 && strstr(req, "Host: [::1]\r\n"));
    CHECK(http_build_request(&u, req, 20) == -1);
}

/* ---- fetch() over a scripted transport ---- */
struct Conn
{
    std::string data;
    int chunk = 0;                  /* > 0: at most this many bytes per recv; 0: random */
    int stall_at = -1;              /* after this many bytes recv only times out */
    int keep_open = 0;              /* at the end of data recv times out instead of reporting a close */
    int connect_err = 0;
    std::string msg;
    int break_at = -1;              /* after this many bytes recv fails */
};

struct Fake
{
    std::vector<Conn> conns;
    size_t next = 0;
    std::vector<std::string> requests, hosts;
    std::vector<int> ports, tls;
    Conn cur;
    size_t pos = 0;
    int open = 0, closes = 0, recvs = 0;
    int cancel_after = -1;
    int send_fail = 0;
    uint32_t clock = 0;
};

static int fk_connect(void* c, const char* host, int port, int tls, int, char* msg, int cap)
{
    Fake* f = (Fake*)c;
    if (f->next >= f->conns.size()) return E_CONNECT;
    f->cur = f->conns[f->next++];
    f->hosts.push_back(host);
    f->ports.push_back(port);
    f->tls.push_back(tls);
    if (f->cur.connect_err)
    {
        snprintf(msg, (size_t)cap, "%s", f->cur.msg.c_str());
        return f->cur.connect_err;
    }
    f->open = 1;
    f->pos = 0;
    return 0;
}
static int fk_send(void* c, const uint8_t* d, int n)
{
    Fake* f = (Fake*)c;
    f->requests.push_back(std::string((const char*)d, (size_t)n));
    return f->send_fail ? -1 : n;
}
static int fk_recv(void* c, uint8_t* buf, int cap, int timeout)
{
    Fake* f = (Fake*)c;
    ++f->recvs;
    if (!f->open) return -1;
    f->clock += 1;
    size_t limit = f->cur.data.size();
    if (f->cur.stall_at >= 0 && (size_t)f->cur.stall_at < limit) limit = (size_t)f->cur.stall_at;
    if (f->cur.break_at >= 0 && (size_t)f->cur.break_at < limit) limit = (size_t)f->cur.break_at;
    if (f->pos >= limit)
    {
        if (f->cur.break_at >= 0 && f->pos >= (size_t)f->cur.break_at) return -104;
        if (f->cur.stall_at >= 0 && f->pos >= (size_t)f->cur.stall_at)
        {
            f->clock += (uint32_t)timeout;
            return RECV_TIMEOUT;
        }
        if (f->cur.keep_open)
        {
            f->clock += (uint32_t)timeout;
            return RECV_TIMEOUT;
        }
        return 0;
    }
    size_t n = f->cur.chunk > 0 ? (size_t)f->cur.chunk : 1 + rnd() % 700;
    if (n > (size_t)cap) n = (size_t)cap;
    if (f->pos + n > limit) n = limit - f->pos;
    memcpy(buf, f->cur.data.data() + f->pos, n);
    f->pos += n;
    return (int)n;
}
static void fk_close(void* c)
{
    Fake* f = (Fake*)c;
    f->open = 0;
    ++f->closes;
}
static int fk_cancelled(void* c)
{
    Fake* f = (Fake*)c;
    return f->cancel_after >= 0 && f->recvs > f->cancel_after;
}
static uint32_t fk_now(void* c) { return ((Fake*)c)->clock; }
static int g_progress_calls = 0;
static long long g_progress_last = 0;
static void fk_progress(void*, int, long long bytes)
{
    ++g_progress_calls;
    g_progress_last = bytes;
}

static Transport make_transport(Fake* f)
{
    Transport t;
    t.ctx = f;
    t.connect = fk_connect;
    t.send = fk_send;
    t.recv = fk_recv;
    t.close = fk_close;
    t.cancelled = fk_cancelled;
    t.now = fk_now;
    t.progress = fk_progress;
    return t;
}

static Conn resp(const std::string& head, const std::string& body, int chunk = 0)
{
    Conn c;
    c.data = head + "\r\n\r\n" + body;
    c.chunk = chunk;
    return c;
}

static FetchLimits limits(int max_body = 1 << 20, int redirects = 5, int idle = 2000, int total = 60000)
{
    FetchLimits l;
    l.max_body = max_body;
    l.max_redirects = redirects;
    l.idle_ms = idle;
    l.total_ms = total;
    return l;
}

static std::string body_of(const FetchResult& r) { return r.body ? std::string((const char*)r.body, (size_t)r.body_len) : std::string(); }

static void test_fetch()
{
    FetchLimits lim = limits();
    {   /* plain page */
        Fake f;
        f.conns.push_back(resp("HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: 11", "hello world"));
        Transport t = make_transport(&f);
        FetchResult r;
        g_progress_calls = 0;
        CHECK(fetch("http://example.com/x?y=1", &t, &lim, &r) == E_OK);
        CHECK(r.status == 200 && body_of(r) == "hello world" && !strcmp(r.ctype, "text/html") && !strcmp(r.charset, "utf-8"));
        CHECK(!strcmp(r.url, "http://example.com/x?y=1") && r.redirects == 0 && !r.truncated && !r.incomplete);
        CHECK(r.body[r.body_len] == 0);
        CHECK(f.hosts.size() == 1 && f.hosts[0] == "example.com" && f.ports[0] == 80 && f.tls[0] == 0 && f.closes == 1);
        CHECK(f.requests.size() == 1 && f.requests[0].compare(0, 22, "GET /x?y=1 HTTP/1.1\r\nH") == 0);
        CHECK(g_progress_calls > 0 && g_progress_last > 0);
        fetch_result_free(&r);
        CHECK(r.body == 0 && g_live == 0);
    }
    {   /* https and port */
        Fake f;
        f.conns.push_back(resp("HTTP/1.1 200 OK\r\nContent-Length: 2", "ok"));
        Transport t = make_transport(&f);
        FetchResult r;
        CHECK(fetch("https://h.org:8443/", &t, &lim, &r) == E_OK);
        CHECK(f.ports[0] == 8443 && f.tls[0] == 1 && f.requests[0].find("Host: h.org:8443\r\n") != std::string::npos);
        fetch_result_free(&r);
    }
    {   /* chunked, every chunk size, with big body */
        std::string big;
        for (int i = 0; i < 20000; ++i) big += (char)('a' + i % 26);
        std::string chunked;
        size_t pos = 0;
        while (pos < big.size())
        {
            size_t n = 1 + rnd() % 3000;
            if (pos + n > big.size()) n = big.size() - pos;
            char h[32];
            snprintf(h, sizeof h, "%zx%s\r\n", n, (rnd() & 1) ? ";ext=1" : "");
            chunked += h + big.substr(pos, n) + "\r\n";
            pos += n;
        }
        chunked += "0\r\nTrailer: x\r\n\r\n";
        for (int chunk : {0, 1, 7, 4096})
        {
            Fake f;
            f.conns.push_back(resp("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked", chunked, chunk));
            Transport t = make_transport(&f);
            FetchResult r;
            CHECK(fetch("http://a.b/", &t, &lim, &r) == E_OK);
            CHECK(body_of(r) == big && !r.incomplete);
            fetch_result_free(&r);
        }
    }
    {   /* body until close, keep-alive ignored */
        Fake f;
        f.conns.push_back(resp("HTTP/1.0 200 OK\r\nConnection: keep-alive", "until the end"));
        Transport t = make_transport(&f);
        FetchResult r;
        CHECK(fetch("http://a.b/", &t, &lim, &r) == E_OK && body_of(r) == "until the end" && !r.incomplete);
        fetch_result_free(&r);
    }
    {   /* redirects: absolute, relative, query, protocol change */
        Fake f;
        f.conns.push_back(resp("HTTP/1.1 301 Moved\r\nLocation: https://www.a.b/start", "moved"));
        f.conns.push_back(resp("HTTP/1.1 302 Found\r\nLocation: next/page?x=1#frag", ""));
        f.conns.push_back(resp("HTTP/1.1 307 Temp\r\nLocation: /final", "x"));
        f.conns.push_back(resp("HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 4", "done"));
        Transport t = make_transport(&f);
        FetchResult r;
        CHECK(fetch("http://a.b/old", &t, &lim, &r) == E_OK);
        CHECK(r.redirects == 3 && body_of(r) == "done" && !strcmp(r.url, "https://www.a.b/final") && r.status == 200);
        CHECK(f.hosts.size() == 4 && f.hosts[1] == "www.a.b" && f.tls[1] == 1 && f.closes == 4);
        CHECK(f.requests[2].compare(0, 36, "GET /next/page?x=1 HTTP/1.1\r\nHost: w") == 0 || f.requests[2].find("GET /next/page?x=1 HTTP/1.1") == 0);
        fetch_result_free(&r);
    }
    {   /* redirect loop and bad targets */
        Fake f;
        for (int i = 0; i < 20; ++i) f.conns.push_back(resp("HTTP/1.1 302 Found\r\nLocation: /again", ""));
        Transport t = make_transport(&f);
        FetchResult r;
        FetchLimits l3 = limits(1 << 20, 3);
        CHECK(fetch("http://a.b/", &t, &l3, &r) == E_REDIRECT && r.body == 0 && r.message[0]);
        Fake g;
        g.conns.push_back(resp("HTTP/1.1 302 Found\r\nLocation: mailto:x@y.z", ""));
        t = make_transport(&g);
        CHECK(fetch("http://a.b/", &t, &lim, &r) == E_REDIRECT);
        Fake h;
        h.conns.push_back(resp("HTTP/1.1 302 Found\r\nLocation: http://", ""));
        t = make_transport(&h);
        CHECK(fetch("http://a.b/", &t, &lim, &r) == E_REDIRECT);
        Fake k;                                     /* 302 without Location is just an answer */
        k.conns.push_back(resp("HTTP/1.1 302 Found\r\nContent-Length: 3", "abc"));
        t = make_transport(&k);
        CHECK(fetch("http://a.b/", &t, &lim, &r) == E_OK && r.status == 302 && body_of(r) == "abc");
        fetch_result_free(&r);
    }
    {   /* HTTP errors keep their body */
        Fake f;
        f.conns.push_back(resp("HTTP/1.1 404 Not Found\r\nContent-Length: 9", "not found"));
        Transport t = make_transport(&f);
        FetchResult r;
        CHECK(fetch("http://a.b/nope", &t, &lim, &r) == E_OK && r.status == 404 && body_of(r) == "not found");
        fetch_result_free(&r);
        Fake g;
        g.conns.push_back(resp("HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 200 OK\r\nContent-Length: 1", "k"));
        t = make_transport(&g);
        CHECK(fetch("http://a.b/", &t, &lim, &r) == E_OK && body_of(r) == "k");
        fetch_result_free(&r);
    }
    {   /* connect failures */
        Fake f;
        Conn c;
        c.connect_err = E_RESOLVE;
        c.msg = "nama.invalid";
        f.conns.push_back(c);
        Transport t = make_transport(&f);
        FetchResult r;
        CHECK(fetch("http://nama.invalid/", &t, &lim, &r) == E_RESOLVE && !strcmp(r.message, "nama.invalid") && r.body == 0);
        Fake g;
        t = make_transport(&g);
        CHECK(fetch("http://a.b/", &t, &lim, &r) == E_CONNECT);
        c.connect_err = E_TLS;
        c.msg = "sertifikat tidak dipercaya";
        Fake h;
        h.conns.push_back(c);
        t = make_transport(&h);
        CHECK(fetch("https://a.b/", &t, &lim, &r) == E_TLS && strstr(r.message, "sertifikat"));
        CHECK(fetch("ftp://a.b/", &t, &lim, &r) == E_SCHEME);
        CHECK(fetch("nonsense", &t, &lim, &r) == E_URL);
        CHECK(fetch("file:///etc/x", &t, &lim, &r) == E_SCHEME);
    }
    {   /* protocol errors */
        const char* bad[] = {"NOT HTTP AT ALL\r\n\r\n", "HTTP/1.1 999999\r\n\r\n", "<html>hi</html>", ""};
        for (const char* b : bad)
        {
            Fake f;
            Conn c;
            c.data = b;
            f.conns.push_back(c);
            Transport t = make_transport(&f);
            FetchResult r;
            int e = fetch("http://a.b/", &t, &lim, &r);
            CHECK(e == E_PROTO || e == E_RECV);
            CHECK(r.body == 0);
        }
        Fake f;
        f.conns.push_back(resp("HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\nContent-Length: 3", "abc"));
        Transport t = make_transport(&f);
        FetchResult r;
        CHECK(fetch("http://a.b/", &t, &lim, &r) == E_ENCODING && r.body == 0);
        Fake g;
        std::string huge = "HTTP/1.1 200 OK\r\nX: " + std::string(70000, 'h') + "\r\n\r\n";
        Conn c;
        c.data = huge;
        g.conns.push_back(c);
        t = make_transport(&g);
        CHECK(fetch("http://a.b/", &t, &lim, &r) == E_BIG);
        Fake s;
        s.conns.push_back(resp("HTTP/1.1 200 OK\r\nContent-Length: 1", "x"));
        s.send_fail = 1;
        t = make_transport(&s);
        CHECK(fetch("http://a.b/", &t, &lim, &r) == E_SEND && s.closes == 1);
    }
    {   /* truncated and oversized bodies */
        Fake f;
        f.conns.push_back(resp("HTTP/1.1 200 OK\r\nContent-Length: 100", "only some"));
        Transport t = make_transport(&f);
        FetchResult r;
        CHECK(fetch("http://a.b/", &t, &lim, &r) == E_OK && r.incomplete && body_of(r) == "only some");
        fetch_result_free(&r);
        Fake g;
        g.conns.push_back(resp("HTTP/1.1 200 OK\r\nContent-Length: 100", ""));
        t = make_transport(&g);
        CHECK(fetch("http://a.b/", &t, &lim, &r) == E_OK && r.incomplete && r.body_len == 0);
        fetch_result_free(&r);
        Fake h;
        std::string big(100000, 'z');
        h.conns.push_back(resp("HTTP/1.1 200 OK\r\nContent-Length: 100000", big));
        t = make_transport(&h);
        FetchLimits small = limits(5000);
        CHECK(fetch("http://a.b/", &t, &small, &r) == E_OK && r.truncated && r.body_len == 5000 && r.body[5000] == 0);
        fetch_result_free(&r);
        Fake k;
        k.conns.push_back(resp("HTTP/1.1 200 OK\r\nContent-Length: 5000", std::string(5000, 'q')));
        t = make_transport(&k);
        CHECK(fetch("http://a.b/", &t, &small, &r) == E_OK && !r.truncated && r.body_len == 5000);
        fetch_result_free(&r);
        Fake m;
        m.conns.push_back(resp("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked", "5\r\nhello\r\n"));
        t = make_transport(&m);
        CHECK(fetch("http://a.b/", &t, &lim, &r) == E_OK && r.incomplete && body_of(r) == "hello");
        fetch_result_free(&r);
        Fake n;
        Conn c = resp("HTTP/1.1 200 OK\r\nContent-Length: 50", "0123456789");
        c.break_at = (int)c.data.size();
        n.conns.push_back(c);
        t = make_transport(&n);
        CHECK(fetch("http://a.b/", &t, &lim, &r) == E_OK && r.incomplete && body_of(r) == "0123456789");
        fetch_result_free(&r);
        Fake o;
        c.break_at = 10;
        o.conns.push_back(c);
        t = make_transport(&o);
        CHECK(fetch("http://a.b/", &t, &lim, &r) == E_RECV);
    }
    {   /* a server that goes quiet */
        Fake f;
        Conn c = resp("HTTP/1.1 200 OK\r\nContent-Length: 100", "partial");
        c.stall_at = (int)c.data.size();
        f.conns.push_back(c);
        Transport t = make_transport(&f);
        FetchResult r;
        FetchLimits quick = limits(1 << 20, 5, 1000);
        CHECK(fetch("http://a.b/", &t, &quick, &r) == E_OK && r.incomplete && body_of(r) == "partial");
        fetch_result_free(&r);
        Fake g;
        c.stall_at = 0;
        g.conns.push_back(c);
        t = make_transport(&g);
        CHECK(fetch("http://a.b/", &t, &quick, &r) == E_TIMEOUT && r.body == 0 && g.closes == 1);
        Fake h;
        Conn k = resp("HTTP/1.1 200 OK\r\nContent-Length: 10", "01");
        k.stall_at = 10;
        h.conns.push_back(k);
        t = make_transport(&h);
        CHECK(fetch("http://a.b/", &t, &quick, &r) == E_TIMEOUT);
        Fake m;                                   /* trickles forever: the total limit ends it */
        Conn tr = resp("HTTP/1.1 200 OK\r\nConnection: close", std::string(200000, 'x'), 1);
        tr.keep_open = 1;
        m.conns.push_back(tr);
        t = make_transport(&m);
        FetchLimits total = limits(1 << 20, 5, 100000, 3000);
        CHECK(fetch("http://a.b/", &t, &total, &r) == E_OK && r.incomplete && r.body_len > 0 && r.body_len < 200000);
        fetch_result_free(&r);
        Fake n;
        Conn tr2 = tr;
        tr2.data = "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n";
        tr2.stall_at = -1;
        n.conns.push_back(tr2);
        t = make_transport(&n);
        CHECK(fetch("http://a.b/", &t, &total, &r) == E_TIMEOUT);
    }
    {   /* cancel, at every step */
        for (int after = 0; after < 12; ++after)
        {
            Fake f;
            f.conns.push_back(resp("HTTP/1.1 200 OK\r\nContent-Length: 3000", std::string(3000, 'c'), 100));
            f.cancel_after = after;
            Transport t = make_transport(&f);
            FetchResult r;
            CHECK(fetch("http://a.b/", &t, &lim, &r) == E_CANCEL);
            CHECK(r.body == 0 && f.closes >= 1 && g_live == 0);
        }
        Fake f;
        f.conns.push_back(resp("HTTP/1.1 200 OK\r\nContent-Length: 1", "x"));
        f.cancel_after = 0;
        f.recvs = 5;                                        /* already cancelled before the first connection */
        Transport t = make_transport(&f);
        FetchResult r;
        CHECK(fetch("http://a.b/", &t, &lim, &r) == E_CANCEL && f.hosts.empty());
    }
    {   /* allocation failures never crash or leak */
        std::string pages = "5\r\nhello\r\n6\r\n world\r\n0\r\n\r\n";
        for (int k = 0; k < 40; ++k)
        {
            Fake f;
            f.conns.push_back(resp("HTTP/1.1 302 Found\r\nLocation: /b", ""));
            f.conns.push_back(resp("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked", pages, 3));
            Transport t = make_transport(&f);
            FetchResult r;
            g_allocs = 0;
            g_fail_after = k;
            int e = fetch("http://a.b/", &t, &lim, &r);
            g_fail_after = -1;
            CHECK(e == E_OK || e == E_NOMEM);
            if (e == E_OK) CHECK(body_of(r) == "hello world");
            fetch_result_free(&r);
            CHECK(g_live == 0);
        }
    }
    CHECK(g_live == 0);
}

/* ---- the HTML reader ---- */
static const int k_cw[WS_COUNT] = {6, 6, 12, 10, 8, 8, 5};          /* px per character */
static const int k_lh[WS_COUNT] = {16, 16, 28, 22, 19, 16, 14};     /* line box */
static uint32_t g_hclock = 0;

static int f_measure(void*, int style, const char* s, int len)
{
    int n = 0;
    for (int i = 0; i < len; ++i)
        if (((unsigned char)s[i] & 0xC0) != 0x80) ++n;
    return n * k_cw[style] * 64;
}
static void f_metrics(void*, int style, int* lh, int* base)
{
    *lh = k_lh[style] * 64;
    *base = k_lh[style] * 64 * 3 / 4;
}
static uint32_t f_now(void*) { return ++g_hclock; }

static const int PAGE_W = 320, PAGE_M = 8;
static int g_budget = 0;          /* 0: lay out in one go; 1: one millisecond slices (the test clock ticks per call) */

static LayoutEnv make_env()
{
    LayoutEnv e;
    e.ctx = 0;
    e.width = PAGE_W * 64;
    e.margin = PAGE_M * 64;
    e.measure = f_measure;
    e.metrics = f_metrics;
    e.now = f_now;
    return e;
}

static int run_doc(Doc* d)
{
    int steps = 0;
    while (!doc_step(d, (uint32_t)g_budget)) ++steps;
    return steps;
}

struct Page
{
    Doc* d = 0;
    std::string src;
    ~Page() { doc_free(d); }
};

static void make(Page& p, const std::string& html, const char* charset = "", const char* base = "http://h.com/a/b.html")
{
    LayoutEnv e = make_env();
    p.d = doc_new(&e);
    p.src = html;
    doc_begin_html(p.d, (const uint8_t*)p.src.data(), (int)p.src.size(), charset, base);
    run_doc(p.d);
}

static void make_text(Page& p, const std::string& text, const char* charset = "")
{
    LayoutEnv e = make_env();
    p.d = doc_new(&e);
    p.src = text;
    doc_begin_text(p.d, (const uint8_t*)p.src.data(), (int)p.src.size(), charset);
    run_doc(p.d);
}

static std::string dump(const Doc* d)
{
    std::string out;
    for (int i = 0; i < doc_line_count(d); ++i)
    {
        const Line* ln = doc_line(d, i);
        if (i) out += '\n';
        if (ln->kind == LN_RULE)
        {
            out += "----";
            continue;
        }
        int pe = 0;
        for (int k = 0; k < ln->count; ++k)
        {
            const Run* r = doc_run(d, ln->first + k);
            if (k)
            {
                int gap = r->x - pe;
                if (gap >= 12 * 64) out += "  ";
                else if (gap >= 2 * 64) out += " ";
            }
            out += doc_text(d, r->off);
            pe = r->x + r->w;
        }
    }
    return out;
}

/* what must hold for any document */
static void invariants(const Doc* d, const char* what)
{
    int ok = 1;
    int nl = doc_line_count(d);
    int prev_bottom = 0;
    int link_n = doc_link_count(d);
    int next_run = 0;
    for (int i = 0; i < nl && ok; ++i)
    {
        const Line* ln = doc_line(d, i);
        if (ln->y < prev_bottom || ln->h <= 0 || ln->y + ln->h > doc_height(d)) ok = 0;
        prev_bottom = ln->y + ln->h;
        if (ln->kind != LN_TEXT && ln->kind != LN_RULE) ok = 0;
        if (ln->count < 0 || (ln->count > 0 && ln->first < next_run)) ok = 0;
        if (ln->count > 0) next_run = ln->first + ln->count;
        int pe = -1;
        for (int k = 0; k < ln->count && ok; ++k)
        {
            const Run* r = doc_run(d, ln->first + k);
            if (!r) { ok = 0; break; }
            const char* t = doc_text(d, r->off);
            if ((int)strlen(t) != r->len) ok = 0;
            if (r->style >= WS_COUNT || r->link < -1 || r->link >= link_n) ok = 0;
            if (r->x < 0 || r->w < 0 || r->x + r->w > PAGE_W * 64 + 64) ok = 0;
            if (r->dy < 0 || r->dy > ln->h) ok = 0;
            if (pe >= 0 && r->x < pe - 64 && r->flags == 0 && k > 1) ok = 0;
            pe = r->x + r->w;
            for (int j = 0; j < r->len; ++j)
                if ((unsigned char)t[j] < 0x20 || (unsigned char)t[j] == 0x7F) ok = 0;
            if (!utf8_valid((const uint8_t*)t, r->len)) ok = 0;
        }
    }
    for (int i = 0; i < link_n && ok; ++i)
        if (!doc_link_url(d, i)[0]) ok = 0;
    if (doc_first_line_at(d, 0) < 0 || doc_first_line_at(d, doc_height(d) + 64) != nl) ok = 0;
    if (!ok)
    {
        printf("FAIL invariants (%s)\n", what);
        ++g_failed;
    }
    ++g_checks;
}

/* the page must come out the same whether it is laid out in one go or in tiny slices */
static void H(const std::string& html, const std::string& expected, const char* charset = "", const char* base = "http://h.com/a/b.html")
{
    std::string first;
    for (int mode = 0; mode < 2; ++mode)
    {
        g_budget = mode;
        Page p;
        make(p, html, charset, base);
        std::string got = dump(p.d);
        if (mode == 0) first = got;
        else if (got != first)
        {
            printf("FAIL slices differ for [%s]\n  one go: [%s]\n  sliced: [%s]\n", html.c_str(), first.c_str(), got.c_str());
            ++g_failed;
        }
        ++g_checks;
        if (mode == 0 && got != expected)
        {
            printf("FAIL layout of [%s]\n   got:  [%s]\n   want: [%s]\n", html.c_str(), got.c_str(), expected.c_str());
            ++g_failed;
        }
        ++g_checks;
        invariants(p.d, html.substr(0, 40).c_str());
    }
    g_budget = 0;
}

static void test_html()
{
    H("<p>Hello   world</p><p>Second</p>", "Hello world\nSecond");
    H("plain text only", "plain text only");
    H("", "");
    H("   \n\t  ", "");
    H("a\n b\t\tc   d", "a b c d");
    H("<P>UPPER</P><DIV>Case</DIV>", "UPPER\nCase");
    H("<p>one<p>two<p>three", "one\ntwo\nthree");
    H("<div>a</div><div>b</div>", "a\nb");
    H("<h1>Title</h1><h2>Sub</h2><h3>Three</h3><h4>Four</h4><p>text</p>", "Title\nSub\nThree\nFour\ntext");
    H("<p>See <a href=\"/x/y.html\">this <b>page</b></a>, ok</p>", "See this page, ok");
    H("un<b>believ</b>able", "unbelievable");
    H("<ul><li>One</li><li>Two<ul><li>Nested</li></ul></li></ul><ol><li>A</li><li>B</li></ol>",
      "\xE2\x80\xA2 One\n\xE2\x80\xA2 Two\n\xE2\x80\x93 Nested\n1. A\n2. B");
    H("<ol start=5><li>x<li>y</ol>", "5. x\n6. y");
    H("<ul><li>no close<li>still open</ul>after", "\xE2\x80\xA2 no close\n\xE2\x80\xA2 still open\nafter");
    H("<li>outside</li>", "\xE2\x80\xA2 outside");
    H("<ul><li><p>para in item</p></li></ul>", "\xE2\x80\xA2 para in item");
    H("<ul><li></li><li>x</li></ul>", "\xE2\x80\xA2\n\xE2\x80\xA2 x");
    H("<pre>a  b\n  c\n\nd</pre>", "a  b\n  c\n\nd");
    H("<pre>\nfirst</pre>", "first");
    H("<pre>x\ty</pre>", "x       y");
    H("<pre>one</pre>two", "one\ntwo");
    H("<pre>a <b>b</b> c</pre>", "a b c");
    H("<p>&amp; &lt;b&gt; &#65;&#x42; &eacute; &copy; &nbsp;x &bogus; &amp</p>", "& <b> AB e (c)  x &bogus; &amp");
    H("&#0;&#xD800;&#x110000;&#128;", "?EUR");      /* NUL, surrogate, out of range: one "?" for the run of them; &#128; is the euro sign of windows-1252 */
    H("<p>a</p><script>var x = \"</p>\"; if (a<b) {}</script><style>p{}</style><!-- hidden <b>x</b> --><p>b</p>", "a\nb");
    H("<p>a</p><!-- never ends <p>b</p>", "a");
    H("a<br>b<br><br>c", "a\nb\n\nc");
    H("<p>a</p><br>", "a\n");
    H("a<hr>b", "a\n----\nb");
    H("<table><tr><th>Name</th><th>Age</th></tr><tr><td>Bob</td><td>7</td></tr></table>", "Name  Age\nBob  7");
    H("<p>x <img src=a alt=\"A cat\"> y <img src=b> z <input type=submit value=Go> <input type=hidden> <input type=text></p>", "x [A cat] y z [Go] [ ]");
    H("<a href=\"/p\"><img src=i.png></a>", "[gambar]");
    H("<select><option>one</option></select><textarea>t</textarea>after", "after");
    H("<q>hi</q>", "\"hi\"");
    H("<code>a\xE2\x80\xA2" "b</code> and <b>x</b>", "a*b and x");
    H("<dl><dt>Term</dt><dd>Definition</dd></dl>after", "Term\nDefinition\nafter");
    H("<blockquote>quoted <blockquote>deeper</blockquote></blockquote>back", "quoted\ndeeper\nback");
    H("a < b <3 <", "a < b <3 <");
    H("<<<>>>", "<<<>>>");
    H("<a href=foo.html class='c'>x</a> <A HREF=\"X\">y</A> <p/>z <br/>w", "x y\nz\nw");
    H("<a href=\"a>b\">x</a> after", "x after");
    H("<a href=\"x>y</a>rest", "yrest");              /* no closing quote: the tag ends at the first > */
    H("caf\xC3\xA9 na\xC3\xAFve \xE2\x80\x9Cquote\xE2\x80\x9D", "cafe naive \"quote\"");
    H("caf\xE9", "cafe", "iso-8859-1");
    H("caf\xE9", "cafe");                                     /* invalid UTF-8, no charset: windows-1252 */
    H("<meta charset=windows-1252>\x93hi\x94", "\"hi\"");
    H("<meta http-equiv=\"Content-Type\" content=\"text/html; charset=ISO-8859-1\">\xE9t\xE9", "ete");
    H("\xE9", "e", "windows-1252");
    H("\xC3\xA9", "e", "utf-8");
    H("\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E text \xE4\xB8\xAD", "? text ?");
    H(std::string(130, 'x'), std::string(50, 'x') + "\n" + std::string(50, 'x') + "\n" + std::string(30, 'x'));
    H("abc " + std::string(60, 'y'), "abc\n" + std::string(50, 'y') + "\n" + std::string(10, 'y'));
    {
        std::string words, want_line;
        std::string expect;
        int col = 0;
        for (int i = 0; i < 80; ++i)
        {
            std::string w = "w" + std::to_string(i);
            words += w + " ";
            if (col + (col ? 1 : 0) + (int)w.size() > 50)
            {
                expect += "\n";
                col = 0;
            }
            if (col) { expect += " "; ++col; }
            expect += w;
            col += (int)w.size();
        }
        H(words, expect);
    }
    H("<h1 id=top>T</h1><a name=\"here\"></a><p id=\"a b\">x</p>", "T\nx");
    H("<body><p>x</p></body></html>trailing", "x\ntrailing");
    H("<title>t</title><head><meta name=x></head><body>b</body>", "b");
    H("<noscript>js off</noscript>", "js off");
    H("<span>a</span><span> b</span>", "a b");
    H("<b>bold</b> <i>it</i> <em>em</em> <u>u</u> <font color=red>f</font> <small>s</small>", "bold it em u f s");
    H("text<![CDATA[ not really ]]>more", "textmore");
    H("<?xml version=\"1.0\"?><!DOCTYPE html>x", "x");
    H("</p></div></b>stray ends", "stray ends");
    H("<unknown-tag attr=1>inside</unknown-tag> <x:y>ns</x:y>", "inside ns");
    H("\xC2\xA0\xC2\xA0x\xC2\xA0y", "  x y");
    H("a\xE2\x80\x83" "b", "a b");

    /* structure: styles, flags, links, indent */
    {
        Page p;
        make(p, "<h1>Head</h1><p>See <a href=\"/x\">link</a> <b>bold</b> <code>mono</code></p>", "", "http://h.com/a/b.html");
        const Line* l0 = doc_line(p.d, 0);
        CHECK(doc_run(p.d, l0->first)->style == WS_H1 && l0->h >= 28 * 64);
        const Line* l1 = doc_line(p.d, 1);
        CHECK(l1->y - (l0->y + l0->h) >= 14 * 64 - 1 || l1->y > l0->y + l0->h);
        CHECK(l1->count == 4 || l1->count == 5);
        const Run* rl = 0;
        for (int k = 0; k < l1->count; ++k)
        {
            const Run* r = doc_run(p.d, l1->first + k);
            if (!strcmp(doc_text(p.d, r->off), "link")) rl = r;
        }
        CHECK(rl && rl->link == 0 && (rl->flags & RF_LINK));
        CHECK(doc_link_count(p.d) == 1 && !strcmp(doc_link_url(p.d, 0), "http://h.com/x"));
        CHECK(doc_hit(p.d, rl->x + rl->w / 2, l1->y + l1->h / 2, 0) == 0);
        CHECK(doc_hit(p.d, rl->x + rl->w + 20 * 64, l1->y + l1->h / 2, 0) == -1);
        CHECK(doc_hit(p.d, rl->x + rl->w + 4 * 64, l1->y + l1->h / 2, 8 * 64) == 0);
        CHECK(doc_hit(p.d, rl->x + 2 * 64, l1->y + l1->h + 5 * 64, 8 * 64) == 0 || doc_line_count(p.d) == 2);
        CHECK(doc_hit(p.d, 0, -1000, 0) == -1);
        CHECK(doc_height(p.d) >= l1->y + l1->h);
        CHECK(doc_first_line_at(p.d, 0) == 0 && doc_first_line_at(p.d, l1->y + 1) == 1);
        CHECK(doc_run(p.d, 100000) == 0 && doc_line(p.d, -1) == 0 && !strcmp(doc_text(p.d, -5), ""));
        CHECK(!strcmp(doc_link_url(p.d, 99), ""));
    }
    {   /* titles, anchors, refresh, base */
        Page p;
        make(p, "<title>My   &amp; <b>Page</b>\n</title><h2 id=sec>Sec</h2><p>text</p><p id=\"a b\">x</p><a name=end></a>");
        CHECK_STR(doc_title(p.d), "My & <b>Page</b>");
        int y = -1, y2 = -1;
        CHECK(doc_anchor(p.d, "sec", &y) && y == doc_line(p.d, 0)->y);
        CHECK(doc_anchor(p.d, "a%20b", &y2) && y2 == doc_line(p.d, 2)->y);
        CHECK(doc_anchor(p.d, "end", &y) && y >= 0 && y <= doc_height(p.d));
        CHECK(!doc_anchor(p.d, "nothing", &y) && !doc_anchor(p.d, "", &y));
        Page q;
        make(q, "<meta http-equiv=\"refresh\" content=\"3; url=/next\">x");
        int delay = -1;
        const char* ru = doc_refresh_url(q.d, &delay);
        CHECK(ru && !strcmp(ru, "http://h.com/next") && delay == 3);
        Page q2;
        make(q2, "<meta http-equiv=Refresh content=\"0;URL='x.html'\">");
        ru = doc_refresh_url(q2.d, &delay);
        CHECK(ru && !strcmp(ru, "http://h.com/a/x.html") && delay == 0);
        Page q3;
        make(q3, "<meta http-equiv=refresh content=\"5\">");
        CHECK(doc_refresh_url(q3.d, 0) == 0);
        Page q4;
        make(q4, "<base href=\"http://other.org/dir/\"><a href=\"p\">x</a><a href=\"mailto:a@b\">m</a><a href=\"javascript:x()\">j</a><a href=\"#sec\">s</a><a>none</a>");
        CHECK(doc_link_count(q4.d) == 4);
        CHECK(!strcmp(doc_link_url(q4.d, 0), "http://other.org/dir/p") && !strcmp(doc_link_url(q4.d, 1), "mailto:a@b") &&
              !strcmp(doc_link_url(q4.d, 2), "javascript:x()") && !strcmp(doc_link_url(q4.d, 3), "http://other.org/dir/#sec"));
        Page q5;
        make(q5, "<a href=\"x\">rel</a>", "", "about:home");
        CHECK(doc_link_count(q5.d) == 0);
        Page q6;
        make(q6, "<a href=\"http://a.org/x?a=1&amp;b=2\">q</a>");
        CHECK(!strcmp(doc_link_url(q6.d, 0), "http://a.org/x?a=1&b=2"));
        Page q7;
        make(q7, "<a href=\"p\">a</a> <a href=\"q\">b</a>", "", "http://h.com/dir/");
        CHECK(doc_link_count(q7.d) == 2 && !strcmp(doc_link_url(q7.d, 1), "http://h.com/dir/q"));
    }
    {   /* indentation */
        Page p;
        make(p, "<p>a</p><blockquote>q</blockquote><ul><li>i</li></ul><dl><dd>d</dd></dl><p>b</p>");
        auto x_of = [&](int line) { return doc_run(p.d, doc_line(p.d, line)->first + (doc_line(p.d, line)->count - 1))->x; };
        CHECK(x_of(0) == PAGE_M * 64 && x_of(1) == (PAGE_M + 14) * 64 && x_of(2) == (PAGE_M + 20) * 64 && x_of(3) == (PAGE_M + 24) * 64 && x_of(4) == PAGE_M * 64);
        CHECK(doc_line(p.d, 1)->quote == 1 && doc_line(p.d, 0)->quote == 0 && doc_line(p.d, 4)->quote == 0);
        const Run* mk = doc_run(p.d, doc_line(p.d, 2)->first);
        CHECK(mk->x + mk->w < (PAGE_M + 20) * 64 && mk->x >= 0);
    }
    {   /* gaps between blocks, rules */
        Page p;
        make(p, "<p>a</p><p>b</p><div>c</div><div>d</div>");
        int g1 = doc_line(p.d, 1)->y - (doc_line(p.d, 0)->y + doc_line(p.d, 0)->h);
        int g2 = doc_line(p.d, 3)->y - (doc_line(p.d, 2)->y + doc_line(p.d, 2)->h);
        CHECK(g1 >= 10 * 64 - 1 && g2 == 0);
        Page q;
        make(q, "a<hr>b");
        const Line* r = doc_line(q.d, 1);
        CHECK(r->kind == LN_RULE && r->x0 == PAGE_M * 64 && r->x1 == (PAGE_W - PAGE_M) * 64 && r->count == 0);
    }
    {   /* plain text */
        Page p;
        make_text(p, "line1\nline2\n\n  indented\ttab\r\nend");
        CHECK_STR(dump(p.d), "line1\nline2\n\n  indented      tab\nend");      /* the tab goes to the next 8 column stop */
        invariants(p.d, "text");
        CHECK(doc_run(p.d, 0)->style == WS_MONO);
        Page q;
        make_text(q, std::string(100, 'z') + "\n");
        CHECK_STR(dump(q.d), std::string(38, 'z') + "\n" + std::string(38, 'z') + "\n" + std::string(24, 'z'));
        invariants(q.d, "text wrap");
        Page r;
        make_text(r, "caf\xE9 \x93q\x94", "windows-1252");
        CHECK_STR(dump(r.d), "cafe \"q\"");
        Page s;
        make_text(s, "<b>not markup</b> &amp;");
        CHECK_STR(dump(s.d), "<b>not markup</b> &amp;");
        Page t;
        make_text(t, "");
        CHECK(doc_line_count(t.d) == 0 && doc_done(t.d));
        Page u;
        make_text(u, "\xE2\x80\xA2 bullet \xE2\x80\xA6");
        CHECK_STR(dump(u.d), "* bullet ...");
    }
    {   /* resumable: the slices really are small */
        std::string big;
        for (int i = 0; i < 400; ++i) big += "<p>paragraph " + std::to_string(i) + " with <b>bold</b> and <a href=/p" + std::to_string(i) + ">link</a></p>";
        LayoutEnv e = make_env();
        Doc* d = doc_new(&e);
        doc_begin_html(d, (const uint8_t*)big.data(), (int)big.size(), "", "http://h.com/");
        int steps = 0;
        while (!doc_step(d, 1)) ++steps;
        CHECK(steps > 20);
        CHECK(doc_done(d) && doc_step(d, 1) == 1 && doc_link_count(d) == 400);
        invariants(d, "big");
        doc_free(d);
        Doc* d2 = doc_new(&e);
        CHECK(doc_step(d2, 1) == 0 && !doc_done(d2));      /* not begun */
        doc_free(d2);
        doc_free(0);
    }
    {   /* a long page keeps the title of the first <title> only */
        Page p;
        make(p, "<title>one</title><title>two</title>x");
        CHECK_STR(doc_title(p.d), "one");
    }
}

/* ---- garbage in, sane document out ---- */
static std::string random_soup(int len)
{
    static const char* const bits[] = {
        "<p>", "</p>", "<b>", "</b>", "<a href=\"/x\">", "<a href=y name=z id=w>", "</a>", "<ul>", "<ol>", "<li>", "</ul>", "</ol>", "<pre>", "</pre>",
        "<h1>", "</h1>", "<h3 id=q>", "<br>", "<hr>", "<table>", "<tr>", "<td>", "<th>", "</td>", "</tr>", "</table>", "<blockquote>", "</blockquote>",
        "<dl>", "<dt>", "<dd>", "</dl>", "<code>", "</code>", "<img alt=\"pic\">", "<img>", "<input type=submit>", "<script>", "</script>", "<style>",
        "</style>", "<!--", "-->", "<!DOCTYPE x>", "<?x?>", "&amp;", "&lt;", "&#65;", "&#xZ;", "&", "&#", "<", ">", "\"", "'", "=", "/", " ", "  ", "\n",
        "\t", "word", "longerword", "x", "\xC3\xA9", "\xE2\x80\xA2", "\xE6\x97\xA5", "\xFF", "\x80", "\xC3", "\xE2\x82", "<title>", "</title>", "<select>",
        "<textarea>", "<meta http-equiv=refresh content=\"1;url=/z\">", "<base href=\"/q/\">", "<a href=\"", "<a href='", "<p class=", "<div ", "</", "<!", "<a\n href\n=\n\"u\">"};
    const int n = (int)(sizeof(bits) / sizeof(bits[0]));
    std::string s;
    while ((int)s.size() < len) s += bits[rnd() % (unsigned)n];
    return s;
}

static void fuzz_one(const std::string& html, const char* charset, int text_mode)
{
    g_budget = (int)(rnd() % 2);
    Page p;
    if (text_mode) make_text(p, html, charset);
    else make(p, html, charset, (rnd() & 1) ? "http://h.com/a/b.html" : "http://h.com");
    CHECK(doc_done(p.d));
    invariants(p.d, text_mode ? "fuzz text" : "fuzz html");
    g_budget = 0;
}

static void test_html_fuzz()
{
    g_seed = 4242;
    for (int i = 0; i < 3000; ++i)
    {
        int len = (int)(rnd() % 600);
        if (i % 3 == 0)
        {
            std::string raw;
            for (int k = 0; k < len; ++k) raw += (char)(rnd() & 0xFF);
            fuzz_one(raw, "", i % 2);
        }
        else fuzz_one(random_soup(len), (i % 7 == 0) ? "iso-8859-1" : "", i % 11 == 0);
    }
    /* every prefix of a rich page */
    std::string rich =
        "<html><head><title>T &amp; t</title><meta charset=utf-8><base href=\"http://h.com/z/\"></head><body><h1 id=a>Head</h1>"
        "<p>Some <b>bold</b> and <a href=\"/x?y=1&amp;z=2#f\">link \xC3\xA9</a>.<br>Next&nbsp;line &copy; &#8364;</p><ul><li>one<li>two<ol><li>deep</ol></ul>"
        "<pre>  code\n\tblock</pre><table><tr><th>h<th>i<tr><td>1<td>2</table><blockquote>q</blockquote><hr><img alt=x><!-- c --><script>s</script></body></html>";
    for (size_t n = 0; n <= rich.size(); ++n) fuzz_one(rich.substr(0, n), "", 0);
    /* single byte mutations of it */
    for (int i = 0; i < 1500; ++i)
    {
        std::string m = rich;
        int flips = 1 + (int)(rnd() % 4);
        for (int k = 0; k < flips; ++k) m[rnd() % m.size()] = (char)(rnd() & 0xFF);
        fuzz_one(m, "", 0);
    }
    /* nesting and size */
    {
        std::string deep;
        for (int i = 0; i < 6000; ++i) deep += "<ul><li><blockquote><dl><dd>";
        deep += "bottom text that must still fit on lines";
        fuzz_one(deep, "", 0);
        std::string unclosed;
        for (int i = 0; i < 6000; ++i) unclosed += "<b><code><a href=x><h3>";
        unclosed += "tail";
        fuzz_one(unclosed, "", 0);
        std::string longw(200000, 'w');
        fuzz_one(longw, "", 0);
        fuzz_one("<pre>" + longw + "</pre>", "", 0);
        std::string many_amp;
        for (int i = 0; i < 20000; ++i) many_amp += "&";
        fuzz_one(many_amp, "", 0);
        std::string quote_open = "<a href=\"" + std::string(100000, 'q');
        fuzz_one(quote_open, "", 0);
        std::string attrs = "<p ";
        for (int i = 0; i < 20000; ++i) attrs += "a=b ";
        fuzz_one(attrs + ">x", "", 0);
        std::string lots;
        for (int i = 0; i < 3000; ++i) lots += "<li>x</li>";
        fuzz_one(lots, "", 0);
    }
    CHECK(g_live == 0);
}

static void test_limits()
{
    g_budget = 0;
    {   /* too many lines */
        std::string brs;
        for (int i = 0; i < 130000; ++i) brs += "<br>";
        Page p;
        make(p, brs);
        CHECK(doc_done(p.d) && doc_limit_hit(p.d) && !doc_failed(p.d) && doc_line_count(p.d) <= 120000);
        invariants(p.d, "lines");
    }
    {   /* too many runs */
        std::string w;
        for (int i = 0; i < 300000; ++i) w += (i & 1) ? "<b>x</b> " : "y ";
        Page p;
        make(p, w);
        CHECK(doc_done(p.d) && doc_limit_hit(p.d));
        invariants(p.d, "runs");
    }
    {   /* too much text */
        std::string t;
        for (int i = 0; i < 700000; ++i) t += "word" + std::to_string(i & 7) + " ";
        Page p;
        make(p, t);
        CHECK(doc_done(p.d) && (doc_limit_hit(p.d) || doc_line_count(p.d) > 0));
        invariants(p.d, "text");
    }
    {   /* too many links and anchors */
        std::string l;
        for (int i = 0; i < 9000; ++i) l += "<a href=/p" + std::to_string(i) + " id=a" + std::to_string(i) + ">x</a> ";
        Page p;
        make(p, l);
        CHECK(doc_done(p.d) && doc_link_count(p.d) == 8192);
        invariants(p.d, "links");
    }
    {   /* out of memory at every allocation of a small page */
        std::string page = "<h1>T</h1><p>some <a href=/x>link</a> text and more text to make several lines of it, long enough to wrap around.</p><ul><li>a<li>b</ul>";
        for (int k = 0; k < 60; ++k)
        {
            g_allocs = 0;
            g_fail_after = k;
            LayoutEnv e = make_env();
            Doc* d = doc_new(&e);
            if (d)
            {
                doc_begin_html(d, (const uint8_t*)page.data(), (int)page.size(), "", "http://h.com/");
                run_doc(d);
                CHECK(doc_done(d));
                g_fail_after = -1;
                invariants(d, "oom");
                g_fail_after = k;
                doc_free(d);
            }
            g_fail_after = -1;
            CHECK(g_live == 0);
        }
    }
    CHECK(g_live == 0);
}

int main()
{
    setvbuf(stdout, 0, _IONBF, 0);
    test_urls();
    test_chars();
    test_http_parser();
    test_fetch();
    test_html();
    test_html_fuzz();
    test_limits();
    printf("web_host_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
