#include "audio.h"

#include "../base/log.h"
#include "../math/math.h"
#include "../math/random.h"
#include "../platform.h"

namespace audio {

namespace {

constexpr u32 MAX_VOICES = 32;
constexpr u32 MAX_STREAMS = 4;

struct Voice {
    const Sound* sound = nullptr;
    f64 pos = 0;
    f32 step = 1;
    f32 gain_l = 0, gain_r = 0;
    u32 id = 0;
};

struct Stream {
    StreamFn fn = nullptr;
    void* user = nullptr;
    u32 id = 0;
};

struct State {
    plat::Mutex lock;
    Voice voices[MAX_VOICES];
    Stream streams[MAX_STREAMS];
    u32 next_id = 1;
    f32 master = 0.8f;
    f32 master_smooth = 0.8f;
    bool running = false;
};

State g;

void mix(f32* out, u32 frames, void*) {
    memset(out, 0, sizeof(f32) * 2 * frames);
    plat::mutex_lock(&g.lock);
    for (Voice& v : g.voices) {
        if (!v.sound) continue;
        const f32* s = v.sound->samples.data;
        u32 n = v.sound->samples.count;
        for (u32 i = 0; i < frames; i++) {
            u32 i0 = (u32)v.pos;
            if (i0 + 1 >= n) {
                v.sound = nullptr;
                break;
            }
            f32 fr = (f32)(v.pos - (f64)i0);
            f32 x = s[i0] + (s[i0 + 1] - s[i0]) * fr;
            out[i * 2 + 0] += x * v.gain_l;
            out[i * 2 + 1] += x * v.gain_r;
            v.pos += v.step;
        }
    }
    for (Stream& st : g.streams)
        if (st.fn) st.fn(out, frames, st.user);
    f32 target = g.master;
    plat::mutex_unlock(&g.lock);
    // Master volume (smoothed to avoid clicks) and a soft limiter.
    for (u32 i = 0; i < frames; i++) {
        g.master_smooth += (target - g.master_smooth) * 0.002f;
        for (int c = 0; c < 2; c++) {
            f32 x = out[i * 2 + c] * g.master_smooth;
            out[i * 2 + c] = x / (1.0f + fabsf(x) * 0.25f) * 1.0f;
        }
    }
}

}  // namespace

void init() {
    plat::mutex_init(&g.lock);
    g.running = plat::audio_start(SAMPLE_RATE, mix, nullptr);
    if (!g.running) LOG_WARN("Audio output is not available; the game runs without sound");
}

void shutdown() {
    if (g.running) plat::audio_stop();
    g.running = false;
}

void set_master_volume(f32 v) {
    plat::mutex_lock(&g.lock);
    g.master = Clamp(v, 0.0f, 1.0f);
    plat::mutex_unlock(&g.lock);
}

f32 master_volume() { return g.master; }

u32 play(const Sound* sound, f32 volume, f32 pan, f32 pitch) {
    if (!g.running || !sound || sound->samples.count < 2) return 0;
    pan = Clamp(pan, -1.0f, 1.0f);
    f32 a = (pan + 1.0f) * 0.25f * PI;  // constant-power pan
    plat::mutex_lock(&g.lock);
    Voice* slot = nullptr;
    for (Voice& v : g.voices)
        if (!v.sound) {
            slot = &v;
            break;
        }
    u32 id = 0;
    if (slot) {
        slot->sound = sound;
        slot->pos = 0;
        slot->step = Max(0.05f, pitch);
        slot->gain_l = volume * cosf(a);
        slot->gain_r = volume * sinf(a);
        slot->id = id = g.next_id++;
    }
    plat::mutex_unlock(&g.lock);
    return id;
}

void stop_all() {
    plat::mutex_lock(&g.lock);
    for (Voice& v : g.voices) v.sound = nullptr;
    plat::mutex_unlock(&g.lock);
}

u32 stream_start(StreamFn fn, void* user) {
    if (!g.running || !fn) return 0;
    u32 id = 0;
    plat::mutex_lock(&g.lock);
    for (Stream& st : g.streams)
        if (!st.fn) {
            st.fn = fn;
            st.user = user;
            st.id = id = g.next_id++;
            break;
        }
    plat::mutex_unlock(&g.lock);
    return id;
}

void stream_stop(u32 id) {
    if (id == 0) return;
    plat::mutex_lock(&g.lock);
    for (Stream& st : g.streams)
        if (st.id == id) st = Stream();
    plat::mutex_unlock(&g.lock);
}

void synth_tone(Sound* out, Wave wave, f32 f0, f32 f1, f32 seconds, f32 attack, f32 decay_rate, f32 volume) {
    u32 n = (u32)(seconds * (f32)SAMPLE_RATE) + 2;
    out->samples.resize(n);
    Rng rng(1234);
    f64 phase = 0;
    for (u32 i = 0; i < n; i++) {
        f32 t = (f32)i / (f32)SAMPLE_RATE;
        f32 k = seconds > 0 ? t / seconds : 0;
        f32 f = f0 * powf(f1 / f0, k);  // exponential glide
        phase += (f64)f / (f64)SAMPLE_RATE;
        f32 ph = (f32)(phase - floor(phase));
        f32 x = 0;
        switch (wave) {
            case Wave::Sine: x = sinf(ph * TAU); break;
            case Wave::Triangle: x = 1.0f - 4.0f * fabsf(ph - 0.5f); break;
            case Wave::Square: x = ph < 0.5f ? 0.6f : -0.6f; break;
            case Wave::Noise: x = rng.next_f32() * 2.0f - 1.0f; break;
        }
        f32 env = (attack > 0 ? saturate(t / attack) : 1.0f) * expf(-decay_rate * t);
        // Short fade at the very end so that nothing clicks.
        f32 tail = saturate((seconds - t) / 0.004f);
        out->samples[i] = x * env * tail * volume;
    }
}

void synth_mix(Sound* dst, const Sound& src, f32 offset_seconds) {
    u32 off = (u32)(offset_seconds * (f32)SAMPLE_RATE);
    u32 need = off + src.samples.count;
    if (dst->samples.count < need) {
        u32 old = dst->samples.count;
        dst->samples.resize(need);
        for (u32 i = old; i < need; i++) dst->samples[i] = 0;
    }
    for (u32 i = 0; i < src.samples.count; i++) dst->samples[off + i] += src.samples[i];
}

}  // namespace audio
