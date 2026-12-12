// See engine_sound.h. The synthesis runs on the audio thread (engine/audio stream); the game thread
// only hands over target values, which the synth glides towards sample by sample (no clicks).
#include "engine_sound.h"

#include "../engine/audio/audio.h"
#include "../engine/math/math.h"
#include "../engine/platform.h"

namespace {

constexpr f32 SR = (f32)audio::SAMPLE_RATE;

struct Synth {
    // Targets (written by the game thread under the lock).
    plat::Mutex lock;
    EngineSoundInput target;
    // Smoothed values (audio thread only).
    f32 freq = 0, load = 0, slip = 0, speed = 0, rumble = 0, volume = 0, cyl = 4, rev = 0;
    f64 phase = 0;      // engine cycle phase (one unit per firing)
    f64 sub_phase = 0;  // half the firing rate: the uneven beat of few-cylinder engines
    f32 squeal_phase = 0;
    u32 noise = 0x1234567u;
    // Filters.
    f32 bp1 = 0, bp2 = 0;     // squeal band pass
    f32 wind_lp = 0, wind_lp2 = 0;
    f32 rumble_lp = 0;
    f32 out_lp = 0;
    u32 stream = 0;
    bool started = false;
};

Synth g;

f32 next_noise() {
    g.noise ^= g.noise << 13;
    g.noise ^= g.noise >> 17;
    g.noise ^= g.noise << 5;
    return (f32)(g.noise & 0xFFFFFF) / (f32)0x800000 - 1.0f;
}

void synth(f32* out, u32 frames, void*) {
    plat::mutex_lock(&g.lock);
    EngineSoundInput t = g.target;
    plat::mutex_unlock(&g.lock);

    f32 rpm = Clamp(t.rpm, 0.0f, 20000.0f);
    f32 target_freq = rpm / 60.0f * Max(t.cylinders, 1.0f) * 0.5f;
    f32 rev_t = saturate((rpm - t.idle_rpm) / Max(t.limiter_rpm - t.idle_rpm, 1.0f));
    const f32 k = 0.0012f;   // glide per sample (~17 ms)
    const f32 k_slow = 0.0004f;
    for (u32 i = 0; i < frames; i++) {
        g.freq += (target_freq - g.freq) * k;
        g.load += (saturate(t.throttle) - g.load) * k;
        g.slip += (saturate(t.slip) - g.slip) * k;
        g.speed += (Max(t.speed, 0.0f) - g.speed) * k_slow;
        g.rumble += (saturate(t.rumble) - g.rumble) * k;
        g.volume += (saturate(t.volume) - g.volume) * k_slow;
        g.cyl = t.cylinders;
        g.rev += (rev_t - g.rev) * k;

        // Engine: harmonics of the firing frequency. More load brightens the sound and makes it
        // louder; few cylinders add the half-rate beat.
        g.phase += (f64)g.freq / (f64)SR;
        if (g.phase > 1.0e6) g.phase -= 1.0e6;
        g.sub_phase += (f64)g.freq * 0.5 / (f64)SR;
        if (g.sub_phase > 1.0e6) g.sub_phase -= 1.0e6;
        f32 ph = (f32)(g.phase - floor(g.phase));
        f32 sp = (f32)(g.sub_phase - floor(g.sub_phase));
        f32 bright = 0.35f + 0.65f * g.load;
        f32 x = sinf(ph * TAU) * 1.0f + sinf(ph * TAU * 2.0f) * 0.55f * bright + sinf(ph * TAU * 3.0f) * 0.32f * bright +
                sinf(ph * TAU * 4.0f) * 0.20f * bright * bright + sinf(ph * TAU * 6.0f) * 0.10f * bright * bright;
        f32 sub_amt = g.cyl <= 2.0f ? 0.7f : g.cyl <= 4.0f ? 0.35f : 0.15f;
        x += sinf(sp * TAU) * sub_amt;
        // A rasp of noise on every firing pulse, stronger under load.
        f32 pulse = expf(-ph * 7.0f);
        x += next_noise() * pulse * (0.15f + 0.45f * g.load);
        x = x / (1.0f + fabsf(x) * 0.6f);  // soft saturation
        f32 engine_gain = (0.10f + 0.12f * g.load) * (0.75f + 0.35f * g.rev);

        // Tyre squeal: noise through a resonant band pass that wobbles a little in pitch.
        g.squeal_phase += 5.5f / SR;
        if (g.squeal_phase > 1.0f) g.squeal_phase -= 1.0f;
        f32 fc = 820.0f + 90.0f * sinf(g.squeal_phase * TAU);
        f32 f = 2.0f * sinf(PI * fc / SR);
        f32 q = 0.06f;
        f32 n = next_noise();
        g.bp1 += f * g.bp2;
        f32 hp = n - g.bp1 - q * g.bp2;
        g.bp2 += f * hp;
        f32 squeal_amt = smoothstep(0.25f, 0.9f, g.slip) * saturate(g.speed / 8.0f);
        f32 squeal = g.bp2 * 0.05f * squeal_amt;

        // Wind: low-passed noise, rising with the square of speed.
        f32 wn = next_noise();
        g.wind_lp += (wn - g.wind_lp) * 0.06f;
        g.wind_lp2 += (g.wind_lp - g.wind_lp2) * 0.06f;
        f32 wind = g.wind_lp2 * Min(square(g.speed / 70.0f), 1.4f) * 0.45f;

        // Rumble: very low noise on kerbs and gravel.
        g.rumble_lp += (next_noise() - g.rumble_lp) * 0.01f;
        f32 rumble = g.rumble_lp * g.rumble * saturate(g.speed / 10.0f) * 1.6f;

        f32 s = (x * engine_gain + squeal + wind + rumble) * g.volume;
        g.out_lp += (s - g.out_lp) * 0.5f;  // takes the edge off the top end
        out[i * 2 + 0] += g.out_lp;
        out[i * 2 + 1] += g.out_lp;
    }
}

}  // namespace

void engine_sound_start() {
    if (plat::is_headless()) return;
    if (!g.started) {
        plat::mutex_init(&g.lock);
        g.started = true;
    }
    if (g.stream) return;
    g.volume = 0;
    g.freq = 0;
    g.stream = audio::stream_start(synth, nullptr);
}

void engine_sound_update(const EngineSoundInput& in) {
    if (!g.stream) return;
    plat::mutex_lock(&g.lock);
    g.target = in;
    plat::mutex_unlock(&g.lock);
}

void engine_sound_stop() {
    if (!g.stream) return;
    audio::stream_stop(g.stream);
    g.stream = 0;
}
