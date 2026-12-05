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

#ifndef VIRTIO_SND_H
#define VIRTIO_SND_H

#include "types.h"

/* virtio-sound (device id 25): PCM output through the first output stream, blocking playback.
   QEMU: -audiodev <backend>,id=a -device virtio-sound-device,audiodev=a */
struct SndInfo
{
    uint32_t jacks, streams, chmaps;
    int out_stream;              /* index of the output stream in use, -1 if none */
    uint32_t formats_lo;         /* supported sample formats (bit n = VIRTIO_SND_PCM_FMT n), low 32 bits */
    uint32_t rates;              /* supported rates (bit n = VIRTIO_SND_PCM_RATE n) */
    uint8_t channels_min, channels_max;
};

enum
{
    SND_OK = 0,
    SND_E_NODEV = -1,
    SND_E_ARGS = -2,
    SND_E_PARAMS = -3,
    SND_E_PREPARE = -4,
    SND_E_START = -5,
    SND_E_IO = -6,
    SND_E_WAV = -7,
    SND_E_BUSY = -8             /* a stream is open (play_* refuse), or no free period (snd_stream_write) */
};

int snd_init();                                  /* 1 = an output stream is usable */
int snd_present();
const SndInfo* snd_get_info();
/* PCM16 little-endian, interleaved. bytes is rounded down to whole frames. */
int snd_play_pcm16(const void* data, uint32_t bytes, uint32_t rate_hz, uint32_t channels);
/* Sine tone: freq_hz 20..20000, duration in ms (1..60000), volume 1..100 percent. */
int snd_play_tone(uint32_t freq_hz, uint32_t ms, uint32_t volume_pct, uint32_t rate_hz, uint32_t channels);
/* RIFF/WAVE, PCM 16-bit mono/stereo at a supported rate; *frames gets the number of frames played. */
int snd_play_wav(const uint8_t* wav, uint32_t size, uint32_t* frames, uint32_t* rate_hz, uint32_t* channels);
/* Non-blocking stream (used by the GUI): open once, then hand over one period at a time whenever a slot is free; never waits for the
   device. PCM16 little-endian interleaved. The blocking snd_play_* calls return SND_E_BUSY while a stream is open. */
int snd_stream_open(uint32_t rate_hz, uint32_t channels);          /* SND_OK or SND_E_* */
int snd_stream_is_open();
uint32_t snd_stream_period_frames();                               /* frames of one period (the most snd_stream_write takes) */
uint32_t snd_stream_rate();
int snd_stream_free_slots();                                       /* idle periods (completed ones are reclaimed first); -1: no stream open or the queue is broken */
int snd_stream_inflight();                                         /* periods the device still holds */
int snd_stream_write(const int16_t* pcm, uint32_t frames);         /* SND_OK, SND_E_BUSY when every slot is in flight */
void snd_stream_close();                                           /* stop + release (also hands back what the device held) */
uint64_t snd_bytes_played();
uint32_t snd_error_count();
const char* snd_error_text(int rc);

#endif
