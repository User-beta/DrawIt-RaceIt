// Game shell: start-up, the frame loop, screen navigation and headless render tests.
#include "game.h"

#include <stdio.h>
#include <stdlib.h>

#include "../engine/audio/audio.h"
#include "../engine/base/log.h"
#include "../engine/gfx/gfx.h"
#include "../engine/gfx/render3d.h"
#include "../engine/input/input.h"
#include "../engine/perf.h"
#include "../engine/platform.h"
#include "drive_test.h"
#include "engine_sound.h"
#include "settings.h"
#include "theme.h"
#include "track_library.h"
#include "updater.h"
#include "input_script.h"
#include "version.h"

namespace {

struct RenderTest {
    bool active = false;
    StrBuf out_path;
    i32 frames_left = 0;
    bool done = false;
    i32 exit_code = 0;
};

struct Game {
    draw2d::Canvas canvas;
    ScreenId screen = ScreenId::Home;
    ScreenId stack[8];
    u32 depth = 0;
    f32 fade = 1.0f;
    ComingSoonInfo soon;
    RenderTest test;
    f64 shader_check = 0;
    f32 fps_time = 0;
    u32 fps_frames = 0;
    f32 fps_value = 0;
    f32 frame_ms = 0;
    i32 applied_theme = -1;
    f32 last_scale = 1.0f;
    f64 last_frame_start = 0;
};

Game g;

f32 compute_ui_scale(i32 w, i32 h) {
    f32 base = plat::window_dpi_scale() * ui_size_factor(settings().ui_size);
    // Keep at least ~1000 x 600 points of room so that small windows still fit everything.
    f32 fit = Min((f32)w / (1000.0f * base), (f32)h / (600.0f * base));
    if (fit < 1.0f) base *= Max(fit, 0.55f);
    return Max(base, 0.5f);
}

void apply_theme() {
    if (g.applied_theme == settings().theme) return;
    g.applied_theme = settings().theme;
    ui::set_theme(theme_info((u32)settings().theme).theme);
}

void draw_fps(Rect area) {
    const ui::Theme& t = ui::theme();
    char buf[64];
    gfx::Stats st = gfx::stats();
    f32 rs = render3d::resolution_scale();
    if (g.screen == ScreenId::Drive && rs < 1.0f)
        snprintf(buf, sizeof(buf), "%.0f fps  %.1f ms  %u draws  3D %.0f%%", g.fps_value, g.frame_ms, st.draw_calls, rs * 100.0f);
    else
        snprintf(buf, sizeof(buf), "%.0f fps  %.1f ms  %u draws", g.fps_value, g.frame_ms, st.draw_calls);
    f32 w = ui::text_width(font::UI, ui::SIZE_SMALL, buf) + ui::pt(20);
    Rect r(area.right() - w - ui::pt(12), area.y + ui::pt(10), w, ui::pt(26));
    ui::canvas()->round_rect(r, r.h * 0.5f, color_alpha(t.panel, 0.85f));
    ui::text(r, buf, font::UI, ui::SIZE_SMALL, t.soft, ui::Align::Center);
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// Navigation

void go_to(ScreenId screen) {
    if (screen == g.screen) return;
    if (g.screen == ScreenId::Drive) engine_sound_stop();
    if (g.depth < ARRAY_COUNT(g.stack)) g.stack[g.depth++] = g.screen;
    g.screen = screen;
    g.fade = 0.0f;
}

void go_back() {
    if (g.depth == 0) return;
    if (g.screen == ScreenId::Drive) engine_sound_stop();
    g.screen = g.stack[--g.depth];
    g.fade = 0.0f;
    sound_ui(ui::Sound::Back);
    if (g.screen == ScreenId::Home) settings_save();
}

void go_home() {
    if (g.screen == ScreenId::Drive) engine_sound_stop();
    g.depth = 0;
    if (g.screen != ScreenId::Home) {
        g.screen = ScreenId::Home;
        g.fade = 0.0f;
        sound_ui(ui::Sound::Back);
    }
    settings_save();
}

ScreenId current_screen() { return g.screen; }

void show_coming_soon(const char* title, const char* text, ui::Icon icon) {
    g.soon.title = title;
    g.soon.text = text;
    g.soon.icon = icon;
    go_to(ScreenId::ComingSoon);
}

const ComingSoonInfo& coming_soon_info() { return g.soon; }

// ---------------------------------------------------------------------------------------------
// Common drawing

void draw_background(Rect area, bool with_grid) {
    const ui::Theme& t = ui::theme();
    draw2d::Canvas* cv = ui::canvas();
    cv->rect_gradient(area, t.bg_top, t.bg_bottom);
    if (with_grid) {
        // Faint "graph paper" grid: every fourth line a little stronger.
        f32 step = ui::pt(28);
        f32 lw = Max(1.0f, ui::pt(1));
        i32 i = 0;
        for (f32 x = area.x; x < area.right(); x += step, i++)
            cv->rect(Rect(roundf(x), area.y, lw, area.h), (i % 4 == 0) ? t.grid : color_alpha(t.grid, 0.45f));
        i = 0;
        for (f32 y = area.y; y < area.bottom(); y += step, i++)
            cv->rect(Rect(area.x, roundf(y), area.w, lw), (i % 4 == 0) ? t.grid : color_alpha(t.grid, 0.45f));
    }
}

Rect screen_margins(Rect area) {
    f32 mx = Clamp(area.w * 0.045f, ui::pt(20), ui::pt(64));
    f32 my = Clamp(area.h * 0.05f, ui::pt(16), ui::pt(48));
    return rect_inset(area, mx, my);
}

Rect screen_header(Rect area, const char* title, bool* back_clicked) {
    Rect head = cut_top(&area, ui::pt(56));
    Rect b = cut_left(&head, ui::pt(52));
    *back_clicked = ui::icon_button(ui::make_id("header_back"), rect_centered(b, ui::pt(48), ui::pt(48)), ui::Icon::Back);
    cut_left(&head, ui::pt(16));
    ui::text(head, title, font::DISPLAY_BOLD, 34, ui::theme().ink);
    cut_top(&area, ui::pt(20));
    return area;
}

// ---------------------------------------------------------------------------------------------
// Platform entry points

bool game_init(const AppArgs& args) {
    LOG_INFO("DrawIt-RaceIt %s starting", DRAWIT_VERSION);
    settings_load();
    if (args.has("--theme")) settings().theme = Clamp(atoi(StrBuf(args.value("--theme")).c_str()), 0, 2);
    if (args.has("--ui-size")) settings().ui_size = Clamp(atoi(StrBuf(args.value("--ui-size")).c_str()), 0, 3);
    if (args.has("--show-fps")) settings().show_fps = true;
    if (args.has("--graphics")) settings().graphics = Clamp(atoi(StrBuf(args.value("--graphics")).c_str()), 0, 2);
    if (args.has("--scenery")) settings().scenery = Clamp(atoi(StrBuf(args.value("--scenery")).c_str()), 0, 2);
    // Render tests keep their resolution (repeatable pictures) unless asked for.
    if (plat::is_headless()) settings().dynamic_res = args.has("--dynamic-res");
    if (args.has("--perf-log")) perf::enable(true);
    if (args.has("--perf-skip")) perf::set_skip(StrBuf(args.value("--perf-skip")).c_str());

    f64 t0 = plat::now_seconds();
    draw2d::init();
    f64 t1 = plat::now_seconds();
    font::init();
    f64 t2 = plat::now_seconds();
    audio::init();
    sounds_init();
    f64 t3 = plat::now_seconds();
    track_library_load();
    LOG_INFO("Start-up: 2D %.0f ms, fonts %.0f ms, audio %.0f ms, track library %.0f ms", (t1 - t0) * 1000.0,
             (t2 - t1) * 1000.0, (t3 - t2) * 1000.0, (plat::now_seconds() - t3) * 1000.0);
    ui::set_sound_hook(sound_ui);
    apply_theme();
    settings_apply();
    plat::window_set_title("DrawIt-RaceIt");
    updater_init(args);
    whats_new_init(args);

    Str screen = args.value("--screen", "home");
    if (str_eq(screen, "settings")) {
        if (args.has("--tab")) settings_select_tab(atoi(StrBuf(args.value("--tab")).c_str()));
        go_to(ScreenId::Settings);
    }
    else if (str_eq(screen, "gallery")) go_to(ScreenId::Gallery);
    else if (str_eq(screen, "updates")) go_to(ScreenId::UpdateLog);
    else if (str_eq(screen, "tracks")) {
        if (args.has("--track")) tracks_select(args.value("--track"));
        go_to(ScreenId::Tracks);
    }
    else if (str_eq(screen, "editor")) {
        editor_open_generated(args.value("--generator"), (u32)atoi(StrBuf(args.value("--seed", "1")).c_str()));
        if (args.has("--track-file")) {
            StrBuf text;
            TrackDoc doc;
            if (!plat::file_read_text(args.value("--track-file"), &text) || !track_from_json(text.str(), &doc)) return false;
            editor_open_doc(doc);
        }
        go_to(ScreenId::Editor);
    }
    else if (str_eq(screen, "scene3d")) {
        scene3d_apply_args(args);
        go_to(ScreenId::Scene3D);
    }
    else if (str_eq(screen, "drive")) {
        // Render tests: --screen drive [--generator <style> --seed <n> | --track <circuit id>]
        // [--track-file <track.json>] [--camera chase|cockpit|tv] [--handling standard|beta] [--autopilot]
        drive_apply_args(args);
        StrBuf track_text;
        TrackDoc file_doc;
        if (args.has("--track-file")) {
            // A saved track (.json), e.g. a figure-8 for tests; Back returns to Home.
            if (!plat::file_read_text(args.value("--track-file"), &track_text) || !track_from_json(track_text.str(), &file_doc)) return false;
            track_doc_sanitize(&file_doc);
            drive_open(file_doc, 0);
        } else if (args.has("--track")) {
            tracks_select(args.value("--track"));
            go_to(ScreenId::Tracks);
            i32 idx = track_find(args.value("--track"));
            if (idx >= 0) drive_open_circuit(track_get((u32)idx));
        } else {
            editor_open_generated(args.value("--generator", "gp"), (u32)atoi(StrBuf(args.value("--seed", "3")).c_str()));
            go_to(ScreenId::Editor);
            editor_drive();
        }
    }
    else if (str_eq(screen, "soon")) show_coming_soon("Track editor", "Drawing tracks arrives in the next update.", ui::Icon::Pencil);
    g.fade = 1.0f;

    if (args.has("--input-script") && !input_script_load(args.value("--input-script"))) return false;
    if (args.has("--render-test")) {
        g.test.active = true;
        g.test.out_path.set(args.value("--render-test"));
        g.test.frames_left = Max(1, atoi(StrBuf(args.value("--frames", "240")).c_str()));
    }
    return true;
}

void game_frame(f64 dt_) {
    f32 dt = (f32)dt_;
    {
        f64 now = plat::now_seconds();
        if (g.last_frame_start > 0) perf::end_frame(now - g.last_frame_start);
        g.last_frame_start = now;
    }
    if (input_script_active()) {
        i32 bw, bh;
        gfx::backbuffer_size(&bw, &bh);
        input_script_step((f32)bw, (f32)bh, compute_ui_scale(bw, bh));
    }
    input::begin_frame();
#ifndef NDEBUG
    f64 now = plat::now_seconds();
    if (now > g.shader_check) {
        g.shader_check = now + 0.5;
        gfx::reload_changed_shaders();
    }
#endif
    apply_theme();
    if (!plat::is_headless()) settings().fullscreen = plat::window_is_fullscreen();  // F11 / Alt+Enter

    // Frame-rate counter.
    g.fps_time += dt;
    g.fps_frames++;
    if (g.fps_time >= 0.5f) {
        g.fps_value = (f32)g.fps_frames / g.fps_time;
        g.frame_ms = g.fps_time * 1000.0f / (f32)g.fps_frames;
        g.fps_time = 0;
        g.fps_frames = 0;
    }

    i32 w, h;
    gfx::backbuffer_size(&w, &h);
    f32 scale = compute_ui_scale(w, h);
    g.last_scale = scale;
    g.canvas.begin((f32)w, (f32)h);
    ui::begin_frame(&g.canvas, (f32)w, (f32)h, scale, dt);

    if (input::key_pressed(input::Key::F1) && g.screen != ScreenId::Gallery && !whats_new_open()) go_to(ScreenId::Gallery);
    // 7 7 5 5 4 4 reveals the hidden "Car handling" chooser from any menu screen (the drive screen
    // reads it in its pause menu only).
    if (g.screen != ScreenId::Drive) settings_unlock_check();

    Rect area(0, 0, (f32)w, (f32)h);
    g.fade = Min(1.0f, g.fade + dt * 7.0f);
    switch (g.screen) {
        case ScreenId::Home: screen_home(area); break;
        case ScreenId::Settings: screen_settings(area); break;
        case ScreenId::Gallery: screen_gallery(area); break;
        case ScreenId::ComingSoon: screen_coming_soon(area); break;
        case ScreenId::Tracks: screen_tracks(area); break;
        case ScreenId::Editor: screen_editor(area); break;
        case ScreenId::Scene3D: screen_scene3d(area); break;
        case ScreenId::Drive: screen_drive(area); break;
        case ScreenId::UpdateLog: screen_update_log(area); break;
    }
    if (g.fade < 1.0f) g.canvas.rect(area, color_alpha(ui::theme().bg_top, 1.0f - smoothstep(0, 1, g.fade)));
    if (settings().show_fps) draw_fps(area);

    ui::end_frame();
    {
        perf::Scope ps(perf::Ui);
        draw2d::render(g.canvas);
    }

    StrBuf shot;
    if (input_script_take_shot(&shot)) {
        Array<u8> pixels;
        i32 pw, ph;
        if (gfx::read_backbuffer(&pixels, &pw, &ph) && plat::image_write_png(shot.str(), pixels.data, pw, ph))
            LOG_INFO("Script shot written: %s", shot.c_str());
        else
            LOG_ERROR("Script shot failed: %s", shot.c_str());
    }
    if (g.test.active && !g.test.done && !input_script_active()) {
        if (--g.test.frames_left <= 0) {
            Array<u8> pixels;
            i32 pw, ph;
            bool ok = gfx::read_backbuffer(&pixels, &pw, &ph) && plat::image_write_png(g.test.out_path.str(), pixels.data, pw, ph);
            if (ok) {
                LOG_INFO("Render test written: %s (%dx%d)", g.test.out_path.c_str(), pw, ph);
            } else {
                LOG_ERROR("Render test failed to write %s", g.test.out_path.c_str());
            }
            g.test.exit_code = ok ? 0 : 1;
            g.test.done = true;
        }
    }
}

void game_shutdown() {
    if (!plat::is_headless()) settings_save();
    editor_shutdown();
    drive_shutdown();
    audio::shutdown();
    font::shutdown();
    render3d::shutdown();
    draw2d::shutdown();
}

bool game_command_line(const AppArgs& args, i32* exit_code) {
    if (drive_test_command_line(args, exit_code)) return true;
    return updater_command_line(args, exit_code);
}

bool game_headless_done(i32* exit_code) {
    if (!g.test.active) {
        *exit_code = 0;
        return true;
    }
    *exit_code = g.test.exit_code;
    return g.test.done;
}
