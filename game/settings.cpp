#include "settings.h"

#include "../engine/audio/audio.h"
#include "../engine/base/log.h"
#include "../engine/io/json.h"
#include "../engine/input/input.h"
#include "../engine/platform.h"
#include "../engine/ui/ui.h"
#include "unlock_code.h"

#include <math.h>

namespace {
Settings g_settings;

StrBuf settings_path() {
    StrBuf p = str_copy(plat::user_data_dir());
    p.append("\\settings.json");
    return p;
}
}  // namespace

Settings& settings() { return g_settings; }

f32 ui_size_factor(i32 ui_size) {
    static const f32 factors[4] = {0.86f, 1.0f, 1.16f, 1.34f};
    return factors[Clamp(ui_size, 0, 3)];
}

void settings_load() {
    StrBuf text;
    if (!plat::file_read_text(settings_path().str(), &text)) return;
    json::Doc doc;
    if (!json::parse(&doc, text.str())) {
        LOG_WARN("settings.json could not be read (%s); using defaults", doc.error.c_str());
        return;
    }
    const json::Value* r = doc.root;
    Settings& s = g_settings;
    s.fullscreen = json::get_bool(r, "fullscreen", s.fullscreen);
    s.ui_size = Clamp(json::get_int(r, "ui_size", s.ui_size), 0, 3);
    s.theme = Clamp(json::get_int(r, "theme", s.theme), 0, 2);
    s.frame_mode = Clamp(json::get_int(r, "frame_mode", s.frame_mode), 0, 3);
    s.show_fps = json::get_bool(r, "show_fps", s.show_fps);
    s.master_volume = Clamp(json::get_f32(r, "master_volume", s.master_volume), 0.0f, 1.0f);
    s.ui_sounds = json::get_bool(r, "ui_sounds", s.ui_sounds);
    s.graphics = Clamp(json::get_int(r, "graphics", s.graphics), 0, 2);
    s.scenery = Clamp(json::get_int(r, "scenery", s.scenery), 0, 2);
    s.dynamic_res = json::get_bool(r, "dynamic_res", s.dynamic_res);
    s.check_updates = json::get_bool(r, "check_updates", s.check_updates);
    s.handling = Clamp(json::get_int(r, "handling", s.handling), 0, 1);
    s.handling_unlocked = json::get_bool(r, "handling_unlocked", s.handling_unlocked);
    s.assist_auto_gears = json::get_bool(r, "assist_auto_gears", s.assist_auto_gears);
    s.assist_abs = json::get_bool(r, "assist_abs", s.assist_abs);
    s.assist_traction = json::get_bool(r, "assist_traction", s.assist_traction);
    s.assist_stability = json::get_bool(r, "assist_stability", s.assist_stability);
    s.assist_steering = json::get_bool(r, "assist_steering", s.assist_steering);
    s.camera = Clamp(json::get_int(r, "camera", s.camera), 0, 2);
    s.units = Clamp(json::get_int(r, "units", s.units), 0, 1);
    s.whats_new_seen.set(json::get_str(r, "whats_new_seen", Str()));
}

void settings_save() {
    const Settings& s = g_settings;
    StrBuf out;
    json::Writer w(&out);
    w.begin_object();
    w.field("version", 1);
    w.field("fullscreen", s.fullscreen);
    w.field("ui_size", s.ui_size);
    w.field("theme", s.theme);
    w.field("frame_mode", s.frame_mode);
    w.field("show_fps", s.show_fps);
    w.field("master_volume", (f64)roundf(s.master_volume * 100.0f) / 100.0);
    w.field("ui_sounds", s.ui_sounds);
    w.field("graphics", s.graphics);
    w.field("scenery", s.scenery);
    w.field("dynamic_res", s.dynamic_res);
    w.field("check_updates", s.check_updates);
    w.field("handling", s.handling);
    w.field("handling_unlocked", s.handling_unlocked);
    w.field("assist_auto_gears", s.assist_auto_gears);
    w.field("assist_abs", s.assist_abs);
    w.field("assist_traction", s.assist_traction);
    w.field("assist_stability", s.assist_stability);
    w.field("assist_steering", s.assist_steering);
    w.field("camera", s.camera);
    w.field("units", s.units);
    w.field("whats_new_seen", s.whats_new_seen.str());
    w.end_object();
    out.append("\n");
    if (!plat::file_write_atomic(settings_path().str(), out.c_str(), out.len())) LOG_WARN("Could not save settings.json");
}

void settings_apply() {
    const Settings& s = g_settings;
    if (!plat::is_headless()) plat::window_set_fullscreen(s.fullscreen);
    switch (s.frame_mode) {
        case 0: plat::set_vsync(true); plat::set_frame_cap(0); break;
        case 1: plat::set_vsync(false); plat::set_frame_cap(30); break;
        case 2: plat::set_vsync(false); plat::set_frame_cap(60); break;
        default: plat::set_vsync(false); plat::set_frame_cap(0); break;
    }
    audio::set_master_volume(s.master_volume);
}

void settings_unlock_check() {
    static UnlockCode code;
    Str typed = input::text_typed();
    if (!typed.len) return;
    if (!unlock_code_feed_text(&code, typed.ptr, typed.len, ui::time())) return;
    if (g_settings.handling_unlocked) return;
    g_settings.handling_unlocked = true;
    settings_save();
    LOG_INFO("Settings: car handling chooser revealed");
    ui::toast("Car handling unlocked: Settings > Driving.");
}
