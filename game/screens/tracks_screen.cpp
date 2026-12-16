// Circuits: browse the built-in real-world layouts by collection.
#include <stdio.h>

#include "../../engine/input/input.h"
#include "../game.h"
#include "../track_library.h"

namespace {

struct State {
    i32 group = 0;
    i32 selected = -1;   // library index
    f32 lap_s = 0;       // animated car position along the selected circuit
    i32 lap_track = -1;
};

State g;

void format_km(char* buf, usize n, f32 m) { snprintf(buf, n, "%.3f km", m / 1000.0f); }

}  // namespace

void tracks_select(Str id) {
    i32 i = track_find(id);
    if (i < 0) return;
    g.selected = i;
    const TrackInfo& t = track_get((u32)i);
    for (u32 k = 0; k < track_group_count(); k++)
        if (str_eq(track_group_get(k).id.str(), t.group.str())) g.group = (i32)k;
}

void draw_track_map(Rect r, const TrackInfo& t, f32 car_s, bool details) {
    const ui::Theme& th = ui::theme();
    draw2d::Canvas* cv = ui::canvas();
    Vec2 size = t.max - t.min;
    f32 scale = Min(r.w / Max(size.x, 1.0f), r.h / Max(size.y, 1.0f));
    Vec2 c = r.center();
    Vec2 mid = (t.min + t.max) * 0.5f;
    auto map = [&](Vec2 p) { return Vec2(c.x + (p.x - mid.x) * scale, c.y - (p.y - mid.y) * scale); };

    // Road: drawn at real width, but never thinner than a few pixels so small maps stay readable.
    f32 road = Max(t.width_m * scale, ui::pt(details ? 7 : 4));
    static Array<Vec2> pts;
    pts.clear();
    for (Vec2 p : t.points) pts.push(map(p));
    if (details && t.pit.count >= 2) {
        static Array<Vec2> pit;
        pit.clear();
        for (Vec2 p : t.pit) pit.push(map(p));
        cv->polyline(pit.data, pit.count, Max(1.5f, road * 0.45f), color_alpha(th.soft, 0.45f), false);
    }
    cv->polyline(pts.data, pts.count, road + ui::pt(details ? 6 : 3), color_alpha(th.accent, 0.16f), true);
    cv->polyline(pts.data, pts.count, road, th.dark ? hex(0x2A3550FF) : hex(0x3A3F4CFF), true);
    cv->polyline(pts.data, pts.count, Max(1.0f, ui::pt(details ? 2.2f : 1.4f)), th.accent, true);

    if (!details) return;

    // Direction arrows every ~1/12 of a lap.
    for (int k = 1; k < 12; k++) {
        Vec2 p, d;
        track_sample(t, t.length_m * (f32)k / 12.0f, &p, &d);
        Vec2 sp = map(p);
        Vec2 sd = normalize(Vec2(d.x, -d.y));
        Vec2 n = perp(sd);
        f32 a = ui::pt(6);
        cv->line(sp + sd * a * 0.6f, sp - sd * a * 0.6f + n * a, ui::pt(2), th.ink);
        cv->line(sp + sd * a * 0.6f, sp - sd * a * 0.6f - n * a, ui::pt(2), th.ink);
    }

    // Start / finish line.
    Vec2 p0, d0;
    track_sample(t, 0, &p0, &d0);
    Vec2 sp = map(p0);
    Vec2 along = normalize(Vec2(d0.x, -d0.y));
    Vec2 across = perp(along);
    f32 w = Max(road * 1.5f, ui::pt(22));
    const int cells = 6;
    cv->rotated_rect(sp, along, Vec2(w / (f32)cells + ui::pt(1.5f), w * 0.5f + ui::pt(1.5f)), ui::pt(2), th.ink);
    f32 cell = w / (f32)cells;
    for (int row = 0; row < 2; row++)
        for (int k = 0; k < cells; k++) {
            Vec2 q = sp + across * (-w * 0.5f + cell * ((f32)k + 0.5f)) + along * (cell * ((f32)row - 0.5f));
            cv->rotated_rect(q, along, Vec2(cell * 0.5f, cell * 0.5f), 0, ((k + row) & 1) ? th.ink : rgba8(12, 14, 20));
        }

    // A car lapping.
    if (car_s >= 0) {
        for (int k = 10; k >= 1; k--) {
            Vec2 p, d;
            track_sample(t, car_s - (f32)k * t.length_m * 0.004f, &p, &d);
            cv->circle(map(p), ui::pt(4.5f) * (1.0f - (f32)k / 12.0f), color_alpha(th.accent2, 0.5f * (1.0f - (f32)k / 11.0f)));
        }
        Vec2 p, d;
        track_sample(t, car_s, &p, &d);
        Vec2 cp = map(p);
        Vec2 cd = normalize(Vec2(d.x, -d.y));
        cv->line(cp - cd * ui::pt(6), cp + cd * ui::pt(6), ui::pt(8), th.accent2);
        cv->circle(cp + cd * ui::pt(2.5f), ui::pt(2.2f), th.ink);
    }
}

void screen_tracks(Rect area) {
    const ui::Theme& t = ui::theme();
    draw_background(area, true);
    Rect content = screen_margins(area);
    bool back = false;
    content = screen_header(content, "Circuits", &back);
    if (back || ui::back_pressed()) {
        go_back();
        return;
    }
    if (track_count() == 0) {
        ui::text(cut_top(&content, ui::pt(40)), "No circuits found in data\\tracks\\world.", font::UI, ui::SIZE_BODY, t.soft);
        return;
    }

    // Collections
    u32 ng = Min(track_group_count(), 6u);
    Str names[6];
    for (u32 i = 0; i < ng; i++) names[i] = track_group_get(i).name.str();
    Rect tabs = cut_top(&content, ui::pt(46));
    tabs.w = Min(tabs.w, ui::pt(200) * (f32)ng);
    if (ui::chips(ui::make_id("groups"), tabs, names, ng, &g.group)) g.selected = -1;
    cut_top(&content, ui::pt(16));
    const TrackGroup& grp = track_group_get((u32)Clamp(g.group, 0, (i32)ng - 1));
    if (g.selected < 0 && grp.tracks.count) g.selected = (i32)grp.tracks[0];

    // List
    Rect list = cut_left(&content, Clamp(content.w * 0.3f, ui::pt(250), ui::pt(340)));
    cut_left(&content, ui::pt(20));
    f32 item_h = ui::pt(58), gap = ui::pt(6);
    ui::push_id(ui::make_id("group", g.group));
    Rect inner = ui::scroll_begin(ui::make_id("list"), list, (f32)grp.tracks.count * (item_h + gap));
    for (u32 i = 0; i < grp.tracks.count; i++) {
        const TrackInfo& tr = track_get(grp.tracks[i]);
        Rect it = cut_top(&inner, item_h);
        cut_top(&inner, gap);
        char title[96], sub[96];
        if (tr.round > 0) snprintf(title, sizeof(title), "%d  \xC2\xB7  %s", tr.round, tr.name.c_str());
        else snprintf(title, sizeof(title), "%s", tr.name.c_str());
        snprintf(sub, sizeof(sub), "%s  \xC2\xB7  %.2f km", tr.country.c_str(), tr.length_m / 1000.0f);
        if (ui::list_item(ui::make_id("trk", (i32)i), Rect(it.x, it.y, it.w - ui::pt(12), it.h), title, sub,
                          g.selected == (i32)grp.tracks[i]))
            g.selected = (i32)grp.tracks[i];
    }
    ui::scroll_end();
    ui::pop_id();

    // Keyboard / controller: up and down move through the list.
    i32 pos = -1;
    for (u32 i = 0; i < grp.tracks.count; i++)
        if ((i32)grp.tracks[i] == g.selected) pos = (i32)i;
    if (!ui::text_input_active() && pos >= 0) {
        if ((input::key_pressed_repeat(input::Key::Down) || input::gamepad_any_pressed(input::GP_DOWN)) && pos + 1 < (i32)grp.tracks.count)
            g.selected = (i32)grp.tracks[(u32)pos + 1];
        if ((input::key_pressed_repeat(input::Key::Up) || input::gamepad_any_pressed(input::GP_UP)) && pos > 0)
            g.selected = (i32)grp.tracks[(u32)pos - 1];
    }

    // Details
    ui::panel(content);
    if (g.selected < 0) return;
    const TrackInfo& tr = track_get((u32)g.selected);
    if (g.lap_track != g.selected) {
        g.lap_track = g.selected;
        g.lap_s = 0;
    }
    // Same on-screen speed for every circuit: about 14 seconds per lap.
    g.lap_s += ui::dt() * tr.length_m / 14.0f;

    Rect in = rect_inset(content, ui::pt(24), ui::pt(20));
    Rect head = cut_top(&in, ui::pt(46));
    ui::text(head, tr.name.str(), font::DISPLAY_BOLD, 32, t.ink);
    Rect sub = cut_top(&in, ui::pt(24));
    ui::text(sub, tr.country.str(), font::UI, ui::SIZE_BODY, t.soft);
    cut_top(&in, ui::pt(10));

    // Stat chips
    Rect stats = cut_top(&in, ui::pt(30));
    char a[48], b[48], c[64];
    format_km(a, sizeof(a), tr.length_m);
    snprintf(b, sizeof(b), "%s", tr.figure8 ? "Figure of eight" : tr.anticlockwise ? "Anticlockwise" : "Clockwise");
    snprintf(c, sizeof(c), "Longest straight %.2f km", tr.longest_straight_m / 1000.0f);
    const char* chips_text[3] = {a, b, c};
    for (const char* s : chips_text) {
        f32 w = ui::text_width(font::UI_BOLD, ui::SIZE_SMALL, s) + ui::pt(24);
        ui::badge(cut_left(&stats, w), s, t.raised, t.ink);
        cut_left(&stats, ui::pt(8));
    }

    Rect foot = cut_bottom(&in, ui::pt(48));
    cut_bottom(&in, ui::pt(10));
    // Credits for the layout, the land around it (OpenStreetMap) and the elevation (Copernicus DEM).
    Rect credit2 = cut_bottom(&in, ui::pt(18));
    Rect credit = cut_bottom(&in, ui::pt(18));
    ui::text(credit, "Layout and land: map data \xC2\xA9 OpenStreetMap contributors (ODbL)", font::UI, ui::SIZE_SMALL - 1, t.dim,
             ui::Align::Right);
    ui::text(credit2, "Elevation: produced using Copernicus WorldDEM-30 \xC2\xA9 DLR e.V. 2010-2014 and \xC2\xA9 Airbus 2014-2018",
             font::UI, ui::SIZE_SMALL - 1, t.dim, ui::Align::Right);
    Rect map_area = rect_inset(in, ui::pt(16), ui::pt(16));
    draw_track_map(map_area, tr, g.lap_s, true);

    Rect b1 = cut_left(&foot, ui::pt(200));
    if (ui::button(ui::make_id("race_here"), b1, "Drive", ui::ButtonKind::Primary, true, ui::Icon::Play)) drive_open_circuit(tr);
    cut_left(&foot, ui::pt(12));
    Rect b2 = cut_left(&foot, ui::pt(200));
    ui::button(ui::make_id("edit_copy"), b2, "Edit a copy", ui::ButtonKind::Secondary, false, ui::Icon::Pencil);
    cut_left(&foot, ui::pt(16));
    ui::text(foot, "Free practice on the real layout.", font::UI, ui::SIZE_SMALL, t.dim);
}
