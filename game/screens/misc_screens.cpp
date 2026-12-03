// "Coming soon" placeholder and the widget gallery (F1) used to check the interface.
#include <stdio.h>

#include "../../engine/base/str.h"
#include "../game.h"

void screen_coming_soon(Rect area) {
    const ui::Theme& t = ui::theme();
    draw_background(area, true);
    Rect content = screen_margins(area);
    bool back = false;
    const ComingSoonInfo& info = coming_soon_info();
    content = screen_header(content, info.title, &back);
    if (back || ui::back_pressed()) {
        go_back();
        return;
    }
    f32 w = Min(content.w, ui::pt(560));
    f32 h = ui::pt(330);
    Rect card = rect_centered(content, w, h);
    card.y = Max(content.y, card.y - ui::pt(40));
    ui::panel(card);
    Rect in = rect_inset(card, ui::pt(32), ui::pt(28));
    Rect ic = cut_top(&in, ui::pt(76));
    f32 pulse = 0.5f + 0.5f * sinf(ui::time() * 2.4f);
    Vec2 c(ic.x + ui::pt(38), ic.center().y);
    ui::canvas()->circle(c, ui::pt(34) + pulse * ui::pt(4), color_alpha(t.accent, 0.12f));
    ui::canvas()->circle(c, ui::pt(30), color_alpha(t.accent, 0.18f));
    ui::icon(info.icon, Rect(c.x - ui::pt(18), c.y - ui::pt(18), ui::pt(36), ui::pt(36)), t.accent, 2.4f);
    ui::badge(Rect(ic.x + ui::pt(88), c.y - ui::pt(14), ui::pt(120), ui::pt(28)), "IN THE WORKS", color_alpha(t.accent2, 0.2f), t.accent2);
    cut_top(&in, ui::pt(12));
    ui::text(cut_top(&in, ui::pt(40)), info.title, font::DISPLAY_BOLD, 30, t.ink);
    cut_top(&in, ui::pt(6));
    ui::text_wrapped(cut_top(&in, ui::pt(90)), info.text, font::UI, 16, t.soft);
    Rect b = cut_bottom(&in, ui::pt(48));
    if (ui::button(ui::make_id("soon_back"), Rect(b.x, b.y, ui::pt(200), b.h), "Back to the menu", ui::ButtonKind::Primary,
                   true, ui::Icon::Back))
        go_back();
}

void screen_gallery(Rect area) {
    const ui::Theme& t = ui::theme();
    draw_background(area, true);
    Rect content = screen_margins(area);
    bool back = false;
    content = screen_header(content, "Interface gallery", &back);
    if (back || ui::back_pressed()) {
        go_back();
        return;
    }
    static bool flag_a = true, flag_b = false;
    static f32 value = 0.35f;
    static i32 chip = 1;
    static StrBuf name("Sunday Loop");
    static i32 selected = 0;

    Rect left = cut_left(&content, content.w * 0.5f - ui::pt(10));
    cut_left(&content, ui::pt(20));
    Rect right = content;

    ui::panel(left);
    Rect l = rect_inset(left, ui::pt(20), ui::pt(18));
    ui::text(cut_top(&l, ui::pt(34)), "Buttons", font::DISPLAY, 19, t.soft);
    Rect row = cut_top(&l, ui::pt(48));
    f32 bw = (row.w - ui::pt(24)) / 3.0f;
    ui::button(ui::make_id("b1"), cut_left(&row, bw), "Primary", ui::ButtonKind::Primary, true, ui::Icon::Play);
    cut_left(&row, ui::pt(12));
    ui::button(ui::make_id("b2"), cut_left(&row, bw), "Secondary", ui::ButtonKind::Secondary);
    cut_left(&row, ui::pt(12));
    ui::button(ui::make_id("b3"), row, "Danger", ui::ButtonKind::Danger, true, ui::Icon::Trash);
    cut_top(&l, ui::pt(12));
    row = cut_top(&l, ui::pt(48));
    ui::button(ui::make_id("b4"), cut_left(&row, bw), "Ghost", ui::ButtonKind::Ghost);
    cut_left(&row, ui::pt(12));
    ui::button(ui::make_id("b5"), cut_left(&row, bw), "Disabled", ui::ButtonKind::Primary, false);
    cut_left(&row, ui::pt(12));
    if (ui::button(ui::make_id("b6"), row, "Toast", ui::ButtonKind::Secondary, true, ui::Icon::Info)) ui::toast("Saved: Sunday Loop");
    cut_top(&l, ui::pt(16));
    ui::text(cut_top(&l, ui::pt(34)), "Controls", font::DISPLAY, 19, t.soft);
    ui::toggle(ui::make_id("ta"), cut_top(&l, ui::pt(50)), "Rain", &flag_a);
    ui::toggle(ui::make_id("tb"), cut_top(&l, ui::pt(50)), "Safety car", &flag_b);
    char buf[32];
    snprintf(buf, sizeof(buf), "%.0f m", 300.0f + value * 3700.0f);
    ui::slider(ui::make_id("s"), cut_top(&l, ui::pt(64)), "Track length", &value, 0, 1, 0, buf);
    const Str opts[] = {"Gravel", "Tarmac", "Grass"};
    ui::chips(ui::make_id("c"), cut_top(&l, ui::pt(46)), opts, 3, &chip);
    cut_top(&l, ui::pt(12));
    ui::text_field(ui::make_id("name"), cut_top(&l, ui::pt(46)), &name, 32, "Track name");

    ui::panel(right);
    Rect r = rect_inset(right, ui::pt(20), ui::pt(18));
    ui::text(cut_top(&r, ui::pt(34)), "Icons", font::DISPLAY, 19, t.soft);
    Rect icons = cut_top(&r, ui::pt(96));
    for (int i = 1; i <= (int)ui::Icon::Refresh; i++) {
        int col = (i - 1) % 11, rowi = (i - 1) / 11;
        Rect ir(icons.x + (f32)col * ui::pt(44), icons.y + (f32)rowi * ui::pt(44), ui::pt(36), ui::pt(36));
        ui::canvas()->round_rect(ir, ui::pt(6), t.panel_alt);
        ui::icon((ui::Icon)i, rect_inset(ir, ui::pt(6)), t.ink);
    }
    ui::text(cut_top(&r, ui::pt(34)), "List", font::DISPLAY, 19, t.soft);
    Rect list_view = r;
    const char* tracks[] = {"Sunday Loop", "Harbour Sprint", "Pine Hills", "Night Figure 8", "Quarry Rally", "Kart Kingdom", "Long Straight", "Hairpin Heaven"};
    Rect inner = ui::scroll_begin(ui::make_id("list"), list_view, (f32)ARRAY_COUNT(tracks) * ui::pt(62));
    for (i32 i = 0; i < (i32)ARRAY_COUNT(tracks); i++) {
        Rect it = cut_top(&inner, ui::pt(56));
        cut_top(&inner, ui::pt(6));
        char sub[48];
        snprintf(sub, sizeof(sub), "%.2f km  \xC2\xB7  %d corners", 1.2 + i * 0.37, 7 + i * 2);
        if (ui::list_item(ui::make_id("trk", i), Rect(it.x, it.y, it.w - ui::pt(12), it.h), tracks[i], sub, selected == i, ui::Icon::Flag))
            selected = i;
    }
    ui::scroll_end();
}
