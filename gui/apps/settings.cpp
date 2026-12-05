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
 * RioOS native GUI - Settings app (reference: app/setting). A searchable list (Setelan) that opens full height sub pages which slide in
 * from the right (.32 s, cubic-bezier .22 1 .36 1): network, connected devices, display, sound, battery, about, plus two pages the
 * native port adds - Sistem (switch back to the text console, hardware facts) and Wallpaper (preview of the wallpaper in use).
 * Switches animate like the reference (.2 s ease); sliders are the browser's range input (accent colour #a8c7fa) and only change
 * their own position - the kernel has no brightness, volume or dark mode to drive. Facts shown on About / Sistem / Wi-Fi / Battery are
 * read from the machine through the platform layer. The search box really filters the list (the reference script looks for a class
 * the markup does not have, so there it never filters).
 */

#include "gui/gui.h"
#include "gui/ui.h"
#include "gui/assets.h"
#include "gui/animation.h"
#include "gui/platform.h"
#include "gui/internal.h"

namespace gui {

#define CSS(v) GUI_L6(v)
#define CSS100(v) ((int)(((long long)(v) * 2048 + 2250) / 4500))      /* css px * 100 -> Q6 viewport px */
#define CSSH(v2) CSS100((v2) * 50)                                     /* half css px -> Q6 viewport px */
#define VWQ (512 * 64)

static const Color C_WIN = 0xFF1A1A1Au;
static const Color C_BG = 0xFF101314u;
static const Color C_CARD = 0xFF1E2023u;
static const Color C_CARD2 = 0xFF222527u;
static const Color C_PRESS = 0xFF17191Cu;
static const Color C_ACC = 0xFFA8C7FAu;
static const Color C_ON_ACC = 0xFF062E6Fu;
static const Color C_TEXT = 0xFFE3E3E3u;
static const Color C_MUTED = 0xFF8A918Fu;
static const Color C_WHITE = 0xFFFFFFFFu;
static const Color C_TRACK = 0xFF3B3B3Bu;
static const Color C_RIM = 0xFF858585u;

/* ---- layout in css px (720 x 1080); Roboto line boxes are whole pixels: round(ascent) + round(descent) ---- */
static constexpr int LH(int px) { return ((px * 60800 + 32768) >> 16) + ((px * 16000 + 32768) >> 16); }
static constexpr int L14 = LH(14), L15 = LH(15), L16 = LH(16), L20 = LH(20), L22 = LH(22), L36 = LH(36), L48 = LH(48);
static constexpr int BAR_Y = 12 + 8 + L22 + 12;                 /* search bar top */
static constexpr int HDR_H = BAR_Y + 52 + 8 + 1;                /* list header incl. its 1px bottom border */
static constexpr int ITEM_H = 72;
static constexpr int LIST_PAD = 100;
static constexpr int PH_H = 6 + 44 + 6 + 1;                     /* sub page header */
static constexpr int BLK2 = L16 + 2 + L14;                      /* title + sub block */
static constexpr int ROW_SW1 = 18 + (BLK2 > 32 ? BLK2 : 32) + 18 + 1;
static constexpr int ROW_SW0 = 18 + 32 + 18 + 1;
static constexpr int ROW_VAL = 18 + L16 + 18 + 1;
static constexpr int ROW_CHEV = 18 + (BLK2 > 24 ? BLK2 : 24) + 18 + 1;
static constexpr int CARD_BATT_H = 1 + 20 + L48 + 2 + L14 + 20 + 1;
static constexpr int CARD_ABOUT_H = 1 + 20 + 72 + 12 + L20 + 2 + L14 + 20 + 1;
static constexpr int SECTION_H = 16 + L14 + 8;
static constexpr int WT_W = 208, WT_H = 312, WT_GAP = 16, WT_X0 = 32;      /* wallpaper previews: 3 columns, 2 rows */
static constexpr int ROW_TZ = 56;

enum { PG_WIFI = 0, PG_BT, PG_DISPLAY, PG_SOUND, PG_BATTERY, PG_SYSTEM, PG_ABOUT, PG_WALLPAPER, PG_TZ, NPAGE };
static const char* const k_page_title[NPAGE] = {"Jaringan & internet", "Perangkat tersambung", "Layar", "Suara & getaran",
                                                "Baterai", "Sistem", "Tentang ponsel", "Wallpaper", "Zona waktu"};

struct Item
{
    int icon;
    const char* title;
    const char* sub;                /* 0 = none (Baterai shows the level) */
    const char* kw;                 /* extra search words: the icon names of the reference markup */
    int page;
};
#define NITEMS 7
static const Item k_items[NITEMS] = {
    {I_WIFI_22, "Jaringan & internet", "Wi-Fi, data seluler, hotspot", "wifi", PG_WIFI},
    {I_BLUETOOTH_22, "Perangkat tersambung", "Bluetooth, NFC", "bluetooth", PG_BT},
    {I_PALETTE_22, "Layar", "Kecerahan, mode gelap, wallpaper", "palette", PG_DISPLAY},
    {I_VOLUME_HIGH_22, "Suara & getaran", 0, "volume_up", PG_SOUND},
    {I_BATTERY_22, "Baterai", 0, "battery_full", PG_BATTERY},
    {I_CONSOLE_LINE_22, "Sistem", "Mode terminal, zona waktu, perangkat keras", "terminal kernel timezone", PG_SYSTEM},
    {I_INFORMATION_22, "Tentang ponsel", "RioOS V3.0 BETA", "info", PG_ABOUT},
};

enum { SW_WIFI = 0, SW_DATA, SW_HOTSPOT, SW_BT, SW_DARK, SW_VIB, SW_SAVER, SW_OSK, NSW };
enum { SL_BRIGHT = 0, SL_MEDIA, SL_ALARM, SL_RING, NSL };
enum { ACT_WALL = 0, ACT_TERM, ACT_TZ, NACT };

/* what the pointer went down on */
enum { P_NONE = -1, P_BACK = 0, P_SEARCH = 1, P_ITEM = 10, P_SWITCH = 30, P_SLIDER = 50, P_ACT = 60, P_WALL = 70, P_TZ = 90 };

enum { E_ROW_SW = 1, E_ROW_VAL, E_ROW_CHEV, E_TITLE, E_SLIDER, E_CARD_BATT, E_CARD_ABOUT, E_SECTION, E_WALLROW, E_NOTE, E_ROW_TZ };
struct Elem
{
    int type;
    int y, h;                       /* css px, from the top of the page */
    int ctl;                        /* pointer id of the control inside (or P_NONE) */
    int a;                          /* title: padding top; slider: disabled */
    const char* t;
    const char* sub;
};
#define MAXEL 20
struct Lay
{
    Elem e[MAXEL];
    int n, y;
    void add(int type, int h, int ctl, int a, const char* t, const char* sub)
    {
        if (n >= MAXEL) return;
        Elem& x = e[n++];
        x.type = type;
        x.y = y;
        x.h = h;
        x.ctl = ctl;
        x.a = a;
        x.t = t;
        x.sub = sub;
        y += h;
    }
};

struct QR { int x, y, w, h; };      /* Q6 viewport px */

/* ---- state that survives closing the window ---- */
static int s_inited;
static Tween s_sw_tw[NSW];
static int s_cur, s_under, s_closing;               /* open sub page (-1 = list), the page below it (Wallpaper over Layar), closing animation */
static Tween s_slide;                               /* 0 = page off screen right, 65536 = in place */
static TextField s_tf;
static int s_nvis, s_vis[NITEMS];
static int s_focus, s_caret_on;
static uint32_t s_caret_t;
static int s_press, s_press_in;
static int s_sl_focus;
static int s_prev_opx, s_slide_prev, s_sw_prev;
static uint32_t s_dyn_t, s_info_t;
static int s_batt;
static PlatSysInfo s_info;
static char s_batt_txt[8];
static char s_wifi_sub[64];
static char s_str[8][80];
static char s_tzs[TZ_COUNT][12];                  /* "UTC+7" of every zone of the time zone page */

/* ---- small helpers ---- */
static inline QR qr(int x, int y, int w, int h) { QR r = {x, y, w, h}; return r; }
static inline int qr_hit(const QR& r, int px, int py, int slop)
{
    long long X = (long long)px * 64 + 32, Y = (long long)py * 64 + 32, S = (long long)slop * 64;
    return X >= r.x - S && X < (long long)r.x + r.w + S && Y >= r.y - S && Y < (long long)r.y + r.h + S;
}
static inline Rect qr_rect(const QR& r) { return ui_rect_q6(r.x, r.y, r.w, r.h); }
static inline Rect rect_grow(Rect r, int d) { r.x -= d; r.y -= d; r.w += 2 * d; r.h += 2 * d; return r; }

static void tv_set(Tween* t, int v)
{
    t->active = 0;
    t->from = t->to = v;
    t->t0 = 0;
    t->delay = 0;
    t->dur = 1;
    t->ease = EASE_LINEAR;
}

/* snapped (device pixel) background rectangle, like the browser paints boxes */
static void fillr(Surface& s, const Rect& c, int x, int y, int w, int h, Color col)
{
    Rect r = rect_make(q6_round(x), q6_round(y), q6_round(x + w) - q6_round(x), q6_round(y + h) - q6_round(y));
    r = rect_intersect(r, c);
    if (!rect_empty(r)) fill_rect(s, r, col, 0);
}

/* 1 device pixel line at the bottom of a box (CSS border-bottom: 1px) */
static void bline(Surface& s, const Rect& c, int ox, int y, int h, Color col)
{
    int y1 = q6_round(y + h);
    Rect r = rect_intersect(rect_make(q6_round(ox), y1 - 1, 512 - q6_round(ox), 1), c);
    if (!rect_empty(r)) fill_rect(s, r, col, 0);
}

/* ---- dynamic strings ---- */
static void fmt_uptime(char* d, int cap, unsigned sec)
{
    unsigned h = sec / 3600, m = (sec / 60) % 60, sc = sec % 60;
    d[0] = 0;
    if (h)
    {
        ui_append_int(d, cap, (int)h, 1);
        ui_append(d, cap, " jam ");
        ui_append_int(d, cap, (int)m, 1);
        ui_append(d, cap, " mnt");
    }
    else if (m)
    {
        ui_append_int(d, cap, (int)m, 1);
        ui_append(d, cap, " mnt ");
        ui_append_int(d, cap, (int)sc, 1);
        ui_append(d, cap, " dtk");
    }
    else
    {
        ui_append_int(d, cap, (int)sc, 1);
        ui_append(d, cap, " dtk");
    }
}

static void fmt_tz(char* d, int cap, int minutes)
{
    d[0] = 0;
    ui_append(d, cap, "UTC");
    int m = minutes < 0 ? -minutes : minutes;
    ui_append(d, cap, minutes < 0 ? "-" : "+");
    ui_append_int(d, cap, m / 60, 1);
    if (m % 60)
    {
        ui_append(d, cap, ":");
        ui_append_int(d, cap, m % 60, 2);
    }
}

/* the switches and sliders ARE the settings (core/prefs.cpp): reading and writing go to g_prefs */
static int* sw_ref(int k)
{
    switch (k)
    {
    case SW_WIFI: return &g_prefs.wifi;
    case SW_DATA: return &g_prefs.data;
    case SW_HOTSPOT: return &g_prefs.hotspot;
    case SW_BT: return &g_prefs.bt;
    case SW_DARK: return &g_prefs.dark;
    case SW_VIB: return &g_prefs.vib;
    case SW_SAVER: return &g_prefs.saver;
    default: return &g_prefs.osk;
    }
}
static int sw_get(int k) { return *sw_ref(k) ? 1 : 0; }
static int* sl_ref(int k)
{
    switch (k)
    {
    case SL_BRIGHT: return &g_prefs.brightness;
    case SL_MEDIA: return &g_prefs.vol_media;
    case SL_ALARM: return &g_prefs.vol_alarm;
    default: return &g_prefs.vol_ring;
    }
}
static int sl_get(int k) { return *sl_ref(k); }

static void build_tz_strings()
{
    for (int i = 0; i < TZ_COUNT; ++i) fmt_tz(s_tzs[i], 12, i == 0 ? tz_system_minutes() : tz_zone_minutes(i));
}

/* str slots: 0 cpu, 1 cores, 2 memory, 3 gpu, 4 screen, 5 network, 6 uptime, 7 time zone */
static void build_strings()
{
    ui_copy(s_str[0], 80, s_info.cpu[0] ? s_info.cpu : "-");
    s_str[1][0] = 0;
    ui_append_int(s_str[1], 80, s_info.cpus, 1);
    s_str[2][0] = 0;
    ui_append_int(s_str[2], 80, (int)(s_info.ram_free_kb / 1024), 1);
    ui_append(s_str[2], 80, " MB bebas dari ");
    ui_append_int(s_str[2], 80, (int)(s_info.ram_total_kb / 1024), 1);
    ui_append(s_str[2], 80, " MB");
    ui_copy(s_str[3], 80, s_info.gpu[0] ? s_info.gpu : "Tidak ada");
    s_str[4][0] = 0;
    ui_append_int(s_str[4], 80, s_info.fb_w, 1);
    ui_append(s_str[4], 80, "x");
    ui_append_int(s_str[4], 80, s_info.fb_h, 1);
    ui_append(s_str[4], 80, ", UI 720x1080");
    ui_copy(s_str[5], 80, s_info.net[0] ? s_info.net : "Tidak tersambung");
    fmt_uptime(s_str[6], 80, s_info.uptime_s);
    {
        int zi = tz_zone_index(g_prefs.tz_mode, g_prefs.tz_minutes);
        s_str[7][0] = 0;
        ui_append(s_str[7], 80, zi ? tz_zone_name(zi) : "Ikuti sistem");
        ui_append(s_str[7], 80, ", ");
        char z[12];
        fmt_tz(z, 12, s_info.tz_minutes);
        ui_append(s_str[7], 80, z);
    }
    s_wifi_sub[0] = 0;
    if (s_info.net[0])
    {
        ui_append(s_wifi_sub, 64, "Tersambung (");
        ui_append(s_wifi_sub, 64, s_info.net);
        ui_append(s_wifi_sub, 64, ")");
    }
    else
        ui_append(s_wifi_sub, 64, "Tidak tersambung");
}

static void build_batt()
{
    s_batt_txt[0] = 0;
    ui_append_int(s_batt_txt, 8, s_batt, 1);
    ui_append(s_batt_txt, 8, "%");
}

static void refresh_info()
{
    plat_sysinfo(&s_info);
    build_strings();
}

/* ---- list filter ---- */
static const char* item_sub(int i) { return k_items[i].sub ? k_items[i].sub : (i == 4 ? s_batt_txt : 0); }

static void filter_update()
{
    s_nvis = 0;
    for (int i = 0; i < NITEMS; ++i)
    {
        const char* q = s_tf.text;
        const char* sub = item_sub(i);
        int ok = !q[0] || ui_contains_ci(k_items[i].title, q) || (sub && ui_contains_ci(sub, q)) || ui_contains_ci(k_items[i].kw, q);
        if (ok) s_vis[s_nvis++] = i;
    }
}

static int vis_pos(int item)
{
    for (int v = 0; v < s_nvis; ++v)
        if (s_vis[v] == item) return v;
    return -1;
}

/* ---- the sub pages: one list of elements per page, used for painting and for hit testing ---- */
static void layout(int pg, Lay& L)
{
    L.n = 0;
    L.y = PH_H;
    switch (pg)
    {
    case PG_WIFI:
        L.add(E_ROW_SW, ROW_SW1, P_SWITCH + SW_WIFI, 0, "Wi-Fi", s_wifi_sub);
        L.add(E_ROW_SW, ROW_SW0, P_SWITCH + SW_DATA, 0, "Data seluler", 0);
        L.add(E_ROW_SW, ROW_SW0, P_SWITCH + SW_HOTSPOT, 0, "Hotspot", 0);
        L.add(E_NOTE, 16 + 3 * L14 + 16, P_NONE, 0, "Sakelar ini hanya menyimpan pilihan. Jaringan sebenarnya mengikuti kartu jaringan mesin (virtio-net), jadi alamatnya di atas selalu nyata.", 0);
        break;
    case PG_BT:
        L.add(E_ROW_SW, ROW_SW1, P_SWITCH + SW_BT, 0, "Bluetooth", g_prefs.bt ? "Aktif" : "Mati");
        L.add(E_NOTE, 16 + 2 * L14 + 16, P_NONE, 0, "Mesin ini tidak punya Bluetooth; sakelar hanya menyimpan pilihan.", 0);
        break;
    case PG_DISPLAY:
        L.add(E_TITLE, 16 + L16, P_NONE, 16, "Kecerahan", 0);
        L.y += 16;
        L.add(E_SLIDER, 16, P_SLIDER + SL_BRIGHT, SL_BRIGHT << 1, 0, 0);
        L.y += 16;
        L.add(E_ROW_SW, ROW_SW1, P_SWITCH + SW_DARK, 0, "Mode gelap", g_prefs.dark ? "Aktif" : "Mati");
        L.add(E_ROW_CHEV, ROW_CHEV, P_ACT + ACT_WALL, 0, "Wallpaper", wallpaper_name(g_prefs.wallpaper));
        L.add(E_NOTE, 16 + 3 * L14 + 16, P_NONE, 0, "Kecerahan meredupkan seluruh gambar lewat perangkat lunak. Mode gelap mati membuat jendela aplikasi terang; layar kunci, layar utama, keyboard dan panel cepat tetap gelap.", 0);
        break;
    case PG_SOUND:
    {
        int dis = !s_info.has_sound;
        L.add(E_TITLE, 16 + L16, P_NONE, 16, "Volume media", 0);
        L.y += 16;
        L.add(E_SLIDER, 16, dis ? P_NONE : P_SLIDER + SL_MEDIA, (SL_MEDIA << 1) | dis, 0, 0);
        L.y += 16;
        L.add(E_TITLE, 8 + L16, P_NONE, 8, "Volume alarm & timer", 0);
        L.y += 16;
        L.add(E_SLIDER, 16, dis ? P_NONE : P_SLIDER + SL_ALARM, (SL_ALARM << 1) | dis, 0, 0);
        L.y += 16;
        L.add(E_TITLE, 8 + L16, P_NONE, 8, "Volume dering", 0);
        L.y += 16;
        L.add(E_SLIDER, 16, dis ? P_NONE : P_SLIDER + SL_RING, (SL_RING << 1) | dis, 0, 0);
        L.y += 16;
        L.add(E_ROW_SW, ROW_SW0, P_SWITCH + SW_VIB, 0, "Getar saat disentuh", 0);
        if (dis)
        {
            const char* msg = "Mesin ini tidak punya perangkat suara yang bisa dikendalikan kernel, jadi slider volume dinonaktifkan.";
            int lines = ui_text_lines(F400_14, CSS(680), msg);
            L.add(E_NOTE, 16 + lines * L14 + 16, P_NONE, 0, msg, 0);
        }
        else
            L.add(E_NOTE, 16 + 3 * L14 + 16, P_NONE, 0, "Melepas slider membunyikan nada contoh. Volume alarm dipakai Jam, volume dering dipakai nada panggil Telepon. Getar hanya menyimpan pilihan.", 0);
        break;
    }
    case PG_BATTERY:
        L.y += 16;
        L.add(E_CARD_BATT, CARD_BATT_H, P_NONE, 0, 0, 0);
        L.y += 16;
        L.add(E_ROW_SW, ROW_SW0, P_SWITCH + SW_SAVER, 0, "Penghemat baterai", 0);
        L.add(E_NOTE, 16 + 2 * L14 + 16, P_NONE, 0, "Pilihan disimpan, tetapi belum mengatur perangkat keras apa pun.", 0);
        break;
    case PG_SYSTEM:
        L.add(E_ROW_CHEV, ROW_CHEV, P_ACT + ACT_TERM, 0, "Mode terminal", "Ctrl+Alt+F1, kembali dengan Ctrl+Alt+F2");
        L.add(E_ROW_SW, ROW_SW1, P_SWITCH + SW_OSK, 0, "Keyboard layar", "Muncul saat kolom teks disentuh");
        L.add(E_SECTION, SECTION_H, P_NONE, 0, "Perangkat keras", 0);
        L.add(E_ROW_VAL, ROW_VAL, P_NONE, 0, "Prosesor", s_str[0]);
        L.add(E_ROW_VAL, ROW_VAL, P_NONE, 0, "Inti CPU", s_str[1]);
        L.add(E_ROW_VAL, ROW_VAL, P_NONE, 0, "Memori", s_str[2]);
        L.add(E_ROW_VAL, ROW_VAL, P_NONE, 0, "GPU", s_str[3]);
        L.add(E_ROW_VAL, ROW_VAL, P_NONE, 0, "Layar", s_str[4]);
        L.add(E_ROW_VAL, ROW_VAL, P_NONE, 0, "Jaringan", s_str[5]);
        L.add(E_ROW_VAL, ROW_VAL, P_NONE, 0, "Waktu aktif", s_str[6]);
        L.add(E_ROW_CHEV, ROW_CHEV, P_ACT + ACT_TZ, 0, "Zona waktu", s_str[7]);
        break;
    case PG_ABOUT:
        L.y += 16;
        L.add(E_CARD_ABOUT, CARD_ABOUT_H, P_NONE, 0, 0, 0);
        L.y += 16;
        L.add(E_ROW_VAL, ROW_VAL, P_NONE, 0, "Nama perangkat", "Rio Native");
        L.add(E_ROW_VAL, ROW_VAL, P_NONE, 0, "OS", "RioOS");
        L.add(E_ROW_VAL, ROW_VAL, P_NONE, 0, "Versi OS", "3.0 BETA");
        L.add(E_ROW_VAL, ROW_VAL, P_NONE, 0, "Kernel", s_info.kernel[0] ? s_info.kernel : "RioOS");
        break;
    case PG_WALLPAPER:
        L.y += 24;
        L.add(E_WALLROW, WT_H + WT_GAP, P_NONE, 0, 0, 0);
        L.add(E_WALLROW, WT_H, P_NONE, 1, 0, 0);
        L.y += 24;
        L.add(E_ROW_VAL, ROW_VAL, P_NONE, 0, "Wallpaper", wallpaper_name(g_prefs.wallpaper));
        L.add(E_NOTE, 16 + 2 * L14 + 16, P_NONE, 0, "Wallpaper dipakai di layar kunci dan layar utama. Pilihan disimpan di disk.", 0);
        break;
    case PG_TZ:
        for (int i = 0; i < TZ_COUNT; ++i) L.add(E_ROW_TZ, ROW_TZ, P_TZ + i, i, i == 0 ? "Ikuti sistem" : tz_zone_name(i), s_tzs[i]);
        break;
    default:
        break;
    }
}

/* ---- geometry of the controls (Q6 viewport px; ox = horizontal offset of the sub page) ---- */
static QR back_qr(int ox) { return qr(CSS(2) + ox, CSS(6), CSS(44), CSS(44)); }
static QR search_qr() { return qr(CSS(16), CSS(BAR_Y), CSS(688), CSS(52)); }
static QR item_qr(int vi) { return qr(0, CSS(HDR_H + vi * ITEM_H), VWQ, CSS(ITEM_H)); }

static int sw_top_h(const Elem& e)       /* switch top in half css px */
{
    return e.sub ? 2 * (e.y + 18) + (BLK2 - 32) : 2 * (e.y + 18);
}

static QR elem_ctl_qr(const Elem& e, int ox)
{
    switch (e.type)
    {
    case E_ROW_SW: return qr(CSS(648) + ox, CSSH(sw_top_h(e)), CSS(52), CSS(32));
    case E_SLIDER: return qr(CSS(20) + ox, CSS(e.y - 6), CSS(680), CSS(16 + 12));
    default: return qr(ox, CSS(e.y), VWQ, CSS(e.h));
    }
}

/* the preview i of the wallpaper page (Q6 viewport px) */
static QR wall_qr(int i, int ox)
{
    int col = i % 3, row = i / 3;
    return qr(CSS(WT_X0 + col * (WT_W + WT_GAP)) + ox, CSS(PH_H + 24 + row * (WT_H + WT_GAP)), CSS(WT_W), CSS(WT_H));
}

static int page_opx(uint32_t now)
{
    if (s_cur < 0) return 512;
    int v = clampi(tween_value(&s_slide, now), 0, 65536);
    return (int)(((long long)(65536 - v) * 512 + 32768) >> 16);
}

/* Q6 rectangle of control `id` right now; 0 when it does not exist */
static int ctl_qr(int id, QR* out)
{
    if (id == P_SEARCH)
    {
        if (s_cur >= 0) return 0;
        *out = search_qr();
        return 1;
    }
    if (id >= P_ITEM && id < P_ITEM + NITEMS)
    {
        if (s_cur >= 0) return 0;
        int vi = vis_pos(id - P_ITEM);
        if (vi < 0) return 0;
        *out = item_qr(vi);
        return 1;
    }
    if (s_cur < 0) return 0;
    int ox = page_opx(gui_now()) * 64;
    if (id == P_BACK)
    {
        *out = back_qr(ox);
        return 1;
    }
    if (id >= P_WALL && id < P_WALL + WALL_COUNT)
    {
        if (s_cur != PG_WALLPAPER) return 0;
        *out = wall_qr(id - P_WALL, ox);
        return 1;
    }
    Lay L;
    layout(s_cur, L);
    for (int i = 0; i < L.n; ++i)
        if (L.e[i].ctl == id)
        {
            *out = elem_ctl_qr(L.e[i], ox);
            return 1;
        }
    return 0;
}

static int press_hit(int id, int x, int y)
{
    QR r;
    if (!ctl_qr(id, &r)) return 0;
    return qr_hit(r, x, y, id >= P_SWITCH && id < P_SLIDER ? 2 : 0);
}

static int hit_control(int x, int y)
{
    if (s_cur < 0)
    {
        if (press_hit(P_SEARCH, x, y)) return P_SEARCH;
        for (int v = 0; v < s_nvis; ++v)
            if (qr_hit(item_qr(v), x, y, 0)) return P_ITEM + s_vis[v];
        return P_NONE;
    }
    if (press_hit(P_BACK, x, y)) return P_BACK;
    int ox = page_opx(gui_now()) * 64;
    if (s_cur == PG_WALLPAPER)
        for (int i = 0; i < WALL_COUNT; ++i)
            if (qr_hit(wall_qr(i, ox), x, y, 0)) return P_WALL + i;
    Lay L;
    layout(s_cur, L);
    for (int i = 0; i < L.n; ++i)
        if (L.e[i].ctl != P_NONE && qr_hit(elem_ctl_qr(L.e[i], ox), x, y, L.e[i].type == E_ROW_SW ? 2 : 0)) return L.e[i].ctl;
    return P_NONE;
}

static void inv_ctl(int id)
{
    QR r;
    if (ctl_qr(id, &r)) app_invalidate(rect_grow(qr_rect(r), 2));
}

static void inv_below_header()
{
    int y = q6_floor(CSS(s_cur >= 0 ? PH_H : HDR_H));
    app_invalidate(rect_make(0, y, 512, 768 - y));
}

static void inv_search() { app_invalidate(rect_grow(qr_rect(search_qr()), 2)); }

/* ---- painting ---- */
static void paint_switch(Surface& s, const Rect& c, int x, int y, int t)
{
    Color bg = color_mix(C_CARD2, C_ACC, t), bd = color_mix(C_CARD, C_ACC, t), knob = color_mix(C_MUTED, C_ON_ACC, t);
    ui_fill(s, &c, x, y, CSS(52), CSS(32), CSS(16), bg);
    ui_border(s, &c, x, y, CSS(52), CSS(32), CSS(16), 64, bd);
    int kw2 = CSSH(40 + (4 * t) / 256);                 /* knob diameter 20 -> 22 css px, in Q6 */
    int kl = CSS100(600 + (2100 * t) / 256);            /* left 6 -> 27 */
    int kt = CSS100(600 - (100 * t) / 256);             /* top 6 -> 5 */
    ui_circle(s, &c, x + kl + kw2 / 2, y + kt + kw2 / 2, kw2 / 2, knob);
}

static void paint_slider(Surface& s, const Rect& c, int ox, int y, int v, int dis)
{
    Color rim = dis ? color_mix(C_BG, C_RIM, 97) : C_RIM;
    Color fillc = dis ? color_mix(C_BG, C_ACC, 97) : C_ACC;
    Color trk = dis ? color_mix(C_BG, C_TRACK, 97) : C_TRACK;
    int tx = CSS(21) + ox, tw = CSS(678);
    int ty = y + CSS(4), th = CSS(8);
    ui_fill(s, &c, tx, ty, tw, th, th / 2, rim);
    int ix = tx + 64, iy = ty + 64, iw = tw - 128, ih = th - 128;
    ui_fill(s, &c, ix, iy, iw, ih, ih / 2, trk);
    int cx = CSS(28) + ox + (int)(((long long)CSS(664) * v + 50) / 100);
    Rect left = rect_intersect(c, rect_make(0, 0, q6_round(cx), 768));
    if (!rect_empty(left)) ui_fill(s, &left, ix, iy, iw, ih, ih / 2, fillc);
    ui_circle(s, &c, cx, y + CSS(8), CSS(8), fillc);
}

static int pressed(int id) { return s_press == id && s_press_in; }

static void paint_elem(Surface& s, const Rect& c, const Elem& e, int ox, uint32_t now)
{
    int y = CSS(e.y);
    switch (e.type)
    {
    case E_ROW_SW:
    {
        int ty2 = e.sub ? 2 * (e.y + 18) : 2 * (e.y + 18) + (32 - L16);
        ui_text(s, &c, F500_16, FF_ROBOTO, CSS(20) + ox, CSSH(ty2), CSS(L16), e.t, C_TEXT);
        if (e.sub) ui_text(s, &c, F400_14, FF_ROBOTO, CSS(20) + ox, CSS(e.y + 18 + L16 + 2), CSS(L14), e.sub, C_MUTED);
        int k = e.ctl - P_SWITCH;
        int t = (k >= 0 && k < NSW) ? clampi(tween_value(&s_sw_tw[k], now), 0, 256) : 0;
        paint_switch(s, c, CSS(648) + ox, CSSH(sw_top_h(e)), t);
        bline(s, c, ox, y, CSS(e.h), C_CARD);
        break;
    }
    case E_ROW_VAL:
    {
        ui_text(s, &c, F500_16, FF_ROBOTO, CSS(20) + ox, CSS(e.y + 18), CSS(L16), e.t, C_TEXT);
        int tw = ui_text_width(F500_16, e.t);
        int maxw = CSS(680) - tw - CSS(16);
        int top = CSSH(2 * (e.y + 18) + (L16 - 2 - L14) + 4);
        if (e.sub)
        {
            if (ui_text_width(F400_14, e.sub) > maxw) ui_text_fit(s, &c, F400_14, FF_ROBOTO, CSS(700) + ox - maxw, top, CSS(L14), maxw, e.sub, C_MUTED);
            else ui_text_right(s, &c, F400_14, FF_ROBOTO, CSS(20) + ox, CSS(680), top, CSS(L14), e.sub, C_MUTED);
        }
        bline(s, c, ox, y, CSS(e.h), C_CARD);
        break;
    }
    case E_ROW_CHEV:
    {
        if (pressed(e.ctl)) fillr(s, c, ox, y, VWQ, CSS(e.h), C_PRESS);
        ui_text(s, &c, F500_16, FF_ROBOTO, CSS(20) + ox, CSS(e.y + 18), CSS(L16), e.t, C_TEXT);
        if (e.sub) ui_text(s, &c, F400_14, FF_ROBOTO, CSS(20) + ox, CSS(e.y + 18 + L16 + 2), CSS(L14), e.sub, C_MUTED);
        ui_icon_center(s, &c, I_CHEVRON_RIGHT_24, CSS(688) + ox, CSSH(2 * (e.y + 18) + BLK2), C_TEXT);
        bline(s, c, ox, y, CSS(e.h), C_CARD);
        break;
    }
    case E_TITLE:
        ui_text(s, &c, F500_16, FF_ROBOTO, CSS(20) + ox, CSS(e.y + e.a), CSS(L16), e.t, C_TEXT);
        break;
    case E_SECTION:
        ui_text(s, &c, F500_14, FF_ROBOTO, CSS(20) + ox, CSS(e.y + 16), CSS(L14), e.t, C_MUTED);
        break;
    case E_SLIDER:
    {
        int k = clampi(e.a >> 1, 0, NSL - 1);
        paint_slider(s, c, ox, y, sl_get(k), e.a & 1);
        break;
    }
    case E_CARD_BATT:
    {
        ui_fill(s, &c, CSS(16) + ox, y, CSS(688), CSS(e.h), CSS(24), C_CARD);
        ui_text_center(s, &c, F300_48, FF_ROBOTO, CSS(37) + ox, CSS(646), CSS(e.y + 21), CSS(L48), s_batt_txt, C_TEXT);
        ui_text_center(s, &c, F400_14, FF_ROBOTO, CSS(37) + ox, CSS(646), CSS(e.y + 21 + L48 + 2), CSS(L14), "Sisa baterai", C_MUTED);
        break;
    }
    case E_CARD_ABOUT:
    {
        ui_fill(s, &c, CSS(16) + ox, y, CSS(688), CSS(e.h), CSS(24), C_CARD);
        ui_fill(s, &c, CSS(324) + ox, CSS(e.y + 21), CSS(72), CSS(72), CSS(20), C_ACC);
        ui_text_center(s, &c, F700_36, FF_ROBOTO, CSS(324) + ox, CSS(72), CSSH(2 * (e.y + 21) + (72 - L36)), CSS(L36), "R", C_ON_ACC);
        ui_text_center(s, &c, F500_20, FF_ROBOTO, CSS(37) + ox, CSS(646), CSS(e.y + 21 + 72 + 12), CSS(L20), "Rio Phone 1", C_TEXT);
        ui_text_center(s, &c, F400_14, FF_ROBOTO, CSS(37) + ox, CSS(646), CSS(e.y + 21 + 72 + 12 + L20 + 2), CSS(L14), "RioOS V3.0 BETA", C_MUTED);
        break;
    }
    case E_WALLROW:
    {
        for (int col = 0; col < 3; ++col)
        {
            int i = e.a * 3 + col;
            if (i >= WALL_COUNT) break;
            QR q = wall_qr(i, ox);
            int sel = g_prefs.wallpaper == i;
            wallpaper_draw_thumb(s, &c, i, q.x, q.y, q.w, q.h, CSS(20));
            if (pressed(P_WALL + i)) ui_fill(s, &c, q.x, q.y, q.w, q.h, CSS(20), rgba(0, 0, 0, 90));
            /* the name on a dark chip along the bottom edge (readable on every picture, in both themes) */
            ui_fill(s, &c, q.x + CSS(30), q.y + q.h - CSS(46), q.w - CSS(60), CSS(28), CSS(14), rgba(0, 0, 0, 150));
            ui_text_center(s, &c, F500_13, FF_ROBOTO, q.x, q.w, q.y + q.h - CSS(39), CSS(14), wallpaper_name(i), C_WHITE);
            if (sel)
            {
                ui_border(s, &c, q.x, q.y, q.w, q.h, CSS(20), CSS(4), C_ACC);
                ui_circle(s, &c, q.x + q.w - CSS(26), q.y + CSS(26), CSS(15), C_ACC);
                ui_icon_center(s, &c, I_CHECK_24, q.x + q.w - CSS(26), q.y + CSS(26), C_ON_ACC);
            }
            else
                ui_border(s, &c, q.x, q.y, q.w, q.h, CSS(20), 64, C_CARD);
        }
        break;
    }
    case E_ROW_TZ:
    {
        int sel = tz_zone_index(g_prefs.tz_mode, g_prefs.tz_minutes) == e.a;
        if (pressed(e.ctl)) fillr(s, c, ox, y, VWQ, CSS(e.h), C_PRESS);
        ui_text(s, &c, F500_16, FF_ROBOTO, CSS(20) + ox, CSS(e.y + (ROW_TZ - L16) / 2), CSS(L16), e.t, sel ? C_ACC : C_TEXT);
        ui_text_right(s, &c, F400_14, FF_ROBOTO, CSS(20) + ox, CSS(630), CSS(e.y + (ROW_TZ - L14) / 2), CSS(L14), e.sub, C_MUTED);
        if (sel) ui_icon_center(s, &c, I_CHECK_24, CSS(678) + ox, CSS(e.y + ROW_TZ / 2), C_ACC);
        bline(s, c, ox, y, CSS(e.h), C_CARD);
        break;
    }
    case E_NOTE:
        ui_text_wrap(s, &c, F400_14, FF_ROBOTO, CSS(20) + ox, CSS(e.y + 16), CSS(L14), CSS(680), e.t, C_MUTED, 8);
        break;
    default:
        break;
    }
}

static void paint_page(Surface& s, const Rect& c0, int pg, int ox, uint32_t now)
{
    Rect c = rect_intersect(c0, rect_make(q6_round(ox), 0, 512 - q6_round(ox), 768));
    if (rect_empty(c)) return;
    fill_rect(s, c, C_BG, 0);
    if (pressed(P_BACK) && pg == s_cur)
    {
        QR b = back_qr(ox);
        ui_circle(s, &c, b.x + b.w / 2, b.y + b.h / 2, b.w / 2, C_CARD);
    }
    ui_icon_center(s, &c, I_ARROW_LEFT_24, CSS(24) + ox, CSS(28), C_TEXT);
    ui_text(s, &c, F400_20, FF_ROBOTO, CSS(54) + ox, CSS(16), CSS(L20), k_page_title[pg], C_WHITE);
    bline(s, c, ox, 0, CSS(PH_H), C_CARD);
    Lay L;
    layout(pg, L);
    for (int i = 0; i < L.n; ++i) paint_elem(s, c, L.e[i], ox, now);
}

static void paint_main(Surface& s, const Rect& c, uint32_t now)
{
    (void)now;
    fill_rect(s, c, C_WIN, 0);
    fillr(s, c, 0, 0, VWQ, CSS(HDR_H), C_BG);
    bline(s, c, 0, 0, CSS(HDR_H), C_CARD);
    ui_text(s, &c, F400_22, FF_ROBOTO, CSS(20), CSS(20), CSS(L22), "Setelan", C_WHITE);
    QR sb = search_qr();
    ui_fill(s, &c, sb.x, sb.y, sb.w, sb.h, sb.h / 2, C_CARD);
    ui_icon_center(s, &c, I_MAGNIFY_24, CSS(34 + 12), CSS(BAR_Y + 26), C_MUTED);
    tf_paint(&s_tf, s, &c, F400_15, FF_ROBOTO, CSS(70), CSS(BAR_Y + (52 - L15) / 2), CSS(L15), CSS(626), C_WHITE, C_MUTED, "Telusuri setelan", s_focus, s_caret_on);
    fillr(s, c, 0, CSS(HDR_H), VWQ, CSS(s_nvis * ITEM_H + LIST_PAD), C_BG);
    for (int v = 0; v < s_nvis; ++v)
    {
        int i = s_vis[v];
        int y = CSS(HDR_H + v * ITEM_H);
        Rect rc = rect_intersect(c, rect_make(0, q6_round(y), 512, q6_round(y + CSS(ITEM_H)) - q6_round(y)));
        if (rect_empty(rc)) continue;
        if (pressed(P_ITEM + i)) fillr(s, rc, 0, y, VWQ, CSS(ITEM_H), C_PRESS);
        const char* sub = item_sub(i);
        ui_circle(s, &rc, CSS(36), CSSH(2 * (HDR_H + v * ITEM_H + 10) + 11 + 40), CSS(20), C_CARD);
        ui_icon_center(s, &rc, k_items[i].icon, CSS(36), CSSH(2 * (HDR_H + v * ITEM_H + 10) + 11 + 40), C_ACC);
        int ty2 = 2 * (HDR_H + v * ITEM_H + 10) + (51 - (sub ? BLK2 : L16));
        ui_text(s, &rc, F500_16, FF_ROBOTO, CSS(70), CSSH(ty2), CSS(L16), k_items[i].title, C_TEXT);
        if (sub) ui_text(s, &rc, F400_14, FF_ROBOTO, CSS(70), CSSH(ty2 + 2 * (L16 + 2)), CSS(L14), sub, C_MUTED);
        bline(s, rc, 0, y, CSS(ITEM_H), C_CARD);
    }
}

static void paint(Surface& win, const Rect& clip)
{
    Rect c = rect_intersect(clip, surface_bounds(win));
    if (rect_empty(c)) return;
    uint32_t now = gui_now();
    if (s_cur < 0)
    {
        paint_main(win, c, now);
        return;
    }
    int opx = page_opx(now);
    if (s_under >= 0) paint_page(win, c, s_under, 0, now);
    else if (opx > 0) paint_main(win, rect_intersect(c, rect_make(0, 0, opx, 768)), now);
    paint_page(win, c, s_cur, opx * 64, now);
}

/* ---- page navigation ---- */
static void finish_close()
{
    s_closing = 0;
    if (s_under >= 0)
    {
        s_cur = s_under;
        s_under = -1;
        tv_set(&s_slide, 65536);
    }
    else
    {
        s_cur = -1;
        tv_set(&s_slide, 0);
    }
}

static void open_page(int pg, uint32_t now)
{
    if (s_closing || pg < 0 || pg >= NPAGE) return;
    if (s_focus)
    {
        s_focus = 0;
        inv_search();
    }
    app_keyboard_hide();
    s_under = (s_cur >= 0 && pg == PG_WALLPAPER) ? s_cur : -1;
    s_cur = pg;
    s_sl_focus = 0;
    refresh_info();
    s_info_t = now;
    s_batt = app_battery_percent();
    build_batt();
    tween_start(&s_slide, now, 0, 65536, 320, 0, EASE_OUT);
    s_prev_opx = 512;
    s_slide_prev = 1;
}

static void close_page(uint32_t now)
{
    if (s_cur < 0 || s_closing) return;
    s_closing = 1;
    s_prev_opx = page_opx(now);
    tween_start(&s_slide, now, tween_value(&s_slide, now), 0, 320, 0, EASE_OUT);
    s_slide_prev = 1;
}

/* ---- controls ---- */
static void slider_set(int k, int v)
{
    v = clampi(v, 0, 100);
    if (sl_get(k) == v) return;
    *sl_ref(k) = v;
    if (k == SL_BRIGHT) comp_set_brightness(v);                 /* the picture dims at once */
    prefs_changed(gui_now());
    inv_ctl(P_SLIDER + k);
}

/* a slider was let go (pointer or key): play the sound it controls once, at the new volume */
static void slider_released(int k)
{
    if (k == SL_BRIGHT || !sound_present()) return;
    if (k == SL_MEDIA) sound_play(SOUND_DING, g_prefs.vol_media, 0);
    else if (k == SL_ALARM) sound_play(SOUND_ALARM, g_prefs.vol_alarm, 0);
    else sound_play(SOUND_RINGBACK, g_prefs.vol_ring, 0);
}

static void slider_from_pointer(int k, int x)
{
    int ox = page_opx(gui_now()) * 64;
    long long xq = (long long)x * 64 + 32 - ox;
    long long v100 = xq * 4500 / 2048 - 2800;                   /* css px * 100 from the start of the thumb travel (28 css px) */
    int v;
    if (v100 <= 0) v = 0;
    else if (v100 >= 66400) v = 100;
    else v = (int)((v100 * 100 + 33200) / 66400);
    slider_set(k, v);
}

static void activate(int id, uint32_t now)
{
    if (id == P_BACK) close_page(now);
    else if (id >= P_ITEM && id < P_ITEM + NITEMS) open_page(k_items[id - P_ITEM].page, now);
    else if (id >= P_SWITCH && id < P_SWITCH + NSW)
    {
        int k = id - P_SWITCH;
        int v = !sw_get(k);
        if (k == SW_OSK)
            app_keyboard_set_enabled(v);
        else
        {
            *sw_ref(k) = v;
            prefs_changed(now);
        }
        if (k == SW_DARK) comp_set_light(!v);                   /* application windows turn light / dark at once */
        tween_start(&s_sw_tw[k], now, tween_value(&s_sw_tw[k], now), sw_get(k) * 256, 200, 0, EASE_CSS_EASE);
        app_invalidate_all();
    }
    else if (id >= P_WALL && id < P_WALL + WALL_COUNT)
    {
        int w = id - P_WALL;
        if (w != g_prefs.wallpaper && wallpaper_select(w) == 0)
        {
            g_prefs.wallpaper = w;
            comp_wallpaper_changed();                           /* home screen and lock screen follow */
            prefs_changed(now);
        }
        app_invalidate_all();
    }
    else if (id >= P_TZ && id < P_TZ + TZ_COUNT)
    {
        int i = id - P_TZ;
        g_prefs.tz_mode = i == 0 ? TZ_AUTO : TZ_FIXED;
        g_prefs.tz_minutes = i == 0 ? 0 : tz_zone_minutes(i);
        tz_apply();                                             /* every clock follows, also the shell's */
        prefs_changed(now);
        refresh_info();
        app_invalidate_all();
    }
    else if (id == P_ACT + ACT_TZ)
    {
        build_tz_strings();
        open_page(PG_TZ, now);
    }
    else if (id == P_ACT + ACT_WALL) open_page(PG_WALLPAPER, now);
    else if (id == P_ACT + ACT_TERM) plat_request_terminal_mode();
}

static void press_cancel()
{
    if (s_press == P_NONE) return;
    int id = s_press;
    s_press = P_NONE;
    s_press_in = 0;
    inv_ctl(id);
}

static void focus_search(uint32_t now, int kb)
{
    if (kb) app_keyboard_show(KB_TEXT, qr_rect(search_qr()));
    if (s_focus && s_caret_on) return;
    s_focus = 1;
    s_caret_on = 1;
    s_caret_t = now;
    inv_search();
}

static int page_sliders(int* ids, int cap)
{
    int n = 0;
    if (s_cur < 0) return 0;
    Lay L;
    layout(s_cur, L);
    for (int i = 0; i < L.n && n < cap; ++i)
        if (L.e[i].type == E_SLIDER && L.e[i].ctl != P_NONE) ids[n++] = L.e[i].ctl - P_SLIDER;
    return n;
}

static int on_key(int key, uint32_t now)
{
    if (s_closing) return 1;
    if (s_cur >= 0)
    {
        if (key == KEY_ESC || key == KEY_BACKSPACE)
        {
            close_page(now);
            return 1;
        }
        int ids[NSL];
        int n = page_sliders(ids, NSL);
        if (n <= 0) return 0;
        s_sl_focus = clampi(s_sl_focus, 0, n - 1);
        int k = ids[s_sl_focus];
        if (key == KEY_TAB) { s_sl_focus = (s_sl_focus + 1) % n; return 1; }
        if (key == KEY_LEFT) { slider_set(k, sl_get(k) - 5); slider_released(k); return 1; }
        if (key == KEY_RIGHT) { slider_set(k, sl_get(k) + 5); slider_released(k); return 1; }
        if (key == KEY_HOME) { slider_set(k, 0); slider_released(k); return 1; }
        if (key == KEY_END) { slider_set(k, 100); slider_released(k); return 1; }
        return 0;
    }
    if (key == KEY_ESC)
    {
        if (s_tf.len > 0)
        {
            tf_clear(&s_tf);
            filter_update();
            app_invalidate_all();
        }
        else if (s_focus)
        {
            s_focus = 0;
            app_keyboard_hide();
            inv_search();
        }
        else
            app_request_close();
        return 1;
    }
    if (key == KEY_ENTER)
    {
        if (s_nvis == 1) open_page(k_items[s_vis[0]].page, now);
        else if (s_focus)
        {
            s_focus = 0;                                        /* "search" key: done typing */
            app_keyboard_hide();
            inv_search();
        }
        return 1;
    }
    int printable = key >= 32 && key < 127;
    if (!s_focus)
    {
        if (!printable) return 0;
        focus_search(now, 0);
    }
    if (tf_key(&s_tf, key))
    {
        filter_update();
        s_caret_on = 1;
        s_caret_t = now;
        app_invalidate_all();
    }
    return 1;
}

static int on_event(const Event& e)
{
    uint32_t now = gui_now();
    switch (e.type)
    {
    case EV_KEY: return on_key(e.key, now);
    case EV_SCROLL: return 1;
    case EV_POINTER_DOWN:
    {
        press_cancel();
        if (s_closing) return 1;
        int id = hit_control(e.x, e.y);
        if (s_focus && id != P_SEARCH)
        {
            s_focus = 0;
            app_keyboard_hide();
            inv_search();
        }
        if (id == P_NONE) return 1;
        s_press = id;
        s_press_in = 1;
        if (id == P_SEARCH) focus_search(now, 1);
        else if (id >= P_SLIDER && id < P_SLIDER + NSL) slider_from_pointer(id - P_SLIDER, e.x);
        else inv_ctl(id);
        return 1;
    }
    case EV_POINTER_MOVE:
        if (s_press != P_NONE)
        {
            if (s_press >= P_SLIDER && s_press < P_SLIDER + NSL) slider_from_pointer(s_press - P_SLIDER, e.x);
            else
            {
                int in = press_hit(s_press, e.x, e.y);
                if (in != s_press_in)
                {
                    s_press_in = in;
                    inv_ctl(s_press);
                }
            }
        }
        return 1;
    case EV_POINTER_UP:
    {
        int id = s_press, in = s_press_in;
        if (id == P_NONE) return 1;
        press_cancel();
        if (id >= P_SLIDER && id < P_SLIDER + NSL)
            slider_released(id - P_SLIDER);
        else if (in && press_hit(id, e.x, e.y))
            activate(id, now);
        return 1;
    }
    case EV_POINTER_CANCEL:
        press_cancel();
        return 1;
    default:
        return 0;
    }
}

static int on_tick(uint32_t now)
{
    int changed = 0;
    if ((int32_t)(now - s_dyn_t) >= 500)
    {
        s_dyn_t = now;
        int b = app_battery_percent();
        if (b != s_batt)
        {
            s_batt = b;
            build_batt();
            int n = s_nvis;
            filter_update();
            if (n != s_nvis) app_invalidate_all();
            else if (s_cur < 0 || s_cur == PG_BATTERY) inv_below_header();
            changed = 1;
        }
    }
    if (s_cur == PG_SYSTEM && !s_closing && (int32_t)(now - s_info_t) >= 1000)
    {
        s_info_t = now;
        refresh_info();
        inv_below_header();
        changed = 1;
    }
    int run = tween_running(&s_slide, now);
    if (s_cur >= 0 && (run || s_slide_prev))
    {
        int opx = page_opx(now);
        int lo = mini(opx, s_prev_opx);
        if (lo < 512) app_invalidate(rect_make(lo, 0, 512 - lo, 768));
        s_prev_opx = opx;
        changed = 1;
    }
    s_slide_prev = run;
    if (s_closing && !run)
    {
        finish_close();
        app_invalidate_all();
        changed = 1;
    }
    int sr = 0;
    for (int k = 0; k < NSW; ++k)
        if (tween_running(&s_sw_tw[k], now)) sr = 1;
    if ((sr || s_sw_prev) && s_cur >= 0) inv_below_header();
    s_sw_prev = sr;
    if (sr) changed = 1;
    if (s_focus && s_cur < 0 && (int32_t)(now - s_caret_t) >= 530)
    {
        s_caret_t = now;
        s_caret_on = !s_caret_on;
        inv_search();
    }
    return changed;
}

/* ---- window lifetime ---- */
static void init_state()
{
    for (int k = 0; k < NSW; ++k) tv_set(&s_sw_tw[k], sw_get(k) * 256);
    s_cur = s_under = -1;
    s_closing = 0;
    tv_set(&s_slide, 0);
    tf_init(&s_tf, 40);
    s_press = P_NONE;
    s_inited = 1;
}

static void on_open()
{
    uint32_t now = gui_now();
    if (!s_inited) init_state();
    if (s_closing) finish_close();
    else if (s_cur >= 0) tv_set(&s_slide, 65536);
    for (int k = 0; k < NSW; ++k) tv_set(&s_sw_tw[k], sw_get(k) * 256);
    if (s_cur < 0 && s_tf.len > 0) tf_clear(&s_tf);          /* a search left over from the last visit would hide the list */
    build_tz_strings();
    s_batt = app_battery_percent();
    build_batt();
    refresh_info();
    filter_update();
    s_press = P_NONE;
    s_press_in = 0;
    s_focus = 0;
    s_caret_on = 1;
    s_caret_t = now;
    s_dyn_t = s_info_t = now;
    s_prev_opx = s_cur >= 0 ? 0 : 512;
    s_slide_prev = s_sw_prev = 0;
    s_sl_focus = 0;
    app_invalidate_all();
}

static void on_close()
{
    s_press = P_NONE;
    s_press_in = 0;
    s_focus = 0;
}

const App app_settings = {"Setelan", on_open, on_close, paint, on_event, on_tick};

int settings_test_page() { return s_cur; }

}   /* namespace gui */
