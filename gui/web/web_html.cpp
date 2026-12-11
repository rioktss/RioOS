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
 * The HTML reader. It walks the markup once, token by token, and lays text out as it goes: there is no tree, only a handful of
 * counters (bold, monospace, list depth, ...) and the line being built. The result is a list of lines, each with a few runs of text
 * in one style. doc_step() can stop after any token, so a big page never blocks the GUI.
 *
 * Fonts have no italics and only ASCII plus a few marks, so text goes through char_map(); everything is Q6 pixels.
 */

namespace web
{

namespace
{
inline int PX(int v) { return v * 64; }

enum
{
    MAX_RUNS = 250000,
    MAX_LINES = 120000,
    MAX_POOL = 4 << 20,
    MAX_LINKS = 8192,
    MAX_LINKPOOL = 2 << 20,
    MAX_ANCHORS = 1024,
    MAX_LISTS = 12,
    WORD_MAX = 240
};

enum { MODE_HTML = 0, MODE_TEXT = 1 };

template <class T>
struct Vec
{
    T* p;
    int n, cap;
};

template <class T>
T* vpush(Vec<T>* v, int max)
{
    if (v->n >= max) return 0;
    if (v->n >= v->cap)
    {
        int nc = v->cap ? v->cap * 2 : 64;
        if (nc > max) nc = max;
        T* np = (T*)gui::plat_alloc((unsigned long)nc * sizeof(T));
        if (!np) return 0;
        for (int i = 0; i < v->n; ++i) np[i] = v->p[i];
        if (v->p) gui::plat_free(v->p);
        v->p = np;
        v->cap = nc;
    }
    return &v->p[v->n++];
}

/* room for `extra` more items, so that the pushes after it cannot fail */
template <class T>
int vreserve(Vec<T>* v, int extra, int max)
{
    if (extra < 0 || v->n > max - extra) return -1;
    int need = v->n + extra;
    if (need <= v->cap) return 0;
    int nc = v->cap ? v->cap : 64;
    while (nc < need) nc *= 2;
    if (nc > max) nc = max;
    T* np = (T*)gui::plat_alloc((unsigned long)nc * sizeof(T));
    if (!np) return -2;
    for (int i = 0; i < v->n; ++i) np[i] = v->p[i];
    if (v->p) gui::plat_free(v->p);
    v->p = np;
    v->cap = nc;
    return 0;
}

template <class T>
void vfree(Vec<T>* v)
{
    if (v->p) gui::plat_free(v->p);
    v->p = 0;
    v->n = v->cap = 0;
}

struct Anchor
{
    int off;            /* name in the link pool */
    int y;              /* -1 until the next line is known */
};

struct ListState
{
    int ordered;
    int counter;
    int inc;            /* indent this list added */
};

struct Attr
{
    const uint8_t* p;
    int n;
};

enum { A_HREF, A_ALT, A_ID, A_NAME, A_VALUE, A_TYPE, A_CONTENT, A_HTTPEQUIV, A_CHARSET, A_WIDTH, A_HEIGHT, A_START, A_COUNT };

}   // namespace

struct Doc
{
    LayoutEnv env;
    /* input */
    const uint8_t* in;
    int in_len, pos;
    int mode;
    int latin;                          /* the bytes are windows-1252 */
    int begun;
    char base[URL_MAX];
    /* output */
    char title[160];
    int title_n, title_space;
    Vec<Run> runs;
    Vec<Line> lines;
    Vec<char> pool;
    Vec<char> lpool;                    /* link urls and anchor names */
    Vec<int> links;                     /* offsets in lpool */
    Vec<Anchor> anchors;
    int anc_done;
    int height;
    int done, failed, limit_hit;
    int has_refresh, refresh_delay;
    char refresh[URL_MAX];
    /* style state */
    int bold, mono, small, muted, pre, quote;
    int hstyle;
    int cur_link;
    int in_dd, dd_inc, in_th;
    int qinc[32];                       /* indent each of the first 32 block quotes added */
    int cells;
    int pre_skip_nl;
    int lists_n;
    ListState lists[MAX_LISTS];
    /* line state */
    int indent, cur_x;
    int line_first_run, open_run;
    int line_has_text;
    int pending_space, pending_hgap, pending_gap;
    int pre_col;
    int last_unsup;
    int marker_line;                    /* the line holds only a list marker so far */
    char wbuf[WORD_MAX + 16];
    int wlen, wcols;
    /* metrics cache */
    int have_metrics[WS_COUNT];
    int m_line_h[WS_COUNT], m_base[WS_COUNT], m_space[WS_COUNT], m_cw;
};

namespace
{
char lc(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
int is_alnum(unsigned char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
int is_ws(unsigned char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }

int encode_utf8(unsigned cp, char* out)
{
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800)
    {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000)
    {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

int slen(const char* s)
{
    int n = 0;
    while (s[n]) ++n;
    return n;
}

/* ---- pool helpers ---------------------------------------------------------------------------------------------------------- */
void fail_limit(Doc* d, int oom)
{
    if (oom) d->failed = 1;
    else d->limit_hit = 1;
    d->pos = d->in_len;          /* nothing more is read; what exists is shown */
}

/* room in the text pool for n bytes and the zero that closes the run: either all of it is there or nothing is written */
int pool_reserve(Doc* d, int n)
{
    int r = vreserve(&d->pool, n + 1, MAX_POOL);
    if (r)
    {
        fail_limit(d, r == -2);
        return -1;
    }
    return 0;
}

void pool_raw(Doc* d, const char* s, int n)          /* only after pool_reserve */
{
    for (int i = 0; i < n; ++i) d->pool.p[d->pool.n++] = s[i];
}

/* a zero terminated string in the link pool; returns its offset or -1 */
int lpool_put(Doc* d, const char* s, int n)
{
    int off = d->lpool.n;
    if (vreserve(&d->lpool, n + 1, MAX_LINKPOOL)) return -1;
    for (int i = 0; i < n; ++i) d->lpool.p[d->lpool.n++] = s[i];
    d->lpool.p[d->lpool.n++] = 0;
    return off;
}

void run_close(Doc* d)
{
    if (d->open_run >= 0)
    {
        d->open_run = -1;
        d->pool.p[d->pool.n++] = 0;           /* the terminating zero; pool_reserve left room for it */
    }
}

/* ---- metrics --------------------------------------------------------------------------------------------------------------- */
void ensure_metrics(Doc* d, int style)
{
    if (d->have_metrics[style]) return;
    d->have_metrics[style] = 1;
    d->env.metrics(d->env.ctx, style, &d->m_line_h[style], &d->m_base[style]);
    d->m_space[style] = d->env.measure(d->env.ctx, style, " ", 1);
    if (style == WS_MONO) d->m_cw = d->env.measure(d->env.ctx, WS_MONO, "M", 1);
}

int cur_style(const Doc* d)
{
    if (d->hstyle) return d->hstyle;
    if (d->mono) return WS_MONO;
    if (d->bold) return WS_BOLD;
    if (d->small) return WS_SMALL;
    return WS_BODY;
}

int cur_flags(const Doc* d) { return (d->cur_link >= 0 ? RF_LINK : 0) | (d->muted > 0 ? RF_MUTED : 0); }
int right_edge(const Doc* d) { return d->env.width - d->env.margin; }

/* ---- lines ----------------------------------------------------------------------------------------------------------------- */
void resolve_anchors(Doc* d, int y)
{
    for (int i = d->anc_done; i < d->anchors.n; ++i) d->anchors.p[i].y = y;
    d->anc_done = d->anchors.n;
}

int start_y(const Doc* d) { return d->height + (d->height > PX(8) ? d->pending_gap : 0); }

void reset_line(Doc* d)
{
    d->line_first_run = d->runs.n;
    d->line_has_text = 0;
    d->cur_x = d->indent;
    d->pending_space = 0;
    d->pending_hgap = 0;
    d->pre_col = 0;
    d->marker_line = 0;
    d->last_unsup = 0;
}

void flush_line(Doc* d)
{
    run_close(d);
    int first = d->line_first_run;
    int n = d->runs.n - first;
    if (n <= 0)
    {
        reset_line(d);
        return;
    }
    int base = 0;
    for (int i = 0; i < n; ++i)
    {
        int st = d->runs.p[first + i].style;
        ensure_metrics(d, st);
        if (d->m_base[st] > base) base = d->m_base[st];
    }
    int h = 0;
    for (int i = 0; i < n; ++i)
    {
        Run* r = &d->runs.p[first + i];
        r->dy = base - d->m_base[r->style];
        if (r->dy + d->m_line_h[r->style] > h) h = r->dy + d->m_line_h[r->style];
    }
    h += PX(3);
    Line* ln = vpush(&d->lines, MAX_LINES);
    if (!ln)
    {
        fail_limit(d, d->lines.n < MAX_LINES);
        return;
    }
    int y = start_y(d);
    ln->y = y;
    ln->h = h;
    ln->first = first;
    ln->count = n;
    ln->kind = LN_TEXT;
    ln->quote = (uint8_t)(d->quote > 255 ? 255 : d->quote);
    ln->x0 = ln->x1 = 0;
    d->height = y + h;
    d->pending_gap = 0;
    resolve_anchors(d, y);
    reset_line(d);
}

void blank_line(Doc* d)
{
    ensure_metrics(d, WS_BODY);
    int style = cur_style(d);
    ensure_metrics(d, style);
    Line* ln = vpush(&d->lines, MAX_LINES);
    if (!ln)
    {
        fail_limit(d, d->lines.n < MAX_LINES);
        return;
    }
    int y = start_y(d);
    ln->y = y;
    ln->h = d->m_line_h[style] + PX(3);
    ln->first = d->runs.n;
    ln->count = 0;
    ln->kind = LN_TEXT;
    ln->quote = (uint8_t)(d->quote > 255 ? 255 : d->quote);
    ln->x0 = ln->x1 = 0;
    d->height = y + ln->h;
    d->pending_gap = 0;
    resolve_anchors(d, y);
    reset_line(d);
}

void rule_line(Doc* d)
{
    flush_line(d);
    Line* ln = vpush(&d->lines, MAX_LINES);
    if (!ln)
    {
        fail_limit(d, d->lines.n < MAX_LINES);
        return;
    }
    int y = start_y(d);
    ln->y = y;
    ln->h = PX(3);
    ln->first = d->runs.n;
    ln->count = 0;
    ln->kind = LN_RULE;
    ln->quote = (uint8_t)(d->quote > 255 ? 255 : d->quote);
    ln->x0 = d->indent;
    ln->x1 = right_edge(d);
    d->height = y + ln->h;
    d->pending_gap = 0;
    resolve_anchors(d, y);
    reset_line(d);
}

/* ends the line being built and makes sure at least `gap` is left before whatever comes next */
void block_gap(Doc* d, int gap)
{
    flush_line(d);
    if (gap > d->pending_gap) d->pending_gap = gap;
}

/* like block_gap, but a list marker keeps the line it is on: "<li><p>text" shows the bullet beside the text */
void soft_gap(Doc* d, int gap)
{
    if (d->marker_line && !d->line_has_text) return;
    block_gap(d, gap);
}

/* ---- words ----------------------------------------------------------------------------------------------------------------- */
/* puts text into the current line: merges into the open run when it continues it, otherwise starts a run at x */
void emit(Doc* d, int style, int flags, const char* s, int len, int w, int x, int space_before)
{
    Run* last = d->open_run >= 0 ? &d->runs.p[d->open_run] : 0;
    int xend = x + w;
    if (last && last->style == style && last->flags == flags && last->link == d->cur_link && d->line_has_text && d->pending_hgap == 0 &&
        last->len + len + 1 < 60000 && x == d->cur_x + (space_before ? d->m_space[style] : 0))
    {
        if (pool_reserve(d, len + (space_before ? 1 : 0))) return;
        if (space_before) pool_raw(d, " ", 1);
        pool_raw(d, s, len);
        last->len = (uint16_t)(last->len + len + (space_before ? 1 : 0));
        last->w = xend - last->x;
    }
    else
    {
        run_close(d);
        if (pool_reserve(d, len)) return;
        Run* r = vpush(&d->runs, MAX_RUNS);
        if (!r)
        {
            fail_limit(d, d->runs.n < MAX_RUNS);
            return;
        }
        r->x = x;
        r->w = w;
        r->off = d->pool.n;
        r->len = (uint16_t)len;
        r->style = (uint8_t)style;
        r->flags = (uint8_t)flags;
        r->dy = 0;
        r->link = d->cur_link;
        d->open_run = d->runs.n - 1;
        pool_raw(d, s, len);
    }
    d->cur_x = xend;
    d->line_has_text = 1;
}

/* a word wider than the whole line: cut it into pieces that fit */
void place_long(Doc* d, int style, int flags, const char* s, int len)
{
    while (len > 0 && !d->failed && !d->limit_hit)
    {
        int right = right_edge(d);
        int room = right - d->cur_x;
        int idx[WORD_MAX + 20];
        int ni = 0;
        for (int i = 1; i < len; ++i)
            if (((unsigned char)s[i] & 0xC0) != 0x80) idx[ni++] = i;
        idx[ni++] = len;
        /* largest boundary whose prefix fits (at least the first character) */
        int lo = 0, hi = ni - 1, best = 0;
        while (lo <= hi)
        {
            int m = (lo + hi) / 2;
            if (d->env.measure(d->env.ctx, style, s, idx[m]) <= room)
            {
                best = m;
                lo = m + 1;
            }
            else hi = m - 1;
        }
        int k = idx[best];
        int pw = d->env.measure(d->env.ctx, style, s, k);
        if (k >= len && pw <= room)
        {
            emit(d, style, flags, s, k, pw, d->cur_x, 0);
            return;
        }
        if (pw > room && d->line_has_text)
        {
            flush_line(d);
            continue;
        }
        emit(d, style, flags, s, k, pw, d->cur_x, 0);
        s += k;
        len -= k;
        if (len > 0) flush_line(d);
    }
}

void place(Doc* d, int style, int flags, const char* s, int len, int w)
{
    ensure_metrics(d, style);
    int right = right_edge(d);
    int space = 0, hgap = 0;
    if (d->line_has_text)
    {
        if (d->pending_space) space = d->m_space[style];
        hgap = d->pending_hgap;
    }
    d->pending_space = 0;
    int space_flag = space > 0;
    int x = d->cur_x + hgap + space;
    if (x + w > right && d->line_has_text)
    {
        d->pending_hgap = 0;
        flush_line(d);
        x = d->cur_x;
        space = hgap = 0;
        space_flag = 0;
    }
    d->pending_hgap = hgap;                 /* kept for emit(): a gap forbids merging */
    if (x + w > right && len > 1)
    {
        d->pending_hgap = 0;
        place_long(d, style, flags, s, len);
        return;
    }
    emit(d, style, flags, s, len, w, x, space_flag);
    d->pending_hgap = 0;
}

void pre_flush(Doc* d);

void word_flush(Doc* d)
{
    if (d->wlen == 0) return;
    if (d->pre > 0)
    {
        pre_flush(d);
        return;
    }
    int style = cur_style(d);
    d->wbuf[d->wlen] = 0;
    int len = d->wlen;
    d->wlen = 0;
    d->wcols = 0;
    ensure_metrics(d, style);
    int w = d->env.measure(d->env.ctx, style, d->wbuf, len);
    place(d, style, cur_flags(d), d->wbuf, len, w);
}

/* preformatted text: the pending characters become a run at the current position */
void pre_flush(Doc* d)
{
    if (d->wlen == 0) return;
    ensure_metrics(d, WS_MONO);
    int len = d->wlen;
    int cols = d->wcols;
    d->wbuf[len] = 0;
    d->wlen = 0;
    d->wcols = 0;
    emit(d, WS_MONO, cur_flags(d), d->wbuf, len, cols * d->m_cw, d->cur_x, 0);
}

/* the glyphs a monospace font has: ASCII only */
int mono_ascii(const char* in, int k, char* out)
{
    if ((unsigned char)in[0] < 0x80)
    {
        for (int i = 0; i < k; ++i) out[i] = in[i];
        return k;
    }
    const uint8_t* p = (const uint8_t*)in;
    unsigned cp = utf8_decode(&p, p + k);
    const char* r = "?";
    switch (cp)
    {
    case 0x2022: r = "*"; break;
    case 0x2026: r = "..."; break;
    case 0x2013: case 0x2014: r = "-"; break;
    case 0x2019: r = "'"; break;
    case 0xD7: r = "x"; break;
    case 0xB0: r = "o"; break;
    case 0xB7: r = "."; break;
    default: break;
    }
    int n = 0;
    while (r[n])
    {
        out[n] = r[n];
        ++n;
    }
    return n;
}

void pre_newline(Doc* d)
{
    pre_flush(d);
    if (d->runs.n > d->line_first_run) flush_line(d);
    else blank_line(d);
}

void pre_char(Doc* d, const char* g, int k)
{
    ensure_metrics(d, WS_MONO);
    int cw = d->m_cw > 0 ? d->m_cw : PX(8);
    int cols_max = (right_edge(d) - d->indent) / cw;
    if (cols_max < 1) cols_max = 1;
    if (d->pre_col + k > cols_max && d->pre_col > 0)
    {
        pre_flush(d);
        flush_line(d);
    }
    for (int i = 0; i < k; ++i) d->wbuf[d->wlen++] = g[i];
    d->wcols += k;
    d->pre_col += k;
    if (d->wlen > WORD_MAX - 8) pre_flush(d);
}

/* one decoded character of text */
void put_cp(Doc* d, unsigned cp)
{
    if (d->pre > 0)
    {
        if (cp == '\n')
        {
            if (d->pre_skip_nl) d->pre_skip_nl = 0;
            else pre_newline(d);
            return;
        }
        d->pre_skip_nl = 0;
        if (cp == '\r') return;
        if (cp == '\t')
        {
            int n = 8 - (d->pre_col % 8);
            for (int i = 0; i < n; ++i) pre_char(d, " ", 1);
            return;
        }
        char g[8], a[8];
        int k = char_map(cp, g);
        if (k == 0) return;
        if (k < 0)
        {
            g[0] = '?';
            k = 1;
        }
        k = mono_ascii(g, k, a);
        pre_char(d, a, k);
        return;
    }
    if (is_space_cp(cp))
    {
        word_flush(d);
        d->pending_space = 1;
        return;
    }
    char g[8];
    int k = char_map(cp, g);
    if (k == 0) return;
    if (k < 0)
    {
        if (d->last_unsup) return;              /* a run of characters the fonts lack becomes a single '?' */
        g[0] = '?';
        k = 1;
        d->last_unsup = 1;
    }
    else d->last_unsup = 0;
    char a[8];
    if (cur_style(d) == WS_MONO) k = mono_ascii(g, k, a);
    else for (int i = 0; i < k; ++i) a[i] = g[i];
    if (d->wlen + k > WORD_MAX) word_flush(d);
    for (int i = 0; i < k; ++i) d->wbuf[d->wlen++] = a[i];
}

/* &...; after the '&' at s (s points at the character after it); returns the bytes used (0 = not an entity) */
int parse_entity(const uint8_t* s, const uint8_t* end, unsigned* cp)
{
    if (s >= end) return 0;
    if (*s == '#')
    {
        int i = 1;
        int hex = 0;
        if (i < end - s && (s[i] == 'x' || s[i] == 'X'))
        {
            hex = 1;
            ++i;
        }
        unsigned v = 0;
        int digits = 0;
        while (i < end - s)
        {
            int c = s[i];
            int dv = (c >= '0' && c <= '9') ? c - '0' : (hex && c >= 'a' && c <= 'f') ? c - 'a' + 10 : (hex && c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
            if (dv < 0) break;
            if (v < 0x1000000u) v = v * (hex ? 16u : 10u) + (unsigned)dv;
            ++digits;
            ++i;
        }
        if (digits == 0) return 0;
        if (i < end - s && s[i] == ';') ++i;
        if (v == 0 || v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF)) v = 0xFFFD;
        else if (v >= 0x80 && v <= 0x9F) v = cp1252_to_unicode((unsigned char)v);
        *cp = v;
        return i;
    }
    int i = 0;
    while (i < end - s && i < 12 && is_alnum(s[i])) ++i;
    if (i == 0 || i >= end - s || s[i] != ';') return 0;
    unsigned v = entity_lookup((const char*)s, i);
    if (!v) return 0;
    *cp = v;
    return i + 1;
}

/* the next character of a text slice: handles the charset and entities */
unsigned next_cp(Doc* d, const uint8_t** pp, const uint8_t* end, int entities)
{
    const uint8_t* s = *pp;
    unsigned cp;
    if (d->latin)
    {
        cp = cp1252_to_unicode(*s);
        ++s;
    }
    else cp = utf8_decode(&s, end);
    if (cp == '&' && entities)
    {
        unsigned v;
        int used = parse_entity(s, end, &v);
        if (used)
        {
            cp = v;
            s += used;
        }
    }
    *pp = s;
    return cp;
}

void text_feed(Doc* d, const uint8_t* s, int n)
{
    const uint8_t* end = s + n;
    while (s < end && !d->failed && !d->limit_hit)
    {
        unsigned cp = next_cp(d, &s, end, d->mode == MODE_HTML);
        put_cp(d, cp);
    }
}

/* text of an attribute or other markup string as plain UTF-8 (entities decoded, nothing reduced) */
int decode_raw(Doc* d, const uint8_t* s, int n, char* out, int cap)
{
    const uint8_t* end = s + n;
    int o = 0;
    while (s < end)
    {
        unsigned cp = next_cp(d, &s, end, 1);
        char b[4];
        int k = encode_utf8(cp, b);
        if (o + k + 1 > cap) break;
        for (int i = 0; i < k; ++i) out[o++] = b[i];
    }
    out[o] = 0;
    return o;
}

void title_feed(Doc* d, const uint8_t* s, int n)
{
    const uint8_t* end = s + n;
    while (s < end)
    {
        unsigned cp = next_cp(d, &s, end, 1);
        if (is_space_cp(cp))
        {
            d->title_space = 1;
            continue;
        }
        char g[8];
        int k = char_map(cp, g);
        if (k <= 0) continue;
        if (d->title_n > 0 && d->title_space)
        {
            if (d->title_n + 1 < (int)sizeof(d->title)) d->title[d->title_n++] = ' ';
        }
        d->title_space = 0;
        if (d->title_n + k >= (int)sizeof(d->title)) break;
        for (int i = 0; i < k; ++i) d->title[d->title_n++] = g[i];
        d->title[d->title_n] = 0;
    }
}

/* ---- links and anchors ----------------------------------------------------------------------------------------------------- */
int add_link(Doc* d, const char* href)
{
    if (d->links.n >= MAX_LINKS) return -1;
    char url[URL_MAX];
    int r = url_resolve(d->base, href, url, (int)sizeof(url));
    const char* use = url;
    if (r == E_SCHEME)
    {
        int n = 0;
        for (; href[n] && n < 200; ++n) url[n] = href[n];
        url[n] = 0;
    }
    else if (r) return -1;
    int off = lpool_put(d, use, slen(use));
    if (off < 0) return -1;
    int* slot = vpush(&d->links, MAX_LINKS);
    if (!slot) return -1;
    *slot = off;
    return d->links.n - 1;
}

void add_anchor(Doc* d, const char* name)
{
    if (!name[0] || d->anchors.n >= MAX_ANCHORS) return;
    int off = lpool_put(d, name, slen(name));
    if (off < 0) return;
    Anchor* a = vpush(&d->anchors, MAX_ANCHORS);
    if (!a) return;
    a->off = off;
    a->y = -1;
}

/* ---- tags ------------------------------------------------------------------------------------------------------------------ */
enum
{
    T_NONE = 0, T_BLOCK, T_P, T_H1, T_H2, T_H3, T_H4, T_BR, T_HR, T_PRE, T_UL, T_OL, T_LI, T_DL, T_DT, T_DD, T_BQ, T_A, T_B, T_MONO, T_SMALL,
    T_IMG, T_INPUT, T_TABLE, T_TR, T_TD, T_TH, T_TITLE, T_BASE, T_META, T_SKIP, T_Q
};

struct TagDef
{
    const char* name;
    uint8_t id;
};

const TagDef k_tags[] = {
    {"a", T_A}, {"p", T_P}, {"div", T_BLOCK}, {"section", T_BLOCK}, {"article", T_BLOCK}, {"header", T_BLOCK}, {"footer", T_BLOCK},
    {"nav", T_BLOCK}, {"aside", T_BLOCK}, {"main", T_BLOCK}, {"form", T_BLOCK}, {"fieldset", T_BLOCK}, {"figure", T_BLOCK},
    {"figcaption", T_BLOCK}, {"details", T_BLOCK}, {"summary", T_BLOCK}, {"center", T_BLOCK}, {"address", T_BLOCK}, {"dialog", T_BLOCK},
    {"hgroup", T_BLOCK}, {"caption", T_BLOCK}, {"legend", T_BLOCK}, {"body", T_BLOCK}, {"h1", T_H1}, {"h2", T_H2}, {"h3", T_H3}, {"h4", T_H4},
    {"h5", T_H4}, {"h6", T_H4}, {"br", T_BR}, {"hr", T_HR}, {"pre", T_PRE}, {"listing", T_PRE}, {"ul", T_UL}, {"menu", T_UL}, {"dir", T_UL},
    {"ol", T_OL}, {"li", T_LI}, {"dl", T_DL}, {"dt", T_DT}, {"dd", T_DD}, {"blockquote", T_BQ}, {"b", T_B}, {"strong", T_B}, {"code", T_MONO},
    {"kbd", T_MONO}, {"samp", T_MONO}, {"tt", T_MONO}, {"var", T_MONO}, {"small", T_SMALL}, {"img", T_IMG}, {"input", T_INPUT},
    {"table", T_TABLE}, {"tr", T_TR}, {"td", T_TD}, {"th", T_TH}, {"title", T_TITLE}, {"base", T_BASE}, {"meta", T_META}, {"q", T_Q},
    {"script", T_SKIP}, {"style", T_SKIP}, {"textarea", T_SKIP}, {"svg", T_SKIP}, {"select", T_SKIP}, {"template", T_SKIP}, {"iframe", T_SKIP},
    {"object", T_SKIP}, {"embed", T_SKIP}, {"audio", T_SKIP}, {"video", T_SKIP}, {"canvas", T_SKIP}, {"math", T_SKIP}, {"map", T_SKIP},
    {"noembed", T_SKIP}, {"noframes", T_SKIP}, {"datalist", T_SKIP}, {"xmp", T_SKIP}, {"applet", T_SKIP}};

int tag_id(const char* name)
{
    for (unsigned i = 0; i < sizeof(k_tags) / sizeof(k_tags[0]); ++i)
    {
        const char* a = k_tags[i].name;
        int k = 0;
        while (a[k] && a[k] == name[k]) ++k;
        if (!a[k] && !name[k]) return k_tags[i].id;
    }
    return T_NONE;
}

int list_indent() { return PX(20); }

/* widens the left indent by up to `amount` but never beyond half the page; returns what was added */
int push_indent(Doc* d, int amount)
{
    int room = d->env.width / 2 - d->indent;
    if (room < 0) room = 0;
    int add = amount < room ? amount : room;
    d->indent += add;
    return add;
}

void close_dd(Doc* d)
{
    if (d->in_dd)
    {
        d->in_dd = 0;
        d->indent -= d->dd_inc;
        d->dd_inc = 0;
        flush_line(d);
    }
}

void close_th(Doc* d)
{
    if (d->in_th)
    {
        word_flush(d);
        d->in_th = 0;
        if (d->bold > 0) --d->bold;
    }
}

/* the bullet or number in front of a list item, hanging in the margin left of the text */
void add_marker(Doc* d, const char* text, int implicit_list)
{
    run_close(d);
    ensure_metrics(d, WS_BODY);
    int w = d->env.measure(d->env.ctx, WS_BODY, text, slen(text));
    if (pool_reserve(d, slen(text) + 1)) return;
    Run* r = vpush(&d->runs, MAX_RUNS);
    if (!r)
    {
        fail_limit(d, d->runs.n < MAX_RUNS);
        return;
    }
    int x = d->indent + (implicit_list ? PX(14) : 0) - PX(5) - w;
    if (x < PX(2)) x = PX(2);
    r->x = x;
    r->w = w;
    r->off = d->pool.n;
    r->len = (uint16_t)slen(text);
    r->style = WS_BODY;
    r->flags = 0;
    r->dy = 0;
    r->link = -1;
    pool_raw(d, text, slen(text) + 1);
    d->marker_line = 1;
    if (implicit_list) d->cur_x = d->indent + PX(14);          /* an <li> outside any list: the text moves over for this line */
}

void feed_str(Doc* d, const char* s)
{
    const uint8_t* p = (const uint8_t*)s;
    const uint8_t* end = p + slen(s);
    while (p < end)
    {
        unsigned cp = utf8_decode(&p, end);
        put_cp(d, cp);
    }
}

void number_text(int v, char* out)
{
    char t[12];
    int k = 0;
    if (v <= 0) t[k++] = '0';
    while (v > 0 && k < 10)
    {
        t[k++] = (char)('0' + v % 10);
        v /= 10;
    }
    int n = 0;
    while (k > 0) out[n++] = t[--k];
    out[n++] = '.';
    out[n] = 0;
}

void meta_refresh(Doc* d, const Attr* a)
{
    char c[URL_MAX + 32];
    decode_raw(d, a[A_CONTENT].p, a[A_CONTENT].n, c, (int)sizeof(c));
    int i = 0, secs = 0;
    while (c[i] == ' ') ++i;
    while (c[i] >= '0' && c[i] <= '9' && secs < 100000) secs = secs * 10 + (c[i++] - '0');
    while (c[i] == ' ' || c[i] == ';' || c[i] == ',') ++i;
    const char* key = "url";
    int k = 0;
    while (key[k] && lc(c[i + k]) == key[k]) ++k;
    if (!key[k])
    {
        i += k;
        while (c[i] == ' ') ++i;
        if (c[i] == '=') ++i;
        while (c[i] == ' ') ++i;
    }
    if (c[i] == '"' || c[i] == '\'')
    {
        char q = c[i++];
        int e = i;
        while (c[e] && c[e] != q) ++e;
        c[e] = 0;
    }
    if (!c[i]) return;
    char url[URL_MAX];
    if (url_resolve(d->base, c + i, url, (int)sizeof(url))) return;
    int n = 0;
    for (; url[n] && n < URL_MAX - 1; ++n) d->refresh[n] = url[n];
    d->refresh[n] = 0;
    d->has_refresh = 1;
    d->refresh_delay = secs;
}

void start_tag(Doc* d, const char* name, const Attr* a)
{
    int id = tag_id(name);
    if (a[A_ID].n > 0 || a[A_NAME].n > 0)
    {
        word_flush(d);
        char nm[128];
        if (a[A_ID].n > 0)
        {
            decode_raw(d, a[A_ID].p, a[A_ID].n, nm, (int)sizeof(nm));
            add_anchor(d, nm);
        }
        if (a[A_NAME].n > 0 && id == T_A)
        {
            decode_raw(d, a[A_NAME].p, a[A_NAME].n, nm, (int)sizeof(nm));
            add_anchor(d, nm);
        }
    }
    switch (id)
    {
    case T_BLOCK:
        word_flush(d);
        close_th(d);
        soft_gap(d, 0);
        break;
    case T_P:
        word_flush(d);
        soft_gap(d, PX(10));
        break;
    case T_H1:
    case T_H2:
    case T_H3:
    case T_H4:
        word_flush(d);
        soft_gap(d, id == T_H1 ? PX(14) : id == T_H2 ? PX(12) : PX(10));
        d->hstyle = id == T_H1 ? WS_H1 : id == T_H2 ? WS_H2 : id == T_H3 ? WS_H3 : WS_BOLD;
        break;
    case T_BR:
        word_flush(d);
        if (d->runs.n > d->line_first_run) flush_line(d);
        else blank_line(d);
        break;
    case T_HR:
        word_flush(d);
        block_gap(d, PX(6));
        rule_line(d);
        d->pending_gap = PX(6);
        break;
    case T_PRE:
        word_flush(d);
        block_gap(d, PX(8));
        ++d->pre;
        ++d->mono;
        d->pre_skip_nl = 1;
        break;
    case T_UL:
    case T_OL:
    {
        word_flush(d);
        block_gap(d, d->lists_n > 0 ? PX(2) : PX(8));
        if (d->lists_n < MAX_LISTS)
        {
            d->lists[d->lists_n].ordered = id == T_OL;
            int start = 1;
            if (id == T_OL && a[A_START].n > 0)
            {
                start = 0;
                for (int i = 0; i < a[A_START].n && i < 6; ++i)
                    if (a[A_START].p[i] >= '0' && a[A_START].p[i] <= '9') start = start * 10 + (a[A_START].p[i] - '0');
            }
            d->lists[d->lists_n].counter = start - 1;
            d->lists[d->lists_n].inc = push_indent(d, list_indent());
            ++d->lists_n;
        }
        reset_line(d);
        break;
    }
    case T_LI:
    {
        word_flush(d);
        close_th(d);
        flush_line(d);
        if (d->pending_gap < PX(2)) d->pending_gap = PX(2);
        char marker[16];
        if (d->lists_n > 0 && d->lists[d->lists_n - 1].ordered)
        {
            number_text(++d->lists[d->lists_n - 1].counter, marker);
        }
        else
        {
            int depth = d->lists_n;
            const char* b = (depth % 2 == 0 && depth > 0) ? "\xE2\x80\x93" : "\xE2\x80\xA2";     /* en dash / bullet */
            int i = 0;
            while (b[i])
            {
                marker[i] = b[i];
                ++i;
            }
            marker[i] = 0;
        }
        add_marker(d, marker, d->lists_n == 0);
        break;
    }
    case T_DL:
        word_flush(d);
        close_dd(d);
        block_gap(d, PX(8));
        break;
    case T_DT:
        word_flush(d);
        close_dd(d);
        block_gap(d, PX(4));
        break;
    case T_DD:
        word_flush(d);
        close_dd(d);
        block_gap(d, PX(2));
        d->in_dd = 1;
        d->dd_inc = push_indent(d, PX(24));
        reset_line(d);
        break;
    case T_BQ:
        word_flush(d);
        block_gap(d, PX(8));
        {
            int inc = push_indent(d, PX(14));
            if (d->quote < 32) d->qinc[d->quote] = inc;
            ++d->quote;
        }
        reset_line(d);
        break;
    case T_A:
    {
        word_flush(d);
        d->cur_link = -1;
        if (a[A_HREF].n > 0)
        {
            char href[URL_MAX + 16];
            decode_raw(d, a[A_HREF].p, a[A_HREF].n, href, (int)sizeof(href));
            d->cur_link = add_link(d, href);
        }
        break;
    }
    case T_B:
        word_flush(d);
        ++d->bold;
        break;
    case T_MONO:
        word_flush(d);
        ++d->mono;
        break;
    case T_SMALL:
        word_flush(d);
        ++d->small;
        break;
    case T_IMG:
    {
        word_flush(d);
        ++d->muted;
        int shown = 0;
        if (a[A_ALT].n > 0)
        {
            const uint8_t* p = a[A_ALT].p;
            int nonblank = 0;
            for (int i = 0; i < a[A_ALT].n; ++i)
                if (!is_ws(p[i])) nonblank = 1;
            if (nonblank)
            {
                feed_str(d, "[");
                text_feed(d, p, a[A_ALT].n);
                feed_str(d, "]");
                shown = 1;
            }
        }
        if (!shown && d->cur_link >= 0) feed_str(d, "[gambar]");
        word_flush(d);
        --d->muted;
        d->pending_space = 1;
        break;
    }
    case T_INPUT:
    {
        word_flush(d);
        char type[16];
        decode_raw(d, a[A_TYPE].p, a[A_TYPE].n, type, (int)sizeof(type));
        for (int i = 0; type[i]; ++i) type[i] = lc(type[i]);
        if (slen(type) == 6 && type[0] == 'h' && type[1] == 'i') break;          /* hidden */
        ++d->muted;
        d->pending_space = 1;
        int button = (type[0] == 's' && type[1] == 'u') || (type[0] == 'b' && type[1] == 'u') || (type[0] == 'r' && type[1] == 'e' && type[2] == 's') ||
                     (type[0] == 'i' && type[1] == 'm');
        if (button)
        {
            feed_str(d, "[");
            if (a[A_VALUE].n > 0) text_feed(d, a[A_VALUE].p, a[A_VALUE].n);
            else feed_str(d, type[0] == 's' ? "Kirim" : "OK");
            feed_str(d, "]");
        }
        else feed_str(d, "[ ]");
        word_flush(d);
        --d->muted;
        d->pending_space = 1;
        break;
    }
    case T_TABLE:
        word_flush(d);
        close_th(d);
        block_gap(d, PX(8));
        d->cells = 0;
        break;
    case T_TR:
        word_flush(d);
        close_th(d);
        flush_line(d);
        d->cells = 0;
        break;
    case T_TD:
    case T_TH:
        word_flush(d);
        close_th(d);
        if (d->cells++ > 0) d->pending_hgap = PX(14);
        if (id == T_TH)
        {
            d->in_th = 1;
            ++d->bold;
        }
        break;
    case T_BASE:
        if (a[A_HREF].n > 0)
        {
            char href[URL_MAX + 16], url[URL_MAX];
            decode_raw(d, a[A_HREF].p, a[A_HREF].n, href, (int)sizeof(href));
            if (url_resolve(d->base, href, url, (int)sizeof(url)) == 0)
            {
                url_strip_fragment(url);
                int n = 0;
                for (; url[n] && n < URL_MAX - 1; ++n) d->base[n] = url[n];
                d->base[n] = 0;
            }
        }
        break;
    case T_META:
    {
        char he[24];
        decode_raw(d, a[A_HTTPEQUIV].p, a[A_HTTPEQUIV].n, he, (int)sizeof(he));
        for (int i = 0; he[i]; ++i) he[i] = lc(he[i]);
        if (he[0] == 'r' && he[1] == 'e' && he[2] == 'f' && !d->has_refresh && a[A_CONTENT].n > 0) meta_refresh(d, a);
        break;
    }
    case T_Q:
        word_flush(d);
        feed_str(d, "\"");
        break;
    default: break;
    }
}

void end_tag(Doc* d, const char* name)
{
    int id = tag_id(name);
    switch (id)
    {
    case T_BLOCK:
        word_flush(d);
        close_th(d);
        block_gap(d, 0);
        break;
    case T_P:
        word_flush(d);
        block_gap(d, PX(10));
        break;
    case T_H1:
    case T_H2:
    case T_H3:
    case T_H4:
        word_flush(d);
        block_gap(d, PX(8));
        d->hstyle = 0;
        break;
    case T_PRE:
        if (d->pre > 0)
        {
            pre_flush(d);
            flush_line(d);
            --d->pre;
            if (d->mono > 0) --d->mono;
            block_gap(d, PX(8));
        }
        break;
    case T_UL:
    case T_OL:
        word_flush(d);
        if (d->lists_n > 0)
        {
            --d->lists_n;
            d->indent -= d->lists[d->lists_n].inc;
            if (d->indent < d->env.margin) d->indent = d->env.margin;
        }
        block_gap(d, d->lists_n > 0 ? PX(2) : PX(8));
        break;
    case T_LI:
        word_flush(d);
        close_th(d);
        flush_line(d);
        break;
    case T_DL:
        word_flush(d);
        close_dd(d);
        block_gap(d, PX(8));
        break;
    case T_DT:
        word_flush(d);
        flush_line(d);
        break;
    case T_DD:
        word_flush(d);
        close_dd(d);
        break;
    case T_BQ:
        word_flush(d);
        flush_line(d);
        if (d->quote > 0)
        {
            --d->quote;
            if (d->quote < 32) d->indent -= d->qinc[d->quote];
            if (d->indent < d->env.margin) d->indent = d->env.margin;
        }
        block_gap(d, PX(8));
        reset_line(d);
        break;
    case T_A:
        word_flush(d);
        d->cur_link = -1;
        break;
    case T_B:
        word_flush(d);
        if (d->bold > 0) --d->bold;
        break;
    case T_MONO:
        word_flush(d);
        if (d->mono > d->pre && d->mono > 0) --d->mono;
        break;
    case T_SMALL:
        word_flush(d);
        if (d->small > 0) --d->small;
        break;
    case T_TABLE:
        word_flush(d);
        close_th(d);
        block_gap(d, PX(8));
        break;
    case T_TR:
        word_flush(d);
        close_th(d);
        flush_line(d);
        break;
    case T_TD:
    case T_TH:
        word_flush(d);
        close_th(d);
        break;
    case T_Q:
        word_flush(d);
        feed_str(d, "\"");
        break;
    default: break;
    }
}

/* ---- the tokenizer --------------------------------------------------------------------------------------------------------- */
/* position of "</name" (any case) at or after `from`, or in_len */
int find_close(const Doc* d, const char* name, int from)
{
    int nl = slen(name);
    for (int i = from; i + 1 < d->in_len; ++i)
    {
        if (d->in[i] != '<' || d->in[i + 1] != '/') continue;
        int k = 0;
        while (k < nl && i + 2 + k < d->in_len && lc((char)d->in[i + 2 + k]) == name[k]) ++k;
        if (k != nl) continue;
        int e = i + 2 + nl;
        if (e >= d->in_len || is_ws(d->in[e]) || d->in[e] == '>' || d->in[e] == '/') return i;
    }
    return d->in_len;
}

int skip_to_gt(const Doc* d, int from)
{
    int i = from;
    while (i < d->in_len && d->in[i] != '>') ++i;
    return i < d->in_len ? i + 1 : d->in_len;
}

void step_markup(Doc* d)
{
    const uint8_t* s = d->in;
    int n = d->in_len;
    int p = d->pos;                      /* s[p] == '<' */
    if (p + 3 < n && s[p + 1] == '!' && s[p + 2] == '-' && s[p + 3] == '-')
    {
        int i = p + 4;
        while (i + 2 < n && !(s[i] == '-' && s[i + 1] == '-' && s[i + 2] == '>')) ++i;
        d->pos = i + 2 < n ? i + 3 : n;
        return;
    }
    if (p + 1 < n && (s[p + 1] == '!' || s[p + 1] == '?'))
    {
        d->pos = skip_to_gt(d, p + 2);
        return;
    }
    int end_tag_flag = p + 1 < n && s[p + 1] == '/';
    int q = p + 1 + (end_tag_flag ? 1 : 0);
    if (q >= n || !((s[q] >= 'a' && s[q] <= 'z') || (s[q] >= 'A' && s[q] <= 'Z')))
    {
        /* a lone '<' is text */
        word_flush(d);
        put_cp(d, '<');
        d->pos = p + 1;
        return;
    }
    char name[20];
    int nl = 0;
    while (q < n && (is_alnum(s[q]) || s[q] == '-' || s[q] == ':'))
    {
        if (nl < (int)sizeof(name) - 1) name[nl++] = lc((char)s[q]);
        ++q;
    }
    name[nl] = 0;
    if (end_tag_flag)
    {
        d->pos = skip_to_gt(d, q);
        end_tag(d, name);
        return;
    }
    Attr a[A_COUNT];
    for (int i = 0; i < A_COUNT; ++i)
    {
        a[i].p = 0;
        a[i].n = 0;
    }
    while (q < n)
    {
        while (q < n && (is_ws(s[q]) || s[q] == '/')) ++q;
        if (q >= n || s[q] == '>') break;
        char an[16];
        int al = 0;
        while (q < n && !is_ws(s[q]) && s[q] != '=' && s[q] != '>' && s[q] != '/')
        {
            if (al < (int)sizeof(an) - 1) an[al++] = lc((char)s[q]);
            ++q;
        }
        an[al] = 0;
        const uint8_t* vp = s + q;
        int vn = 0;
        while (q < n && is_ws(s[q])) ++q;
        if (q < n && s[q] == '=')
        {
            ++q;
            while (q < n && is_ws(s[q])) ++q;
            if (q < n && (s[q] == '"' || s[q] == '\''))
            {
                uint8_t qc = s[q++];
                int vs = q;
                int lim = q + 8192 < n ? q + 8192 : n;
                while (q < lim && s[q] != qc) ++q;
                if (q < lim && s[q] == qc)
                {
                    vp = s + vs;
                    vn = q - vs;
                    ++q;
                }
                else
                {
                    /* no closing quote: the value ends at the next '>' */
                    q = vs;
                    while (q < n && s[q] != '>') ++q;
                    vp = s + vs;
                    vn = q - vs;
                }
            }
            else
            {
                int vs = q;
                while (q < n && !is_ws(s[q]) && s[q] != '>') ++q;
                vp = s + vs;
                vn = q - vs;
            }
        }
        else vp = s + q;
        int which = -1;
        if (al == 4 && an[0] == 'h' && an[1] == 'r' && an[2] == 'e' && an[3] == 'f') which = A_HREF;
        else if (al == 3 && an[0] == 'a' && an[1] == 'l' && an[2] == 't') which = A_ALT;
        else if (al == 2 && an[0] == 'i' && an[1] == 'd') which = A_ID;
        else if (al == 4 && an[0] == 'n' && an[1] == 'a' && an[2] == 'm' && an[3] == 'e') which = A_NAME;
        else if (al == 5 && an[0] == 'v' && an[1] == 'a' && an[2] == 'l' && an[3] == 'u' && an[4] == 'e') which = A_VALUE;
        else if (al == 4 && an[0] == 't' && an[1] == 'y' && an[2] == 'p' && an[3] == 'e') which = A_TYPE;
        else if (al == 7 && an[0] == 'c' && an[1] == 'o' && an[2] == 'n' && an[3] == 't' && an[4] == 'e' && an[5] == 'n' && an[6] == 't') which = A_CONTENT;
        else if (al == 10 && an[0] == 'h' && an[1] == 't' && an[2] == 't' && an[3] == 'p' && an[4] == '-') which = A_HTTPEQUIV;
        else if (al == 5 && an[0] == 's' && an[1] == 't' && an[2] == 'a' && an[3] == 'r' && an[4] == 't') which = A_START;
        if (which >= 0 && !a[which].p)
        {
            a[which].p = vp;
            a[which].n = vn;
        }
    }
    d->pos = q < n ? q + 1 : n;
    int id = tag_id(name);
    if (id == T_SKIP)
    {
        word_flush(d);
        int c = find_close(d, name, d->pos);
        d->pos = skip_to_gt(d, c);
        return;
    }
    if (id == T_TITLE)
    {
        int c = find_close(d, "title", d->pos);
        if (d->title_n == 0) title_feed(d, s + d->pos, c - d->pos);
        d->pos = skip_to_gt(d, c);
        return;
    }
    start_tag(d, name, a);
}

void step_text(Doc* d)
{
    const uint8_t* s = d->in;
    int n = d->in_len;
    int p = d->pos;
    int limit = p + 2048 < n ? p + 2048 : n;
    int e = p;
    if (d->mode == MODE_HTML)
        while (e < limit && s[e] != '<') ++e;
    else
        e = limit;
    if (e == limit && e < n && s[e] != '<' && d->mode == MODE_HTML)
    {
        /* the slice ends in the middle of text: cut at white space, else at a character boundary outside an entity */
        int k = e;
        while (k > p + 1 && e - k < 256 && !is_ws(s[k - 1])) --k;
        if (k > p + 1 && e - k < 256) e = k;
        else
        {
            while (e > p + 1 && (s[e] & 0xC0) == 0x80) --e;
            for (int b = e - 1; b > p && e - b <= 12; --b)
            {
                if (s[b] == ';' || is_ws(s[b])) break;
                if (s[b] == '&')
                {
                    e = b;
                    break;
                }
            }
        }
    }
    else if (e == limit && e < n && d->mode == MODE_TEXT)
    {
        while (e > p + 1 && (s[e] & 0xC0) == 0x80) --e;
    }
    if (e <= p) e = limit > p ? limit : p + 1;
    text_feed(d, s + p, e - p);
    d->pos = e;
}

void finish(Doc* d)
{
    if (d->pre > 0) pre_flush(d);
    word_flush(d);
    flush_line(d);
    resolve_anchors(d, d->height);
    d->done = 1;
}
}   // namespace

/* ---- public API ------------------------------------------------------------------------------------------------------------ */
Doc* doc_new(const LayoutEnv* env)
{
    Doc* d = (Doc*)gui::plat_alloc(sizeof(Doc));
    if (!d) return 0;
    d->env = *env;
    d->cur_link = -1;
    d->open_run = -1;
    return d;
}

void doc_free(Doc* d)
{
    if (!d) return;
    vfree(&d->runs);
    vfree(&d->lines);
    vfree(&d->pool);
    vfree(&d->lpool);
    vfree(&d->links);
    vfree(&d->anchors);
    gui::plat_free(d);
}

namespace
{
void begin_common(Doc* d, const uint8_t* data, int len, const char* charset)
{
    d->in = data;
    d->in_len = len;
    d->pos = 0;
    d->begun = 1;
    d->height = PX(8);
    d->indent = d->env.margin;
    d->cur_x = d->indent;
    d->latin = 0;
    int decided = 0;
    if (charset && charset[0])
    {
        static const char* const latin[] = {"iso-8859-1", "latin1", "windows-1252", "cp1252", "us-ascii", "ascii", "iso-8859-15", "l1", "iso8859-1"};
        for (unsigned i = 0; i < sizeof(latin) / sizeof(latin[0]); ++i)
        {
            const char* a = latin[i];
            int k = 0;
            while (a[k] && a[k] == charset[k]) ++k;
            if (!a[k] && !charset[k]) d->latin = 1, decided = 1;
        }
        if (charset[0] == 'u' && charset[1] == 't' && charset[2] == 'f') decided = 1;
    }
    if (!decided)
    {
        int sample = len < 65536 ? len : 65536;
        /* do not judge a sample cut in the middle of a character */
        while (sample > 0 && sample < len && (data[sample] & 0xC0) == 0x80) --sample;
        if (!utf8_valid(data, sample)) d->latin = 1;
    }
}
}   // namespace

void doc_begin_html(Doc* d, const uint8_t* data, int len, const char* charset, const char* base)
{
    d->mode = MODE_HTML;
    int n = 0;
    for (; base && base[n] && n < URL_MAX - 1; ++n) d->base[n] = base[n];
    d->base[n] = 0;
    url_strip_fragment(d->base);
    /* <meta charset=...> in the first bytes decides when the server said nothing */
    const char* cs = charset;
    char found[24];
    if (!cs || !cs[0])
    {
        int lim = len < 2048 ? len : 2048;
        for (int i = 0; i + 8 < lim; ++i)
        {
            if (lc((char)data[i]) != 'c') continue;
            const char* key = "charset=";
            int k = 0;
            while (key[k] && lc((char)data[i + k]) == key[k]) ++k;
            if (key[k]) continue;
            int j = i + k;
            if (data[j] == '"' || data[j] == '\'') ++j;
            int fn = 0;
            while (j < lim && fn < (int)sizeof(found) - 1 && (is_alnum(data[j]) || data[j] == '-' || data[j] == '_')) found[fn++] = lc((char)data[j++]);
            found[fn] = 0;
            if (fn > 0) cs = found;
            break;
        }
    }
    begin_common(d, data, len, cs);
}

void doc_begin_text(Doc* d, const uint8_t* data, int len, const char* charset)
{
    d->mode = MODE_TEXT;
    d->base[0] = 0;
    begin_common(d, data, len, charset);
    d->pre = 1;
    d->mono = 1;
    d->pre_skip_nl = 0;
}

int doc_step(Doc* d, uint32_t budget_ms)
{
    if (!d->begun) return 0;
    if (d->done) return 1;
    uint32_t t0 = d->env.now ? d->env.now(d->env.ctx) : 0;
    int count = 0;
    while (d->pos < d->in_len)
    {
        if (d->mode == MODE_HTML && d->in[d->pos] == '<') step_markup(d);
        else step_text(d);
        if (d->failed || d->limit_hit) break;
        if (budget_ms && d->env.now && (++count & 7) == 0 && d->env.now(d->env.ctx) - t0 >= budget_ms) return 0;
    }
    if (d->pos < d->in_len && !(d->failed || d->limit_hit)) return 0;
    finish(d);
    return 1;
}

int doc_done(const Doc* d) { return d->done; }
int doc_failed(const Doc* d) { return d->failed; }
int doc_limit_hit(const Doc* d) { return d->limit_hit; }
const char* doc_title(const Doc* d) { return d->title; }
int doc_height(const Doc* d) { return d->height; }
int doc_line_count(const Doc* d) { return d->lines.n; }
const Line* doc_line(const Doc* d, int i) { return i >= 0 && i < d->lines.n ? &d->lines.p[i] : 0; }
const Run* doc_run(const Doc* d, int i) { return i >= 0 && i < d->runs.n ? &d->runs.p[i] : 0; }
const char* doc_text(const Doc* d, int off) { return off >= 0 && off < d->pool.n ? d->pool.p + off : ""; }

int doc_first_line_at(const Doc* d, int y)
{
    int lo = 0, hi = d->lines.n;
    while (lo < hi)
    {
        int m = (lo + hi) / 2;
        if (d->lines.p[m].y + d->lines.p[m].h > y) hi = m;
        else lo = m + 1;
    }
    return lo;
}

int doc_link_count(const Doc* d) { return d->links.n; }

const char* doc_link_url(const Doc* d, int i)
{
    if (i < 0 || i >= d->links.n) return "";
    return d->lpool.p + d->links.p[i];
}

int doc_hit(const Doc* d, int x, int y, int tol)
{
    int best = -1, best_score = 0x7FFFFFFF;
    for (int i = doc_first_line_at(d, y - tol); i < d->lines.n; ++i)
    {
        const Line* ln = &d->lines.p[i];
        if (ln->y - tol > y) break;
        int dyv = y < ln->y ? ln->y - y : y > ln->y + ln->h ? y - (ln->y + ln->h) : 0;
        for (int k = 0; k < ln->count; ++k)
        {
            const Run* r = &d->runs.p[ln->first + k];
            if (r->link < 0) continue;
            int dxv = x < r->x ? r->x - x : x > r->x + r->w ? x - (r->x + r->w) : 0;
            if (dxv > tol || dyv > tol) continue;
            int score = dxv + dyv;
            if (score < best_score)
            {
                best_score = score;
                best = r->link;
            }
        }
    }
    return best;
}

int doc_anchor(const Doc* d, const char* name, int* y)
{
    char dec[128];
    int n = 0;
    for (const char* p = name; *p && n < (int)sizeof(dec) - 1; ++p)
    {
        unsigned char c = (unsigned char)*p;
        if (c == '%' && p[1] && p[2])
        {
            int hv = 0, ok = 1;
            for (int k = 1; k <= 2; ++k)
            {
                char h = lc(p[k]);
                int dv = (h >= '0' && h <= '9') ? h - '0' : (h >= 'a' && h <= 'f') ? h - 'a' + 10 : -1;
                if (dv < 0) ok = 0;
                hv = hv * 16 + (dv < 0 ? 0 : dv);
            }
            if (ok)
            {
                c = (unsigned char)hv;
                p += 2;
            }
        }
        dec[n++] = (char)c;
    }
    dec[n] = 0;
    for (int i = 0; i < d->anchors.n; ++i)
    {
        const char* a = d->lpool.p + d->anchors.p[i].off;
        int k = 0;
        while (a[k] && a[k] == dec[k]) ++k;
        if (!a[k] && !dec[k] && d->anchors.p[i].y >= 0)
        {
            *y = d->anchors.p[i].y;
            return 1;
        }
    }
    return 0;
}

const char* doc_refresh_url(const Doc* d, int* delay_s)
{
    if (!d->has_refresh) return 0;
    if (delay_s) *delay_s = d->refresh_delay;
    return d->refresh;
}

}   // namespace web
