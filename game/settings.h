// Player settings, stored as settings.json in the user data folder.
#pragma once

#include "../engine/base/base.h"
#include "../engine/base/str.h"

struct Settings {
    bool fullscreen = false;
    i32 ui_size = 1;       // 0 small, 1 normal, 2 large, 3 huge
    i32 theme = 0;
    i32 frame_mode = 0;    // 0 VSync, 1 30 fps, 2 60 fps, 3 unlimited
    bool show_fps = false;
    f32 master_volume = 0.8f;
    bool ui_sounds = true;
    i32 graphics = 0;      // 0 full, 1 low, 2 lowest
    i32 scenery = 0;       // 0 high, 1 medium, 2 low: trees and how far scenery is drawn (SceneryDensity)
    bool dynamic_res = true;  // lower the 3D resolution when the frame rate would drop below 60 fps
    bool check_updates = true;
    // Driving
    i32 handling = 0;      // 0 Standard, 1 Formula handling (beta)
    bool handling_unlocked = false;  // the "Car handling" chooser is shown (typed 7 7 5 5 4 4, unlock_code.h)
    bool assist_auto_gears = true;
    bool assist_abs = true;
    bool assist_traction = true;
    bool assist_stability = true;
    bool assist_steering = true;
    i32 camera = 0;        // 0 chase, 1 cockpit, 2 TV
    i32 units = 0;         // 0 km/h, 1 mph
    // The newest version whose "What's new" popup was shown (empty: none yet).
    StrBuf whats_new_seen;
};

Settings& settings();
void settings_load();
void settings_save();
// Applies settings that talk to the platform (full screen, frame rate, volume).
void settings_apply();
f32 ui_size_factor(i32 ui_size);
// Feeds this frame's typed text to the hidden-handling code (unlock_code.h); on the code it reveals
// the "Car handling" chooser for good (saved) and shows a toast. Called at most once per frame: by
// game_frame on every menu screen, and by the drive screen's pause menu.
void settings_unlock_check();
