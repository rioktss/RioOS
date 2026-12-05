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

#include "gui/internal.h"

/*
 * Sound. The GUI plays four sounds (the alarm, the timer, the ring-back tone of the Phone app, a short "ding" for the volume sliders).
 * Each is a list of tone / silence segments that are synthesised sample by sample (sine with an optional second harmonic, a short
 * attack and release against clicks) and handed to the platform's non-blocking PCM stream one period at a time: sound_tick() is
 * called every GUI frame and writes as many periods as the device has free, so nothing here ever waits for the sound card. The
 * stream is opened when a sound starts and closed 250 ms after the last one ended, so the shell's own `sound` command works
 * whenever the GUI is quiet.
 */

namespace gui {

namespace
{
struct Seg
{
    unsigned short hz;       /* 0 = silence */
    unsigned short ms;
};

const Seg k_alarm[] = {{1046, 120}, {0, 80}, {1046, 120}, {0, 80}, {1046, 120}, {0, 80}, {1046, 120}, {0, 780}};      /* 1500 ms */
const Seg k_timer[] = {{1319, 90}, {0, 70}, {1319, 90}, {0, 70}, {1319, 90}, {0, 1100}};                               /* 1520 ms */
const Seg k_ring[] = {{425, 1000}, {0, 3000}};                                                                         /* the ring-back tone */
const Seg k_ding[] = {{660, 120}, {880, 300}};

struct Pat
{
    const Seg* seg;
    int n;
    int harmonic;            /* second harmonic, 0..256 */
    int decay;               /* the tone fades out over its segment (0..256) */
    int once_ms;             /* how long a non looping play lasts (0 = the whole pattern) */
};

const Pat k_pat[5] = {
    {0, 0, 0, 0, 0},
    {k_ding, 2, 0, 200, 0},                                       /* SOUND_DING */
    {k_ring, 2, 0, 0, 1100},                                      /* SOUND_RINGBACK */
    {k_timer, 6, 90, 0, 0},                                       /* SOUND_TIMER */
    {k_alarm, 8, 70, 0, 0},                                       /* SOUND_ALARM */
};

const int PEAK = 12000;                                            /* of 32767, at volume 100 */
const int CLOSE_AFTER_MS = 250;
const int MAX_SAMPLES = 4096;

int s_present;
int s_open;
uint32_t s_rate;
int s_channels, s_period;
int16_t s_buf[MAX_SAMPLES];
uint32_t s_last_write;
unsigned long long s_mixed;

struct Voice
{
    int id;
    int loop;
    int seg;
    uint32_t pos, len;       /* frames played / length of the segment */
    uint32_t phase, inc;
    uint32_t once_left;      /* frames left of a non looping play (0 = until the pattern ends) */
    int once;
    int gain;                /* Q15 */
    int ended;
} s_v;

int total_len_ok(const Pat& p) { return p.n > 0 && p.seg; }

void begin_segment(uint32_t rate)
{
    const Pat& p = k_pat[s_v.id];
    const Seg& g = p.seg[s_v.seg];
    s_v.pos = 0;
    s_v.len = (uint32_t)((unsigned long long)g.ms * rate / 1000ull);
    if (s_v.len == 0) s_v.len = 1;
    s_v.inc = g.hz ? (uint32_t)(((unsigned long long)g.hz << 32) / rate) : 0u;
}

/* one sample of the current voice (the caller advanced nothing yet) */
int voice_sample()
{
    const Pat& p = k_pat[s_v.id];
    const Seg& g = p.seg[s_v.seg];
    if (!g.hz) return 0;
    int att = (int)(s_rate * 4 / 1000), rel = (int)(s_rate * 8 / 1000);
    int env = 256;
    if ((int)s_v.pos < att) env = (int)s_v.pos * 256 / (att ? att : 1);
    int left = (int)s_v.len - (int)s_v.pos;
    if (left < rel) env = env * left / (rel ? rel : 1);
    if (p.decay) env = env * (256 - p.decay * (int)s_v.pos / (int)s_v.len) / 256;
    int a = sin_q16((int)(s_v.phase >> 16));
    int v = a;
    if (p.harmonic) v = (a * (256 - p.harmonic / 4) + sin_q16((int)((s_v.phase << 1) >> 16)) * p.harmonic / 4) / 256;
    long long out = (long long)v * PEAK >> 16;                      /* +-PEAK */
    out = out * env >> 8;
    out = out * s_v.gain >> 15;
    return (int)out;
}

/* fills one period; returns 1 when the voice ended inside it (the rest of the period is silence) */
int fill_period(int16_t* out, int frames)
{
    for (int i = 0; i < frames; ++i)
    {
        int v = 0;
        if (!s_v.ended)
        {
            v = voice_sample();
            s_v.phase += s_v.inc;
            ++s_v.pos;
            if (s_v.once && s_v.once_left && --s_v.once_left == 0) s_v.ended = 1;
            if (!s_v.ended && s_v.pos >= s_v.len)
            {
                const Pat& p = k_pat[s_v.id];
                ++s_v.seg;
                if (s_v.seg >= p.n)
                {
                    if (s_v.loop)
                        s_v.seg = 0;
                    else
                        s_v.ended = 1;
                }
                if (!s_v.ended) begin_segment(s_rate);
            }
        }
        for (int c = 0; c < s_channels; ++c) out[i * s_channels + c] = (int16_t)v;
    }
    return s_v.ended;
}

void close_stream()
{
    if (s_open)
    {
        plat_audio_close();
        s_open = 0;
    }
}
}   // namespace

void sound_init()
{
    PlatSysInfo si;
    plat_sysinfo(&si);
    s_present = si.has_sound ? 1 : 0;
    s_open = 0;
    s_v.id = SOUND_NONE;
    s_v.ended = 1;
    s_mixed = 0;
}

int sound_present() { return s_present; }
int sound_stream_open() { return s_open; }
unsigned long long sound_frames_mixed() { return s_mixed; }
int sound_playing() { return s_v.id != SOUND_NONE && !s_v.ended ? s_v.id : SOUND_NONE; }

int sound_play(int id, int volume, int loop)
{
    if (id <= SOUND_NONE || id > SOUND_ALARM) return 0;
    if (s_v.id != SOUND_NONE && !s_v.ended && s_v.id > id) return 0;       /* a more important sound is playing */
    volume = clampi(volume, 0, 100);
    if (!s_present) return 0;
    if (!s_open)
    {
        uint32_t rate = 0;
        int ch = 0, period = 0;
        if (plat_audio_open(&rate, &ch, &period) != 0) return 0;
        if (rate < 8000 || ch < 1 || ch > 2 || period < 64 || period * ch > MAX_SAMPLES)
        {
            plat_audio_close();
            return 0;
        }
        s_open = 1;
        s_rate = rate;
        s_channels = ch;
        s_period = period;
    }
    const Pat& p = k_pat[id];
    if (!total_len_ok(p)) return 0;
    s_v.id = id;
    s_v.loop = loop ? 1 : 0;
    s_v.seg = 0;
    s_v.phase = 0;
    s_v.once = !loop && p.once_ms > 0;
    s_v.once_left = s_v.once ? (uint32_t)((unsigned long long)p.once_ms * s_rate / 1000ull) : 0u;
    s_v.gain = volume * volume * 32768 / 10000;
    s_v.ended = 0;
    begin_segment(s_rate);
    s_last_write = plat_millis();
    sound_tick(s_last_write);                    /* pre-buffer right away */
    return 1;
}

void sound_stop(int id)
{
    if (s_v.id == SOUND_NONE) return;
    if (id != SOUND_NONE && s_v.id != id) return;
    s_v.ended = 1;
    s_v.id = SOUND_NONE;
}

void sound_tick(uint32_t now)
{
    if (!s_open) return;
    int guard = 4;
    while (!s_v.ended && guard-- > 0)
    {
        int room = plat_audio_free();
        if (room < 0)
        {
            sound_stop(SOUND_NONE);                // the stream is gone or broken: do not keep a dead sound alive
            close_stream();
            return;
        }
        if (room == 0) break;
        fill_period(s_buf, s_period);
        int rc = plat_audio_write(s_buf, s_period);
        if (rc < 0)
        {
            sound_stop(SOUND_NONE);                // the device went away
            close_stream();
            return;
        }
        if (rc > 0) break;
        s_mixed += (unsigned long long)s_period;
        s_last_write = now;
    }
    if (s_v.ended)
    {
        s_v.id = SOUND_NONE;
        if ((int32_t)(now - s_last_write) >= CLOSE_AFTER_MS) close_stream();
    }
}

void sound_shutdown()
{
    s_v.ended = 1;
    s_v.id = SOUND_NONE;
    close_stream();
}

}   // namespace gui
