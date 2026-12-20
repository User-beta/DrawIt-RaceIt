#include "ui.h"

#include "../base/hashmap.h"
#include "../input/input.h"
#include "../platform.h"

#include <stdio.h>

namespace ui {

namespace {

struct AnimEntry {
    f32 value = 0;
    u32 last_frame = 0;
};

struct ScrollState {
    f32 offset = 0;
    f32 target = 0;
    f32 drag_start_offset = 0;
    f32 activity = 0;  // shows the scroll bar for a moment after scrolling
};

struct ScrollCtx {
    Id id;
    Rect view;
    f32 content_h;
};

struct Toast {
    char text[160];
    f32 start;
};

struct State {
    draw2d::Canvas* cv = nullptr;
    f32 w = 0, h = 0;
    f32 scale = 1, dt = 0, time = 0;
    u32 frame = 0;
    Theme theme;
    void (*sound)(Sound) = nullptr;

    Id id_stack[32];
    u32 id_depth = 0;

    Id hot = 0, active = 0, focus = 0;
    bool active_seen = false;
    bool focus_seen = false;
    Vec2 press_pos;

    Id modal_open = 0;
    bool in_modal = false;

    HashMap64<AnimEntry> anims;
    HashMap64<ScrollState> scrolls;
    ScrollCtx scroll_stack[8];
    u32 scroll_depth = 0;
    Id scroll_candidate = 0;
    Vec2 scroll_press;

    usize caret = 0;
    f32 caret_time = 0;
    bool text_active = false;
    bool want_hand = false;

    Toast toasts[4];
    u32 toast_count = 0;
};

State g;

void play(Sound s) {
    if (g.sound) g.sound(s);
}

Color darken(Color c, f32 t) { return color_lerp(c, (c & 0xFF000000u), t); }

bool blocked() { return g.modal_open != 0 && !g.in_modal; }

}  // namespace

void set_theme(const Theme& t) { g.theme = t; }
const Theme& theme() { return g.theme; }
void set_sound_hook(void (*hook)(Sound s)) { g.sound = hook; }
f32 scale() { return g.scale; }
draw2d::Canvas* canvas() { return g.cv; }
f32 time() { return g.time; }
f32 dt() { return g.dt; }

void begin_frame(draw2d::Canvas* cv, f32 width, f32 height, f32 scale_, f32 dt_) {
    g.cv = cv;
    g.w = width;
    g.h = height;
    g.scale = scale_;
    g.dt = dt_;
    g.time += dt_;
    g.frame++;
    g.hot = 0;
    g.active_seen = false;
    g.focus_seen = false;
    g.in_modal = false;
    g.id_depth = 0;
    g.scroll_depth = 0;
    g.text_active = false;
    g.want_hand = false;
    font::begin_frame();
}

void end_frame() {
    if (g.active && !g.active_seen) g.active = 0;
    if (g.focus && !g.focus_seen) g.focus = 0;
    // A press anywhere but on the focused text field ends the typing (also on a button or a list).
    if (input::mouse_pressed(input::MouseButton::Left) && g.hot != g.focus) g.focus = 0;
    if (!input::mouse_down(input::MouseButton::Left) && g.scroll_candidate && g.active != g.scroll_candidate)
        g.scroll_candidate = 0;
    draw_toasts();
    plat::set_cursor_hand(g.want_hand);

    if ((g.frame % 300) == 0) {
        Array<u64> dead;
        g.anims.for_each([&](u64 key, AnimEntry& e) {
            if (g.frame - e.last_frame > 600) dead.push(key);
        });
        for (u64 k : dead) g.anims.remove(k);
    }
}

// ---------------------------------------------------------------------------------------------
// Ids

static Id seed() { return g.id_depth ? g.id_stack[g.id_depth - 1] : 0x51a7e3b2c0ffee11ull; }

Id make_id(Str label) { return hash_bytes(label.ptr, label.len, seed()); }

Id make_id(Str label, i32 index) { return hash_combine(make_id(label), (u64)(i64)index * 0x9E3779B97F4A7C15ull + 1); }

void push_id(Id id) {
    ASSERT(g.id_depth < ARRAY_COUNT(g.id_stack));
    g.id_stack[g.id_depth++] = hash_combine(seed(), id);
}

void push_id(Str label) { push_id(make_id(label)); }

void pop_id() {
    if (g.id_depth) g.id_depth--;
}

// ---------------------------------------------------------------------------------------------
// Text

f32 text_width(font::FontId f, f32 size_pt, Str s) { return font::measure(f, pt(size_pt), s); }

f32 line_height(font::FontId f, f32 size_pt) {
    font::Metrics m = font::metrics(f, pt(size_pt));
    return m.line_height;
}

void text(Rect r, Str s, font::FontId f, f32 size_pt, Color c, Align align) {
    f32 px = pt(size_pt);
    font::Metrics m = font::metrics(f, px);
    f32 w = font::measure(f, px, s);
    StrBuf shortened;
    if (w > r.w + 0.5f && r.w > 0) {
        // Cut at the end and add an ellipsis.
        f32 ell = font::measure(f, px, "\xE2\x80\xA6");
        usize end = s.len;
        while (end > 0) {
            end = utf8_prev(s, end);
            if (font::measure(f, px, str_sub(s, 0, end)) + ell <= r.w) break;
        }
        shortened.set(str_sub(s, 0, end));
        shortened.append("\xE2\x80\xA6");
        s = shortened.str();
        w = font::measure(f, px, s);
    }
    f32 x = r.x;
    if (align == Align::Center) x = r.x + (r.w - w) * 0.5f;
    else if (align == Align::Right) x = r.right() - w;
    f32 y = r.y + (r.h - (m.ascent + m.descent)) * 0.5f;
    font::draw(g.cv, f, px, Vec2(roundf(x), roundf(y)), c, s);
}

f32 text_wrapped(Rect r, Str s, font::FontId f, f32 size_pt, Color c, Align align) {
    f32 px = pt(size_pt);
    font::Metrics m = font::metrics(f, px);
    Array<Str> lines;
    font::wrap(f, px, s, r.w, &lines);
    f32 y = r.y;
    for (Str line : lines) {
        f32 w = font::measure(f, px, line);
        f32 x = r.x;
        if (align == Align::Center) x = r.x + (r.w - w) * 0.5f;
        else if (align == Align::Right) x = r.right() - w;
        font::draw(g.cv, f, px, Vec2(roundf(x), roundf(y)), c, line);
        y += m.line_height;
    }
    return y - r.y;
}

// ---------------------------------------------------------------------------------------------
// Interaction

Interaction interact(Id id, Rect r, bool enabled) {
    Interaction it;
    Vec2 m = input::mouse_pos();
    bool inside = r.contains(m) && g.cv->current_clip().contains(m) && !blocked();
    bool touch = input::last_input_was_touch();
    if (g.active == id) g.active_seen = true;
    if (inside) g.hot = id;
    if (enabled && inside) {
        if (!touch || input::mouse_down(input::MouseButton::Left)) it.hovered = true;
        g.want_hand = true;
    }
    if (enabled && inside && g.active == 0 && input::mouse_pressed(input::MouseButton::Left)) {
        g.active = id;
        g.active_seen = true;
        g.press_pos = m;
        it.started = true;
    }
    if (g.active == id) {
        it.held = input::mouse_down(input::MouseButton::Left);
        it.drag = m - g.press_pos;
        if (input::mouse_released(input::MouseButton::Left) || !it.held) {
            it.clicked = inside && enabled && input::mouse_released(input::MouseButton::Left);
            it.held = false;
            g.active = 0;
        }
    }
    return it;
}

bool is_active(Id id) { return g.active == id; }
bool any_active() { return g.active != 0; }

f32 anim(Id id, f32 target, f32 rate) {
    bool fresh = false;
    AnimEntry* e = g.anims.insert(id ^ 0xA5A5A5A5DEADBEEFull, &fresh);
    if (fresh) e->value = target;
    e->value = approach_exp(e->value, target, rate, g.dt);
    if (fabsf(e->value - target) < 0.001f) e->value = target;
    e->last_frame = g.frame;
    return e->value;
}

// ---------------------------------------------------------------------------------------------
// Icons (drawn from lines and circles on a 24 x 24 grid)

void icon(Icon ic, Rect r, Color c, f32 stroke_pt) {
    if (ic == Icon::None) return;
    f32 s = Min(r.w, r.h) / 24.0f;
    Vec2 o(r.x + (r.w - 24.0f * s) * 0.5f, r.y + (r.h - 24.0f * s) * 0.5f);
    f32 lw = Max(1.0f, stroke_pt * s * (24.0f / 22.0f));
    draw2d::Canvas* cv = g.cv;
    auto P = [&](f32 x, f32 y) { return Vec2(o.x + x * s, o.y + y * s); };
    auto L = [&](f32 x0, f32 y0, f32 x1, f32 y1) { cv->line(P(x0, y0), P(x1, y1), lw, c); };
    auto C = [&](f32 x, f32 y, f32 rad) { cv->circle_stroke(P(x, y), rad * s, lw, c); };
    auto D = [&](f32 x, f32 y, f32 rad) { cv->circle(P(x, y), rad * s, c); };
    switch (ic) {
        case Icon::None: break;
        case Icon::Back: L(19, 12, 5, 12); L(11, 6, 5, 12); L(11, 18, 5, 12); break;
        case Icon::Close: L(6, 6, 18, 18); L(18, 6, 6, 18); break;
        case Icon::Check: L(5, 12.5f, 10, 17.5f); L(10, 17.5f, 19, 7); break;
        case Icon::Gear: {
            C(12, 12, 3.2f);
            C(12, 12, 7.0f);
            for (int k = 0; k < 8; k++) {
                f32 a = (f32)k * (TAU / 8.0f);
                L(12 + cosf(a) * 7.0f, 12 + sinf(a) * 7.0f, 12 + cosf(a) * 9.8f, 12 + sinf(a) * 9.8f);
            }
            break;
        }
        case Icon::Play: cv->triangle(P(8, 5), P(19.5f, 12), P(8, 19), c); break;
        case Icon::Pencil: {
            // Outline of a pencil lying diagonally: body, sharpened tip and the end cap.
            Vec2 body[] = {P(15.5f, 4.5f), P(19.5f, 8.5f), P(9, 19), P(5, 15)};
            cv->polyline(body, 4, lw, c, true);
            cv->triangle(P(5, 15), P(9, 19), P(3.6f, 20.4f), c);
            L(13.5f, 6.5f, 17.5f, 10.5f);
            break;
        }
        case Icon::Flag: {
            L(6, 3.5f, 6, 21);
            f32 cw = 3.0f, ch = 2.8f;
            for (int yy = 0; yy < 3; yy++)
                for (int xx = 0; xx < 4; xx++)
                    if (((xx + yy) & 1) == 0) cv->rect(Rect(P(6 + xx * cw, 4 + yy * ch).x, P(0, 4 + yy * ch).y, cw * s, ch * s), c);
            cv->round_rect_stroke(Rect(P(6, 4).x, P(6, 4).y, 12 * s, 8.4f * s), 0, Max(1.0f, lw * 0.6f), c);
            break;
        }
        case Icon::Plus: L(12, 5, 12, 19); L(5, 12, 19, 12); break;
        case Icon::Minus: L(5, 12, 19, 12); break;
        case Icon::Trash: L(4.5f, 7, 19.5f, 7); L(10, 4, 14, 4); L(7, 7, 8, 20); L(17, 7, 16, 20); L(8, 20, 16, 20); break;
        case Icon::Folder: {
            Vec2 pts[] = {P(3, 6), P(9, 6), P(11, 8.5f), P(21, 8.5f), P(21, 19), P(3, 19)};
            cv->polyline(pts, ARRAY_COUNT(pts), lw, c, true);
            break;
        }
        case Icon::Info: C(12, 12, 9); D(12, 7.6f, 1.4f); L(12, 11, 12, 17); break;
        case Icon::Download: L(12, 4, 12, 15); L(7, 10, 12, 15); L(17, 10, 12, 15); L(5, 20, 19, 20); break;
        case Icon::Car: {
            Vec2 body[] = {P(3, 16), P(3, 12.5f), P(6.5f, 11.5f), P(9, 7), P(15.5f, 7), P(18.5f, 11.5f), P(21, 12.5f), P(21, 16)};
            cv->polyline(body, ARRAY_COUNT(body), lw, c, false);
            L(3, 16, 4.5f, 16); L(10, 16, 14, 16); L(19.5f, 16, 21, 16);
            C(7.3f, 16.5f, 2.2f);
            C(16.7f, 16.5f, 2.2f);
            break;
        }
        case Icon::Trophy: {
            Vec2 cup[] = {P(7, 4), P(17, 4), P(16.3f, 10), P(12, 13.5f), P(7.7f, 10)};
            cv->polyline(cup, ARRAY_COUNT(cup), lw, c, true);
            L(12, 13.5f, 12, 18); L(8, 20, 16, 20); L(9, 18, 15, 18);
            Vec2 hl[] = {P(7, 5.5f), P(4, 5.5f), P(4.5f, 8.5f), P(7.6f, 10)};
            Vec2 hr[] = {P(17, 5.5f), P(20, 5.5f), P(19.5f, 8.5f), P(16.4f, 10)};
            cv->polyline(hl, 4, lw, c, false);
            cv->polyline(hr, 4, lw, c, false);
            break;
        }
        case Icon::Power: {
            Vec2 arc[13];
            for (int k = 0; k < 13; k++) {
                f32 a = -PI * 0.5f + (30.0f + (f32)k * 25.0f) * DEG_TO_RAD;
                arc[k] = P(12 + cosf(a) * 8.0f, 12.5f + sinf(a) * 8.0f);
            }
            cv->polyline(arc, 13, lw, c, false);
            L(12, 3, 12, 11.5f);
            break;
        }
        case Icon::Chevron: L(9, 6, 15, 12); L(15, 12, 9, 18); break;
        case Icon::Keyboard: {
            cv->round_rect_stroke(Rect(P(2, 6).x, P(2, 6).y, 20 * s, 12 * s), 2 * s, lw, c);
            for (int k = 0; k < 5; k++) D(5.5f + (f32)k * 3.25f, 9.8f, 0.9f);
            L(7, 14.3f, 17, 14.3f);
            break;
        }
        case Icon::Gamepad: {
            cv->round_rect_stroke(Rect(P(2.5f, 7.5f).x, P(2.5f, 7.5f).y, 19 * s, 10 * s), 5 * s, lw, c);
            L(6, 12.5f, 10, 12.5f); L(8, 10.5f, 8, 14.5f);
            D(15, 11.3f, 1.2f); D(17.6f, 13.7f, 1.2f);
            break;
        }
        case Icon::Sound: {
            Vec2 spk[] = {P(4, 9.5f), P(8, 9.5f), P(12.5f, 5.5f), P(12.5f, 18.5f), P(8, 14.5f), P(4, 14.5f)};
            cv->polyline(spk, ARRAY_COUNT(spk), lw, c, true);
            Vec2 w1[] = {P(15.5f, 9), P(16.8f, 12), P(15.5f, 15)};
            Vec2 w2[] = {P(18.2f, 6.5f), P(20.2f, 12), P(18.2f, 17.5f)};
            cv->polyline(w1, 3, lw, c, false);
            cv->polyline(w2, 3, lw, c, false);
            break;
        }
        case Icon::Display: {
            cv->round_rect_stroke(Rect(P(3, 4).x, P(3, 4).y, 18 * s, 12 * s), 1.5f * s, lw, c);
            L(12, 16, 12, 20); L(8, 20, 16, 20);
            break;
        }
        case Icon::Globe: {
            C(12, 12, 9);
            L(3, 12, 21, 12);
            L(4.8f, 7.5f, 19.2f, 7.5f);
            L(4.8f, 16.5f, 19.2f, 16.5f);
            for (int side = -1; side <= 1; side += 2) {
                Vec2 m[13];
                for (int k = 0; k < 13; k++) {
                    f32 a = -PI * 0.5f + PI * (f32)k / 12.0f;
                    m[k] = P(12 + (f32)side * cosf(a) * 4.2f, 12 + sinf(a) * 9.0f);
                }
                cv->polyline(m, 13, lw, c, false);
            }
            break;
        }
        case Icon::Refresh: {
            Vec2 arc[12];
            for (int k = 0; k < 12; k++) {
                f32 a = (40.0f + (f32)k * 25.0f) * DEG_TO_RAD;
                arc[k] = P(12 + cosf(a) * 7.5f, 12 + sinf(a) * 7.5f);
            }
            cv->polyline(arc, 12, lw, c, false);
            Vec2 tip = arc[11];
            cv->line(tip, tip + Vec2(-4.0f * s, -0.5f * s), lw, c);
            cv->line(tip, tip + Vec2(0.5f * s, 4.0f * s), lw, c);
            break;
        }
        case Icon::Undo:
        case Icon::Redo: {
            // A hooked arrow: a half circle on the right, a top line ending in the arrow head.
            // Redo is the same shape mirrored left to right.
            f32 m = ic == Icon::Redo ? -1.0f : 1.0f;
            auto X = [&](f32 x) { return 12.0f + (x - 12.0f) * m; };
            Vec2 arc[11];
            for (int k = 0; k < 11; k++) {
                f32 a = PI * 0.5f - PI * (f32)k / 10.0f;
                arc[k] = P(X(13.5f + cosf(a) * 6.0f), 12.5f + sinf(a) * 6.0f);
            }
            cv->polyline(arc, 11, lw, c, false);
            L(X(13.5f), 18.5f, X(8.5f), 18.5f);
            L(X(13.5f), 6.5f, X(5), 6.5f);
            L(X(5), 6.5f, X(8.5f), 3);
            L(X(5), 6.5f, X(8.5f), 10);
            break;
        }
        case Icon::Share: {
            C(17.5f, 5.5f, 2.6f);
            C(6.5f, 12, 2.6f);
            C(17.5f, 18.5f, 2.6f);
            L(8.8f, 10.7f, 15.2f, 6.8f);
            L(8.8f, 13.3f, 15.2f, 17.2f);
            break;
        }
        case Icon::Pan: {
            // Four-way arrow.
            L(12, 3, 12, 21); L(3, 12, 21, 12);
            L(12, 3, 9.5f, 5.5f); L(12, 3, 14.5f, 5.5f);
            L(12, 21, 9.5f, 18.5f); L(12, 21, 14.5f, 18.5f);
            L(3, 12, 5.5f, 9.5f); L(3, 12, 5.5f, 14.5f);
            L(21, 12, 18.5f, 9.5f); L(21, 12, 18.5f, 14.5f);
            break;
        }
        case Icon::Dots: {
            // Control points joined by a thin outline.
            Vec2 pts[] = {P(5, 17), P(8.5f, 6), P(19, 8), P(17.5f, 19)};
            cv->polyline(pts, 4, Max(1.0f, lw * 0.6f), c, true);
            for (Vec2 q : pts) cv->circle(q, 2.4f * s, c);
            break;
        }
        case Icon::Fit: {
            // Four corner brackets around a small target.
            L(4, 9, 4, 4); L(4, 4, 9, 4);
            L(15, 4, 20, 4); L(20, 4, 20, 9);
            L(20, 15, 20, 20); L(20, 20, 15, 20);
            L(9, 20, 4, 20); L(4, 20, 4, 15);
            C(12, 12, 2.6f);
            break;
        }
    }
}

// ---------------------------------------------------------------------------------------------
// Widgets

static void disabled_begin(bool enabled, f32* saved) {
    *saved = g.cv->alpha;
    if (!enabled) g.cv->alpha *= 0.42f;
}
static void disabled_end(f32 saved) { g.cv->alpha = saved; }

bool button(Id id, Rect r, Str label, ButtonKind kind, bool enabled, Icon ic) {
    Interaction it = interact(id, r, enabled);
    f32 hover = anim(id, it.hovered ? 1.0f : 0.0f);
    f32 press = anim(id + 1, it.held ? 1.0f : 0.0f, 30.0f);
    const Theme& t = g.theme;
    f32 saved;
    disabled_begin(enabled, &saved);

    Color fill = 0, ink = t.ink, border = 0;
    switch (kind) {
        case ButtonKind::Primary:
            fill = color_lerp(t.accent, color_mix_white(t.accent, 0.35f), hover * 0.55f);
            ink = t.accent_ink;
            break;
        case ButtonKind::Secondary:
            fill = color_lerp(t.raised, t.dark ? color_mix_white(t.raised, 0.10f) : darken(t.raised, 0.05f), hover);
            border = color_lerp(t.line, t.soft, hover * 0.5f);
            break;
        case ButtonKind::Ghost:
            fill = color_alpha(t.raised, hover);
            ink = color_lerp(t.soft, t.ink, hover);
            break;
        case ButtonKind::Danger:
            fill = color_lerp(t.bad, color_mix_white(t.bad, 0.3f), hover * 0.5f);
            ink = rgba8(255, 255, 255);
            break;
    }
    fill = darken(fill, press * 0.18f);
    Rect b = rect_inset(r, press * pt(1.5f));
    f32 rad = pt(t.radius_small);
    if (kind == ButtonKind::Primary)
        g.cv->shadow(Rect(b.x, b.y + pt(3), b.w, b.h), rad, pt(10), color_alpha(t.accent, 0.25f + 0.2f * hover));
    g.cv->round_rect(b, rad, fill);
    if (border) g.cv->round_rect_stroke(b, rad, Max(1.0f, pt(1)), border);

    font::FontId f = font::UI_BOLD;
    f32 size = SIZE_LABEL;
    f32 tw = text_width(f, size, label);
    f32 isz = ic != Icon::None ? pt(20) : 0;
    f32 gap = (ic != Icon::None && label.len) ? pt(8) : 0;
    f32 total = isz + gap + tw;
    f32 x = b.x + (b.w - total) * 0.5f;
    if (ic != Icon::None) icon(ic, Rect(x, b.y + (b.h - isz) * 0.5f, isz, isz), ink);
    if (label.len) text(Rect(x + isz + gap, b.y, b.w - (x + isz + gap - b.x), b.h), label, f, size, ink);
    disabled_end(saved);
    if (it.clicked) play(Sound::Click);
    return it.clicked;
}

bool icon_button(Id id, Rect r, Icon ic, bool enabled, Str tooltip) {
    UNUSED(tooltip);
    Interaction it = interact(id, r, enabled);
    f32 hover = anim(id, it.hovered ? 1.0f : 0.0f);
    f32 press = anim(id + 1, it.held ? 1.0f : 0.0f, 30.0f);
    const Theme& t = g.theme;
    f32 saved;
    disabled_begin(enabled, &saved);
    Rect b = rect_inset(r, press * pt(1.5f));
    g.cv->round_rect(b, pt(t.radius_small), color_alpha(t.raised, 0.6f + 0.4f * hover));
    g.cv->round_rect_stroke(b, pt(t.radius_small), Max(1.0f, pt(1)), color_alpha(t.line, 1.0f));
    f32 isz = Min(b.w, b.h) * 0.55f;
    icon(ic, rect_centered(b, isz, isz), color_lerp(t.soft, t.ink, hover));
    disabled_end(saved);
    if (it.clicked) play(Sound::Click);
    return it.clicked;
}

bool menu_button(Id id, Rect r, Icon ic, Str title, Str subtitle, bool primary, bool enabled) {
    Interaction it = interact(id, r, enabled);
    f32 hover = anim(id, it.hovered ? 1.0f : 0.0f);
    f32 press = anim(id + 1, it.held ? 1.0f : 0.0f, 30.0f);
    const Theme& t = g.theme;
    f32 saved;
    disabled_begin(enabled, &saved);
    Rect b = rect_inset(r, press * pt(2));
    b.x += hover * pt(4);
    f32 rad = pt(t.radius);
    Color fill = primary ? color_lerp(t.accent, color_mix_white(t.accent, 0.3f), hover * 0.5f)
                         : color_lerp(t.panel, t.raised, 0.4f + 0.6f * hover);
    Color ink = primary ? t.accent_ink : t.ink;
    Color sub = primary ? color_alpha(t.accent_ink, 0.72f) : t.soft;
    g.cv->shadow(Rect(b.x, b.y + pt(4), b.w, b.h), rad, pt(14), color_alpha(primary ? t.accent : t.shadow, primary ? 0.3f : 0.45f));
    g.cv->round_rect(b, rad, darken(fill, press * 0.15f));
    if (!primary) g.cv->round_rect_stroke(b, rad, Max(1.0f, pt(1)), color_lerp(t.line, t.accent, hover * 0.7f));

    Rect inner = rect_inset(b, pt(16), 0);
    f32 isz = pt(26);
    Rect ir = cut_left(&inner, isz + pt(14));
    icon(ic, Rect(ir.x, ir.y + (ir.h - isz) * 0.5f, isz, isz), primary ? ink : color_lerp(t.soft, t.accent, hover));
    Rect cr = cut_right(&inner, pt(20));
    icon(Icon::Chevron, rect_centered(cr, pt(18), pt(18)), color_alpha(ink, 0.4f + 0.6f * hover));
    f32 th = line_height(font::DISPLAY, 21);
    f32 sh = subtitle.len ? line_height(font::UI, SIZE_SMALL + 0.5f) : 0;
    f32 y = inner.y + (inner.h - th - sh) * 0.5f;
    text(Rect(inner.x, y, inner.w, th), title, font::DISPLAY, 21, ink);
    if (subtitle.len) text(Rect(inner.x, y + th, inner.w, sh), subtitle, font::UI, SIZE_SMALL + 0.5f, sub);
    disabled_end(saved);
    if (it.clicked) play(Sound::Click);
    return it.clicked;
}

Rect row_label(Rect row, Str label, f32 label_width_pt) {
    Rect l = cut_left(&row, pt(label_width_pt));
    text(l, label, font::UI, SIZE_BODY, g.theme.ink);
    return row;
}

bool toggle(Id id, Rect r, Str label, bool* value, bool enabled) {
    Interaction it = interact(id, r, enabled);
    if (it.clicked) {
        *value = !*value;
        play(Sound::Toggle);
    }
    const Theme& t = g.theme;
    f32 hover = anim(id, it.hovered ? 1.0f : 0.0f);
    f32 on = anim(id + 1, *value ? 1.0f : 0.0f, 18.0f);
    f32 saved;
    disabled_begin(enabled, &saved);
    if (hover > 0.001f) g.cv->round_rect(r, pt(t.radius_small), color_alpha(t.raised, hover * 0.5f));
    Rect inner = rect_inset(r, pt(10), 0);
    f32 tw = pt(50), th = pt(28);
    Rect sw(inner.right() - tw, inner.y + (inner.h - th) * 0.5f, tw, th);
    if (label.len) text(Rect(inner.x, inner.y, inner.w - tw - pt(12), inner.h), label, font::UI, SIZE_BODY, t.ink);
    Color track = color_lerp(t.dark ? t.line : darken(t.panel_alt, 0.12f), t.accent, on);
    g.cv->round_rect(sw, th * 0.5f, track);
    f32 kr = th * 0.5f - pt(3);
    f32 kx = lerpf(sw.x + th * 0.5f, sw.right() - th * 0.5f, on);
    g.cv->shadow(Rect(kx - kr, sw.y + pt(3) + pt(1), kr * 2, kr * 2), kr, pt(3), color_alpha(t.shadow, 0.5f));
    g.cv->circle(Vec2(kx, sw.y + th * 0.5f), kr, rgba8(244, 246, 250));
    disabled_end(saved);
    return it.clicked;
}

bool slider(Id id, Rect r, Str label, f32* value, f32 mn, f32 mx, f32 step, Str value_text, bool enabled) {
    Interaction it = interact(id, r, enabled);
    const Theme& t = g.theme;
    Rect inner = rect_inset(r, pt(10), pt(4));
    Rect top = cut_top(&inner, inner.h * 0.5f);
    Rect track_area = inner;
    f32 knob_r = pt(10);
    Rect track(track_area.x + knob_r, track_area.y + track_area.h * 0.5f - pt(3), track_area.w - knob_r * 2, pt(6));
    bool changed = false;
    if (it.held || it.started) {
        f32 tt = saturate((input::mouse_pos().x - track.x) / Max(track.w, 1.0f));
        f32 v = mn + (mx - mn) * tt;
        if (step > 0) v = mn + roundf((v - mn) / step) * step;
        v = Clamp(v, mn, mx);
        if (v != *value) {
            *value = v;
            changed = true;
            play(Sound::Tick);
        }
    }
    f32 hover = anim(id, (it.hovered || it.held) ? 1.0f : 0.0f);
    f32 saved;
    disabled_begin(enabled, &saved);
    text(top, label, font::UI, SIZE_BODY, t.ink);
    text(top, value_text, font::DISPLAY, SIZE_BODY + 1, t.accent, Align::Right);
    f32 frac = (mx > mn) ? saturate((*value - mn) / (mx - mn)) : 0.0f;
    g.cv->round_rect(track, track.h * 0.5f, t.dark ? t.line : darken(t.panel_alt, 0.1f));
    g.cv->round_rect(Rect(track.x, track.y, track.w * frac, track.h), track.h * 0.5f, t.accent);
    Vec2 kc(track.x + track.w * frac, track.y + track.h * 0.5f);
    g.cv->circle(kc, knob_r + pt(5) * hover, color_alpha(t.accent, 0.18f * hover));
    g.cv->shadow(Rect(kc.x - knob_r, kc.y - knob_r + pt(2), knob_r * 2, knob_r * 2), knob_r, pt(4), color_alpha(t.shadow, 0.6f));
    g.cv->circle(kc, knob_r, rgba8(246, 248, 250));
    g.cv->circle(kc, knob_r * 0.42f, t.accent);
    disabled_end(saved);
    return changed;
}

bool chips(Id id, Rect r, const Str* options, u32 count, i32* selected, bool enabled) {
    if (count == 0) return false;
    const Theme& t = g.theme;
    f32 saved;
    disabled_begin(enabled, &saved);
    f32 rad = pt(t.radius_small);
    g.cv->round_rect(r, rad, t.dark ? t.panel_alt : darken(t.panel_alt, 0.04f));
    g.cv->round_rect_stroke(r, rad, Max(1.0f, pt(1)), t.line_soft);
    f32 cw = r.w / (f32)count;
    f32 pos = anim(id, (f32)Clamp(*selected, 0, (i32)count - 1), 20.0f);
    Rect hl(r.x + cw * pos + pt(3), r.y + pt(3), cw - pt(6), r.h - pt(6));
    if (*selected >= 0) {
        g.cv->shadow(Rect(hl.x, hl.y + pt(2), hl.w, hl.h), rad - pt(2), pt(6), color_alpha(t.accent, 0.3f));
        g.cv->round_rect(hl, rad - pt(2), t.accent);
    }
    bool changed = false;
    for (u32 i = 0; i < count; i++) {
        Rect cell(r.x + cw * (f32)i, r.y, cw, r.h);
        Id cid = hash_combine(id, i + 1);
        Interaction it = interact(cid, cell, enabled);
        f32 hover = anim(cid, it.hovered && (i32)i != *selected ? 1.0f : 0.0f);
        if (hover > 0.001f)
            g.cv->round_rect(rect_inset(cell, pt(3)), rad - pt(2), color_alpha(t.raised, hover));
        f32 sel = 1.0f - Min(1.0f, fabsf(pos - (f32)i));
        Color ink = color_lerp(t.soft, t.accent_ink, sel);
        text(rect_inset(cell, pt(6), 0), options[i], font::UI_BOLD, SIZE_LABEL - 1, ink, Align::Center);
        if (it.clicked && *selected != (i32)i) {
            *selected = (i32)i;
            changed = true;
            play(Sound::Toggle);
        }
    }
    disabled_end(saved);
    return changed;
}

bool text_field(Id id, Rect r, StrBuf* str, u32 max_chars, Str placeholder, bool enabled) {
    Interaction it = interact(id, r, enabled);
    const Theme& t = g.theme;
    bool focused = g.focus == id;
    if (it.started) {
        if (!focused) {
            g.focus = id;
            focused = true;
        }
        f32 tx = input::mouse_pos().x - (r.x + pt(12));
        g.caret = font::hit_index(font::UI, pt(SIZE_BODY), str->str(), tx);
        g.caret_time = 0;
    }
    bool changed = false;
    if (focused) {
        g.focus_seen = true;
        g.text_active = true;
        g.caret = Min(g.caret, str->len());
        g.caret_time += g.dt;
        Str typed = input::text_typed();
        if (typed.len) {
            usize n = utf8_length(str->str());
            usize add = utf8_length(typed);
            if (n + add <= max_chars) {
                str->insert(g.caret, typed);
                g.caret += typed.len;
                changed = true;
                g.caret_time = 0;
            }
        }
        if (input::key_pressed_repeat(input::Key::Backspace) && g.caret > 0) {
            usize p = utf8_prev(str->str(), g.caret);
            str->erase(p, g.caret - p);
            g.caret = p;
            changed = true;
            g.caret_time = 0;
        }
        if (input::key_pressed_repeat(input::Key::Delete) && g.caret < str->len()) {
            usize n = g.caret;
            utf8_next(str->str(), &n);
            str->erase(g.caret, n - g.caret);
            changed = true;
            g.caret_time = 0;
        }
        if (input::key_pressed_repeat(input::Key::Left) && g.caret > 0) {
            g.caret = utf8_prev(str->str(), g.caret);
            g.caret_time = 0;
        }
        if (input::key_pressed_repeat(input::Key::Right) && g.caret < str->len()) {
            utf8_next(str->str(), &g.caret);
            g.caret_time = 0;
        }
        if (input::key_pressed(input::Key::Home)) g.caret = 0;
        if (input::key_pressed(input::Key::End)) g.caret = str->len();
        if ((input::modifiers() & input::MODIFIER_CTRL) && input::key_pressed(input::Key::V)) {
            StrBuf clip;
            if (plat::clipboard_get(&clip)) {
                StrBuf line;
                for (usize i = 0; i < clip.len(); i++)
                    if (clip.c_str()[i] != '\r' && clip.c_str()[i] != '\n') line.append_char(clip.c_str()[i]);
                if (utf8_length(str->str()) + utf8_length(line.str()) <= max_chars) {
                    str->insert(g.caret, line.str());
                    g.caret += line.len();
                    changed = true;
                }
            }
        }
        if ((input::modifiers() & input::MODIFIER_CTRL) && input::key_pressed(input::Key::C)) plat::clipboard_set(str->str());
        if (input::key_pressed(input::Key::Enter) || input::key_pressed(input::Key::Escape) ||
            input::key_pressed(input::Key::KpEnter)) {
            input::consume_key(input::Key::Escape);
            input::consume_key(input::Key::Enter);
            g.focus = 0;
            focused = false;
        }
    }
    f32 saved;
    disabled_begin(enabled, &saved);
    f32 hover = anim(id, it.hovered ? 1.0f : 0.0f);
    f32 foc = anim(id + 1, focused ? 1.0f : 0.0f, 20.0f);
    f32 rad = pt(t.radius_small);
    g.cv->round_rect(r, rad, t.dark ? darken(t.panel_alt, 0.15f) : rgba8(255, 255, 255));
    g.cv->round_rect_stroke(r, rad, Max(1.0f, pt(1 + foc)), color_lerp(color_lerp(t.line, t.soft, hover * 0.5f), t.accent, foc));
    Rect inner = rect_inset(r, pt(12), 0);
    g.cv->push_clip(inner);
    f32 px = pt(SIZE_BODY);
    f32 tw = font::measure(font::UI, px, str->str());
    f32 caret_x = font::measure(font::UI, px, str_sub(str->str(), 0, g.caret));
    f32 shift = 0;
    if (focused && caret_x > inner.w - pt(2)) shift = caret_x - (inner.w - pt(2));
    if (str->len() == 0 && !focused) {
        text(inner, placeholder, font::UI, SIZE_BODY, t.faint);
    } else {
        text(Rect(inner.x - shift, inner.y, Max(inner.w + shift, tw + 1), inner.h), str->str(), font::UI, SIZE_BODY, t.ink);
    }
    if (focused && fmodf(g.caret_time, 1.0f) < 0.6f) {
        f32 ch = line_height(font::UI, SIZE_BODY) * 0.8f;
        g.cv->rect(Rect(inner.x - shift + caret_x, inner.y + (inner.h - ch) * 0.5f, Max(1.0f, pt(1.5f)), ch), t.accent);
    }
    g.cv->pop_clip();
    disabled_end(saved);
    return changed;
}

bool list_item(Id id, Rect r, Str title, Str subtitle, bool selected, Icon ic) {
    Interaction it = interact(id, r, true);
    const Theme& t = g.theme;
    f32 hover = anim(id, it.hovered ? 1.0f : 0.0f);
    f32 sel = anim(id + 1, selected ? 1.0f : 0.0f);
    f32 rad = pt(t.radius_small);
    Color fill = color_lerp(color_alpha(t.raised, hover * 0.6f), t.raised, sel);
    g.cv->round_rect(r, rad, fill);
    if (sel > 0.01f) {
        g.cv->round_rect(Rect(r.x + pt(4), r.y + pt(10), pt(4), r.h - pt(20)), pt(2), color_alpha(t.accent, sel));
    }
    Rect inner = rect_inset(r, pt(16), pt(6));
    if (ic != Icon::None) {
        Rect ir = cut_left(&inner, pt(34));
        icon(ic, Rect(ir.x, ir.y + (ir.h - pt(22)) * 0.5f, pt(22), pt(22)), color_lerp(t.soft, t.accent, sel));
    }
    if (subtitle.len) {
        Rect a = cut_top(&inner, inner.h * 0.55f);
        text(a, title, font::UI_BOLD, SIZE_BODY, t.ink);
        text(inner, subtitle, font::UI, SIZE_SMALL, t.soft);
    } else {
        text(inner, title, font::UI_BOLD, SIZE_BODY, t.ink);
    }
    if (it.clicked) play(Sound::Click);
    return it.clicked;
}

void panel(Rect r, bool with_shadow) {
    const Theme& t = g.theme;
    f32 rad = pt(t.radius);
    if (with_shadow) g.cv->shadow(Rect(r.x, r.y + pt(6), r.w, r.h), rad, pt(22), color_alpha(t.shadow, 0.55f));
    g.cv->round_rect(r, rad, t.panel);
    g.cv->round_rect_stroke(r, rad, Max(1.0f, pt(1)), t.line_soft);
}

void separator(Rect r) {
    g.cv->rect(Rect(r.x, r.y + r.h * 0.5f, r.w, Max(1.0f, pt(1))), g.theme.line_soft);
}

void progress_bar(Rect r, f32 tt) {
    const Theme& t = g.theme;
    g.cv->round_rect(r, r.h * 0.5f, t.line);
    g.cv->round_rect(Rect(r.x, r.y, r.w * saturate(tt), r.h), r.h * 0.5f, t.accent);
}

void badge(Rect r, Str label, Color fill, Color ink) {
    g.cv->round_rect(r, r.h * 0.5f, fill);
    text(r, label, font::UI_BOLD, SIZE_SMALL, ink, Align::Center);
}

// ---------------------------------------------------------------------------------------------
// Scrolling

Rect scroll_begin(Id id, Rect view, f32 content_h) {
    ScrollState* s = g.scrolls.insert(id);
    f32 max_off = Max(0.0f, content_h - view.h);
    Vec2 m = input::mouse_pos();
    bool inside = view.contains(m) && g.cv->current_clip().contains(m) && !blocked();
    if (inside) {
        f32 wh = input::wheel();
        if (wh != 0.0f) {
            s->target -= wh * pt(72);
            s->activity = 1.0f;
        }
        if (input::mouse_pressed(input::MouseButton::Left)) {
            g.scroll_candidate = id;
            g.scroll_press = m;
            s->drag_start_offset = s->target;
        }
    }
    if (g.scroll_candidate == id && input::mouse_down(input::MouseButton::Left) && max_off > 0) {
        f32 dy = m.y - g.scroll_press.y;
        if (g.active != id && fabsf(dy) > pt(8)) {
            g.active = id;  // take over from the widget that was pressed
        }
        if (g.active == id) {
            g.active_seen = true;
            s->target = s->drag_start_offset - dy;
            s->offset = s->target;
            s->activity = 1.0f;
        }
    }
    if (g.active == id) {
        g.active_seen = true;
        if (!input::mouse_down(input::MouseButton::Left)) {
            g.active = 0;
            g.scroll_candidate = 0;
        }
    }
    s->target = Clamp(s->target, 0.0f, max_off);
    s->offset = approach_exp(s->offset, s->target, 18.0f, g.dt);
    if (fabsf(s->offset - s->target) < 0.25f) s->offset = s->target;
    s->activity = Max(0.0f, s->activity - g.dt * 1.2f);

    ASSERT(g.scroll_depth < ARRAY_COUNT(g.scroll_stack));
    g.scroll_stack[g.scroll_depth++] = {id, view, content_h};
    g.cv->push_clip(view);
    return Rect(view.x, view.y - roundf(s->offset), view.w, Max(content_h, view.h));
}

void scroll_by(Id id, f32 dy) {
    ScrollState* s = g.scrolls.insert(id);
    s->target += dy;
    s->activity = 1.0f;
}

void scroll_end() {
    if (!g.scroll_depth) return;
    ScrollCtx ctx = g.scroll_stack[--g.scroll_depth];
    g.cv->pop_clip();
    if (ctx.content_h <= ctx.view.h) return;
    ScrollState* s = g.scrolls.find(ctx.id);
    if (!s) return;
    bool hovered = ctx.view.contains(input::mouse_pos());
    f32 vis = anim(ctx.id ^ 0x5C011ull, (hovered || s->activity > 0) ? 1.0f : 0.25f, 8.0f);
    f32 track_h = ctx.view.h - pt(8);
    f32 thumb_h = Max(pt(30), track_h * ctx.view.h / ctx.content_h);
    f32 max_off = ctx.content_h - ctx.view.h;
    f32 y = ctx.view.y + pt(4) + (track_h - thumb_h) * (max_off > 0 ? s->offset / max_off : 0);
    g.cv->round_rect(Rect(ctx.view.right() - pt(6), y, pt(3.5f), thumb_h), pt(2), color_alpha(g.theme.soft, 0.6f * vis));
}

// ---------------------------------------------------------------------------------------------
// Modals and toasts

void open_modal(Id id) { g.modal_open = id; }
void close_modal() { g.modal_open = 0; }
bool modal_is_open(Id id) { return g.modal_open == id; }

bool modal_begin(Id id, Rect r) {
    if (g.modal_open != id) return false;
    f32 a = anim(id, 1.0f, 14.0f);
    g.cv->rect(Rect(0, 0, g.w, g.h), color_alpha(g.theme.shadow, 0.6f * a));
    g.in_modal = true;
    panel(r, true);
    return true;
}

void modal_end() { g.in_modal = false; }

void toast(Str message) {
    if (g.toast_count == ARRAY_COUNT(g.toasts)) {
        memmove(&g.toasts[0], &g.toasts[1], sizeof(Toast) * (ARRAY_COUNT(g.toasts) - 1));
        g.toast_count--;
    }
    Toast& tt = g.toasts[g.toast_count++];
    usize n = Min(message.len, sizeof(tt.text) - 1);
    memcpy(tt.text, message.ptr, n);
    tt.text[n] = '\0';
    tt.start = g.time;
}

void draw_toasts() {
    const Theme& t = g.theme;
    f32 y = pt(20);
    u32 keep = 0;
    for (u32 i = 0; i < g.toast_count; i++) {
        Toast& tt = g.toasts[i];
        f32 age = g.time - tt.start;
        if (age > 3.0f) continue;
        g.toasts[keep++] = tt;
        f32 a = saturate(age * 6.0f) * saturate((3.0f - age) * 3.0f);
        f32 w = text_width(font::UI_BOLD, SIZE_BODY, tt.text) + pt(48);
        Rect r((g.w - w) * 0.5f, y - (1.0f - a) * pt(12), w, pt(44));
        f32 saved = g.cv->alpha;
        g.cv->alpha = a;
        g.cv->shadow(Rect(r.x, r.y + pt(4), r.w, r.h), r.h * 0.5f, pt(16), color_alpha(t.shadow, 0.6f));
        g.cv->round_rect(r, r.h * 0.5f, t.raised);
        g.cv->round_rect_stroke(r, r.h * 0.5f, Max(1.0f, pt(1)), color_alpha(t.accent, 0.6f));
        text(r, tt.text, font::UI_BOLD, SIZE_BODY, t.ink, Align::Center);
        g.cv->alpha = saved;
        y += pt(52);
    }
    g.toast_count = keep;
}

bool back_pressed() {
    if (g.text_active || g.focus != 0) return false;
    bool b = input::key_pressed(input::Key::Escape) || input::gamepad_any_pressed(input::GP_B);
    if (b) {
        input::consume_key(input::Key::Escape);
        input::consume_gamepad_button(input::GP_B);
    }
    return b;
}

bool text_input_active() { return g.text_active || g.focus != 0; }

}  // namespace ui
