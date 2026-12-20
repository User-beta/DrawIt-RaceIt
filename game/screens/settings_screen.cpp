// Settings: display, sound, controls and about.
#include <stdio.h>

#include "../../engine/gfx/gfx.h"
#include "../../engine/input/input.h"
#include "../../engine/platform.h"
#include "../game.h"
#include "../settings.h"
#include "../theme.h"
#include "../updater.h"
#include "version.h"

namespace {

i32 g_tab = 0;

f32 row_gap() { return ui::pt(10); }

Rect next_row(Rect* content, f32 h_pt) {
    Rect r = cut_top(content, ui::pt(h_pt));
    cut_top(content, row_gap());
    return r;
}

void section_title(Rect* content, const char* title) {
    Rect r = cut_top(content, ui::pt(34));
    ui::text(r, title, font::DISPLAY, 19, ui::theme().soft);
    cut_top(content, ui::pt(4));
}

void labelled_chips(Rect* content, const char* id, const char* label, const Str* options, u32 n, i32* value) {
    Rect row = next_row(content, 52);
    Rect lab = cut_left(&row, Min(ui::pt(220), row.w * 0.38f));
    ui::text(rect_inset(lab, ui::pt(10), 0), label, font::UI, ui::SIZE_BODY, ui::theme().ink);
    ui::chips(ui::make_id(id), rect_inset(row, 0, ui::pt(3)), options, n, value);
}

f32 page_display(Rect content) {
    f32 start = content.y;
    Settings& s = settings();
    const ui::Theme& t = ui::theme();
    section_title(&content, "Screen");
    bool fs = s.fullscreen;
    if (ui::toggle(ui::make_id("fullscreen"), next_row(&content, 52), "Full screen  (F11)", &fs)) {
        s.fullscreen = fs;
        plat::window_set_fullscreen(fs);
    }
    const Str sizes[] = {"Small", "Normal", "Large", "Huge"};
    labelled_chips(&content, "ui_size", "Interface size", sizes, 4, &s.ui_size);
    const Str rates[] = {"VSync", "30 fps", "60 fps", "Unlimited"};
    i32 fm = s.frame_mode;
    labelled_chips(&content, "frame_mode", "Frame rate", rates, 4, &fm);
    if (fm != s.frame_mode) {
        s.frame_mode = fm;
        settings_apply();
    }
    ui::toggle(ui::make_id("show_fps"), next_row(&content, 52), "Show frame rate", &s.show_fps);

    cut_top(&content, ui::pt(12));
    section_title(&content, "Look");
    Str names[3];
    for (u32 i = 0; i < theme_count(); i++) names[i] = theme_info(i).name;
    labelled_chips(&content, "theme", "Colour theme", names, theme_count(), &s.theme);
    // Small preview swatches of the selected theme.
    Rect sw = next_row(&content, 40);
    cut_left(&sw, Min(ui::pt(220), sw.w * 0.38f));
    Color cols[] = {t.bg_top, t.panel, t.raised, t.ink, t.accent, t.accent2, t.good, t.bad};
    f32 cw = ui::pt(34);
    for (u32 i = 0; i < ARRAY_COUNT(cols); i++) {
        Rect c(sw.x + (f32)i * (cw + ui::pt(8)), sw.y + ui::pt(4), cw, sw.h - ui::pt(8));
        ui::canvas()->round_rect(c, ui::pt(6), cols[i]);
        ui::canvas()->round_rect_stroke(c, ui::pt(6), Max(1.0f, ui::pt(1)), t.line);
    }
    const Str gfx_opts[] = {"Full", "Low", "Lowest"};
    cut_top(&content, ui::pt(12));
    section_title(&content, "3D graphics");
    labelled_chips(&content, "graphics", "Detail", gfx_opts, 3, &s.graphics);
    const Str scenery_opts[] = {"High", "Medium", "Low"};
    labelled_chips(&content, "scenery", "Scenery", scenery_opts, 3, &s.scenery);
    ui::toggle(ui::make_id("dynamic_res"), next_row(&content, 52), "Keep 60 fps: lower the 3D resolution when needed",
               &s.dynamic_res);
    Rect note = next_row(&content, 24);
    ui::text(rect_inset(note, ui::pt(10), 0), "Lower detail means simpler shadows, less smoothing and nearer simple trees.",
             font::UI, ui::SIZE_SMALL, t.dim);
    Rect note2 = next_row(&content, 24);
    ui::text(rect_inset(note2, ui::pt(10), 0), "Less scenery means fewer trees and a shorter view of buildings and roads.",
             font::UI, ui::SIZE_SMALL, t.dim);
    return content.y - start;
}

f32 page_sound(Rect content) {
    f32 start = content.y;
    Settings& s = settings();
    section_title(&content, "Volume");
    char buf[32];
    snprintf(buf, sizeof(buf), "%d %%", (int)roundf(s.master_volume * 100.0f));
    if (ui::slider(ui::make_id("volume"), next_row(&content, 64), "Master volume", &s.master_volume, 0.0f, 1.0f, 0.05f, buf))
        settings_apply();
    ui::toggle(ui::make_id("ui_sounds"), next_row(&content, 52), "Interface sounds", &s.ui_sounds);
    Rect b = next_row(&content, 48);
    if (ui::button(ui::make_id("test_sound"), Rect(b.x + ui::pt(10), b.y, ui::pt(220), b.h), "Play a test sound",
                   ui::ButtonKind::Secondary, true, ui::Icon::Sound))
        sound_test();
    Rect note = next_row(&content, 44);
    ui::text_wrapped(rect_inset(note, ui::pt(10), 0),
                     "Every sound in the game is synthesised by the game itself, so there are no sound files to download.",
                     font::UI, ui::SIZE_SMALL, ui::theme().dim);
    return content.y - start;
}

f32 page_driving(Rect content) {
    f32 start = content.y;
    Settings& s = settings();
    const ui::Theme& t = ui::theme();
    // The handling chooser is hidden until the code is typed (settings_unlock_check); a hidden
    // Formula setting still applies.
    if (s.handling_unlocked) {
        section_title(&content, "Handling");
        const Str hand[] = {"Standard", "Formula handling (beta)"};
        labelled_chips(&content, "handling", "Car handling", hand, 2, &s.handling);
        Rect note = next_row(&content, 40);
        cut_left(&note, Min(ui::pt(220), note.w * 0.38f));
        ui::text_wrapped(note,
                         s.handling == 1 ? "Experimental: the detailed formula-car model, with more grip, downforce and a car that "
                                           "bites back. Settings and feel may still change."
                                         : "Simple and forgiving. Recommended.",
                         font::UI, ui::SIZE_SMALL, t.dim);
        cut_top(&content, ui::pt(8));
    }
    section_title(&content, "Assists");
    ui::toggle(ui::make_id("as_gears"), next_row(&content, 52), "Automatic gears", &s.assist_auto_gears);
    ui::toggle(ui::make_id("as_abs"), next_row(&content, 52), "Anti-lock brakes", &s.assist_abs);
    ui::toggle(ui::make_id("as_tc"), next_row(&content, 52), "Traction help", &s.assist_traction);
    ui::toggle(ui::make_id("as_stab"), next_row(&content, 52), "Stability help", &s.assist_stability);
    ui::toggle(ui::make_id("as_steer"), next_row(&content, 52), "Steering help", &s.assist_steering);
    cut_top(&content, ui::pt(8));
    section_title(&content, "View");
    const Str cams[] = {"Chase", "Cockpit", "TV"};
    labelled_chips(&content, "camera", "Starting camera", cams, 3, &s.camera);
    const Str units[] = {"km/h", "mph"};
    labelled_chips(&content, "units", "Speed", units, 2, &s.units);
    return content.y - start;
}

void bind_row(Rect* content, const char* action, const char* keys) {
    const ui::Theme& t = ui::theme();
    Rect r = cut_top(content, ui::pt(40));
    Rect a = cut_left(&r, Min(ui::pt(220), r.w * 0.45f));
    ui::text(rect_inset(a, ui::pt(10), 0), action, font::UI, ui::SIZE_BODY, t.ink);
    f32 w = ui::text_width(font::UI_BOLD, ui::SIZE_SMALL, keys) + ui::pt(20);
    Rect k(r.x, r.y + ui::pt(6), w, r.h - ui::pt(12));
    ui::canvas()->round_rect(k, ui::pt(6), t.raised);
    ui::canvas()->round_rect_stroke(k, ui::pt(6), Max(1.0f, ui::pt(1)), t.line);
    ui::text(k, keys, font::UI_BOLD, ui::SIZE_SMALL, t.soft, ui::Align::Center);
}

f32 page_controls(Rect content) {
    f32 start = content.y;
    const ui::Theme& t = ui::theme();
    section_title(&content, "Keyboard (driving)");
    bind_row(&content, "Steer", "A / D   or   \xE2\x86\x90 / \xE2\x86\x92");
    bind_row(&content, "Throttle", "W   or   \xE2\x86\x91");
    bind_row(&content, "Brake / reverse", "S   or   \xE2\x86\x93");
    bind_row(&content, "Handbrake", "Space");
    bind_row(&content, "Gear up / down (manual)", "E / Q   or   Shift / Ctrl");
    bind_row(&content, "Change camera", "C");
    bind_row(&content, "Back on the road", "R");
    bind_row(&content, "Pause", "Esc   or   P");
    Rect note = cut_top(&content, ui::pt(30));
    ui::text(rect_inset(note, ui::pt(10), 0),
             "Controller: left stick steers, triggers drive and brake, A / B change gear, X handbrake, Y camera.", font::UI,
             ui::SIZE_SMALL, t.dim);
    cut_top(&content, ui::pt(16));

    section_title(&content, "Controllers");
    bool any = false;
    for (u32 i = 0; i < input::MAX_GAMEPADS; i++) {
        const input::GamepadState& p = input::gamepad(i);
        if (!p.connected) continue;
        any = true;
        Rect r = cut_top(&content, ui::pt(92));
        cut_top(&content, row_gap());
        ui::canvas()->round_rect(r, ui::pt(ui::theme().radius_small), t.panel_alt);
        Rect in = rect_inset(r, ui::pt(14), ui::pt(10));
        Rect title = cut_top(&in, ui::pt(26));
        char buf[64];
        snprintf(buf, sizeof(buf), "Controller %u", i + 1);
        ui::icon(ui::Icon::Gamepad, cut_left(&title, ui::pt(30)), t.accent);
        ui::text(title, buf, font::UI_BOLD, ui::SIZE_BODY, t.ink);
        cut_top(&in, ui::pt(8));
        const char* labels[4] = {"Steer", "Throttle", "Brake", "Buttons"};
        f32 vals[4] = {p.lx * 0.5f + 0.5f, p.rt, p.lt, p.buttons ? 1.0f : 0.0f};
        f32 cw = in.w / 4.0f;
        for (int k = 0; k < 4; k++) {
            Rect c(in.x + cw * (f32)k, in.y, cw - ui::pt(12), in.h);
            Rect lab = cut_top(&c, ui::pt(20));
            ui::text(lab, labels[k], font::UI, ui::SIZE_SMALL, t.soft);
            ui::progress_bar(Rect(c.x, c.y + ui::pt(4), c.w, ui::pt(8)), vals[k]);
        }
    }
    if (!any) {
        Rect r = cut_top(&content, ui::pt(52));
        ui::icon(ui::Icon::Gamepad, cut_left(&r, ui::pt(44)), t.faint);
        ui::text(r, "No controller connected. Xbox-compatible controllers work out of the box.", font::UI, ui::SIZE_BODY, t.dim);
    }
    return content.y - start;
}

f32 page_about(Rect content) {
    f32 start = content.y;
    const ui::Theme& t = ui::theme();
    Settings& s = settings();
    Rect top = cut_top(&content, ui::pt(56));
    ui::text(top, "DrawIt-RaceIt", font::DISPLAY_BOLD, 30, t.ink);
    Rect ver = cut_top(&content, ui::pt(26));
    ui::text(ver, "Version " DRAWIT_VERSION "  \xC2\xB7  \xC2\xA9 2026 NWorks. All rights reserved.", font::UI, ui::SIZE_BODY, t.soft);
    cut_top(&content, ui::pt(10));
    Rect txt = cut_top(&content, ui::pt(168));
    ui::text_wrapped(txt,
                     "The code, graphics, sounds and cars are made by NWorks; textures and sounds are generated by the "
                     "game itself. The real-world circuit layouts come from OpenStreetMap: map data \xC2\xA9 OpenStreetMap "
                     "contributors, available under the Open Database Licence (openstreetmap.org/copyright); so do the "
                     "land use, roads and buildings around them. Their elevation is produced using Copernicus WorldDEM-30 "
                     "\xC2\xA9 DLR e.V. 2010-2014 and \xC2\xA9 Airbus Defence and Space GmbH 2014-2018 provided under "
                     "COPERNICUS by the European Union and ESA; all rights reserved. Circuits "
                     "are named after their places and are not affiliated with their owners or any championship.",
                     font::UI, ui::SIZE_BODY, t.soft);
    cut_top(&content, ui::pt(8));
    char buf[256];
    snprintf(buf, sizeof(buf), "Graphics: %s", gfx::adapter_name().ptr);
    ui::text(cut_top(&content, ui::pt(26)), buf, font::UI, ui::SIZE_SMALL, t.dim);
    cut_top(&content, ui::pt(16));

    section_title(&content, "Updates");
    ui::toggle(ui::make_id("check_updates"), next_row(&content, 52), "Check for updates when the game starts", &s.check_updates);
    Rect b = next_row(&content, 48);
    Rect act = Rect(b.x + ui::pt(10), b.y, ui::pt(240), b.h);
    Rect msg_r = Rect(b.x + ui::pt(266), b.y, b.w - ui::pt(266), b.h);
    UpdateState us = updater_state();
    const UpdateInfo& ui_info = updater_info();
    StrBuf label;
    switch (us) {
        case UpdateState::Available:
            if (updater_installed_copy()) {
                label = str_format("Download %s", ui_info.version.c_str());
                if (ui::button(ui::make_id("update_dl"), act, label.str(), ui::ButtonKind::Primary, true, ui::Icon::Download)) updater_download();
            } else {
                label = str_format("Get %s", ui_info.version.c_str());
                if (ui::button(ui::make_id("update_page"), act, label.str(), ui::ButtonKind::Primary, true, ui::Icon::Globe))
                    updater_open_download_page();
            }
            break;
        case UpdateState::Downloading:
            ui::button(ui::make_id("update_dl"), act, "Downloading", ui::ButtonKind::Primary, false, ui::Icon::Download);
            break;
        case UpdateState::Ready:
            if (ui::button(ui::make_id("update_go"), act, "Restart and update", ui::ButtonKind::Primary, true, ui::Icon::Refresh))
                updater_install();
            break;
        default:
            if (ui::button(ui::make_id("check_now"), act, "Check for updates", ui::ButtonKind::Secondary,
                           us != UpdateState::Checking, ui::Icon::Refresh))
                updater_check();
            break;
    }
    StrBuf msg;
    updater_message(&msg);
    if (us == UpdateState::Available && !updater_installed_copy()) msg.append(" This copy was not installed, so get it from the download page.");
    if (us == UpdateState::Downloading) {
        f32 p = updater_progress();
        ui::progress_bar(Rect(msg_r.x, msg_r.y + msg_r.h * 0.5f - ui::pt(4), Min(msg_r.w, ui::pt(320)), ui::pt(8)), Max(p, 0.0f));
    } else {
        ui::text_wrapped(msg_r, msg.str(), font::UI, ui::SIZE_SMALL, us == UpdateState::Failed ? t.soft : t.dim);
    }
    if ((us == UpdateState::Available || us == UpdateState::Downloading || us == UpdateState::Ready) && ui_info.notes.count) {
        ui::text(cut_top(&content, ui::pt(26)), "What's new:", font::UI, ui::SIZE_SMALL, t.soft);
        for (u32 i = 0; i < Min((u32)ui_info.notes.count, 6u); i++) {
            StrBuf line = str_format("•  %s", ui_info.notes[i].c_str());
            ui::text_wrapped(cut_top(&content, ui::pt(24)), line.str(), font::UI, ui::SIZE_SMALL, t.dim);
        }
    }
    Rect log_row = next_row(&content, 48);
    if (ui::button(ui::make_id("update_log"), Rect(log_row.x + ui::pt(10), log_row.y, ui::pt(240), log_row.h), "Update log",
                   ui::ButtonKind::Secondary, true, ui::Icon::Info))
        go_to(ScreenId::UpdateLog);
    ui::text(Rect(log_row.x + ui::pt(266), log_row.y, log_row.w - ui::pt(266), log_row.h),
             "Every version and what it brought.", font::UI, ui::SIZE_SMALL, t.dim);
    cut_top(&content, ui::pt(12));

    section_title(&content, "Your files");
    Rect f = next_row(&content, 48);
    if (ui::button(ui::make_id("open_folder"), Rect(f.x + ui::pt(10), f.y, ui::pt(240), f.h), "Open save folder",
                   ui::ButtonKind::Secondary, true, ui::Icon::Folder))
        plat::open_folder(plat::user_data_dir());
    ui::text(cut_top(&content, ui::pt(26)), plat::user_data_dir(), font::UI, ui::SIZE_SMALL, t.dim);
    return content.y - start;
}

}  // namespace

void settings_select_tab(i32 tab) { g_tab = Clamp(tab, 0, 4); }

void screen_settings(Rect area) {
    const ui::Theme& t = ui::theme();
    draw_background(area, false);
    Rect content = screen_margins(area);
    bool back = false;
    content = screen_header(content, "Settings", &back);
    if (back || ui::back_pressed()) {
        go_back();
        return;
    }

    bool narrow = content.w < ui::pt(760);
    Rect nav = narrow ? cut_top(&content, ui::pt(52)) : cut_left(&content, ui::pt(250));
    if (!narrow) cut_left(&content, ui::pt(20));
    else cut_top(&content, ui::pt(12));

    struct Tab {
        const char* name;
        ui::Icon icon;
    };
    const Tab tabs[] = {{"Display", ui::Icon::Display}, {"Sound", ui::Icon::Sound}, {"Driving", ui::Icon::Car},
                        {"Controls", ui::Icon::Gamepad}, {"About", ui::Icon::Info}};
    constexpr i32 TAB_COUNT = 5;
    if (narrow) {
        Str names[TAB_COUNT];
        for (int i = 0; i < TAB_COUNT; i++) names[i] = tabs[i].name;
        ui::chips(ui::make_id("tabs"), nav, names, TAB_COUNT, &g_tab);
    } else {
        for (i32 i = 0; i < TAB_COUNT; i++) {
            Rect r = cut_top(&nav, ui::pt(54));
            cut_top(&nav, ui::pt(6));
            if (ui::list_item(ui::make_id("tab", i), r, tabs[i].name, Str(), g_tab == i, tabs[i].icon)) g_tab = i;
        }
    }

    ui::panel(content);
    Rect view = rect_inset(content, ui::pt(18), ui::pt(16));
    static f32 content_h = 0;
    ui::push_id("page");
    ui::push_id(ui::make_id("tab", g_tab));
    Rect inner = ui::scroll_begin(ui::make_id("scroll"), view, content_h);
    Rect page(inner.x, inner.y, inner.w - ui::pt(12), inner.h);
    f32 used = 0;
    switch (g_tab) {
        case 0: used = page_display(page); break;
        case 1: used = page_sound(page); break;
        case 2: used = page_driving(page); break;
        case 3: used = page_controls(page); break;
        default: used = page_about(page); break;
    }
    ui::scroll_end();
    ui::pop_id();
    ui::pop_id();
    content_h = used + ui::pt(8);
    UNUSED(t);
}
