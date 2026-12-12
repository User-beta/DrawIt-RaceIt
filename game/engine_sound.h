// Procedural car sound while driving: engine harmonics from rpm, cylinder count and throttle load,
// tyre squeal from slip, wind from speed and a rumble on kerbs and rough ground. No sound files.
// Silent in headless runs.
#pragma once

#include "../engine/base/base.h"

struct EngineSoundInput {
    f32 rpm = 0;
    f32 idle_rpm = 1000, limiter_rpm = 8000;
    f32 cylinders = 4;     // firing frequency = rpm / 60 * cylinders / 2
    f32 throttle = 0;      // 0..1, load
    f32 slip = 0;          // 0..1, tyre squeal amount
    f32 speed = 0;         // m/s
    f32 rumble = 0;        // 0..1, kerbs and rough surfaces
    f32 volume = 1;        // 0 mutes (pause)
};

void engine_sound_start();
void engine_sound_update(const EngineSoundInput& in);
void engine_sound_stop();
