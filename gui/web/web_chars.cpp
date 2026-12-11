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
 * Characters of the web engine: UTF-8 and the legacy 8 bit charsets, named entities, and the reduction of every code point to what
 * the GUI fonts can draw (ASCII plus a few typographic marks; accented letters lose their accent).
 */

namespace web
{

unsigned utf8_decode(const uint8_t** p, const uint8_t* end)
{
    const uint8_t* s = *p;
    if (s >= end) return 0;
    unsigned c = s[0];
    if (c < 0x80)
    {
        *p = s + 1;
        return c;
    }
    int need;
    unsigned cp, min;
    if (c >= 0xC2 && c <= 0xDF) { need = 1; cp = c & 0x1F; min = 0x80; }
    else if (c >= 0xE0 && c <= 0xEF) { need = 2; cp = c & 0x0F; min = 0x800; }
    else if (c >= 0xF0 && c <= 0xF4) { need = 3; cp = c & 0x07; min = 0x10000; }
    else
    {
        *p = s + 1;
        return 0xFFFD;
    }
    if (end - s <= need)
    {
        *p = s + 1;
        return 0xFFFD;
    }
    for (int i = 1; i <= need; ++i)
    {
        if ((s[i] & 0xC0) != 0x80)
        {
            *p = s + 1;
            return 0xFFFD;
        }
        cp = (cp << 6) | (s[i] & 0x3F);
    }
    if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
    {
        *p = s + 1;
        return 0xFFFD;
    }
    *p = s + need + 1;
    return cp;
}

int utf8_valid(const uint8_t* s, int n)
{
    const uint8_t* p = s;
    const uint8_t* end = s + n;
    while (p < end)
    {
        const uint8_t* q = p;
        unsigned cp = utf8_decode(&q, end);
        if (cp == 0xFFFD && !(end - p >= 3 && p[0] == 0xEF && p[1] == 0xBF && p[2] == 0xBD)) return 0;
        p = q;
    }
    return 1;
}

unsigned cp1252_to_unicode(unsigned char b)
{
    static const unsigned short hi[32] = {
        0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
        0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178};
    if (b >= 0x80 && b <= 0x9F) return hi[b - 0x80];
    return b;
}

int is_space_cp(unsigned cp)
{
    if (cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == '\f') return 1;
    if (cp >= 0x2000 && cp <= 0x200A && cp != 0x2007) return 1;
    return cp == 0x1680 || cp == 0x202F || cp == 0x205F || cp == 0x3000 || cp == 0x2028 || cp == 0x2029;
}

namespace
{
/* U+00C0 .. U+017F reduced to ASCII (generated from the Unicode decompositions; "" = keep / handled by hand) */
const char* const k_fold[192] = {
    "A", "A", "A", "A", "A", "A", "AE", "C",
    "E", "E", "E", "E", "I", "I", "I", "I",
    "D", "N", "O", "O", "O", "O", "O", "",
    "O", "U", "U", "U", "U", "Y", "Th", "ss",
    "a", "a", "a", "a", "a", "a", "ae", "c",
    "e", "e", "e", "e", "i", "i", "i", "i",
    "d", "n", "o", "o", "o", "o", "o", "/",
    "o", "u", "u", "u", "u", "y", "th", "y",
    "A", "a", "A", "a", "A", "a", "C", "c",
    "C", "c", "C", "c", "C", "c", "D", "d",
    "D", "d", "E", "e", "E", "e", "E", "e",
    "E", "e", "E", "e", "G", "g", "G", "g",
    "G", "g", "G", "g", "H", "h", "H", "h",
    "I", "i", "I", "i", "I", "i", "I", "i",
    "I", "i", "?", "?", "J", "j", "K", "k",
    "k", "L", "l", "L", "l", "L", "l", "L",
    "l", "L", "l", "N", "n", "N", "n", "N",
    "n", "'n", "N", "n", "O", "o", "O", "o",
    "O", "o", "OE", "oe", "R", "r", "R", "r",
    "R", "r", "S", "s", "S", "s", "S", "s",
    "S", "s", "T", "t", "T", "t", "T", "t",
    "U", "u", "U", "u", "U", "u", "U", "u",
    "U", "u", "U", "u", "W", "w", "Y", "y",
    "Y", "Z", "z", "Z", "z", "Z", "z", "s",
};

int put(char* out, const char* s)
{
    int n = 0;
    while (s[n])
    {
        out[n] = s[n];
        ++n;
    }
    return n;
}

int put_cp(char* out, unsigned cp)
{
    if (cp < 0x80)
    {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800)
    {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    out[0] = (char)(0xE0 | (cp >> 12));
    out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[2] = (char)(0x80 | (cp & 0x3F));
    return 3;
}
}   // namespace

int char_map(unsigned cp, char* out)
{
    if (cp >= 0x20 && cp < 0x7F)
    {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x20 || (cp >= 0x7F && cp < 0xA0)) return 0;
    /* characters the fonts have */
    switch (cp)
    {
    case 0x2022: case 0x2026: case 0xB0: case 0xD7: case 0x2013: case 0x2014: case 0x2019: case 0xB7: return put_cp(out, cp);
    case 0xA0: out[0] = ' '; return 1;
    case 0xAD: case 0x200B: case 0x200C: case 0x200D: case 0x200E: case 0x200F: case 0x202A: case 0x202B: case 0x202C: case 0x202D:
    case 0x202E: case 0x2060: case 0xFEFF: return 0;
    /* typography */
    case 0x2018: case 0x201B: case 0x2032: case 0xB4: return put(out, "'");
    case 0x201C: case 0x201D: case 0x201E: case 0x201F: case 0x2033: return put(out, "\"");
    case 0x201A: case 0xB8: return put(out, ",");
    case 0x2039: return put(out, "<");
    case 0x203A: return put(out, ">");
    case 0xAB: return put(out, "<<");
    case 0xBB: return put(out, ">>");
    case 0x2010: case 0x2011: case 0x2012: case 0x2212: case 0xAF: case 0x2043: case 0xAC: return put(out, "-");
    case 0x2015: return put_cp(out, 0x2014);
    case 0x2044: return put(out, "/");
    case 0x2023: case 0x25E6: case 0x25AA: case 0x25CF: case 0x25A0: case 0x2219: return put_cp(out, 0x2022);
    case 0x22C5: return put_cp(out, 0xB7);
    case 0x2020: return put(out, "+");
    case 0x2021: return put(out, "++");
    case 0x2190: return put(out, "<-");
    case 0x2192: return put(out, "->");
    case 0x2194: return put(out, "<->");
    case 0x2191: return put(out, "^");
    case 0x2193: return put(out, "v");
    /* symbols */
    case 0x20AC: return put(out, "EUR");
    case 0xA3: return put(out, "GBP");
    case 0xA5: return put(out, "JPY");
    case 0xA2: return put(out, "c");
    case 0xA9: return put(out, "(c)");
    case 0xAE: return put(out, "(R)");
    case 0x2122: return put(out, "(TM)");
    case 0xA7: return put(out, "S.");
    case 0xB6: return put(out, "P.");
    case 0xB1: return put(out, "+/-");
    case 0xBC: return put(out, "1/4");
    case 0xBD: return put(out, "1/2");
    case 0xBE: return put(out, "3/4");
    case 0xB5: return put(out, "u");
    case 0xBF: return put(out, "?");
    case 0xA1: return put(out, "!");
    case 0xB2: return put(out, "2");
    case 0xB3: return put(out, "3");
    case 0xB9: return put(out, "1");
    case 0xAA: return put(out, "a");
    case 0xBA: return put(out, "o");
    case 0xA6: return put(out, "|");
    case 0xA8: return 0;
    case 0xA4: return put(out, "$");
    case 0x2605: case 0x2606: case 0x2665: case 0x2660: case 0x2663: case 0x2666: return put(out, "*");
    case 0x2713: case 0x2714: return put(out, "v");
    case 0x2717: case 0x2718: return put(out, "x");
    case 0x25CA: return put(out, "<>");
    case 0x2030: return put(out, "%o");
    case 0x2260: return put(out, "!=");
    case 0x2264: return put(out, "<=");
    case 0x2265: return put(out, ">=");
    case 0x2248: return put(out, "~");
    case 0x221E: return put(out, "inf");
    case 0x2C6: return put(out, "^");
    case 0x2DC: return put(out, "~");
    default: break;
    }
    if (cp >= 0xC0 && cp < 0x180)
    {
        const char* f = k_fold[cp - 0xC0];
        if (f[0]) return put(out, f);
    }
    return -1;
}

namespace
{
struct Ent
{
    const char* name;
    unsigned short cp;
};

const char* const k_latin1[96] = {
    "nbsp", "iexcl", "cent", "pound", "curren", "yen", "brvbar", "sect", "uml", "copy", "ordf", "laquo", "not", "shy", "reg", "macr",
    "deg", "plusmn", "sup2", "sup3", "acute", "micro", "para", "middot", "cedil", "sup1", "ordm", "raquo", "frac14", "frac12", "frac34", "iquest",
    "Agrave", "Aacute", "Acirc", "Atilde", "Auml", "Aring", "AElig", "Ccedil", "Egrave", "Eacute", "Ecirc", "Euml", "Igrave", "Iacute", "Icirc", "Iuml",
    "ETH", "Ntilde", "Ograve", "Oacute", "Ocirc", "Otilde", "Ouml", "times", "Oslash", "Ugrave", "Uacute", "Ucirc", "Uuml", "Yacute", "THORN", "szlig",
    "agrave", "aacute", "acirc", "atilde", "auml", "aring", "aelig", "ccedil", "egrave", "eacute", "ecirc", "euml", "igrave", "iacute", "icirc", "iuml",
    "eth", "ntilde", "ograve", "oacute", "ocirc", "otilde", "ouml", "divide", "oslash", "ugrave", "uacute", "ucirc", "uuml", "yacute", "thorn", "yuml"};

const Ent k_ents[] = {
    {"amp", 38}, {"lt", 60}, {"gt", 62}, {"quot", 34}, {"apos", 39}, {"OElig", 0x152}, {"oelig", 0x153}, {"Scaron", 0x160}, {"scaron", 0x161},
    {"Yuml", 0x178}, {"fnof", 0x192}, {"circ", 0x2C6}, {"tilde", 0x2DC}, {"ensp", 0x2002}, {"emsp", 0x2003}, {"thinsp", 0x2009},
    {"zwnj", 0x200C}, {"zwj", 0x200D}, {"lrm", 0x200E}, {"rlm", 0x200F}, {"ndash", 0x2013}, {"mdash", 0x2014}, {"lsquo", 0x2018},
    {"rsquo", 0x2019}, {"sbquo", 0x201A}, {"ldquo", 0x201C}, {"rdquo", 0x201D}, {"bdquo", 0x201E}, {"dagger", 0x2020}, {"Dagger", 0x2021},
    {"bull", 0x2022}, {"hellip", 0x2026}, {"permil", 0x2030}, {"prime", 0x2032}, {"Prime", 0x2033}, {"lsaquo", 0x2039}, {"rsaquo", 0x203A},
    {"oline", 0x203E}, {"frasl", 0x2044}, {"euro", 0x20AC}, {"trade", 0x2122}, {"larr", 0x2190}, {"uarr", 0x2191}, {"rarr", 0x2192},
    {"darr", 0x2193}, {"harr", 0x2194}, {"minus", 0x2212}, {"lowast", 0x2217}, {"infin", 0x221E}, {"ne", 0x2260}, {"le", 0x2264},
    {"ge", 0x2265}, {"asymp", 0x2248}, {"sum", 0x2211}, {"radic", 0x221A}, {"loz", 0x25CA}, {"spades", 0x2660}, {"clubs", 0x2663},
    {"hearts", 0x2665}, {"diams", 0x2666}, {"check", 0x2713}, {"star", 0x2606}, {"starf", 0x2605}, {"hyphen", 0x2010}, {"dash", 0x2010}};
}   // namespace

unsigned entity_lookup(const char* name, int len)
{
    if (len <= 0 || len > 16) return 0;
    for (int i = 0; i < 96; ++i)
    {
        const char* a = k_latin1[i];
        int k = 0;
        while (k < len && a[k] == name[k]) ++k;
        if (k == len && !a[k]) return 0xA0u + (unsigned)i;
    }
    for (unsigned i = 0; i < sizeof(k_ents) / sizeof(k_ents[0]); ++i)
    {
        const char* a = k_ents[i].name;
        int k = 0;
        while (k < len && a[k] == name[k]) ++k;
        if (k == len && !a[k]) return k_ents[i].cp;
    }
    return 0;
}

}   // namespace web
