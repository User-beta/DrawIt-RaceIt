// Interface sounds, synthesised at start-up.
#include "../engine/audio/audio.h"
#include "../engine/platform.h"
#include "game.h"
#include "settings.h"

namespace {

struct Sounds {
    audio::Sound click, toggle, back, tick, test;
    f64 last_tick = 0;
};

Sounds g;

}  // namespace

void sounds_init() {
    audio::Sound a, b;
    audio::synth_tone(&a, audio::Wave::Triangle, 1900, 1150, 0.05f, 0.002f, 60.0f, 0.22f);
    audio::synth_tone(&b, audio::Wave::Noise, 1, 1, 0.012f, 0.0005f, 300.0f, 0.05f);
    audio::synth_mix(&g.click, a, 0);
    audio::synth_mix(&g.click, b, 0);

    audio::synth_tone(&g.toggle, audio::Wave::Sine, 880, 1320, 0.075f, 0.003f, 35.0f, 0.2f);
    audio::synth_tone(&g.back, audio::Wave::Sine, 1100, 620, 0.09f, 0.003f, 30.0f, 0.2f);
    audio::synth_tone(&g.tick, audio::Wave::Sine, 2600, 2400, 0.018f, 0.001f, 120.0f, 0.06f);

    // A short "engine blip": three detuned square waves rising in pitch.
    for (int k = 0; k < 3; k++) {
        audio::Sound s;
        f32 detune = 1.0f + 0.007f * (f32)k;
        audio::synth_tone(&s, audio::Wave::Square, 70.0f * detune, 190.0f * detune, 0.7f, 0.02f, 2.2f, 0.09f);
        audio::synth_mix(&g.test, s, 0);
    }
    audio::Sound pop;
    audio::synth_tone(&pop, audio::Wave::Noise, 1, 1, 0.08f, 0.001f, 45.0f, 0.12f);
    audio::synth_mix(&g.test, pop, 0.68f);
}

void sound_ui(ui::Sound s) {
    if (!settings().ui_sounds) return;
    switch (s) {
        case ui::Sound::Click: audio::play(&g.click, 1.0f); break;
        case ui::Sound::Toggle: audio::play(&g.toggle, 1.0f); break;
        case ui::Sound::Back: audio::play(&g.back, 1.0f); break;
        case ui::Sound::Tick: {
            f64 now = plat::now_seconds();
            if (now - g.last_tick > 0.035) {
                g.last_tick = now;
                audio::play(&g.tick, 1.0f);
            }
            break;
        }
    }
}

void sound_test() { audio::play(&g.test, 1.0f); }
