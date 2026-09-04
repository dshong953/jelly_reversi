#include "audio.h"

#include "raylib.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define AUDIO_SR 22050
#define BGM_SECONDS 26
#define BGM_SAMPLES (AUDIO_SR * BGM_SECONDS)
#define BGM_CHUNK 1024
#define SFX_VOLUME 0.48f
#define SFX_VOLUME_START 0.58f
#define PI2 6.28318530718f

#define FLIP_VOICE_N 8

static AudioStream g_bgm;
static int16_t *g_bgm_pcm;
static int g_bgm_pos;
static int g_bgm_ok;
static Sound g_sfx[SFX_COUNT];
static Sound g_flip_voice[FLIP_VOICE_N];
static int g_flip_voice_i;
static unsigned g_flip_rng;
static int g_ready;
static int g_muted;

static float SoftClip(float x)
{
    if (x > 1.0f) return 1.0f;
    if (x < -1.0f) return -1.0f;
    return x;
}

static int16_t ToS16(float x)
{
    return (int16_t)(SoftClip(x) * 28000.0f);
}

static float EnvADSR(float t, float dur, float a, float d, float s, float r)
{
    float sus_end;
    if (t < 0.0f || t >= dur) return 0.0f;
    if (t < a) return t / a;
    if (t < a + d) return 1.0f - (1.0f - s) * ((t - a) / d);
    sus_end = dur - r;
    if (t < sus_end) return s;
    if (r <= 0.0f) return 0.0f;
    return s * (1.0f - (t - sus_end) / r);
}

static float NoteHz(int midi)
{
    return 440.0f * powf(2.0f, (float)(midi - 69) / 12.0f);
}

static void FillTone(int16_t *dst, int n, float hz, float amp, float a, float d, float s, float r)
{
    int i;
    float dur = (float)n / (float)AUDIO_SR;
    for (i = 0; i < n; i++) {
        float t = (float)i / (float)AUDIO_SR;
        float env = EnvADSR(t, dur, a, d, s, r);
        float ph = PI2 * hz * t;
        float sq = (sinf(ph) >= 0.0f) ? 1.0f : -1.0f;
        float sample = (0.55f * sinf(ph) + 0.35f * sq + 0.10f * sinf(ph * 2.0f)) * amp * env;
        dst[i] = ToS16(sample);
    }
}

static void MixAdd(int16_t *dst, int n, float hz, float amp, float a, float d, float s, float r)
{
    int i;
    float dur = (float)n / (float)AUDIO_SR;
    for (i = 0; i < n; i++) {
        float t = (float)i / (float)AUDIO_SR;
        float env = EnvADSR(t, dur, a, d, s, r);
        float ph = PI2 * hz * t;
        float sq = (sinf(ph) >= 0.0f) ? 1.0f : -1.0f;
        float sample = (0.6f * sinf(ph) + 0.4f * sq) * amp * env;
        float mixed = (float)dst[i] / 28000.0f + sample;
        dst[i] = ToS16(mixed);
    }
}

static void MixAddAt(int16_t *dst, int total, int start, int len, float hz, float amp,
                     float a, float d, float s, float r)
{
    int i;
    float dur;

    if (start < 0 || len <= 0 || start >= total) return;
    if (start + len > total) len = total - start;
    dur = (float)len / (float)AUDIO_SR;
    for (i = 0; i < len; i++) {
        float t = (float)i / (float)AUDIO_SR;
        float env = EnvADSR(t, dur, a, d, s, r);
        float ph = PI2 * hz * t;
        float sq = (sinf(ph) >= 0.0f) ? 1.0f : -1.0f;
        float sample = (0.6f * sinf(ph) + 0.4f * sq) * amp * env;
        float mixed = (float)dst[start + i] / 28000.0f + sample;
        dst[start + i] = ToS16(mixed);
    }
}

static void MixFanfareNoteAt(int16_t *data, int total, int start, float note_dur, int midi, float amp)
{
    int len = (int)(note_dur * (float)AUDIO_SR);
    int i;

    if (start < 0 || len <= 0 || start >= total) return;
    if (start + len > total) len = total - start;
    for (i = 0; i < len; i++) {
        float t = (float)i / (float)AUDIO_SR;
        float env = EnvADSR(t, note_dur, 0.008f, 0.07f, 0.58f, note_dur * 0.38f);
        float hz = NoteHz(midi);
        float ph = PI2 * hz * t;
        float sq = (sinf(ph) >= 0.0f) ? 0.30f : -0.30f;
        float shimmer = 0.07f * sinf(PI2 * 5.5f * t) * env;
        float sample = (0.50f * sinf(ph) + sq + 0.24f * sinf(ph * 2.0f) +
                        0.10f * sinf(ph * 3.0f) + shimmer) * amp * env;
        float mixed = (float)data[start + i] / 28000.0f + sample;
        data[start + i] = ToS16(mixed);
    }
}

static void MixNoise(int16_t *dst, int n, float amp, float a, float d, float s, float r)
{
    int i;
    unsigned seed = 0xA5A5u;
    float dur = (float)n / (float)AUDIO_SR;
    for (i = 0; i < n; i++) {
        float t = (float)i / (float)AUDIO_SR;
        float env = EnvADSR(t, dur, a, d, s, r);
        seed = seed * 1664525u + 1013904223u;
        {
            float noise = ((float)(seed & 0xFFFFu) / 32768.0f) - 1.0f;
            float mixed = (float)dst[i] / 28000.0f + noise * amp * env;
            dst[i] = ToS16(mixed);
        }
    }
}

static Sound MakeSfxTone(float hz, float dur, float amp)
{
    Wave w;
    Sound s;
    int n = (int)(dur * (float)AUDIO_SR);
    int16_t *data;

    if (n < 32) n = 32;
    data = (int16_t *)calloc((size_t)n, sizeof(int16_t));
    if (!data) {
        memset(&s, 0, sizeof(s));
        return s;
    }
    FillTone(data, n, hz, amp, 0.005f, 0.04f, 0.35f, dur * 0.45f);
    w.frameCount = (unsigned int)n;
    w.sampleRate = AUDIO_SR;
    w.sampleSize = 16;
    w.channels = 1;
    w.data = data;
    s = LoadSoundFromWave(w);
    UnloadWave(w);
    return s;
}

static Sound MakeSfxPoisonTick(void)
{
    Wave w;
    Sound s;
    float dur = 0.08f;
    int n = (int)(dur * (float)AUDIO_SR);
    int16_t *data;
    int i;
    const float hz = 330.0f;

    if (n < 32) n = 32;
    data = (int16_t *)calloc((size_t)n, sizeof(int16_t));
    if (!data) {
        memset(&s, 0, sizeof(s));
        return s;
    }
    for (i = 0; i < n; i++) {
        float t = (float)i / (float)AUDIO_SR;
        float env = EnvADSR(t, dur, 0.002f, 0.018f, 0.55f, 0.04f);
        float ph = PI2 * hz * t;
        float sample = (0.85f * sinf(ph) + 0.20f * sinf(ph * 2.0f)) * 0.62f * env;
        data[i] = ToS16(sample);
    }
    w.frameCount = (unsigned int)n;
    w.sampleRate = AUDIO_SR;
    w.sampleSize = 16;
    w.channels = 1;
    w.data = data;
    s = LoadSoundFromWave(w);
    UnloadWave(w);
    return s;
}

static Sound MakeSfxHit(void)
{
    Wave w;
    Sound s;
    int n = (int)(0.14f * (float)AUDIO_SR);
    int16_t *data = (int16_t *)calloc((size_t)n, sizeof(int16_t));
    if (!data) {
        memset(&s, 0, sizeof(s));
        return s;
    }
    FillTone(data, n, 180.0f, 0.55f, 0.001f, 0.03f, 0.2f, 0.08f);
    MixNoise(data, n, 0.45f, 0.001f, 0.02f, 0.15f, 0.09f);
    MixAdd(data, n / 2, 420.0f, 0.25f, 0.001f, 0.02f, 0.1f, 0.05f);
    w.frameCount = (unsigned int)n;
    w.sampleRate = AUDIO_SR;
    w.sampleSize = 16;
    w.channels = 1;
    w.data = data;
    s = LoadSoundFromWave(w);
    UnloadWave(w);
    return s;
}

static Sound MakeSfxAttack(void)
{
    Wave w;
    Sound s;
    int n = (int)(0.16f * (float)AUDIO_SR);
    int i;
    int16_t *data = (int16_t *)calloc((size_t)n, sizeof(int16_t));
    unsigned seed = 0x51CEu;
    float prev = 0.0f;
    float lp = 0.0f;

    if (!data) {
        memset(&s, 0, sizeof(s));
        return s;
    }
    for (i = 0; i < n; i++) {
        float t = (float)i / (float)AUDIO_SR;
        float dur = (float)n / (float)AUDIO_SR;
        float u = t / dur;
        float env = EnvADSR(t, dur, 0.008f, 0.03f, 0.45f, 0.07f);
        float hz = 420.0f + 2600.0f * u * u;
        float white;
        float hp;
        float air;
        float whistle;
        seed = seed * 1664525u + 1013904223u;
        white = ((float)(seed & 0xFFFFu) / 32768.0f) - 1.0f;
        hp = white - prev;
        prev = white;
        lp = lp + (0.22f + 0.7f * u) * (hp - lp);
        air = lp * 0.7f + hp * 0.35f;
        whistle = sinf(PI2 * hz * t) * (0.1f + 0.38f * u);
        data[i] = ToS16((air * 0.72f + whistle) * env);
    }
    w.frameCount = (unsigned int)n;
    w.sampleRate = AUDIO_SR;
    w.sampleSize = 16;
    w.channels = 1;
    w.data = data;
    s = LoadSoundFromWave(w);
    UnloadWave(w);
    return s;
}

static Sound MakeSfxDeath(void)
{
    Wave w;
    Sound s;
    int n = (int)(0.32f * (float)AUDIO_SR);
    int i;
    int16_t *data = (int16_t *)calloc((size_t)n, sizeof(int16_t));
    if (!data) {
        memset(&s, 0, sizeof(s));
        return s;
    }
    for (i = 0; i < n; i++) {
        float t = (float)i / (float)AUDIO_SR;
        float dur = (float)n / (float)AUDIO_SR;
        float env = EnvADSR(t, dur, 0.01f, 0.08f, 0.4f, 0.18f);
        float hz = 380.0f - 260.0f * (t / dur);
        float ph = PI2 * hz * t;
        float sample = (0.7f * sinf(ph) + 0.3f * sinf(ph * 0.5f)) * 0.7f * env;
        data[i] = ToS16(sample);
    }
    w.frameCount = (unsigned int)n;
    w.sampleRate = AUDIO_SR;
    w.sampleSize = 16;
    w.channels = 1;
    w.data = data;
    s = LoadSoundFromWave(w);
    UnloadWave(w);
    return s;
}

static Sound MakeSfxArpeggio(const int *midi, int count, float step, float amp)
{
    Wave w;
    Sound s;
    int n = (int)(((float)count * step + 0.08f) * (float)AUDIO_SR);
    int i, k;
    int16_t *data;

    if (n < 64) n = 64;
    data = (int16_t *)calloc((size_t)n, sizeof(int16_t));
    if (!data) {
        memset(&s, 0, sizeof(s));
        return s;
    }
    for (k = 0; k < count; k++) {
        int start = (int)((float)k * step * (float)AUDIO_SR);
        int len = (int)(0.12f * (float)AUDIO_SR);
        if (start + len > n) len = n - start;
        if (len <= 0) continue;
        for (i = 0; i < len; i++) {
            float t = (float)i / (float)AUDIO_SR;
            float env = EnvADSR(t, (float)len / (float)AUDIO_SR, 0.004f, 0.03f, 0.35f, 0.06f);
            float hz = NoteHz(midi[k]);
            float ph = PI2 * hz * t;
            float sample = sinf(ph) * amp * env;
            float mixed = (float)data[start + i] / 28000.0f + sample;
            data[start + i] = ToS16(mixed);
        }
    }
    w.frameCount = (unsigned int)n;
    w.sampleRate = AUDIO_SR;
    w.sampleSize = 16;
    w.channels = 1;
    w.data = data;
    s = LoadSoundFromWave(w);
    UnloadWave(w);
    return s;
}

/* Upbeat A/B loop: same register, A climbs, B is ostinato/leaps (~26s). */
static void BuildBgmPcm(int16_t *dst, int n)
{
    /* 0 = rest. A: busy G-major bounce. B: space, E-minor hook, not a transpose. */
    static const int melody[] = {
        /* A1 */
        79, 0, 84, 79, 86, 84, 79, 76,
        79, 84, 86, 88, 86, 84, 81, 79,
        76, 79, 84, 0, 86, 84, 79, 72,
        74, 76, 79, 84, 86, 88, 86, 84,
        /* A2 */
        79, 84, 88, 91, 88, 84, 86, 84,
        79, 76, 79, 84, 81, 79, 76, 72,
        74, 76, 79, 81, 84, 86, 84, 79,
        76, 79, 84, 86, 88, 84, 79, 76,
        /* B1 - ostinato + leaps, same register as A */
        84, 84, 0, 79, 81, 0, 84, 0,
        88, 76, 84, 0, 79, 88, 76, 84,
        0, 81, 81, 84, 0, 79, 84, 88,
        76, 84, 0, 88, 81, 0, 79, 76,
        /* B2 - syncopated riff */
        0, 86, 86, 0, 84, 0, 79, 84,
        88, 0, 0, 84, 86, 79, 0, 84,
        81, 81, 0, 88, 76, 84, 0, 79,
        0, 84, 88, 84, 79, 86, 84, 79
    };
    static const int bass[] = {
        /* A - walking */
        43, 43, 50, 50, 48, 48, 55, 55,
        43, 50, 55, 50, 48, 43, 41, 43,
        45, 45, 52, 52, 50, 50, 43, 43,
        48, 43, 50, 55, 53, 50, 48, 43,
        /* B - octave bounce, same register as A */
        43, 55, 43, 55, 48, 55, 43, 50,
        43, 55, 43, 50, 48, 43, 55, 50,
        45, 52, 45, 52, 43, 55, 50, 43,
        48, 55, 43, 50, 55, 48, 43, 55
    };
    /* Eighth notes @ ~150BPM: 0.2s * 128 ~= 25.6s */
    const float step = 0.20f;
    int i, k;
    int melody_n = (int)(sizeof(melody) / sizeof(melody[0]));
    int bass_n = (int)(sizeof(bass) / sizeof(bass[0]));
    int beat_n = (int)((float)n / ((float)AUDIO_SR * step));
    int chord_n = beat_n / 4;

    memset(dst, 0, (size_t)n * sizeof(int16_t));

    for (k = 0; k < melody_n; k++) {
        int start = (int)((float)k * step * (float)AUDIO_SR);
        int is_b = (k >= 64);
        int len = (int)((is_b ? 0.12f : 0.16f) * (float)AUDIO_SR);
        if (melody[k] <= 0) continue;
        if (start >= n) break;
        if (start + len > n) len = n - start;
        for (i = 0; i < len; i++) {
            float t = (float)i / (float)AUDIO_SR;
            float env = EnvADSR(t, (float)len / (float)AUDIO_SR,
                                0.005f, is_b ? 0.02f : 0.03f,
                                is_b ? 0.28f : 0.45f, is_b ? 0.05f : 0.06f);
            float hz = NoteHz(melody[k]);
            float ph = PI2 * hz * t;
            float sq = (sinf(ph) >= 0.0f) ? 0.4f : -0.4f;
            float sample = (0.45f * sinf(ph) + 0.35f * sq + 0.12f * sinf(ph * 2.0f)) * 0.34f * env;
            float mixed = (float)dst[start + i] / 28000.0f + sample;
            dst[start + i] = ToS16(mixed);
        }
    }

    for (k = 0; k < bass_n; k++) {
        int start = (int)((float)k * (step * 2.0f) * (float)AUDIO_SR);
        int len = (int)(0.34f * (float)AUDIO_SR);
        if (start >= n) break;
        if (start + len > n) len = n - start;
        for (i = 0; i < len; i++) {
            float t = (float)i / (float)AUDIO_SR;
            float env = EnvADSR(t, (float)len / (float)AUDIO_SR, 0.008f, 0.05f, 0.55f, 0.1f);
            float hz = NoteHz(bass[k]);
            float ph = PI2 * hz * t;
            float sq = (sinf(ph) >= 0.0f) ? 0.2f : -0.2f;
            float sample = (0.7f * sinf(ph) + 0.2f * sq + 0.15f * sinf(ph * 2.0f)) * 0.28f * env;
            float mixed = (float)dst[start + i] / 28000.0f + sample;
            dst[start + i] = ToS16(mixed);
        }
    }

    /* Kick / clap on 8ths; B accents offbeats more */
    for (k = 0; k < beat_n; k++) {
        int start = (int)((float)k * step * (float)AUDIO_SR);
        int is_b = (k >= 64);
        int strong;
        float amp;
        int len;
        unsigned seed;
        if (is_b)
            strong = ((k % 4) == 1) || ((k % 4) == 3);
        else
            strong = ((k % 2) == 0);
        amp = strong ? 0.32f : (is_b ? 0.10f : 0.14f);
        seed = 0xC0FFu + (unsigned)k * 97u;
        len = (int)(0.045f * (float)AUDIO_SR);
        if (start >= n) break;
        if (start + len > n) len = n - start;
        for (i = 0; i < len; i++) {
            float t = (float)i / (float)AUDIO_SR;
            float env = EnvADSR(t, (float)len / (float)AUDIO_SR, 0.001f, 0.01f, 0.15f, 0.025f);
            float thump = sinf(PI2 * (90.0f + 40.0f * (1.0f - t / ((float)len / (float)AUDIO_SR))) * t);
            seed = seed * 1664525u + 1013904223u;
            {
                float noise = ((float)(seed & 0xFFFFu) / 32768.0f) - 1.0f;
                float sample = (thump * 0.55f + noise * 0.35f) * amp * env;
                float mixed = (float)dst[start + i] / 28000.0f + sample;
                dst[start + i] = ToS16(mixed);
            }
        }
    }

    /* A: G / Am / Bm / C stabs. B: C / F / Am / G, same register, different order */
    for (k = 0; k < chord_n; k++) {
        int start = (int)((float)k * (step * 4.0f) * (float)AUDIO_SR);
        int is_b = (k >= 16);
        int len = (int)(0.28f * (float)AUDIO_SR);
        int chord[3];
        int c;
        int pat = is_b ? ((k - 16) % 4) : (k % 4);
        if (!is_b) {
            if (pat == 0) {
                chord[0] = 67; chord[1] = 71; chord[2] = 74;
            } else if (pat == 1) {
                chord[0] = 69; chord[1] = 72; chord[2] = 76;
            } else if (pat == 2) {
                chord[0] = 71; chord[1] = 74; chord[2] = 79;
            } else {
                chord[0] = 67; chord[1] = 72; chord[2] = 76;
            }
        } else if (pat == 0) {
            chord[0] = 72; chord[1] = 76; chord[2] = 79;
        } else if (pat == 1) {
            chord[0] = 69; chord[1] = 72; chord[2] = 77;
        } else if (pat == 2) {
            chord[0] = 69; chord[1] = 72; chord[2] = 76;
        } else {
            chord[0] = 67; chord[1] = 71; chord[2] = 74;
        }
        if (start >= n) break;
        if (start + len > n) len = n - start;
        for (c = 0; c < 3; c++) {
            for (i = 0; i < len; i++) {
                float t = (float)i / (float)AUDIO_SR;
                float env = EnvADSR(t, (float)len / (float)AUDIO_SR, 0.01f, 0.06f, 0.35f, 0.12f);
                float hz = NoteHz(chord[c]);
                float ph = PI2 * hz * t;
                float sample = (0.55f * sinf(ph) + 0.25f * sinf(ph * 2.0f)) * 0.09f * env;
                float mixed = (float)dst[start + i] / 28000.0f + sample;
                dst[start + i] = ToS16(mixed);
            }
        }
    }
}

static void FeedBgmChunk(void)
{
    int16_t chunk[BGM_CHUNK];
    int i;

    if (!g_bgm_pcm || !g_bgm_ok) return;
    for (i = 0; i < BGM_CHUNK; i++) {
        chunk[i] = g_bgm_pcm[g_bgm_pos];
        g_bgm_pos++;
        if (g_bgm_pos >= BGM_SAMPLES)
            g_bgm_pos = 0;
    }
    UpdateAudioStream(g_bgm, chunk, BGM_CHUNK);
}

static int LoadBgmFromPcm(void)
{
    g_bgm_pcm = (int16_t *)calloc((size_t)BGM_SAMPLES, sizeof(int16_t));
    if (!g_bgm_pcm) return 0;

    BuildBgmPcm(g_bgm_pcm, BGM_SAMPLES);
    g_bgm_pos = 0;
    SetAudioStreamBufferSizeDefault(BGM_CHUNK);
    g_bgm = LoadAudioStream((unsigned int)AUDIO_SR, 16, 1);
    if (g_bgm.buffer == NULL) {
        free(g_bgm_pcm);
        g_bgm_pcm = NULL;
        return 0;
    }
    SetAudioStreamVolume(g_bgm, 0.48f);
    PlayAudioStream(g_bgm);
    FeedBgmChunk();
    FeedBgmChunk();
    g_bgm_ok = 1;
    return 1;
}

static Sound MakeSfxPlace(void)
{
    Wave w;
    Sound s;
    int n = (int)(0.11f * (float)AUDIO_SR);
    int16_t *data = (int16_t *)calloc((size_t)n, sizeof(int16_t));
    if (!data) {
        memset(&s, 0, sizeof(s));
        return s;
    }
    FillTone(data, n, 260.0f, 0.45f, 0.002f, 0.025f, 0.2f, 0.06f);
    MixNoise(data, n, 0.22f, 0.001f, 0.015f, 0.12f, 0.05f);
    MixAdd(data, n / 3, 140.0f, 0.28f, 0.002f, 0.02f, 0.15f, 0.04f);
    w.frameCount = (unsigned int)n;
    w.sampleRate = AUDIO_SR;
    w.sampleSize = 16;
    w.channels = 1;
    w.data = data;
    s = LoadSoundFromWave(w);
    UnloadWave(w);
    return s;
}

static Sound MakeSfxSummon(void)
{
    Wave w;
    Sound s;
    int n = (int)(0.28f * (float)AUDIO_SR);
    int i;
    int16_t *data = (int16_t *)calloc((size_t)n, sizeof(int16_t));
    if (!data) {
        memset(&s, 0, sizeof(s));
        return s;
    }
    for (i = 0; i < n; i++) {
        float t = (float)i / (float)AUDIO_SR;
        float dur = (float)n / (float)AUDIO_SR;
        float env = EnvADSR(t, dur, 0.02f, 0.06f, 0.5f, 0.12f);
        float hz = 320.0f + 480.0f * (t / dur);
        float ph = PI2 * hz * t;
        float sample = sinf(ph) * 0.42f * env + sinf(ph * 2.0f) * 0.12f * env;
        data[i] = ToS16(sample);
    }
    MixAdd(data, n / 2, 660.0f, 0.18f, 0.01f, 0.04f, 0.25f, 0.08f);
    w.frameCount = (unsigned int)n;
    w.sampleRate = AUDIO_SR;
    w.sampleSize = 16;
    w.channels = 1;
    w.data = data;
    s = LoadSoundFromWave(w);
    UnloadWave(w);
    return s;
}

/* Soft bell arpeggio: 또로롱 game-start cue */
static Sound MakeSfxStart(void)
{
    static const int notes[] = { 72, 76, 79, 84, 88 };
    Wave w;
    Sound s;
    float step = 0.085f;
    int count = (int)(sizeof(notes) / sizeof(notes[0]));
    int n = (int)(((float)count * step + 0.22f) * (float)AUDIO_SR);
    int i, k;
    int16_t *data;

    if (n < 64) n = 64;
    data = (int16_t *)calloc((size_t)n, sizeof(int16_t));
    if (!data) {
        memset(&s, 0, sizeof(s));
        return s;
    }
    for (k = 0; k < count; k++) {
        int start = (int)((float)k * step * (float)AUDIO_SR);
        int len = (int)(0.22f * (float)AUDIO_SR);
        if (start + len > n) len = n - start;
        if (len <= 0) continue;
        for (i = 0; i < len; i++) {
            float t = (float)i / (float)AUDIO_SR;
            float env = EnvADSR(t, (float)len / (float)AUDIO_SR, 0.006f, 0.04f, 0.4f, 0.12f);
            float hz = NoteHz(notes[k]);
            float ph = PI2 * hz * t;
            float sample = sinf(ph) * 0.42f * env + sinf(ph * 2.0f) * 0.16f * env
                           + sinf(ph * 3.0f) * 0.06f * env;
            float mixed = (float)data[start + i] / 28000.0f + sample;
            data[start + i] = ToS16(mixed);
        }
    }
    w.frameCount = (unsigned int)n;
    w.sampleRate = AUDIO_SR;
    w.sampleSize = 16;
    w.channels = 1;
    w.data = data;
    s = LoadSoundFromWave(w);
    UnloadWave(w);
    return s;
}

/* One hard pebble click; voices overlap so each flipped stone can tick. */
static Sound MakeSfxFlip(void)
{
    Wave w;
    Sound s;
    int n = (int)(0.042f * (float)AUDIO_SR);
    int i;
    int16_t *data;
    unsigned seed = 0x9E37u;

    if (n < 32) n = 32;
    data = (int16_t *)calloc((size_t)n, sizeof(int16_t));
    if (!data) {
        memset(&s, 0, sizeof(s));
        return s;
    }
    for (i = 0; i < n; i++) {
        float t = (float)i / (float)AUDIO_SR;
        float dur = (float)n / (float)AUDIO_SR;
        float env = EnvADSR(t, dur, 0.0004f, 0.006f, 0.08f, 0.018f);
        float knock;
        float snap;
        float grit;
        seed = seed * 1664525u + 1013904223u;
        knock = sinf(PI2 * 920.0f * t) * expf(-t * 95.0f);
        snap = ((sinf(PI2 * 2100.0f * t) >= 0.0f) ? 1.0f : -1.0f) * expf(-t * 140.0f);
        grit = (((float)(seed & 0xFFFFu) / 32768.0f) - 1.0f) * expf(-t * 80.0f);
        data[i] = ToS16((knock * 0.62f + snap * 0.38f + grit * 0.22f) * env * 1.15f);
    }
    w.frameCount = (unsigned int)n;
    w.sampleRate = AUDIO_SR;
    w.sampleSize = 16;
    w.channels = 1;
    w.data = data;
    s = LoadSoundFromWave(w);
    UnloadWave(w);
    return s;
}

/* Sharp camera-like click for focus target */
static Sound MakeSfxFocus(void)
{
    Wave w;
    Sound s;
    int n = (int)(0.055f * (float)AUDIO_SR);
    int i;
    int16_t *data = (int16_t *)calloc((size_t)n, sizeof(int16_t));
    unsigned seed = 0xC1ACu;

    if (!data) {
        memset(&s, 0, sizeof(s));
        return s;
    }
    for (i = 0; i < n; i++) {
        float t = (float)i / (float)AUDIO_SR;
        float env1 = expf(-t * 120.0f);
        float env2 = (t > 0.018f) ? expf(-(t - 0.018f) * 140.0f) : 0.0f;
        float click1 = ((sinf(PI2 * 2400.0f * t) >= 0.0f) ? 1.0f : -1.0f) * env1;
        float click2 = sinf(PI2 * 1900.0f * t) * env2;
        seed = seed * 1664525u + 1013904223u;
        {
            float grit = (((float)(seed & 0xFFFFu) / 32768.0f) - 1.0f) * env1 * 0.15f;
            data[i] = ToS16(click1 * 0.55f + click2 * 0.4f + grit);
        }
    }
    w.frameCount = (unsigned int)n;
    w.sampleRate = AUDIO_SR;
    w.sampleSize = 16;
    w.channels = 1;
    w.data = data;
    s = LoadSoundFromWave(w);
    UnloadWave(w);
    return s;
}

/* Short triumphant fanfare for Reversi Win Bonus */
static Sound MakeSfxFanfare(void)
{
    static const int notes[] = { 67, 71, 74, 79, 83, 86, 91 };
    Wave w;
    Sound s;
    float step = 0.09f;
    int count = (int)(sizeof(notes) / sizeof(notes[0]));
    int n = (int)(((float)count * step + 0.35f) * (float)AUDIO_SR);
    int i, k;
    int16_t *data;

    if (n < 64) n = 64;
    data = (int16_t *)calloc((size_t)n, sizeof(int16_t));
    if (!data) {
        memset(&s, 0, sizeof(s));
        return s;
    }
    for (k = 0; k < count; k++) {
        int start = (int)((float)k * step * (float)AUDIO_SR);
        int len = (int)(0.28f * (float)AUDIO_SR);
        if (start + len > n) len = n - start;
        if (len <= 0) continue;
        for (i = 0; i < len; i++) {
            float t = (float)i / (float)AUDIO_SR;
            float env = EnvADSR(t, (float)len / (float)AUDIO_SR, 0.01f, 0.05f, 0.55f, 0.12f);
            float hz = NoteHz(notes[k]);
            float ph = PI2 * hz * t;
            float sq = (sinf(ph) >= 0.0f) ? 0.25f : -0.25f;
            float sample = (0.5f * sinf(ph) + 0.25f * sq + 0.2f * sinf(ph * 2.0f)) * 0.42f * env;
            float mixed = (float)data[start + i] / 28000.0f + sample;
            data[start + i] = ToS16(mixed);
        }
    }
    /* Final held chord */
    {
        static const int chord[] = { 67, 71, 74, 79 };
        int start = (int)((float)(count - 1) * step * (float)AUDIO_SR);
        int len = n - start;
        int c;
        if (len > 0) {
            for (c = 0; c < 4; c++) {
                for (i = 0; i < len; i++) {
                    float t = (float)i / (float)AUDIO_SR;
                    float env = EnvADSR(t, (float)len / (float)AUDIO_SR, 0.02f, 0.08f, 0.5f, 0.22f);
                    float hz = NoteHz(chord[c]);
                    float sample = sinf(PI2 * hz * t) * 0.18f * env;
                    float mixed = (float)data[start + i] / 28000.0f + sample;
                    data[start + i] = ToS16(mixed);
                }
            }
        }
    }
    w.frameCount = (unsigned int)n;
    w.sampleRate = AUDIO_SR;
    w.sampleSize = 16;
    w.channels = 1;
    w.data = data;
    s = LoadSoundFromWave(w);
    UnloadWave(w);
    return s;
}

/* Longer victory fanfare for the result screen */
static Sound MakeSfxResultFanfare(void)
{
    static const int phrase1[] = { 60, 64, 67, 72, 76, 79, 84 };
    static const int phrase2[] = { 67, 72, 76, 79, 84, 88, 91 };
    static const int finale[] = { 60, 64, 67, 72, 76, 79, 84, 88 };
    static const int sparkle[] = { 91, 95, 98 };
    Wave w;
    Sound s;
    float step = 0.105f;
    float note_dur = 0.28f;
    float gap = 0.16f;
    int p1n = (int)(sizeof(phrase1) / sizeof(phrase1[0]));
    int p2n = (int)(sizeof(phrase2) / sizeof(phrase2[0]));
    int fn = (int)(sizeof(finale) / sizeof(finale[0]));
    int sn = (int)(sizeof(sparkle) / sizeof(sparkle[0]));
    float chord_dur = 1.25f;
    float total_dur = (float)p1n * step + gap + (float)p2n * step + gap + chord_dur + 0.18f;
    int n = (int)(total_dur * (float)AUDIO_SR);
    int16_t *data;
    int k, c, start;

    if (n < 128) n = 128;
    data = (int16_t *)calloc((size_t)n, sizeof(int16_t));
    if (!data) {
        memset(&s, 0, sizeof(s));
        return s;
    }

    for (k = 0; k < p1n; k++) {
        start = (int)((float)k * step * (float)AUDIO_SR);
        MixFanfareNoteAt(data, n, start, note_dur, phrase1[k], 0.46f);
    }
    for (k = 0; k < p2n; k++) {
        start = (int)(((float)p1n * step + gap) + (float)k * step) * AUDIO_SR;
        MixFanfareNoteAt(data, n, start, note_dur + 0.04f, phrase2[k], 0.50f);
    }

    start = (int)(((float)p1n * step + gap) + (float)p2n * step + gap) * AUDIO_SR;
    for (c = 0; c < fn; c++)
        MixAddAt(data, n, start, (int)(chord_dur * (float)AUDIO_SR),
                 NoteHz(finale[c]), 0.17f, 0.02f, 0.10f, 0.72f, 0.42f);

    for (k = 0; k < sn; k++) {
        int spark_start = start + (int)((chord_dur * 0.55f + (float)k * 0.07f) * (float)AUDIO_SR);
        MixFanfareNoteAt(data, n, spark_start, 0.16f, sparkle[k], 0.34f);
    }

    w.frameCount = (unsigned int)n;
    w.sampleRate = AUDIO_SR;
    w.sampleSize = 16;
    w.channels = 1;
    w.data = data;
    s = LoadSoundFromWave(w);
    UnloadWave(w);
    return s;
}

/* Monotone fanfare when the opponent won the Reversi board */
static Sound MakeSfxResultFanfareFlat(void)
{
    static const int phrase[] = { 64, 67, 69, 72, 74, 72, 69, 67 };
    Wave w;
    Sound s;
    float step = 0.13f;
    float note_dur = 0.24f;
    int count = (int)(sizeof(phrase) / sizeof(phrase[0]));
    int n = (int)(((float)count * step + 0.35f) * (float)AUDIO_SR);
    int16_t *data;
    int k, start;

    if (n < 128) n = 128;
    data = (int16_t *)calloc((size_t)n, sizeof(int16_t));
    if (!data) {
        memset(&s, 0, sizeof(s));
        return s;
    }
    for (k = 0; k < count; k++) {
        start = (int)((float)k * step * (float)AUDIO_SR);
        MixFanfareNoteAt(data, n, start, note_dur, phrase[k], 0.34f);
    }
    w.frameCount = (unsigned int)n;
    w.sampleRate = AUDIO_SR;
    w.sampleSize = 16;
    w.channels = 1;
    w.data = data;
    s = LoadSoundFromWave(w);
    UnloadWave(w);
    return s;
}

/* Somber sting for a match loss */
static Sound MakeSfxResultLose(void)
{
    static const int phrase[] = { 62, 60, 58, 55, 53 };
    Wave w;
    Sound s;
    float step = 0.22f;
    float note_dur = 0.42f;
    int count = (int)(sizeof(phrase) / sizeof(phrase[0]));
    int n = (int)(((float)count * step + 0.55f) * (float)AUDIO_SR);
    int16_t *data;
    int k, start, i, len;

    if (n < 128) n = 128;
    data = (int16_t *)calloc((size_t)n, sizeof(int16_t));
    if (!data) {
        memset(&s, 0, sizeof(s));
        return s;
    }
    for (k = 0; k < count; k++) {
        start = (int)((float)k * step * (float)AUDIO_SR);
        len = (int)(note_dur * (float)AUDIO_SR);
        if (start + len > n) len = n - start;
        if (len <= 0) continue;
        for (i = 0; i < len; i++) {
            float t = (float)i / (float)AUDIO_SR;
            float env = EnvADSR(t, note_dur, 0.03f, 0.12f, 0.48f, 0.28f);
            float hz = NoteHz(phrase[k]);
            float ph = PI2 * hz * t;
            float sample = (0.78f * sinf(ph) + 0.14f * sinf(ph * 2.0f)) * 0.36f * env;
            float mixed = (float)data[start + i] / 28000.0f + sample;
            data[start + i] = ToS16(mixed);
        }
    }
    w.frameCount = (unsigned int)n;
    w.sampleRate = AUDIO_SR;
    w.sampleSize = 16;
    w.channels = 1;
    w.data = data;
    s = LoadSoundFromWave(w);
    UnloadWave(w);
    return s;
}

void Audio_Init(void)
{
    static const int apply_notes[] = { 76, 79, 83, 88 };
    static const int use_notes[] = { 72, 84, 79 };
    int i;

    if (g_ready) return;

    g_sfx[SFX_CLICK] = MakeSfxTone(880.0f, 0.06f, 0.4f);
    g_sfx[SFX_ATTACK] = MakeSfxAttack();
    g_sfx[SFX_HIT] = MakeSfxHit();
    g_sfx[SFX_DEATH] = MakeSfxDeath();
    g_sfx[SFX_ITEM_APPLY] = MakeSfxArpeggio(apply_notes, 4, 0.05f, 0.35f);
    g_sfx[SFX_ITEM_USE] = MakeSfxArpeggio(use_notes, 3, 0.06f, 0.4f);
    g_sfx[SFX_START] = MakeSfxStart();
    g_sfx[SFX_PLACE] = MakeSfxPlace();
    g_sfx[SFX_SUMMON] = MakeSfxSummon();
    g_sfx[SFX_FLIP] = MakeSfxFlip();
    g_sfx[SFX_FOCUS] = MakeSfxFocus();
    g_sfx[SFX_FANFARE] = MakeSfxFanfare();
    g_sfx[SFX_RESULT_FANFARE] = MakeSfxResultFanfare();
    g_sfx[SFX_RESULT_FANFARE_FLAT] = MakeSfxResultFanfareFlat();
    g_sfx[SFX_RESULT_LOSE] = MakeSfxResultLose();
    g_sfx[SFX_POISON_TICK] = MakeSfxPoisonTick();

    for (i = 0; i < SFX_COUNT; i++) {
        float vol = SFX_VOLUME;
        if (i == SFX_START)
            vol = SFX_VOLUME_START;
        if (i == SFX_FANFARE)
            vol = 0.62f;
        if (i == SFX_RESULT_FANFARE)
            vol = 0.72f;
        if (i == SFX_RESULT_FANFARE_FLAT)
            vol = 0.58f;
        if (i == SFX_RESULT_LOSE)
            vol = 0.64f;
        if (i == SFX_POISON_TICK)
            vol = 0.58f;
        SetSoundVolume(g_sfx[i], vol);
    }
    for (i = 0; i < FLIP_VOICE_N; i++) {
        g_flip_voice[i] = LoadSoundAlias(g_sfx[SFX_FLIP]);
        SetSoundVolume(g_flip_voice[i], SFX_VOLUME);
    }
    g_flip_voice_i = 0;
    g_flip_rng = 0xC0FFEEu;

    if (!LoadBgmFromPcm()) {
        memset(&g_bgm, 0, sizeof(g_bgm));
        g_bgm_ok = 0;
    }

    g_muted = 0;
    g_ready = 1;
}

void Audio_Shutdown(void)
{
    int i;
    if (!g_ready) return;

    if (g_bgm_ok) {
        StopAudioStream(g_bgm);
        UnloadAudioStream(g_bgm);
        g_bgm_ok = 0;
    }
    if (g_bgm_pcm) {
        free(g_bgm_pcm);
        g_bgm_pcm = NULL;
    }
    for (i = 0; i < FLIP_VOICE_N; i++) {
        UnloadSoundAlias(g_flip_voice[i]);
        memset(&g_flip_voice[i], 0, sizeof(g_flip_voice[i]));
    }
    for (i = 0; i < SFX_COUNT; i++)
        UnloadSound(g_sfx[i]);
    memset(g_sfx, 0, sizeof(g_sfx));
    memset(&g_bgm, 0, sizeof(g_bgm));
    g_bgm_pos = 0;
    g_ready = 0;
}

void Audio_Update(void)
{
    if (!g_ready || g_muted || !g_bgm_ok) return;
    while (IsAudioStreamProcessed(g_bgm))
        FeedBgmChunk();
}

void Audio_SetMuted(int muted)
{
    g_muted = muted ? 1 : 0;
    if (!g_ready) return;

    if (g_muted) {
        if (g_bgm_ok)
            PauseAudioStream(g_bgm);
        SetMasterVolume(0.0f);
    } else {
        SetMasterVolume(1.0f);
        if (g_bgm_ok) {
            ResumeAudioStream(g_bgm);
            if (!IsAudioStreamPlaying(g_bgm))
                PlayAudioStream(g_bgm);
        }
    }
}

void Audio_Play(SfxId id)
{
    if (!g_ready || g_muted) return;
    if (id < 0 || id >= SFX_COUNT) return;
    PlaySound(g_sfx[id]);
}

void Audio_PlayFlip(void)
{
    Sound *voice;
    float pitch;

    if (!g_ready || g_muted) return;
    g_flip_rng = g_flip_rng * 1664525u + 1013904223u;
    pitch = 0.82f + (float)(g_flip_rng % 29u) / 70.0f;
    voice = &g_flip_voice[g_flip_voice_i];
    g_flip_voice_i = (g_flip_voice_i + 1) % FLIP_VOICE_N;
    SetSoundPitch(*voice, pitch);
    PlaySound(*voice);
}
