// Player settings, stored as settings.json in the user data folder.
#pragma once

#include "../engine/base/base.h"

struct Settings {
    bool fullscreen = false;
    i32 ui_size = 1;       // 0 small, 1 normal, 2 large, 3 huge
    i32 theme = 0;
    i32 frame_mode = 0;    // 0 VSync, 1 30 fps, 2 60 fps, 3 unlimited
    bool show_fps = false;
    f32 master_volume = 0.8f;
    bool ui_sounds = true;
    i32 graphics = 0;      // 0 full, 1 low, 2 lowest
    bool check_updates = true;
};

Settings& settings();
void settings_load();
void settings_save();
// Applies settings that talk to the platform (full screen, frame rate, volume).
void settings_apply();
f32 ui_size_factor(i32 ui_size);
