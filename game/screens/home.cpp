// Title screen: logo, main menu and an animated sketch of a circuit being drawn and driven.
#include "../../engine/input/input.h"
#include "../../engine/math/random.h"
#include "../../engine/platform.h"
#include <stdio.h>

#include "../drive_test.h"
#include "../game.h"
#include "../track/track_doc.h"
#include "../track_library.h"
#include "../updater.h"
#include "version.h"

namespace {

constexpr u32 DOODLE_POINTS = 360;

struct Doodle {
    bool built = false;
    Vec2 pts[DOODLE_POINTS];  // unit-sized closed curve
    f32 cum[DOODLE_POINTS + 1];
    f32 total = 0;
    f32 time = 0;
    u32 seed = 7;
};

Doodle d;

// A random closed curve: a circle bent by a few low-frequency waves.
void build_doodle(u32 seed) {
    Rng rng(seed);
    f32 amp[4], ph[4];
    const int freq[4] = {2, 3, 4, 5};
    for (int k = 0; k < 4; k++) {
        amp[k] = rng.range(0.04f, 0.2f) / (f32)(k + 1) * 1.6f;
        ph[k] = rng.range(0.0f, TAU);
    }
    for (u32 i = 0; i < DOODLE_POINTS; i++) {
        f32 a = (f32)i / (f32)DOODLE_POINTS * TAU;
        f32 r = 1.0f;
        for (int k = 0; k < 4; k++) r += amp[k] * sinf((f32)freq[k] * a + ph[k]);
        d.pts[i] = Vec2(cosf(a) * r * 1.18f, sinf(a) * r * 0.86f);
    }
    // Normalise into [-1, 1].
    Vec2 mn(1e9f, 1e9f), mx(-1e9f, -1e9f);
    for (Vec2 p : d.pts) {
        mn = Vec2(Min(mn.x, p.x), Min(mn.y, p.y));
        mx = Vec2(Max(mx.x, p.x), Max(mx.y, p.y));
    }
    Vec2 c = (mn + mx) * 0.5f;
    f32 s = 2.0f / Max(mx.x - mn.x, mx.y - mn.y);
    for (Vec2& p : d.pts) p = (p - c) * s;
    d.cum[0] = 0;
    for (u32 i = 0; i < DOODLE_POINTS; i++) d.cum[i + 1] = d.cum[i] + distance(d.pts[i], d.pts[(i + 1) % DOODLE_POINTS]);
    d.total = d.cum[DOODLE_POINTS];
    d.built = true;
}

// Point and direction at distance s along the curve (wraps around).
void sample(f32 s, Vec2* p, Vec2* dir) {
    s = fmodf(s, d.total);
    if (s < 0) s += d.total;
    u32 lo = 0, hi = DOODLE_POINTS;
    while (hi - lo > 1) {
        u32 mid = (lo + hi) / 2;
        if (d.cum[mid] <= s) lo = mid; else hi = mid;
    }
    Vec2 a = d.pts[lo], b = d.pts[(lo + 1) % DOODLE_POINTS];
    f32 seg = d.cum[lo + 1] - d.cum[lo];
    f32 t = seg > 0 ? (s - d.cum[lo]) / seg : 0;
    *p = lerp(a, b, t);
    *dir = normalize(b - a);
}

void draw_doodle(Rect r) {
    const ui::Theme& t = ui::theme();
    draw2d::Canvas* cv = ui::canvas();
    if (!d.built) build_doodle(d.seed);
    d.time += ui::dt();

    f32 draw_time = 2.6f;
    f32 progress = smoothstep(0.0f, 1.0f, saturate(d.time / draw_time));
    f32 road_in = saturate((d.time - draw_time + 0.2f) / 0.8f);

    Vec2 c = r.center();
    f32 sx = r.w * 0.5f, sy = r.h * 0.5f;
    f32 s = Min(sx, sy * 1.25f);
    auto map = [&](Vec2 p) { return Vec2(c.x + p.x * s, c.y + p.y * s * 0.8f); };

    static Vec2 screen_pts[DOODLE_POINTS + 1];
    for (u32 i = 0; i < DOODLE_POINTS; i++) screen_pts[i] = map(d.pts[i]);
    screen_pts[DOODLE_POINTS] = screen_pts[0];

    // Wide road appearing under the pencil line once the loop is closed.
    if (road_in > 0) {
        f32 road_w = ui::pt(30);
        cv->polyline(screen_pts, DOODLE_POINTS, road_w + ui::pt(8), color_alpha(t.dark ? t.raised : t.line, 0.55f * road_in), true);
        cv->polyline(screen_pts, DOODLE_POINTS, road_w, color_alpha(t.dark ? t.panel_alt : t.panel, 0.95f * road_in), true);
        // Dashed centre line.
        for (u32 i = 0; i < DOODLE_POINTS; i += 8)
            cv->line(screen_pts[i], screen_pts[(i + 3) % DOODLE_POINTS], ui::pt(2), color_alpha(t.soft, 0.35f * road_in));
    }

    // The pencil line being drawn.
    u32 n_drawn = (u32)(progress * (f32)DOODLE_POINTS);
    if (n_drawn >= 2) {
        cv->polyline(screen_pts, Min(n_drawn + 1, DOODLE_POINTS + 1), ui::pt(10), color_alpha(t.accent, 0.12f), false);
        cv->polyline(screen_pts, Min(n_drawn + 1, DOODLE_POINTS + 1), ui::pt(3.5f), t.accent, false);
        if (progress < 1.0f) {
            Vec2 tip = screen_pts[n_drawn];
            cv->circle(tip, ui::pt(9), color_alpha(t.accent, 0.25f));
            cv->circle(tip, ui::pt(5), t.accent);
        }
    }

    // Start / finish line: two rows of chequered squares across the road.
    if (road_in > 0) {
        f32 road_w = ui::pt(30);
        Vec2 p0, dir;
        sample(0, &p0, &dir);
        Vec2 sp = map(p0);
        Vec2 along = normalize(Vec2(dir.x, dir.y * 0.8f));
        Vec2 across = perp(along);
        const int cells = 6;
        f32 cell = road_w / (f32)cells;
        for (int row = 0; row < 2; row++) {
            for (int k = 0; k < cells; k++) {
                Vec2 q = sp + across * (-road_w * 0.5f + cell * ((f32)k + 0.5f)) + along * (cell * ((f32)row - 0.5f));
                Color cc = ((k + row) & 1) ? t.ink : rgba8(12, 14, 20);
                cv->rotated_rect(q, along, Vec2(cell * 0.5f, cell * 0.5f), 0.0f, color_alpha(cc, road_in));
            }
        }
    }

    // A car lapping with a fading trail.
    if (road_in > 0) {
        f32 speed = d.total * 0.11f;
        f32 car_s = (d.time - draw_time) * speed;
        for (int k = 14; k >= 1; k--) {
            Vec2 p, dir;
            sample(car_s - (f32)k * d.total * 0.006f, &p, &dir);
            cv->circle(map(p), ui::pt(4.5f) * (1.0f - (f32)k / 16.0f), color_alpha(t.accent2, 0.5f * road_in * (1.0f - (f32)k / 15.0f)));
        }
        Vec2 p, dir;
        sample(car_s, &p, &dir);
        Vec2 sp = map(p);
        Vec2 sd = normalize(Vec2(dir.x, dir.y * 0.8f));
        Color body = color_alpha(t.accent2, road_in);
        cv->line(sp - sd * ui::pt(7), sp + sd * ui::pt(7), ui::pt(9), body);
        cv->circle(sp + sd * ui::pt(3), ui::pt(2.6f), color_alpha(t.ink, road_in));
    }
}

// Quick race: a freshly generated circuit, straight onto the grid (free practice until rivals arrive).
void quick_race() {
    static const char* const styles[] = {"gp", "flowing", "technical", "street"};
    u32 seed = (u32)(plat::unix_time_ms() & 0x7FFFFFFF);
    TrackDoc doc;
    if (drive_doc_generate(styles[seed % 4], seed / 4 + 1, &doc)) drive_open(doc, 0);
}

}  // namespace

void screen_home(Rect area) {
    const ui::Theme& t = ui::theme();
    draw2d::Canvas* cv = ui::canvas();
    draw_background(area, true);

    Rect content = screen_margins(area);
    bool narrow = content.w < ui::pt(900);
    f32 left_w = narrow ? content.w : Clamp(content.w * 0.42f, ui::pt(380), ui::pt(500));
    Rect left = cut_left(&content, left_w);
    Rect art = content;
    if (!narrow) draw_doodle(rect_inset(art, ui::pt(24), ui::pt(40)));

    // Footer first, so the menu can use whatever height is left.
    Rect foot = cut_bottom(&left, ui::pt(44));
    cut_bottom(&left, ui::pt(16));
    // Short windows: first the tagline goes, then the logo gets smaller; the buttons share the rest.
    const u32 item_count = 5;
    f32 menu_min = (f32)item_count * ui::pt(62) + (f32)(item_count - 1) * ui::pt(10);
    bool show_tag = left.h >= ui::pt(170 + 58) + menu_min;
    bool compact = left.h < ui::pt(170 + 10) + menu_min;
    f32 gap = ui::pt(compact ? 8 : 10);

    // Logo
    Rect logo = cut_top(&left, ui::pt(compact ? 120 : 170));
    f32 big = compact ? 50 : 70;
    f32 lh = ui::line_height(font::DISPLAY_BOLD, big) * 0.86f;
    Rect l1(logo.x, logo.y, logo.w, lh);
    Rect l2(logo.x, logo.y + lh, logo.w, lh);
    ui::text(l1, "DRAW IT.", font::DISPLAY_BOLD, big, t.ink);
    ui::text(l2, "RACE IT.", font::DISPLAY_BOLD, big, t.accent);
    // Hand-drawn underline under the second word.
    f32 uw = ui::text_width(font::DISPLAY_BOLD, big, "RACE IT.");
    Vec2 wave[24];
    for (int i = 0; i < 24; i++) {
        f32 x = (f32)i / 23.0f;
        wave[i] = Vec2(l2.x + x * uw, l2.bottom() + ui::pt(4) + sinf(x * 9.0f) * ui::pt(2.2f) + x * ui::pt(3));
    }
    cv->polyline(wave, 24, ui::pt(4), t.accent2, false);
    if (show_tag) {
        Rect tag = cut_top(&left, ui::pt(36));
        ui::text(tag, "Sketch a circuit with your finger or mouse, then take it for a spin.", font::UI, 16, t.soft);
        cut_top(&left, ui::pt(22));
    } else {
        cut_top(&left, ui::pt(10));
    }

    // Menu
    struct Item {
        const char* title;
        const char* sub;
        ui::Icon icon;
        bool primary;
    };
    char circuits_sub[64];
    snprintf(circuits_sub, sizeof(circuits_sub), "%u real-world circuits to explore", track_count());
    const Item items[item_count] = {
        {"Draw a track", "Sketch, shape and drive your own circuit", ui::Icon::Pencil, true},
        {"Circuits", circuits_sub, ui::Icon::Globe, false},
        {"Quick race", "A fresh track, straight onto the grid", ui::Icon::Flag, false},
        {"Garage", "Your cars, paint and the car builder", ui::Icon::Car, false},
        {"Settings", "Display, sound and controls", ui::Icon::Gear, false},
    };
    f32 item_h = Clamp((left.h - (f32)(item_count - 1) * gap) / (f32)item_count, ui::pt(54), ui::pt(72));
    for (u32 i = 0; i < item_count; i++) {
        Rect r = cut_top(&left, item_h);
        if (ui::menu_button(ui::make_id(items[i].title), r, items[i].icon, items[i].title, items[i].sub, items[i].primary)) {
            switch (i) {
                case 0: go_to(ScreenId::Editor); break;
                case 1: go_to(ScreenId::Tracks); break;
                case 2: quick_race(); break;
                case 3: show_coming_soon("Garage", "Cars, paint and the car builder are on the way.", ui::Icon::Car); break;
                case 4: go_to(ScreenId::Settings); break;
            }
        }
        cut_top(&left, gap);
    }

    // Footer
    Rect quit = cut_left(&foot, ui::pt(120));
    if (ui::button(ui::make_id("quit"), quit, "Quit", ui::ButtonKind::Ghost, true, ui::Icon::Power)) plat::request_quit();
    cut_left(&foot, ui::pt(12));
    {
        // An update found by the automatic check: one button that downloads it, then restarts into it.
        UpdateState us = updater_state();
        if (us == UpdateState::Available || us == UpdateState::Downloading || us == UpdateState::Ready) {
            Rect ub = cut_left(&foot, Min(foot.w, ui::pt(230)));
            cut_left(&foot, ui::pt(12));
            StrBuf label;
            if (us == UpdateState::Available) {
                label = str_format("Update to %s", updater_info().version.c_str());
                if (ui::button(ui::make_id("home_update"), ub, label.str(), ui::ButtonKind::Primary, true, ui::Icon::Download)) {
                    if (updater_installed_copy()) updater_download();
                    else updater_open_download_page();
                }
            } else if (us == UpdateState::Downloading) {
                f32 p = updater_progress();
                label = p >= 0 ? str_format("Downloading %d%%", (int)(p * 100)) : str_copy("Downloading");
                ui::button(ui::make_id("home_update"), ub, label.str(), ui::ButtonKind::Primary, false, ui::Icon::Download);
            } else if (ui::button(ui::make_id("home_update"), ub, "Restart to update", ui::ButtonKind::Primary, true, ui::Icon::Refresh)) {
                updater_install();
            }
        }
    }
    {
        // The version doubles as the way into the update log (also in Settings > About).
        const char* log_label = "v" DRAWIT_VERSION "  \xC2\xB7  Update log";
        f32 lw = ui::text_width(font::UI_BOLD, ui::SIZE_LABEL, log_label) + ui::pt(32);
        if (foot.w >= lw) {
            if (ui::button(ui::make_id("home_update_log"), Rect(foot.x, foot.y, lw, foot.h), log_label, ui::ButtonKind::Ghost))
                go_to(ScreenId::UpdateLog);
        } else if (foot.w >= ui::pt(110)) {
            ui::text(foot, "v" DRAWIT_VERSION "  \xC2\xB7  early build", font::UI, ui::SIZE_SMALL, t.faint);
        }
    }

    if (!narrow) {
        Rect hint = cut_bottom(&art, ui::pt(24));
        ui::text(hint, "Tip: press F11 for full screen", font::UI, ui::SIZE_SMALL, t.faint, ui::Align::Right);
        if (input::key_pressed(input::Key::R) && !ui::text_input_active() && !whats_new_open()) {
            d.seed++;
            d.built = false;
            d.time = 0;
        }
    }
    whats_new_popup(area);
    if (!whats_new_open() && ui::back_pressed()) {
        // Escape on the title screen does nothing on purpose (Quit is a button).
    }
}
