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
 * Host tests of v1.19.0 (included by gui_host_test.cpp after v1.17.0's): the Doom app against the fake engine - the delayed start,
 * the picture and where it is drawn, the touch controls (stick, fire, use, weapons, latches, aiming, the menu cursor), a physical
 * keyboard as key state, typed keys without one, closing and coming back to a game that is still running, the game ending, failing
 * and starting again, and leaving the GUI with a game running.
 */

/* ---- helpers --------------------------------------------------------------------------------------------------------- */
enum
{
    DKT_ESC = 27, DKT_ENTER = 13, DKT_TAB = 9, DKT_RIGHT = 0xAE, DKT_LEFT = 0xAC, DKT_UP = 0xAD, DKT_DOWN = 0xAF,
    DKT_STRAFE_L = 0xA0, DKT_STRAFE_R = 0xA1, DKT_USE = 0xA2, DKT_FIRE = 0xA3, DKT_SHIFT = 0xB6
};

static int doom_held(int key) { return host::doom_key_down_count(key) - host::doom_key_up_count(key); }

static void doom_tap_icon()
{
    Rect b = icon_box_q6(ICON_DOOM);
    tap(q6_floor(b.x + b.w / 2), q6_floor(b.y + b.h / 2));
}

/* the home screen, the Doom icon, the delay and the start: the game runs when this returns */
static void doom_open_running()
{
    doom_tap_icon();
    settle(1500);
    frames(200);
}

static void doom_close_with_x()
{
    tap(476, 20);
    settle(1500);
}

/* centre of a control (viewport) */
static int btn_cx(int x, int w) { return x + w / 2; }

static void test_doom_app()
{
    CHECK_EQ(start_gui(), 0);
    wait_ms(4000);
    unlock();
    CHECK_EQ(manager_screen(), SCR_HOME);

    /* the icon is on the home screen and opens the app; the engine does not start before the opening animation is over */
    CHECK(k_icons[ICON_DOOM].app == &app_doom);
    CHECK_EQ(NUM_GRID_ICONS, 8);
    CHECK_EQ(DOCK_FIRST, 8);
    doom_tap_icon();
    CHECK(launcher_app() == &app_doom);
    frames(100);
    CHECK_EQ(host::doom_starts, 0u);
    CHECK_EQ(host::doom_state, DOOM_OFF);
    frames(800);
    CHECK_EQ(host::doom_starts, 1u);
    CHECK_EQ(host::doom_state, DOOM_RUNNING);
    settle(1000);
    CHECK_EQ(manager_screen(), SCR_APP);

    /* the picture: palette index 1 on the left half, 2 on the right half, scaled to 512 x 384 at y 40 */
    frames(160);
    CHECK(host::doom_steps > 10);
    uint32_t c1 = host::doom_palette[1] & 0xFFFFFFu, c2 = host::doom_palette[2] & 0xFFFFFFu;
    CHECK_EQ(fb_at(100, 100), c1);
    CHECK_EQ(fb_at(255, 400), c1);
    CHECK_EQ(fb_at(256, 100), c2);
    CHECK_EQ(fb_at(500, 420), c2);
    CHECK(fb_at(100, 30) != c1);                           /* the header is not the picture */
    CHECK(fb_at(100, 430) != c1);                          /* nor are the controls */
    /* a new picture shows: change a pixel row and the next step paints it */
    for (int x = 0; x < 320; ++x) host::doom_frame[100 * 320 + x] = 7;
    frames(100);
    CHECK_EQ(fb_at(50, 40 + 100 * 384 / 200 + 1), host::doom_palette[7] & 0xFFFFFFu);
    /* no new picture from the engine: the window is not repainted */
    host::doom_step_ret = 0;
    frames(1200);                                          /* (the frames per second in the header settle at 0) */
    unsigned pc = host::present_calls;
    frames(160);
    CHECK_EQ(host::present_calls, pc);
    host::doom_step_ret = 1;
    frames(64);
    CHECK(host::present_calls > pc);
    host::doom_step_ret = 1;

    /* buttons: each one is its Doom key, held while it is pressed and for at least two game tics */
    enum { B_FIRE, B_USE, B_PREV, B_NEXT, B_OK, B_Y, B_N, B_MAP, B_MENU };
    struct { int b; int key; } bt[] = {{B_FIRE, DKT_FIRE}, {B_USE, DKT_USE}, {B_PREV, '['}, {B_NEXT, ']'}, {B_OK, DKT_ENTER},
                                       {B_Y, 'y'}, {B_N, 'n'}, {B_MAP, DKT_TAB}, {B_MENU, DKT_ESC}};
    for (unsigned i = 0; i < sizeof(bt) / sizeof(bt[0]); ++i)
    {
        int bx = 0, by = 0, bw = 0, bh = 0;
        switch (bt[i].b)
        {
        case B_FIRE: bx = 268; by = 476; bw = 116; bh = 120; break;
        case B_USE: bx = 392; by = 476; bw = 112; bh = 120; break;
        case B_PREV: bx = 268; by = 604; bw = 116; bh = 60; break;
        case B_NEXT: bx = 392; by = 604; bw = 112; bh = 60; break;
        case B_OK: bx = 268; by = 672; bw = 72; bh = 64; break;
        case B_Y: bx = 348; by = 672; bw = 72; bh = 64; break;
        case B_N: bx = 428; by = 672; bw = 72; bh = 64; break;
        case B_MAP: bx = 308; by = 430; bw = 94; bh = 38; break;
        default: bx = 408; by = 430; bw = 94; bh = 38; break;
        }
        int d0 = host::doom_key_down_count(bt[i].key), u0 = host::doom_key_up_count(bt[i].key);
        ptr(btn_cx(bx, bw), by + bh / 2, 1);
        frames(16);
        CHECK_EQ(host::doom_key_down_count(bt[i].key), d0 + 1);
        CHECK_EQ(host::doom_key_up_count(bt[i].key), u0);
        ptr(btn_cx(bx, bw), by + bh / 2, 0);                /* released at once: the key still stays down for a while */
        frames(16);
        CHECK_EQ(host::doom_key_up_count(bt[i].key), u0);
        frames(160);
        CHECK_EQ(host::doom_key_down_count(bt[i].key), d0 + 1);
        CHECK_EQ(host::doom_key_up_count(bt[i].key), u0 + 1);
    }
    /* a press that began on a button and ends elsewhere still lets the key go */
    {
        int d0 = host::doom_key_down_count(DKT_USE), u0 = host::doom_key_up_count(DKT_USE);
        ptr(448, 536, 1);
        frames(32);
        ptr(100, 200, 1);
        frames(32);
        ptr(100, 200, 0);
        frames(200);
        CHECK_EQ(host::doom_key_down_count(DKT_USE), d0 + 1);
        CHECK_EQ(host::doom_key_up_count(DKT_USE), u0 + 1);
    }

    /* the latches: AUTO holds fire, LARI holds run; GESER only changes the stick */
    {
        int dF = host::doom_key_down_count(DKT_FIRE), uF = host::doom_key_up_count(DKT_FIRE);
        tap(55, 449);
        frames(200);
        CHECK_EQ(host::doom_key_down_count(DKT_FIRE), dF + 1);
        CHECK_EQ(doom_held(DKT_FIRE), 1);
        frames(1000);
        CHECK_EQ(host::doom_key_down_count(DKT_FIRE), dF + 1);                 /* held, not pressed again and again */
        CHECK_EQ(host::doom_key_up_count(DKT_FIRE), uF);
        tap(55, 449);
        frames(200);
        CHECK_EQ(host::doom_key_up_count(DKT_FIRE), uF + 1);
        CHECK_EQ(doom_held(DKT_FIRE), 0);
        tap(155, 449);
        frames(200);
        CHECK_EQ(doom_held(DKT_SHIFT), 1);
        tap(155, 449);
        frames(200);
        CHECK_EQ(doom_held(DKT_SHIFT), 0);
    }

    /* the stick: up walks, down walks back, left / right turn, far out runs; letting go lets everything go */
    {
        ptr(132, 606, 1);
        frames(48);
        CHECK_EQ(doom_held(DKT_UP) + doom_held(DKT_DOWN) + doom_held(DKT_LEFT) + doom_held(DKT_RIGHT), 0);   /* the middle: nothing */
        ptr(132, 540, 1);
        frames(96);
        CHECK_EQ(doom_held(DKT_UP), 1);
        CHECK_EQ(doom_held(DKT_SHIFT), 0);
        ptr(132, 500, 1);                                    /* 106 up: run */
        frames(96);
        CHECK_EQ(doom_held(DKT_UP), 1);
        CHECK_EQ(doom_held(DKT_SHIFT), 1);
        ptr(132, 670, 1);
        frames(96);
        CHECK_EQ(doom_held(DKT_UP), 0);
        CHECK_EQ(doom_held(DKT_DOWN), 1);
        CHECK_EQ(doom_held(DKT_SHIFT), 0);
        ptr(200, 540, 1);                                    /* up and right together */
        frames(96);
        CHECK_EQ(doom_held(DKT_UP), 1);
        CHECK_EQ(doom_held(DKT_RIGHT), 1);
        CHECK_EQ(doom_held(DKT_DOWN), 0);
        ptr(70, 606, 1);
        frames(96);
        CHECK_EQ(doom_held(DKT_LEFT), 1);
        CHECK_EQ(doom_held(DKT_RIGHT), 0);
        CHECK_EQ(doom_held(DKT_UP), 0);
        ptr(70, 606, 0);
        frames(200);
        CHECK_EQ(doom_held(DKT_LEFT) + doom_held(DKT_RIGHT) + doom_held(DKT_UP) + doom_held(DKT_DOWN) + doom_held(DKT_SHIFT), 0);
        /* GESER: left / right strafe instead of turning */
        tap(255, 449);
        frames(100);
        ptr(132, 606, 1);
        frames(32);
        ptr(210, 606, 1);
        frames(96);
        CHECK_EQ(doom_held(DKT_STRAFE_R), 1);
        CHECK_EQ(doom_held(DKT_RIGHT), 0);
        ptr(50, 606, 1);
        frames(96);
        CHECK_EQ(doom_held(DKT_STRAFE_L), 1);
        CHECK_EQ(doom_held(DKT_STRAFE_R), 0);
        ptr(50, 606, 0);
        frames(200);
        CHECK_EQ(doom_held(DKT_STRAFE_L), 0);
        tap(255, 449);
        frames(100);
    }

    /* the game view: touch = fire, drag sideways = turn */
    {
        int d0 = host::doom_key_down_count(DKT_FIRE);
        ptr(256, 200, 1);
        frames(96);
        CHECK_EQ(host::doom_key_down_count(DKT_FIRE), d0 + 1);
        CHECK_EQ(doom_held(DKT_FIRE), 1);
        CHECK_EQ(doom_held(DKT_RIGHT), 0);
        ptr(256 + 20, 200, 1);
        frames(32);
        CHECK_EQ(doom_held(DKT_RIGHT), 0);                   /* inside the dead zone */
        ptr(256 + 60, 200, 1);
        frames(96);
        CHECK_EQ(doom_held(DKT_RIGHT), 1);
        ptr(256 - 60, 200, 1);
        frames(96);
        CHECK_EQ(doom_held(DKT_LEFT), 1);
        CHECK_EQ(doom_held(DKT_RIGHT), 0);
        ptr(256 - 60, 200, 0);
        frames(200);
        CHECK_EQ(doom_held(DKT_FIRE) + doom_held(DKT_LEFT) + doom_held(DKT_RIGHT), 0);
        /* a quick tap on the picture is a shot that Doom can see */
        int d1 = host::doom_key_down_count(DKT_FIRE);
        tap(256, 200);
        frames(100);
        CHECK_EQ(host::doom_key_down_count(DKT_FIRE), d1 + 1);
        CHECK_EQ(doom_held(DKT_FIRE), 0);
    }

    /* Doom's menu is open: the stick moves the cursor (a press, then repeating), the picture does not fire */
    {
        host::doom_menu = 1;
        frames(64);
        int dU = host::doom_key_down_count(DKT_UP), dD = host::doom_key_down_count(DKT_DOWN), dF = host::doom_key_down_count(DKT_FIRE);
        ptr(132, 606, 1);
        frames(32);
        ptr(132, 540, 1);
        frames(64);
        CHECK_EQ(host::doom_key_down_count(DKT_UP), dU + 1);
        frames(200);
        CHECK_EQ(host::doom_key_down_count(DKT_UP), dU + 1);                    /* before the first repeat */
        frames(480);
        int n = host::doom_key_down_count(DKT_UP) - dU;
        CHECK(n >= 3 && n <= 5);                                                /* it repeats about every 140 ms after 380 ms */
        CHECK_EQ(doom_held(DKT_UP) <= 1, 1);
        ptr(132, 680, 1);
        frames(64);
        CHECK_EQ(host::doom_key_down_count(DKT_DOWN), dD + 1);
        ptr(132, 680, 0);
        frames(300);
        CHECK_EQ(doom_held(DKT_UP) + doom_held(DKT_DOWN), 0);
        ptr(256, 200, 1);
        frames(100);
        ptr(256, 200, 0);
        frames(100);
        CHECK_EQ(host::doom_key_down_count(DKT_FIRE), dF);
        host::doom_menu = 0;
        frames(64);
    }

    /* closing keeps the game: nothing is held, the engine is not stopped or started again, and the game goes on when it is opened */
    {
        ptr(132, 606, 1);
        frames(32);
        ptr(132, 530, 1);
        frames(64);
        CHECK_EQ(doom_held(DKT_UP), 1);
        unsigned stops = host::doom_stops, starts = host::doom_starts;
        ptr(132, 530, 0);
        frames(200);
        doom_close_with_x();
        CHECK_EQ(manager_screen(), SCR_HOME);
        CHECK_EQ(doom_held(DKT_UP) + doom_held(DKT_FIRE) + doom_held(DKT_SHIFT), 0);
        CHECK_EQ(host::doom_stops, stops);
        CHECK_EQ(host::doom_state, DOOM_RUNNING);
        frames(500);
        unsigned away = host::doom_steps;
        frames(1000);
        CHECK_EQ(host::doom_steps, away);                                       /* a closed window does not run the game */
        unsigned rs = host::doom_resyncs;
        doom_tap_icon();
        settle(1500);
        CHECK_EQ(manager_screen(), SCR_APP);
        CHECK_EQ(host::doom_starts, starts);
        CHECK_EQ(host::doom_resyncs, rs + 1);
        frames(100);
        CHECK(host::doom_steps > away);
        CHECK_EQ(fb_at(100, 100), c1);                                          /* the picture is there at once */
    }

    /* the game ends from its own menu: the end screen, then Main lagi starts it again */
    {
        host::doom_end_after = 3;
        frames(200);
        CHECK_EQ(host::doom_state, DOOM_ENDED);
        CHECK(host::doom_stops >= 1);
        CHECK(fb_at(100, 100) != c1);
        unsigned starts = host::doom_starts;
        frames(500);
        CHECK_EQ(host::doom_starts, starts);
        tap(256, 320);                                       /* Main lagi */
        frames(100);
        CHECK_EQ(host::doom_starts, starts);                 /* shows "memuat" first */
        frames(800);
        CHECK_EQ(host::doom_starts, starts + 1);
        CHECK_EQ(host::doom_state, DOOM_RUNNING);
        frames(100);
        CHECK_EQ(fb_at(100, 100), c1);
    }

    /* the engine fails while it plays: the message is shown and Coba lagi tries again */
    {
        host::doom_end_after = -2;
        frames(200);
        CHECK_EQ(host::doom_state, DOOM_ERROR);
        unsigned starts = host::doom_starts;
        host::doom_start_rc = -1;
        strcpy(host::doom_message, "IWAD not found");
        tap(256, 320);
        frames(1000);
        CHECK_EQ(host::doom_starts, starts + 1);
        CHECK_EQ(host::doom_state, DOOM_ERROR);
        CHECK(fb_at(100, 100) != c1);
        host::doom_start_rc = 0;
        tap(256, 320);
        frames(1000);
        CHECK_EQ(host::doom_starts, starts + 2);
        CHECK_EQ(host::doom_state, DOOM_RUNNING);
        frames(100);
        CHECK_EQ(fb_at(100, 100), c1);
    }

    /* leaving the GUI with the game running ends the game */
    unsigned stops = host::doom_stops;
    stop_gui();
    CHECK(host::doom_stops > stops);
    CHECK(host::doom_state != DOOM_RUNNING);
}

static void test_doom_keyboard()
{
    CHECK_EQ(start_gui(), 0);
    wait_ms(4000);
    unlock();
    host::kbd_present = 1;
    host::kbd_press(28);                                       /* Enter typed before the game: not the game's */
    host::kbd_release(28);
    doom_open_running();
    CHECK_EQ(host::doom_state, DOOM_RUNNING);
    CHECK_EQ(host::doom_key_down_count(DKT_ENTER), 0);

    /* keys are key state: down while held, up when let go */
    host::kbd_press(29);                                       /* Ctrl: fire */
    frames(100);
    CHECK_EQ(doom_held(DKT_FIRE), 1);
    host::kbd_press(97);                                       /* the other Ctrl too */
    frames(48);
    host::kbd_release(29);
    frames(100);
    CHECK_EQ(doom_held(DKT_FIRE), 1);                          /* still held by the other one */
    host::kbd_release(97);
    frames(160);
    CHECK_EQ(doom_held(DKT_FIRE), 0);
    CHECK_EQ(host::doom_key_down_count(DKT_FIRE), 1);
    host::kbd_press(103);
    host::kbd_press(42);                                       /* arrow up + Shift */
    frames(200);
    CHECK_EQ(doom_held(DKT_UP), 1);
    CHECK_EQ(doom_held(DKT_SHIFT), 1);
    host::kbd_release(103);
    host::kbd_release(42);
    frames(160);
    CHECK_EQ(doom_held(DKT_UP) + doom_held(DKT_SHIFT), 0);
    host::kbd_press(57);                                       /* Space = use in the game, a space in the menu */
    frames(100);
    host::kbd_release(57);
    frames(160);
    CHECK_EQ(host::doom_key_down_count(DKT_USE), 1);
    CHECK_EQ(doom_held(DKT_USE), 0);
    host::doom_menu = 1;
    frames(64);
    host::kbd_press(57);
    frames(100);
    host::kbd_release(57);
    frames(160);
    CHECK_EQ(host::doom_key_down_count(' '), 1);
    CHECK_EQ(host::doom_key_down_count(DKT_USE), 1);
    host::kbd_press(30);                                       /* a letter */
    frames(100);
    host::kbd_release(30);
    frames(160);
    CHECK_EQ(host::doom_key_down_count('a'), 1);
    host::doom_menu = 0;
    frames(64);
    /* pressed and let go between two frames: still seen, and long enough */
    host::kbd_press(28);
    host::kbd_release(28);
    frames(16);
    CHECK_EQ(host::doom_key_down_count(DKT_ENTER), 1);
    frames(160);
    CHECK_EQ(host::doom_key_up_count(DKT_ENTER), 1);
    /* digits, Esc, F-keys, Tab and the strafe keys of the game */
    const struct { int code; int key; } map[] = {{2, '1'}, {8, '7'}, {1, DKT_ESC}, {15, DKT_TAB}, {59, 0xBB}, {68, 0xC4}, {87, 0xD7}, {88, 0xD8},
                                                 {51, DKT_STRAFE_L}, {52, DKT_STRAFE_R}, {105, DKT_LEFT}, {106, DKT_RIGHT}, {108, DKT_DOWN},
                                                 {56, 0xB8}, {54, DKT_SHIFT}, {21, 'y'}, {49, 'n'}};
    for (unsigned i = 0; i < sizeof(map) / sizeof(map[0]); ++i)
    {
        host::kbd_press(map[i].code);
        frames(100);
        CHECK_EQ(doom_held(map[i].key), 1);
        host::kbd_release(map[i].code);
        frames(160);
        CHECK_EQ(doom_held(map[i].key), 0);
    }
    /* typed keys (EV_KEY) are the same keys: with a keyboard they are not used twice and Esc does not close the window */
    int e0 = host::doom_key_down_count(DKT_ESC);
    gui_input_key(KEY_ESC);
    gui_input_key('x');
    frames(200);
    CHECK_EQ(host::doom_key_down_count(DKT_ESC), e0);
    CHECK_EQ(host::doom_key_down_count('x'), 0);
    CHECK_EQ(manager_screen(), SCR_APP);

    /* a keyboard that is not a keyboard to the game (a touch screen phone): typed keys are short presses */
    host::kbd_present = 0;
    frames(100);
    int up0 = host::doom_key_down_count(DKT_UP), a0 = host::doom_key_down_count('a');
    gui_input_key(KEY_UP);
    frames(160);
    CHECK_EQ(host::doom_key_down_count(DKT_UP), up0 + 1);
    CHECK_EQ(doom_held(DKT_UP), 0);
    gui_input_key('A');
    frames(160);
    CHECK_EQ(host::doom_key_down_count('a'), a0 + 1);
    gui_input_key(' ');
    frames(160);
    CHECK_EQ(host::doom_key_down_count(DKT_USE), 2);
    gui_input_key(KEY_ENTER);
    frames(160);
    CHECK_EQ(host::doom_key_down_count(DKT_ENTER), 2);
    gui_input_key(KEY_ESC);
    frames(160);
    CHECK_EQ(host::doom_key_down_count(DKT_ESC), e0 + 1);       /* Doom's menu, not the window */
    CHECK_EQ(manager_screen(), SCR_APP);
    gui_input_key(KEY_DELETE);                                  /* nothing for Doom */
    int n0 = host::doom_key_n;
    frames(160);
    CHECK_EQ(host::doom_key_n, n0);

    /* when the game is not running Esc closes the window as in every app, Enter starts it again */
    host::doom_end_after = 2;
    frames(200);
    CHECK_EQ(host::doom_state, DOOM_ENDED);
    unsigned starts = host::doom_starts;
    gui_input_key(KEY_ENTER);
    frames(1000);
    CHECK_EQ(host::doom_starts, starts + 1);
    CHECK_EQ(host::doom_state, DOOM_RUNNING);
    host::doom_end_after = 2;
    frames(200);
    CHECK_EQ(host::doom_state, DOOM_ENDED);
    gui_input_key(KEY_ESC);
    settle(1500);
    CHECK_EQ(manager_screen(), SCR_HOME);
    stop_gui();
}

static void test_doom_edges()
{
    /* a window closed while the engine is still loading, then opened again */
    CHECK_EQ(start_gui(), 0);
    wait_ms(4000);
    unlock();
    doom_tap_icon();
    frames(100);
    CHECK_EQ(host::doom_starts, 0u);
    drag(256, 765, 256, 300, 12);                              /* the navigation gesture */
    settle(1500);
    CHECK_EQ(manager_screen(), SCR_HOME);
    frames(1500);
    CHECK_EQ(host::doom_starts, 0u);                           /* the window is gone: no engine */
    doom_open_running();
    CHECK_EQ(host::doom_starts, 1u);
    CHECK_EQ(host::doom_state, DOOM_RUNNING);

    /* no memory / no WAD: the message is on screen and the window can be closed */
    doom_close_with_x();
    stop_gui();

    CHECK_EQ(start_gui(), 0);
    wait_ms(4000);
    unlock();
    host::doom_start_rc = -1;
    strcpy(host::doom_message, "No WAD: put doom1.wad into ~/games/doom");
    doom_tap_icon();
    settle(1500);
    frames(500);
    CHECK_EQ(host::doom_state, DOOM_ERROR);
    CHECK_EQ(host::doom_starts, 1u);
    doom_close_with_x();
    CHECK_EQ(manager_screen(), SCR_HOME);
    host::doom_start_rc = 0;
    doom_open_running();                                       /* opening again tries again */
    CHECK_EQ(host::doom_starts, 2u);
    CHECK_EQ(host::doom_state, DOOM_RUNNING);

    /* random touches and keys while it runs: never a crash, and a held key is never left behind when the window closes */
    for (int i = 0; i < 400; ++i)
    {
        int x = rnd_range(0, 511), y = rnd_range(40, 735), r = rnd_range(0, 9);
        if (r < 4) ptr(x, y, 1);
        else if (r < 7) ptr(x, y, 0);
        else if (r == 7) gui_input_key(rnd_range(1, 126));
        else if (r == 8) host::doom_menu = !host::doom_menu;
        frames(16 * rnd_range(1, 4));
    }
    ptr(10, 400, 0);
    frames(200);
    CHECK_EQ(manager_screen(), SCR_APP);
    stop_gui();
    int held = 0;
    for (int k = 1; k < 256; ++k) held += doom_held(k) != 0;
    CHECK_EQ(held, 0);
}
