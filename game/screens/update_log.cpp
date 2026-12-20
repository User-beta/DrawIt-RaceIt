// "What's new" popup (once after each update, over the title screen) and the update log screen
// (every version and what it brought, newest first). Both read the release notes built into the
// game (RELEASE_NOTES.md, see release_notes.h).
#include "../../engine/base/log.h"
#include "../../engine/input/input.h"
#include "../../engine/platform.h"
#include "../game.h"
#include "../release_notes.h"
#include "../settings.h"
#include "release_notes_text.h"
#include "version.h"

namespace {

const ui::Id WHATS_NEW_MODAL = 0x77686174735f6e65ull;

struct WhatsNew {
    bool pending = false;  // open the popup the next time the title screen is drawn
    Array<u32> shown;      // indices into the notes, newest first
};

WhatsNew wn;

const ReleaseNotes& notes() {
    static ReleaseNotes rn;
    static bool loaded = false;
    if (!loaded) {
        loaded = true;
        if (!release_notes_parse(Str(RELEASE_NOTES_TEXT, sizeof(RELEASE_NOTES_TEXT) - 1), &rn))
            LOG_WARN("Release notes: no versions found");
    }
    return rn;
}

struct NotesStyle {
    bool headings = true;    // a version number above each version's bullets
    f32 heading_size = 26;   // pt
    bool rules = false;      // a thin line between versions
    Color heading_ink;
    Color ink;
};

f32 wrapped_height(font::FontId f, f32 size_pt, Str s, f32 width) {
    f32 px = ui::pt(size_pt);
    Array<Str> lines;
    font::wrap(f, px, s, width, &lines);
    return (f32)Max(lines.count, 1u) * font::metrics(f, px).line_height;
}

// Lays out the listed versions from the top of r (drawing them when draw is set); returns the height.
f32 notes_block(Rect r, const u32* idx, u32 n, const NotesStyle& st, bool draw) {
    const ui::Theme& t = ui::theme();
    const ReleaseNotes& rn = notes();
    Rect clip = ui::canvas()->current_clip();
    f32 indent = ui::pt(22);
    f32 text_w = Max(r.w - indent, ui::pt(40));
    f32 lh = font::metrics(font::UI, ui::pt(ui::SIZE_BODY)).line_height;
    f32 y = r.y;
    for (u32 k = 0; k < n; k++) {
        const ReleaseNotesVersion& v = rn.versions[idx[k]];
        if (k > 0) {
            y += ui::pt(st.rules ? 14 : 10);
            if (st.rules) {
                if (draw) ui::separator(Rect(r.x, y, r.w, Max(1.0f, ui::pt(1))));
                y += ui::pt(14);
            }
        }
        if (st.headings) {
            f32 hh = ui::pt(st.heading_size * 1.45f);
            if (draw) {
                Rect hr(r.x, y, r.w, hh);
                ui::text(hr, v.name.str(), font::DISPLAY_BOLD, st.heading_size, st.heading_ink);
                if (str_eq(v.name.str(), DRAWIT_VERSION) && st.rules) {
                    f32 nw = ui::text_width(font::DISPLAY_BOLD, st.heading_size, v.name.str());
                    f32 bw = ui::text_width(font::UI_BOLD, ui::SIZE_SMALL, "THIS VERSION") + ui::pt(22);
                    ui::badge(Rect(r.x + nw + ui::pt(14), hr.center().y - ui::pt(12), bw, ui::pt(24)), "THIS VERSION",
                              color_alpha(t.accent, 0.18f), t.accent);
                }
            }
            y += hh + ui::pt(4);
        }
        for (const StrBuf& item : v.items) {
            f32 h = wrapped_height(font::UI, ui::SIZE_BODY, item.str(), text_w);
            if (draw && y + h >= clip.y && y <= clip.bottom()) {
                ui::canvas()->circle(Vec2(r.x + ui::pt(8), y + lh * 0.5f), ui::pt(3), t.accent);
                ui::text_wrapped(Rect(r.x + indent, y, text_w, h), item.str(), font::UI, ui::SIZE_BODY, st.ink);
            }
            y += h + ui::pt(8);
        }
    }
    return y - r.y;
}

// Arrow keys, Page Up / Down, Home / End, the d-pad and the sticks scroll a view.
void scroll_with_keys(ui::Id id, f32 view_h) {
    if (ui::text_input_active()) return;
    using input::Key;
    f32 step = ui::pt(64);
    f32 dy = 0;
    if (input::key_pressed_repeat(Key::Down) || input::gamepad_any_pressed(input::GP_DOWN)) dy += step;
    if (input::key_pressed_repeat(Key::Up) || input::gamepad_any_pressed(input::GP_UP)) dy -= step;
    if (input::key_pressed_repeat(Key::PageDown) || input::gamepad_any_pressed(input::GP_RB)) dy += view_h * 0.85f;
    if (input::key_pressed_repeat(Key::PageUp) || input::gamepad_any_pressed(input::GP_LB)) dy -= view_h * 0.85f;
    if (input::key_pressed(Key::Home)) dy -= 1e9f;
    if (input::key_pressed(Key::End)) dy += 1e9f;
    input::GamepadState gp = input::gamepad_any();
    f32 stick = fabsf(gp.ly) > fabsf(gp.ry) ? gp.ly : gp.ry;  // +y is up
    if (fabsf(stick) > 0.2f) dy -= stick * ui::pt(1100) * ui::dt();
    if (dy != 0) ui::scroll_by(id, dy);
}

void close_whats_new() {
    ui::close_modal();
    sound_ui(ui::Sound::Back);
}

}  // namespace

void whats_new_init(const AppArgs& args) {
    // --whats-new [last seen version]: show it anyway (screenshots); nothing is stored then.
    bool forced = args.has("--whats-new");
    if (plat::is_headless() && !forced) return;
    Str seen = forced ? args.value("--whats-new") : settings().whats_new_seen.str();
    release_notes_whats_new(notes(), seen, DRAWIT_VERSION, &wn.shown);
    if (!forced) {
        Version last, cur;
        bool newer = !version_parse(settings().whats_new_seen.str(), &last) ||
                     (version_parse(DRAWIT_VERSION, &cur) && version_compare(cur, last) > 0);
        if (newer) {
            settings().whats_new_seen.set(DRAWIT_VERSION);
            settings_save();
        }
    }
    wn.pending = wn.shown.count > 0;
    if (wn.pending) LOG_INFO("What's new: %u version(s) to show", wn.shown.count);
}

bool whats_new_open() { return ui::modal_is_open(WHATS_NEW_MODAL); }

void whats_new_popup(Rect area) {
    if (wn.pending) {
        wn.pending = false;
        ui::open_modal(WHATS_NEW_MODAL);
    }
    if (!ui::modal_is_open(WHATS_NEW_MODAL)) return;
    const ui::Theme& t = ui::theme();

    NotesStyle st;
    st.headings = wn.shown.count > 1;
    st.heading_size = 20;
    st.heading_ink = t.accent;
    st.ink = t.ink;
    f32 w = Min(area.w - ui::pt(32), ui::pt(620));
    f32 pad_x = ui::pt(28), pad_y = ui::pt(22);
    f32 list_w = w - pad_x * 2 - ui::pt(12);  // room for the scroll bar
    f32 list_h = notes_block(Rect(0, 0, list_w, 0), wn.shown.data, wn.shown.count, st, false);
    f32 chrome = pad_y * 2 + ui::pt(46 + 12 + 20 + 48);
    f32 h = Min(Min(area.h - ui::pt(32), ui::pt(560)), chrome + list_h);  // a little popup: longer lists scroll
    Rect r = rect_centered(area, w, h);
    if (!ui::modal_begin(WHATS_NEW_MODAL, r)) return;

    Rect in = rect_inset(r, pad_x, pad_y);
    Rect head = cut_top(&in, ui::pt(46));
    StrBuf title = str_format("What's new in %s", DRAWIT_VERSION);
    ui::text(head, title.str(), font::DISPLAY_BOLD, 28, t.ink);
    cut_top(&in, ui::pt(12));
    Rect foot = cut_bottom(&in, ui::pt(48));
    cut_bottom(&in, ui::pt(20));

    ui::Id sid = ui::make_id("whats_new_scroll");
    Rect inner = ui::scroll_begin(sid, in, list_h);
    notes_block(Rect(inner.x, inner.y, list_w, inner.h), wn.shown.data, wn.shown.count, st, true);
    ui::scroll_end();
    scroll_with_keys(sid, in.h);

    f32 ok_w = Min(ui::pt(150), foot.w * 0.4f);
    f32 log_w = Min(ui::pt(190), foot.w - ok_w - ui::pt(12));
    bool open_log = ui::button(ui::make_id("whats_new_log"), Rect(foot.x, foot.y, log_w, foot.h), "Update log",
                               ui::ButtonKind::Secondary, true, ui::Icon::Info);
    bool ok = ui::button(ui::make_id("whats_new_ok"), Rect(foot.right() - ok_w, foot.y, ok_w, foot.h), "OK",
                         ui::ButtonKind::Primary, true, ui::Icon::Check);
    if (!ok && !open_log) {
        // Keyboard and controller: Enter / A is OK, Esc / B closes too, Y opens the update log.
        if (input::key_pressed(input::Key::Enter) || input::key_pressed(input::Key::KpEnter) ||
            input::gamepad_any_pressed(input::GP_A)) {
            input::consume_key(input::Key::Enter);
            input::consume_key(input::Key::KpEnter);
            input::consume_gamepad_button(input::GP_A);
            ok = true;
        } else if (input::gamepad_any_pressed(input::GP_Y)) {
            input::consume_gamepad_button(input::GP_Y);
            open_log = true;
        } else if (ui::back_pressed()) {
            ok = true;
        }
    }
    ui::modal_end();
    if (ok) {
        close_whats_new();
    } else if (open_log) {
        ui::close_modal();
        go_to(ScreenId::UpdateLog);
    }
}

void screen_update_log(Rect area) {
    const ui::Theme& t = ui::theme();
    draw_background(area, false);
    Rect content = screen_margins(area);
    bool back = false;
    content = screen_header(content, "Update log", &back);
    if (back || ui::back_pressed()) {
        go_back();
        return;
    }
    content.w = Min(content.w, ui::pt(920));
    ui::panel(content);
    Rect view = rect_inset(content, ui::pt(24), ui::pt(18));

    const ReleaseNotes& rn = notes();
    static Array<u32> all;
    if (all.count != rn.versions.count) {
        all.clear();
        for (u32 k = 0; k < rn.versions.count; k++) all.push(k);
    }
    NotesStyle st;
    st.headings = true;
    st.heading_size = 26;
    st.rules = true;
    st.heading_ink = t.ink;
    st.ink = t.soft;

    static f32 content_h = 0;
    ui::Id sid = ui::make_id("update_log_scroll");
    Rect inner = ui::scroll_begin(sid, view, content_h);
    Rect page(inner.x, inner.y, inner.w - ui::pt(14), inner.h);
    f32 used = ui::text_wrapped(page, "Every version of DrawIt-RaceIt and what it brought, newest first.", font::UI,
                                ui::SIZE_SMALL, t.dim);
    used += ui::pt(14);
    if (!rn.versions.count) {
        ui::text(Rect(page.x, page.y + used, page.w, ui::pt(30)), "No release notes in this build.", font::UI,
                 ui::SIZE_BODY, t.soft);
        used += ui::pt(30);
    } else {
        used += notes_block(Rect(page.x, page.y + used, page.w, 0), all.data, all.count, st, true);
    }
    ui::scroll_end();
    content_h = used + ui::pt(8);
    scroll_with_keys(sid, view.h);
}
