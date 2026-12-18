// Track editor: draw a track with the mouse or a finger, shape it with control points, tune it,
// generate layouts, save, open and share them.
#include <stdio.h>

#include "../../engine/input/input.h"
#include "../../engine/platform.h"
#include "../game.h"
#include "../track/generators.h"
#include "../track/track_banking.h"
#include "../track/track_store.h"

namespace {

using ui::pt;

enum Tool : i32 { TOOL_DRAW = 0, TOOL_DOTS = 1, TOOL_PAN = 2 };

enum class Drag : u8 {
    None,
    Stroke,     // drawing a new track
    MoveDot,    // moving a control point
    DotsPress,  // pressed on empty space with the Dots tool: a click inserts, a drag pans
    Pan,
};

constexpr u32 STROKE_MAX = 6000;
constexpr f32 AUTOSAVE_DELAY = 1.5f;  // seconds after the last change

struct CanvasOverlay {
    Rect tools, fit, zoom_in, zoom_out, remove_dot;
    bool has_remove = false;
};

struct Editor {
    bool ready = false;
    TrackDoc doc;
    TrackHistory history;
    TrackShape shape;
    bool dirty = true;          // shape must be rebuilt
    bool fit_pending = true;
    StrBuf file;                // file name in the tracks folder once saved
    StrBuf name_buf;            // what the name field shows
    bool name_pushed = false;   // history already has the state before this name edit

    // View: world metres (x east, y north) to screen pixels.
    Rect canvas;
    Vec2 center;
    f32 zoom = 0.3f;            // pixels per metre

    i32 tool = TOOL_DRAW;
    Drag drag = Drag::None;
    input::MouseButton drag_button = input::MouseButton::Left;
    Vec2 press_pos, last_mouse;
    f32 drag_px = 0;            // pointer travel since the press
    Array<Vec2> stroke;
    i32 drag_dot = -1;
    bool drag_pushed = false;
    Vec2 grab_offset;
    i32 hover_dot = -1;
    i32 selected_dot = -1;

    ui::Id slider_drag = 0;     // slider whose drag already pushed history
    i32 bank_corner = 0;        // the corner the Banking panel shows (index into shape.corners)
    bool bank_focus = false;    // ... ringed on the canvas once the player picked or banked one
    i32 cross_sel = 0;          // the crossing the Crossings panel shows (index into shape.crossings)
    bool cross_focus = false;   // ... ringed on the canvas once the player clicked or changed one

    u32 seed_base = 0;
    u32 seed_count = 0;
    bool seed_ready = false;
    i32 last_style = -1;

    bool autosave_needed = false;
    f32 change_time = 0;

    f32 panel_h = 0;

    // Open dialog
    Array<SavedTrack> saved;
    i32 confirm_delete = -1;
    f32 open_list_h = 0;
    // Share dialog
    StrBuf share_code;
    Array<u32> share_lines;     // start offsets of the wrapped code lines
    f32 share_wrap_w = -1;
    StrBuf share_input;
    bool share_error = false;
};

Editor g;

const ui::Id OPEN_MODAL = 0x6f70656e5f747261ull;
const ui::Id SHARE_MODAL = 0x73686172655f7472ull;

bool any_modal() { return ui::modal_is_open(OPEN_MODAL) || ui::modal_is_open(SHARE_MODAL); }
void drive_now();

// ---------------------------------------------------------------------------------------------
// Document helpers

StrBuf autosave_path(const char* ext) {
    StrBuf p = str_copy(plat::user_data_dir());
    p.append("/editor-autosave");
    p.append(ext);
    return p;
}

void doc_reset(TrackDoc* d, TrackKind kind) {
    TrackLimits lim = track_limits(kind);
    d->name.clear();
    d->kind = kind;
    d->ctrl.clear();
    d->length_m = lim.default_length;
    d->width_m = lim.default_width;
    d->smoothing = 0.35f;
    d->generator = 0;
    d->seed = 0;
    d->banks.clear();
    d->crossings.clear();
}

void mark_changed(bool geometry) {
    if (geometry) g.dirty = true;
    g.autosave_needed = true;
    g.change_time = ui::time();
}

void push_history() { g.history.push(g.doc); }

// Scales the control points so they sit on the built line (only when they do not already).
void normalize_if_needed() {
    TrackShape s;
    if (track_build(g.doc, &s) && fabsf(s.scale - 1.0f) > 1e-4f) track_normalize(&g.doc);
}

void after_replace() {
    g.selected_dot = -1;
    g.hover_dot = -1;
    g.fit_pending = true;
    mark_changed(true);
}

void autosave() {
    if (!g.autosave_needed || plat::is_headless()) return;
    StrBuf text;
    track_to_json(g.doc, &text);
    if (plat::file_write_atomic(autosave_path(".drawit").str(), text.c_str(), text.len())) {
        plat::file_write_atomic(autosave_path(".file").str(), g.file.c_str(), g.file.len());
        g.autosave_needed = false;
    }
}

void ensure_ready() {
    if (g.ready) return;
    g.ready = true;
    doc_reset(&g.doc, TrackKind::Circuit);
    // Render tests must not depend on what the player last edited.
    if (plat::is_headless()) return;
    StrBuf text;
    TrackDoc loaded;
    if (plat::file_read_text(autosave_path(".drawit").str(), &text) && track_from_json(text.str(), &loaded)) {
        track_doc_sanitize(&loaded);
        track_doc_copy(loaded, &g.doc);
        StrBuf file;
        if (plat::file_read_text(autosave_path(".file").str(), &file)) g.file.set(str_trim(file.str()));
    }
    g.name_buf.set(g.doc.name.str());
}

u32 fresh_seed() {
    if (!g.seed_ready) {
        u64 t = (u64)plat::unix_time_ms();
        g.seed_base = (u32)(t ^ (t >> 32));
        g.seed_ready = true;
    }
    u32 v = g.seed_base + ++g.seed_count;
    u32 s = (u32)hash_bytes(&v, sizeof(v));
    return s ? s : 1;
}

void generate(TrackGenerator gen, u32 seed) {
    push_history();
    track_generate(gen, seed, &g.doc);
    g.doc.banks.clear();  // a new layout: its corners and crossings are not the old ones
    g.doc.crossings.clear();
    track_doc_sanitize(&g.doc);
    normalize_if_needed();
    g.last_style = (i32)gen;
    after_replace();
}

void set_kind(TrackKind kind) {
    if (kind == g.doc.kind) return;
    push_history();
    // The points stay: a loop opens at ctrl[0] for a rally stage, a stage closes into a loop.
    g.doc.kind = kind;
    track_doc_sanitize(&g.doc);
    track_normalize(&g.doc);
    after_replace();
}

// Undo/redo across an Open or New must not keep the other file's name, or Save would overwrite it.
void forget_file_if_other_track(const StrBuf& name_before) {
    if (!str_eq(name_before.str(), g.doc.name.str()) || g.doc.name.len() == 0) g.file.clear();
}

void undo() {
    StrBuf before;
    before.set(g.doc.name.str());
    if (!g.history.undo_step(&g.doc)) return;
    forget_file_if_other_track(before);
    g.selected_dot = -1;
    mark_changed(true);
}

void redo() {
    StrBuf before;
    before.set(g.doc.name.str());
    if (!g.history.redo_step(&g.doc)) return;
    forget_file_if_other_track(before);
    g.selected_dot = -1;
    mark_changed(true);
}

void save_track() {
    if (g.doc.ctrl.count == 0) {
        ui::toast("Draw a track first");
        return;
    }
    if (track_store_save(g.doc, &g.file)) ui::toast("Saved");
    else ui::toast("Could not save the track");
    mark_changed(false);  // the autosave remembers the file name
}

void open_share() {
    track_to_share_code(g.doc, &g.share_code);
    g.share_wrap_w = -1;
    g.share_error = false;
    ui::open_modal(SHARE_MODAL);
}

void open_saved_list() {
    track_store_list(&g.saved);
    g.confirm_delete = -1;
    ui::open_modal(OPEN_MODAL);
}

i32 min_points() { return track_closed(g.doc) ? 3 : 2; }

void remove_dot(i32 i) {
    if (i < 0 || i >= (i32)g.doc.ctrl.count) return;
    if ((i32)g.doc.ctrl.count <= min_points()) {
        ui::toast(track_closed(g.doc) ? "A loop needs at least 3 points" : "A stage needs at least 2 points");
        return;
    }
    push_history();
    g.doc.ctrl.remove_ordered((u32)i);
    track_normalize(&g.doc);
    g.selected_dot = -1;
    g.hover_dot = -1;
    mark_changed(true);
}

// Adds a control point at q, between the two points of the nearest control segment.
void insert_dot(Vec2 q) {
    Array<Vec2>& c = g.doc.ctrl;
    if (c.count >= TRACK_MAX_CTRL) {
        ui::toast("This track has the most points it can have");
        return;
    }
    u32 at = c.count;
    if (c.count >= 2) {
        bool closed = track_closed(g.doc) && c.count >= 3;
        f32 t = 0, d2 = 0;
        u32 seg = polyline_nearest(c.data, c.count, closed, q, &t, &d2);
        at = seg + 1;
        // An open stage grows at its ends when the click is beyond them.
        if (!closed && seg == 0 && t <= 0.0f) at = 0;
        if (!closed && seg + 2 == c.count && t >= 1.0f) at = c.count;
    }
    push_history();
    c.insert(at, q);
    g.doc.generator = 0;
    track_normalize(&g.doc);
    g.selected_dot = (i32)at;
    mark_changed(true);
}

// ---------------------------------------------------------------------------------------------
// View

Vec2 to_screen(Vec2 w) {
    Vec2 c = g.canvas.center();
    return Vec2(c.x + (w.x - g.center.x) * g.zoom, c.y - (w.y - g.center.y) * g.zoom);
}

Vec2 to_world(Vec2 s) {
    Vec2 c = g.canvas.center();
    return Vec2(g.center.x + (s.x - c.x) / g.zoom, g.center.y - (s.y - c.y) / g.zoom);
}

// Direction of a world vector on screen (y flips).
Vec2 screen_dir(Vec2 d) { return normalize(Vec2(d.x, -d.y)); }

f32 zoom_min() { return Max(Min(g.canvas.w, g.canvas.h), 1.0f) / 30000.0f; }  // 30 km across
f32 zoom_max() { return Max(Min(g.canvas.w, g.canvas.h), 1.0f) / 30.0f; }     // 30 m across

void zoom_at(Vec2 screen_pos, f32 factor) {
    Vec2 w = to_world(screen_pos);
    g.zoom = Clamp(g.zoom * factor, zoom_min(), zoom_max());
    Vec2 c = g.canvas.center();
    g.center = Vec2(w.x - (screen_pos.x - c.x) / g.zoom, w.y + (screen_pos.y - c.y) / g.zoom);
}

void fit_view() {
    Rect r = g.canvas;
    if (r.w < 4 || r.h < 4) return;
    Vec2 mn, mx;
    bool any = false;
    const Array<Vec2>& pts = g.shape.valid ? g.shape.pts : g.doc.ctrl;
    for (Vec2 p : pts) {
        if (!any) mn = mx = p;
        mn = Vec2(Min(mn.x, p.x), Min(mn.y, p.y));
        mx = Vec2(Max(mx.x, p.x), Max(mx.y, p.y));
        any = true;
    }
    if (!any) {
        g.center = Vec2(0, 0);
        g.zoom = Clamp(Min(r.w, r.h) / 1500.0f, zoom_min(), zoom_max());
        return;
    }
    // Keep clear of the tool chips at the top and the buttons on the right, with room for the start
    // tag and the A / B markers that sit beside the road.
    Rect use(r.x + pt(28), r.y + pt(68), r.w - pt(28) - pt(72), r.h - pt(68) - pt(44));
    use = rect_inset(use, pt(18));
    if (use.w < pt(120) || use.h < pt(120)) use = rect_inset(r, pt(16));
    f32 pad = g.doc.width_m + 20.0f;
    Vec2 size(Max(mx.x - mn.x + pad, 40.0f), Max(mx.y - mn.y + pad, 40.0f));
    g.zoom = Clamp(Min(use.w / size.x, use.h / size.y), zoom_min(), zoom_max());
    // Centre the track in the usable part, not in the whole canvas.
    Vec2 mid = (mn + mx) * 0.5f;
    Vec2 off = use.center() - r.center();
    g.center = Vec2(mid.x - off.x / g.zoom, mid.y + off.y / g.zoom);
}

// ---------------------------------------------------------------------------------------------
// Canvas input

CanvasOverlay overlay_layout(Rect r) {
    CanvasOverlay o;
    Rect in = rect_inset(r, pt(10));
    f32 b = pt(44), gap = pt(8);
    o.tools = Rect(in.x, in.y, Min(pt(264), Max(in.w - b - gap * 2, pt(150))), b);
    o.fit = Rect(in.right() - b, in.y, b, b);
    o.zoom_in = Rect(o.fit.x, o.fit.bottom() + gap, b, b);
    o.zoom_out = Rect(o.fit.x, o.zoom_in.bottom() + gap, b, b);
    o.has_remove = g.tool == TOOL_DOTS && g.selected_dot >= 0 && g.selected_dot < (i32)g.doc.ctrl.count;
    o.remove_dot = Rect(o.fit.x, o.zoom_out.bottom() + gap * 2, b, b);
    return o;
}

bool over_overlay(const CanvasOverlay& o, Vec2 m) {
    return o.tools.contains(m) || o.fit.contains(m) || o.zoom_in.contains(m) || o.zoom_out.contains(m) ||
           (o.has_remove && o.remove_dot.contains(m));
}

// Control point under the pointer (screen distance), or -1.
i32 dot_at(Vec2 m) {
    i32 best = -1;
    f32 best_d = pt(16) * pt(16);
    for (u32 i = 0; i < g.doc.ctrl.count; i++) {
        f32 d = length_sq(to_screen(g.doc.ctrl[i]) - m);
        if (d <= best_d) {
            best_d = d;
            best = (i32)i;
        }
    }
    return best;
}

void begin_drag(Drag d, input::MouseButton b, Vec2 m) {
    g.drag = d;
    g.drag_button = b;
    g.press_pos = g.last_mouse = m;
    g.drag_px = 0;
}

void finish_stroke() {
    // A tap or a tiny scribble is not an attempt to draw.
    if (g.stroke.count < 3 || g.drag_px < pt(12)) {
        g.stroke.clear();
        return;
    }
    Array<Vec2> ctrl;
    if (!track_from_stroke(g.stroke.data, g.stroke.count, g.doc.kind, &ctrl)) {
        ui::toast(track_closed(g.doc) ? "Draw a bigger loop" : "Draw a longer road");
        g.stroke.clear();
        return;
    }
    push_history();
    g.doc.ctrl.copy_from(ctrl);
    g.doc.generator = 0;
    g.doc.seed = 0;
    g.doc.banks.clear();
    g.doc.crossings.clear();
    track_normalize(&g.doc);
    g.stroke.clear();
    after_replace();
}

// The crossing under screen point m (its marker), or -1.
i32 crossing_at(Vec2 m) {
    f32 r = Max(pt(16), g.doc.width_m * g.zoom * 0.9f);
    i32 best = -1;
    f32 best_d = r;
    for (u32 k = 0; k < g.shape.crossings.count; k++) {
        f32 d = distance(to_screen(g.shape.crossings[k].pos), m);
        if (d < best_d) {
            best_d = d;
            best = (i32)k;
        }
    }
    return best;
}

// What crossing k is: a tunnel or a bridge, and whether its first pass (seg_a) goes over.
void crossing_style(u32 k, bool* tunnel, bool* a_over) {
    i32 e = track_cross_find(g.doc, g.shape, k);
    *tunnel = e >= 0 && g.doc.crossings[(u32)e].tunnel;
    *a_over = e >= 0 && g.doc.crossings[(u32)e].over == 1;  // default: the later pass goes over
}

void set_crossing_style(u32 k, bool tunnel, bool a_over) {
    bool t0, a0;
    crossing_style(k, &t0, &a0);
    if (t0 == tunnel && a0 == a_over) return;
    push_history();
    track_cross_set(&g.doc, g.shape, k, tunnel ? 1 : 0, a_over ? 1 : 0);
    g.cross_sel = (i32)k;
    g.cross_focus = true;
    mark_changed(true);
}

void finish_drag() {
    // A click on a crossing picks it (the Crossings panel shows it); a click on the picked one goes on to
    // its next structure: bridge, the other leg over, tunnel, tunnel under the other leg.
    if (g.drag_px < pt(6) && g.drag != Drag::MoveDot && g.drag_button == input::MouseButton::Left) {
        i32 k = crossing_at(g.press_pos);
        if (k >= 0) {
            if (g.cross_focus && g.cross_sel == k) {
                bool tunnel, a_over;
                crossing_style((u32)k, &tunnel, &a_over);
                u32 step = (tunnel ? 2u : 0u) + (a_over ? 1u : 0u);
                step = (step + 1) % 4;
                set_crossing_style((u32)k, step >= 2, (step & 1) != 0);
            }
            g.cross_sel = k;
            g.cross_focus = true;
            g.bank_focus = false;
            g.drag = Drag::None;
            g.drag_dot = -1;
            g.drag_pushed = false;
            g.stroke.clear();
            return;
        }
    }
    switch (g.drag) {
        case Drag::Stroke: finish_stroke(); break;
        case Drag::MoveDot:
            if (g.drag_pushed) {
                track_normalize(&g.doc);
                mark_changed(true);
            }
            break;
        case Drag::DotsPress: insert_dot(to_world(g.press_pos)); break;
        default: break;
    }
    g.drag = Drag::None;
    g.drag_dot = -1;
    g.drag_pushed = false;
}

// Stops a drag without finishing it (a dialog opened or the screen is left). A moved dot still gets
// its normalize so the document stays consistent.
void cancel_drag() {
    if (g.drag == Drag::MoveDot && g.drag_pushed) {
        track_normalize(&g.doc);
        mark_changed(true);
    }
    g.drag = Drag::None;
    g.drag_dot = -1;
    g.drag_pushed = false;
    g.stroke.clear();
}

void start_canvas_drag(Vec2 m) {
    if (ui::any_active()) return;
    bool space = input::key_down(input::Key::Space) && !ui::text_input_active();
    if (input::mouse_pressed(input::MouseButton::Middle)) {
        begin_drag(Drag::Pan, input::MouseButton::Middle, m);
    } else if (input::mouse_pressed(input::MouseButton::Right)) {
        if (g.tool == TOOL_DOTS) remove_dot(dot_at(m));
    } else if (input::mouse_pressed(input::MouseButton::Left)) {
        if (space || g.tool == TOOL_PAN) {
            begin_drag(Drag::Pan, input::MouseButton::Left, m);
        } else if (g.tool == TOOL_DRAW) {
            begin_drag(Drag::Stroke, input::MouseButton::Left, m);
            g.stroke.clear();
            g.stroke.push(to_world(m));
        } else {
            i32 d = dot_at(m);
            if (d >= 0) {
                begin_drag(Drag::MoveDot, input::MouseButton::Left, m);
                g.drag_dot = d;
                g.drag_pushed = false;
                g.selected_dot = d;
                g.grab_offset = g.doc.ctrl[(u32)d] - to_world(m);
            } else {
                begin_drag(Drag::DotsPress, input::MouseButton::Left, m);
            }
        }
    }
}

void continue_canvas_drag(Vec2 m) {
    Vec2 delta = m - g.last_mouse;
    g.drag_px += length(delta);
    g.last_mouse = m;
    switch (g.drag) {
        case Drag::Pan: g.center = g.center - Vec2(delta.x / g.zoom, -delta.y / g.zoom); break;
        case Drag::Stroke: {
            Vec2 w = to_world(m);
            if (g.stroke.count < STROKE_MAX && distance(w, g.stroke.last()) * g.zoom >= pt(3)) g.stroke.push(w);
            break;
        }
        case Drag::MoveDot:
            if (g.drag_dot >= (i32)g.doc.ctrl.count) {
                g.drag = Drag::None;
                break;
            }
            if (!g.drag_pushed && distance(m, g.press_pos) < pt(3)) break;
            if (!g.drag_pushed) {
                push_history();
                g.drag_pushed = true;
                g.doc.generator = 0;
            }
            g.doc.ctrl[(u32)g.drag_dot] = to_world(m) + g.grab_offset;
            mark_changed(true);
            break;
        case Drag::DotsPress:
            // Dragging on empty space moves the view instead (handy on touch screens).
            if (distance(m, g.press_pos) > pt(8)) g.drag = Drag::Pan;
            break;
        case Drag::None: break;
    }
    if (!input::mouse_down(g.drag_button)) {
        if (g.drag == Drag::Stroke && distance(to_world(m), g.stroke.last()) > 0.0f && g.stroke.count < STROKE_MAX)
            g.stroke.push(to_world(m));
        finish_drag();
    }
}

void canvas_input(const CanvasOverlay& o) {
    Vec2 m = input::mouse_pos();
    if (any_modal()) {
        cancel_drag();
        g.hover_dot = -1;
        return;
    }
    bool inside = g.canvas.contains(m) && !over_overlay(o, m);

    g.hover_dot = -1;
    if (g.tool == TOOL_DOTS) {
        if (g.drag == Drag::MoveDot) g.hover_dot = g.drag_dot;
        else if (inside && g.drag == Drag::None &&
                 (!input::last_input_was_touch() || input::mouse_down(input::MouseButton::Left)))
            g.hover_dot = dot_at(m);
    }

    f32 wheel = input::wheel();
    if (inside && wheel != 0.0f) zoom_at(m, powf(1.2f, wheel));

    if (g.drag == Drag::None) {
        if (inside) start_canvas_drag(m);
    } else {
        continue_canvas_drag(m);
        // Widgets drawn after the canvas should not react to a drag that belongs to it.
        input::consume_mouse();
    }
}

void shortcuts() {
    if (ui::text_input_active() || g.drag != Drag::None) return;
    bool ctrl = (input::modifiers() & input::MODIFIER_CTRL) != 0;
    bool shift = (input::modifiers() & input::MODIFIER_SHIFT) != 0;
    if (ctrl && input::key_pressed(input::Key::Z)) {
        if (shift) redo();
        else undo();
    }
    if (ctrl && input::key_pressed(input::Key::Y)) redo();
    if (ctrl && input::key_pressed(input::Key::S)) save_track();
    if (!ctrl && input::key_pressed(input::Key::F)) g.fit_pending = true;
    if (!ctrl && (input::key_pressed(input::Key::Enter) || input::key_pressed(input::Key::KpEnter))) drive_now();
    if (input::key_pressed_repeat(input::Key::Equals) || input::key_pressed_repeat(input::Key::KpAdd))
        zoom_at(g.canvas.center(), 1.25f);
    if (input::key_pressed_repeat(input::Key::Minus) || input::key_pressed_repeat(input::Key::KpSubtract))
        zoom_at(g.canvas.center(), 0.8f);
    if (g.tool == TOOL_DOTS && (input::key_pressed(input::Key::Delete) || input::key_pressed(input::Key::Backspace))) {
        i32 d = g.hover_dot >= 0 ? g.hover_dot : g.selected_dot;
        if (d >= 0) remove_dot(d);
    }
}

// ---------------------------------------------------------------------------------------------
// Canvas drawing

void format_length(char* buf, usize n, f32 m) {
    if (m >= 1000.0f) snprintf(buf, n, "%.2f km", m / 1000.0f);
    else snprintf(buf, n, "%.0f m", m);
}

void draw_grid(Rect r) {
    const ui::Theme& t = ui::theme();
    draw2d::Canvas* cv = ui::canvas();
    f32 step = 50.0f;
    while (step * g.zoom < pt(8) && step < 500.0f) step = step == 50.0f ? 100.0f : 500.0f;
    if (step * g.zoom < pt(4)) return;
    f32 lw = Max(1.0f, pt(1));
    Vec2 w0 = to_world(Vec2(r.x, r.bottom()));
    Vec2 w1 = to_world(Vec2(r.right(), r.y));
    // Each line is as strong as the largest step it belongs to; fine lines fade in as you zoom.
    auto line_color = [&](i64 metres) {
        f32 level = (metres % 500 == 0) ? 500.0f : (metres % 100 == 0) ? 100.0f : 50.0f;
        f32 weight = level == 500.0f ? 1.0f : level == 100.0f ? 0.65f : 0.4f;
        f32 a = smoothstep(pt(6), pt(36), level * g.zoom) * weight;
        return color_alpha(t.line_soft, a);
    };
    f64 k0_x = floor((f64)w0.x / step), k1_x = floor((f64)w1.x / step);
    if (!(k1_x - k0_x < 2000.0)) return;  // far-out or broken view: no grid rather than millions of lines
    for (i64 k = (i64)k0_x; k <= (i64)k1_x; k++) {
        i64 metres = k * (i64)step;
        f32 x = roundf(to_screen(Vec2((f32)metres, 0)).x);
        cv->rect(Rect(x, r.y, lw, r.h), line_color(metres));
    }
    f64 k0_y = floor((f64)w0.y / step), k1_y = floor((f64)w1.y / step);
    if (!(k1_y - k0_y < 2000.0)) return;  // far-out or broken view: no grid rather than millions of lines
    for (i64 k = (i64)k0_y; k <= (i64)k1_y; k++) {
        i64 metres = k * (i64)step;
        f32 y = roundf(to_screen(Vec2(0, (f32)metres)).y);
        cv->rect(Rect(r.x, y, r.w, lw), line_color(metres));
    }
}

void draw_scale_bar(Rect r) {
    const ui::Theme& t = ui::theme();
    draw2d::Canvas* cv = ui::canvas();
    const f32 nice[] = {5, 10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000};
    f32 metres = nice[0];
    for (f32 v : nice)
        if (v * g.zoom <= pt(130)) metres = v;
    f32 len = metres * g.zoom;
    char label[32];
    if (metres >= 1000.0f) snprintf(label, sizeof(label), "%.0f km", metres / 1000.0f);
    else snprintf(label, sizeof(label), "%.0f m", metres);
    f32 tw = ui::text_width(font::UI_BOLD, ui::SIZE_SMALL, label);
    Rect box(r.x + pt(10), r.bottom() - pt(10) - pt(40), Max(len, tw) + pt(20), pt(40));
    cv->round_rect(box, pt(8), color_alpha(t.panel, 0.82f));
    f32 y = box.bottom() - pt(11);
    f32 x0 = box.x + pt(10), lw = Max(1.0f, pt(2));
    cv->line(Vec2(x0, y), Vec2(x0 + len, y), lw, t.ink);
    cv->line(Vec2(x0, y - pt(5)), Vec2(x0, y + pt(1)), lw, t.ink);
    cv->line(Vec2(x0 + len, y - pt(5)), Vec2(x0 + len, y + pt(1)), lw, t.ink);
    ui::text(Rect(x0, box.y + pt(3), box.w, pt(20)), label, font::UI_BOLD, ui::SIZE_SMALL, t.soft);
}

const Color MARK_DARK = rgba8(10, 12, 18);
const Color MARK_LIGHT = rgba8(240, 242, 246);

// Half the width of the start / finish band across the road (screen pixels).
f32 checker_half_width(f32 road_px) { return Max(road_px + pt(4), pt(20)) * 0.5f; }

// Chequered start / finish band across the whole road at p, facing along dir (screen space). It keeps a
// readable size when zoomed far out, where the road itself is only a few pixels wide.
void draw_checker(Vec2 p, Vec2 dir, f32 road_px) {
    draw2d::Canvas* cv = ui::canvas();
    Vec2 across = perp(dir);
    f32 w = checker_half_width(road_px) * 2.0f;
    f32 depth = Clamp(road_px * 0.3f, pt(7), pt(20));  // along the road: two rows of squares
    f32 cell = depth * 0.5f;
    i32 cells = Clamp((i32)roundf(w / cell), 4, 48);
    f32 cell_w = w / (f32)cells;
    // A dark rim with a thin light edge, so the band reads on the road, the grid and the panel colour.
    cv->rotated_rect(p, dir, Vec2(depth * 0.5f + pt(2.5f), w * 0.5f + pt(2.5f)), pt(3), color_alpha(MARK_LIGHT, 0.9f));
    cv->rotated_rect(p, dir, Vec2(depth * 0.5f + pt(1.5f), w * 0.5f + pt(1.5f)), pt(2), MARK_DARK);
    for (i32 row = 0; row < 2; row++)
        for (i32 k = 0; k < cells; k++) {
            if (((k + row) & 1) == 0) continue;  // the dark squares are the rim colour already
            Vec2 q = p + across * (-w * 0.5f + cell_w * ((f32)k + 0.5f)) + dir * (cell * ((f32)row - 0.5f));
            cv->rotated_rect(q, dir, Vec2(cell * 0.5f, cell_w * 0.5f), 0, MARK_LIGHT);
        }
}

// Squared distance from q to the nearest point of the screen polyline.
f32 dist_sq_to_line(const Array<Vec2>& scr, bool closed, Vec2 q) {
    if (scr.count < 2) return 1e30f;
    f32 t = 0, d2 = 0;
    polyline_nearest(scr.data, scr.count, closed, q, &t, &d2);
    return d2;
}

// Side of the road (unit vector across it) with more free room next to p, for a label.
Vec2 free_side(const Array<Vec2>& scr, bool closed, Vec2 p, Vec2 dir, f32 reach) {
    Vec2 side = perp(dir);
    if (dist_sq_to_line(scr, closed, p - side * reach) > dist_sq_to_line(scr, closed, p + side * reach) + 1.0f)
        side = side * -1.0f;
    return side;
}

// Centre for a box of size (w, h) placed beside the road, its near edge `gap` from p along side.
Vec2 beside(Vec2 p, Vec2 side, f32 gap, f32 w, f32 h) {
    f32 extent = fabsf(side.x) * w * 0.5f + fabsf(side.y) * h * 0.5f;
    return p + side * (gap + extent);
}

void draw_end_marker(const Array<Vec2>& scr, Vec2 p, Vec2 dir, f32 road_px, const char* letter, Color fill) {
    const ui::Theme& t = ui::theme();
    f32 gap = checker_half_width(road_px) + pt(6);
    Vec2 side = free_side(scr, false, p, dir, gap + pt(13));
    Vec2 c = beside(p, side, gap, pt(26), pt(26));
    ui::canvas()->circle(c, pt(13), color_alpha(MARK_DARK, 0.8f));
    ui::canvas()->circle(c, pt(11), fill);
    ui::text(Rect(c.x - pt(11), c.y - pt(11), pt(22), pt(22)), letter, font::UI_BOLD, ui::SIZE_BODY, t.accent_ink,
             ui::Align::Center);
}

// "Start" tag with a flag beside the start line of a loop.
void draw_start_tag(const Array<Vec2>& scr, Vec2 p, Vec2 dir, f32 road_px) {
    const ui::Theme& t = ui::theme();
    draw2d::Canvas* cv = ui::canvas();
    const char* label = "Start";
    f32 tw = ui::text_width(font::UI_BOLD, ui::SIZE_SMALL, label);
    f32 w = pt(8) + pt(16) + pt(4) + tw + pt(10), h = pt(26);
    f32 half = checker_half_width(road_px);
    f32 gap = half + pt(8);
    Vec2 side = free_side(scr, true, p, dir, gap + pt(20));
    Vec2 c = beside(p, side, gap, w, h);
    // A short stalk from the end of the band to the tag.
    Vec2 edge = c - side * (fabsf(side.x) * w * 0.5f + fabsf(side.y) * h * 0.5f);
    cv->line(p + side * (half + pt(1)), edge, Max(1.0f, pt(2)), t.accent);
    Rect r(c.x - w * 0.5f, c.y - h * 0.5f, w, h);
    cv->round_rect(rect_inset(r, -pt(1.5f)), h * 0.5f + pt(1.5f), color_alpha(MARK_DARK, 0.85f));
    cv->round_rect(r, h * 0.5f, t.accent);
    ui::icon(ui::Icon::Flag, Rect(r.x + pt(8), c.y - pt(8), pt(16), pt(16)), t.accent_ink, 2.0f);
    ui::text(Rect(r.x + pt(28), r.y, tw + pt(2), h), label, font::UI_BOLD, ui::SIZE_SMALL, t.accent_ink);
}

// Arrow along the road just after the start line, so the driving direction of a loop is clear.
void draw_start_arrow(const Array<Vec2>& scr, f32 road_px) {
    const ui::Theme& t = ui::theme();
    u32 n = scr.count;
    if (n < 3) return;
    f32 from = checker_half_width(road_px) * 0.5f + pt(14);
    f32 to = from + Clamp(road_px * 2.5f, pt(34), pt(90));
    // Collect the part of the line between the two screen distances from the start.
    static Array<Vec2> pts;
    pts.clear();
    f32 run = 0;
    for (u32 i = 1; i < n && run < to; i++) {
        Vec2 a = scr[i - 1], b = scr[i];
        f32 seg = distance(a, b);
        if (seg <= 0.0f) continue;
        if (run + seg >= from) {
            f32 t0 = Max(0.0f, (from - run) / seg), t1 = Min(1.0f, (to - run) / seg);
            if (pts.count == 0) pts.push(lerp(a, b, t0));
            pts.push(lerp(a, b, t1));
        }
        run += seg;
    }
    if (pts.count < 2 || run < to) return;  // the whole loop is tiny on screen
    Vec2 tip = pts.last();
    Vec2 back = pts[pts.count - 2];
    for (u32 i = pts.count - 1; i > 0 && distance(back, tip) < pt(4); i--) back = pts[i - 1];
    Vec2 d = normalize(tip - back);
    if (length_sq(d) == 0.0f) return;
    f32 lw = Clamp(road_px * 0.22f, pt(2.5f), pt(6));
    f32 head = lw * 1.4f + pt(5);
    Vec2 nrm = perp(d);
    Vec2 h1 = tip - d * head + nrm * head * 0.8f, h2 = tip - d * head - nrm * head * 0.8f;
    draw2d::Canvas* cv = ui::canvas();
    f32 rim = lw + Max(2.0f, pt(2.5f));
    Color dark = MARK_DARK;  // opaque: the polyline segments overlap
    cv->polyline(pts.data, pts.count, rim, dark, false);
    cv->line(tip, h1, rim, dark);
    cv->line(tip, h2, rim, dark);
    cv->polyline(pts.data, pts.count, lw, t.accent, false);
    cv->line(tip, h1, lw, t.accent);
    cv->line(tip, h2, lw, t.accent);
}

void draw_road(f32* road_px_out) {
    const ui::Theme& t = ui::theme();
    draw2d::Canvas* cv = ui::canvas();
    const TrackShape& s = g.shape;
    static Array<Vec2> scr;
    scr.clear();
    scr.reserve(s.pts.count);
    for (Vec2 p : s.pts) scr.push(to_screen(p));
    u32 n = scr.count;
    f32 road = Max(g.doc.width_m * g.zoom, pt(3));
    *road_px_out = road;
    Color asphalt = t.dark ? hex(0x3A4460FF) : hex(0x4A505CFF);
    // Opaque colours: the segments of a polyline overlap, so transparent ones would add up.
    cv->polyline(scr.data, n, road + pt(8), color_lerp(t.panel, t.accent, 0.16f), s.closed);
    cv->polyline(scr.data, n, g.doc.width_m * g.zoom + pt(3), t.dark ? hex(0x0B0E16FF) : hex(0x23272FFF), s.closed);
    cv->polyline(scr.data, n, road, asphalt, s.closed);

    // Centre dashes once the road is wide enough on screen: 6 m painted, 10 m gap (points are 2 m apart).
    if (road >= pt(14)) {
        Color dash = color_alpha(rgba8(240, 242, 246), 0.35f);
        for (u32 i = 0; i + 3 < n; i += 8) cv->line(scr[i], scr[i + 3], Max(1.0f, pt(1.2f)), dash);
    }

    // Direction chevrons about every 250 m.
    f32 a = Clamp(road * 0.35f, pt(3.5f), pt(8));
    for (f32 d = 125.0f; d < s.length - 60.0f; d += 250.0f) {
        Vec2 p, dir;
        track_shape_sample(s, d, &p, &dir);
        Vec2 sp = to_screen(p), sd = screen_dir(dir), sn = perp(sd);
        Color c = color_alpha(rgba8(240, 242, 246), 0.8f);
        cv->line(sp + sd * a * 0.5f, sp - sd * a * 0.5f + sn * a, Max(1.0f, pt(1.8f)), c);
        cv->line(sp + sd * a * 0.5f, sp - sd * a * 0.5f - sn * a, Max(1.0f, pt(1.8f)), c);
    }

    // Crossings (track_world.h): a bridge draws the upper road's deck with rails over the lower one; a
    // tunnel draws the upper road plain on top and portals on the lower road on both sides of it. The
    // upper road is the later one in the lap unless the player chose otherwise (click a crossing).
    for (u32 k = 0; k < s.crossings.count; k++) {
        const Crossing& c = s.crossings[k];
        bool tunnel, a_over;
        crossing_style(k, &tunnel, &a_over);
        u32 iu = a_over ? c.seg_a : c.seg_b, il = a_over ? c.seg_b : c.seg_a;
        auto dir_of = [&](u32 i) {
            u32 j = (i + 1 < n) ? i + 1 : 0;
            return normalize(scr[j] - scr[i]);
        };
        Vec2 sd = dir_of(iu), ld = dir_of(il);
        if (length_sq(sd) == 0.0f || length_sq(ld) == 0.0f) continue;
        Vec2 sp = to_screen(c.pos);
        f32 half_w = road * 0.5f + pt(3);
        f32 sn = Max(fabsf(sd.x * ld.y - sd.y * ld.x), 0.35f);
        f32 half_len = (road * 0.5f + pt(4)) / sn + pt(4);
        Color shadow = color_alpha(rgba8(10, 12, 18), 0.55f);
        if (!tunnel) {
            // The upper road casts a dark outline over the lower one.
            cv->rotated_rect(sp, sd, Vec2(half_len + pt(1.5f), half_w + pt(2.5f)), pt(3), shadow);
            cv->rotated_rect(sp, sd, Vec2(half_len, half_w), pt(2), color_mix_white(asphalt, 0.12f));
            Vec2 side = perp(sd) * half_w;
            Color rail = color_alpha(t.ink, 0.85f);
            cv->line(sp + side - sd * half_len, sp + side + sd * half_len, Max(1.0f, pt(1.6f)), rail);
            cv->line(sp - side - sd * half_len, sp - side + sd * half_len, Max(1.0f, pt(1.6f)), rail);
        } else {
            // The lower road darkens into the tunnel; portals (thick bars) where it goes under.
            f32 tl = (road * 0.5f + pt(6)) / sn + pt(6);
            cv->rotated_rect(sp, ld, Vec2(tl, road * 0.5f + pt(2)), pt(2), color_alpha(rgba8(8, 10, 14), 0.8f));
            Vec2 across = perp(ld) * (road * 0.5f + pt(4));
            for (int e = -1; e <= 1; e += 2) {
                Vec2 q = sp + ld * (tl * (f32)e);
                cv->line(q - across, q + across, Max(2.0f, pt(3.5f)), color_alpha(t.ink, 0.9f));
            }
            cv->rotated_rect(sp, sd, Vec2(half_len, road * 0.5f), pt(1), asphalt);
        }
        if (g.cross_focus && (i32)k == g.cross_sel) cv->circle_stroke(sp, Max(pt(16), road * 1.1f), Max(1.0f, pt(2.5f)), t.accent);
    }

    // Warnings.
    for (const TrackIssue& is : s.issues) {
        Vec2 p = to_screen(is.pos);
        if (is.type == TrackIssueType::TightCorner) {
            cv->circle(p, pt(7), rgba8(10, 12, 18, 200));
            cv->circle(p, pt(5), t.warn);
        } else if (is.type == TrackIssueType::NearOverlap) {
            cv->circle_stroke(p, Max(pt(12), road * 0.8f), Max(1.0f, pt(2.5f)), t.bad);
        }
    }

    // Banking: the corner the panel shows gets a ring; banked corners a tag with their angle.
    for (u32 k = 0; k < s.corners.count; k++) {
        Vec2 p, dir;
        track_shape_sample(s, s.corners[k].s_apex, &p, &dir);
        Vec2 sp = to_screen(p);
        i32 e = track_bank_find(g.doc, s, k);
        if (g.bank_focus && (i32)k == g.bank_corner) cv->circle_stroke(sp, Max(pt(14), road * 0.9f), Max(1.0f, pt(2.5f)), t.accent);
        if (e < 0) continue;
        char tag[16];
        snprintf(tag, sizeof(tag), "%.0f\xC2\xB0", g.doc.banks[(u32)e].deg);
        Rect r(sp.x - pt(18), sp.y - pt(10), pt(36), pt(20));
        cv->round_rect(r, pt(6), color_alpha(rgba8(10, 12, 18), 0.75f));
        ui::text(r, tag, font::UI_BOLD, ui::SIZE_SMALL, rgba8(240, 242, 246), ui::Align::Center);
    }

    // Start line on top of everything else on the road. A loop gets a "Start" tag and an arrow for
    // the driving direction; a stage gets a finish line too and its A and B markers.
    if (n >= 2) {
        // Directions from the world points: on screen they can be less than a pixel apart.
        Vec2 d0 = screen_dir(s.pts[1] - s.pts[0]);
        if (s.closed) {
            draw_start_arrow(scr, road);
            draw_checker(scr[0], d0, road);
            draw_start_tag(scr, scr[0], d0, road);
        } else {
            Vec2 d1 = screen_dir(s.pts[n - 1] - s.pts[n - 2]);
            draw_checker(scr[0], d0, road);
            draw_checker(scr[n - 1], d1, road);
            draw_end_marker(scr, scr[0], d0, road, "A", t.accent);
            draw_end_marker(scr, scr[n - 1], d1, road, "B", t.accent2);
        }
    }
}

void draw_dots() {
    const ui::Theme& t = ui::theme();
    draw2d::Canvas* cv = ui::canvas();
    const Array<Vec2>& c = g.doc.ctrl;
    if (c.count == 0) return;
    static Array<Vec2> scr;
    scr.clear();
    for (Vec2 p : c) scr.push(to_screen(p));
    bool closed = track_closed(g.doc) && c.count >= 3;
    cv->polyline(scr.data, scr.count, Max(1.0f, pt(1.5f)), color_alpha(t.accent, 0.55f), closed);
    for (u32 i = 0; i < scr.count; i++) {
        bool sel = (i32)i == g.selected_dot, hov = (i32)i == g.hover_dot;
        if (hov) cv->circle(scr[i], pt(14), color_alpha(t.accent, 0.22f));
        cv->circle(scr[i], pt(7.5f), rgba8(10, 12, 18, 220));
        cv->circle(scr[i], pt(6), sel ? t.accent : rgba8(240, 242, 246));
        if (sel) cv->circle(scr[i], pt(2.5f), t.accent_ink);
        if (hov) cv->circle_stroke(scr[i], pt(10.5f), Max(1.0f, pt(2)), t.accent);
    }
}

void draw_empty_hint(Rect r) {
    const ui::Theme& t = ui::theme();
    f32 w = Min(r.w - pt(48), pt(420));
    Vec2 c = r.center();
    ui::canvas()->circle(Vec2(c.x, c.y - pt(40)), pt(30), color_alpha(t.accent, 0.14f));
    ui::icon(ui::Icon::Pencil, Rect(c.x - pt(17), c.y - pt(57), pt(34), pt(34)), t.accent, 2.2f);
    ui::text_wrapped(Rect(c.x - w * 0.5f, c.y + pt(4), w, pt(80)),
                     "Draw a loop with your mouse or finger, or pick a style under Generate", font::UI, 16, t.soft,
                     ui::Align::Center);
}

const char* tool_hint() {
    if (g.tool == TOOL_DRAW) return track_closed(g.doc) ? "Drag to draw a loop" : "Drag to draw a road from A to B";
    if (g.tool == TOOL_DOTS) return "Drag a dot to move it, click to add one, right-click to remove";
    return "Drag to move the view, scroll to zoom";
}

void draw_canvas(const CanvasOverlay& o) {
    const ui::Theme& t = ui::theme();
    draw2d::Canvas* cv = ui::canvas();
    Rect r = g.canvas;
    f32 rad = pt(t.radius);
    cv->shadow(Rect(r.x, r.y + pt(6), r.w, r.h), rad, pt(22), color_alpha(t.shadow, 0.55f));
    cv->round_rect(r, rad, t.panel);
    cv->push_clip(rect_inset(r, Max(1.0f, pt(1))));
    draw_grid(r);

    f32 road_px = pt(3);
    if (g.shape.valid) draw_road(&road_px);
    if (g.tool == TOOL_DOTS || (!g.shape.valid && g.doc.ctrl.count > 0)) draw_dots();

    if (g.drag == Drag::Stroke && g.stroke.count >= 2) {
        static Array<Vec2> scr;
        scr.clear();
        for (Vec2 p : g.stroke) scr.push(to_screen(p));
        cv->polyline(scr.data, scr.count, Max(1.0f, pt(3)), t.accent, false);
    }
    if (g.doc.ctrl.count == 0 && g.drag != Drag::Stroke) draw_empty_hint(r);

    draw_scale_bar(r);
    // Hint for the current tool, bottom right.
    Str hint = tool_hint();
    f32 hw = Min(ui::text_width(font::UI, ui::SIZE_SMALL, hint) + pt(24), r.w - pt(200));
    if (hw > pt(80)) {
        Rect hr(r.right() - pt(10) - hw, r.bottom() - pt(10) - pt(32), hw, pt(32));
        cv->round_rect(hr, hr.h * 0.5f, color_alpha(t.panel, 0.82f));
        ui::text(rect_inset(hr, pt(12), 0), hint, font::UI, ui::SIZE_SMALL, t.dim, ui::Align::Center);
    }
    cv->pop_clip();
    cv->round_rect_stroke(r, rad, Max(1.0f, pt(1)), t.line_soft);

    // Floating controls.
    const Str tools[] = {"Draw", "Dots", "Pan"};
    i32 tool = g.tool;
    if (ui::chips(ui::make_id("tool_chips"), o.tools, tools, 3, &tool)) {
        g.tool = tool;
        g.selected_dot = -1;
    }
    if (ui::icon_button(ui::make_id("fit_view"), o.fit, ui::Icon::Fit, true, "Fit (F)")) g.fit_pending = true;
    if (ui::icon_button(ui::make_id("zoom_in"), o.zoom_in, ui::Icon::Plus)) zoom_at(r.center(), 1.4f);
    if (ui::icon_button(ui::make_id("zoom_out"), o.zoom_out, ui::Icon::Minus)) zoom_at(r.center(), 1.0f / 1.4f);
    if (o.has_remove && ui::icon_button(ui::make_id("remove_dot"), o.remove_dot, ui::Icon::Trash, true, "Remove dot"))
        remove_dot(g.selected_dot);
}

// ---------------------------------------------------------------------------------------------
// Side panel

Rect next_row(Rect* c, f32 h_pt) {
    Rect r = cut_top(c, pt(h_pt));
    cut_top(c, pt(8));
    return r;
}

void section_title(Rect* c, const char* title) {
    cut_top(c, pt(8));
    ui::text(cut_top(c, pt(30)), title, font::DISPLAY, 18, ui::theme().soft);
    cut_top(c, pt(4));
}

void split2(Rect r, Rect* a, Rect* b) {
    f32 gap = pt(8);
    f32 w = floorf((r.w - gap) * 0.5f);
    *a = Rect(r.x, r.y, w, r.h);
    *b = Rect(r.x + w + gap, r.y, r.w - w - gap, r.h);
}

// Cuts a UTF-8 string to max bytes without splitting a character.
void cut_utf8(StrBuf* s, usize max) {
    if (s->len() <= max) return;
    usize n = max;
    while (n > 0 && ((u8)s->c_str()[n] & 0xC0) == 0x80) n--;
    s->truncate(n);
}

// A slider bound to a document value. History is pushed once per drag, when the value first changes.
bool doc_slider(const char* key, Rect r, Str label, f32* value, f32 mn, f32 mx, f32 step, Str text) {
    ui::Id id = ui::make_id(key);
    f32 v = *value;
    bool changed = ui::slider(id, r, label, &v, mn, mx, step, text);
    if (changed) {
        if (g.slider_drag != id) {
            push_history();
            g.slider_drag = id;
        }
        *value = v;
    }
    if (g.slider_drag == id && !ui::is_active(id)) g.slider_drag = 0;
    return changed;
}

void info_row(Rect* c, const char* label, const char* value) {
    const ui::Theme& t = ui::theme();
    Rect r = cut_top(c, pt(28));
    ui::text(r, label, font::UI, ui::SIZE_BODY, t.soft);
    ui::text(r, value, font::UI_BOLD, ui::SIZE_BODY, t.ink, ui::Align::Right);
}

void issue_line(Rect* c, const char* text, Color dot) {
    const ui::Theme& t = ui::theme();
    f32 lh = ui::line_height(font::UI, ui::SIZE_BODY);
    ui::canvas()->circle(Vec2(c->x + pt(6), c->y + lh * 0.5f), pt(4.5f), dot);
    f32 h = ui::text_wrapped(Rect(c->x + pt(20), c->y, c->w - pt(20), pt(200)), text, font::UI, ui::SIZE_BODY, t.ink);
    cut_top(c, Max(h, lh) + pt(6));
}

void panel_name(Rect* c) {
    section_title(c, "Name");
    if (!ui::text_input_active()) {
        g.name_buf.set(g.doc.name.str());
        g.name_pushed = false;
    }
    if (ui::text_field(ui::make_id("track_name"), next_row(c, 46), &g.name_buf, TRACK_NAME_MAX, "Unnamed track")) {
        cut_utf8(&g.name_buf, TRACK_NAME_MAX);
        if (!g.name_pushed) {
            push_history();
            g.name_pushed = true;
        }
        g.doc.name.set(g.name_buf.str());
        mark_changed(false);
    }
}

void panel_edit(Rect* c) {
    section_title(c, "Edit");
    Rect a, b;
    split2(next_row(c, 44), &a, &b);
    if (ui::button(ui::make_id("undo"), a, "Undo", ui::ButtonKind::Secondary, g.history.can_undo(), ui::Icon::Undo)) undo();
    if (ui::button(ui::make_id("redo"), b, "Redo", ui::ButtonKind::Secondary, g.history.can_redo(), ui::Icon::Redo)) redo();
    split2(next_row(c, 44), &a, &b);
    if (ui::button(ui::make_id("reverse"), a, "Reverse", ui::ButtonKind::Secondary, g.doc.ctrl.count >= 2,
                   ui::Icon::Refresh)) {
        push_history();
        track_reverse(&g.doc);
        g.selected_dot = -1;
        mark_changed(true);
    }
    if (ui::button(ui::make_id("clear"), b, "Clear", ui::ButtonKind::Secondary, g.doc.ctrl.count > 0, ui::Icon::Trash)) {
        push_history();
        g.doc.ctrl.clear();
        g.doc.generator = 0;
        g.doc.seed = 0;
        g.doc.banks.clear();
        g.doc.crossings.clear();
        after_replace();
    }
}

void panel_track(Rect* c) {
    section_title(c, "Track");
    const Str kinds[] = {"Circuit", "Kart", "Rally"};
    i32 kind = (i32)g.doc.kind;
    if (ui::chips(ui::make_id("kind"), next_row(c, 46), kinds, 3, &kind)) set_kind((TrackKind)kind);

    TrackLimits lim = track_limits(g.doc.kind);
    char buf[32];
    format_length(buf, sizeof(buf), g.doc.length_m);
    if (doc_slider("length", next_row(c, 64), "Length", &g.doc.length_m, lim.min_length, lim.max_length, 10.0f, buf)) {
        track_normalize(&g.doc);
        mark_changed(true);
    }
    snprintf(buf, sizeof(buf), "%.1f m", g.doc.width_m);
    if (doc_slider("width", next_row(c, 64), "Width", &g.doc.width_m, lim.min_width, lim.max_width, 0.5f, buf))
        mark_changed(true);
    snprintf(buf, sizeof(buf), "%d %%", (int)roundf(g.doc.smoothing * 100.0f));
    if (doc_slider("smoothing", next_row(c, 64), "Smoothing", &g.doc.smoothing, 0.0f, 1.0f, 0.01f, buf)) {
        track_normalize(&g.doc);
        mark_changed(true);
    }
    // The land the track is driven on: generated rolling hills (the road follows them, crossings
    // become bridges) or a flat plane.
    const Str lands[] = {"Hills", "Flat"};
    i32 land = g.doc.terrain ? 1 : 0;
    if (ui::chips(ui::make_id("land"), next_row(c, 46), lands, 2, &land) && land != (i32)g.doc.terrain) {
        push_history();
        g.doc.terrain = (u8)land;
        mark_changed(true);
    }
}

// Banking: pick a corner (arrows, or the ring on the canvas follows), set its bank with the slider. 0 is
// the automatic camber; the canvas tags banked corners with their angle.
void panel_banking(Rect* c) {
    const ui::Theme& t = ui::theme();
    section_title(c, "Banking");
    const TrackShape& s = g.shape;
    if (!s.valid || !s.corners.count) {
        issue_line(c, "No corners yet.", t.faint);
        return;
    }
    i32 nc = (i32)s.corners.count;
    g.bank_corner = Clamp(g.bank_corner, 0, nc - 1);
    const Corner& corner = s.corners[(u32)g.bank_corner];
    Rect row = next_row(c, 44);
    Rect prev = cut_left(&row, pt(44));
    Rect next = cut_right(&row, pt(44));
    if (ui::icon_button(ui::make_id("bank_prev"), prev, ui::Icon::Back, true, "Previous corner"))
        g.bank_corner = (g.bank_corner + nc - 1) % nc, g.bank_focus = true;
    if (ui::icon_button(ui::make_id("bank_next"), next, ui::Icon::Chevron, true, "Next corner"))
        g.bank_corner = (g.bank_corner + 1) % nc, g.bank_focus = true;
    char label[64];
    snprintf(label, sizeof(label), "Corner %d of %d  \xC2\xB7  %s, %.0f m", g.bank_corner + 1, nc,
             corner.dir > 0 ? "left" : "right", corner.min_radius);
    ui::text(row, label, font::UI_BOLD, ui::SIZE_BODY, t.ink, ui::Align::Center);

    i32 entry = track_bank_find(g.doc, s, (u32)g.bank_corner);
    f32 deg = entry >= 0 ? Clamp(g.doc.banks[(u32)entry].deg, 0.0f, TRACK_BANK_EDIT_MAX_DEG) : 0.0f;
    char buf[48];
    if (deg > 0.0f) snprintf(buf, sizeof(buf), "%.1f\xC2\xB0", deg);
    else snprintf(buf, sizeof(buf), "Auto (%.1f\xC2\xB0)", track_auto_camber_deg(corner));
    ui::Id id = ui::make_id("bank_deg");
    f32 v = deg;
    if (ui::slider(id, next_row(c, 64), "Bank (outside high)", &v, 0.0f, TRACK_BANK_EDIT_MAX_DEG, 0.5f, buf) && v != deg) {
        if (g.slider_drag != id) {
            push_history();
            g.slider_drag = id;
        }
        track_bank_set(&g.doc, s, (u32)g.bank_corner, v);
        g.bank_focus = true;
        mark_changed(true);
    }
    if (g.slider_drag == id && !ui::is_active(id)) g.slider_drag = 0;
    u32 banked = 0;
    for (const TrackBank& b : g.doc.banks) banked += track_bank_corner(s, b) >= 0 ? 1 : 0;
    char line[96];
    if (banked == 1) snprintf(line, sizeof(line), "1 banked corner; the others have a mild camber");
    else if (banked) snprintf(line, sizeof(line), "%u banked corners; the others have a mild camber", banked);
    else snprintf(line, sizeof(line), "All corners have a mild automatic camber");
    issue_line(c, line, banked ? t.info : t.faint);
}

// Crossings: pick one (arrows, or click it on the canvas), make it a bridge or a tunnel and choose which
// road goes over.
void panel_crossings(Rect* c) {
    const ui::Theme& t = ui::theme();
    const TrackShape& s = g.shape;
    if (!s.valid || !s.crossings.count) return;
    section_title(c, "Crossings");
    i32 nc = (i32)s.crossings.count;
    g.cross_sel = Clamp(g.cross_sel, 0, nc - 1);
    Rect row = next_row(c, 44);
    Rect prev = cut_left(&row, pt(44));
    Rect next = cut_right(&row, pt(44));
    if (ui::icon_button(ui::make_id("cross_prev"), prev, ui::Icon::Back, true, "Previous crossing"))
        g.cross_sel = (g.cross_sel + nc - 1) % nc, g.cross_focus = true, g.bank_focus = false;
    if (ui::icon_button(ui::make_id("cross_next"), next, ui::Icon::Chevron, true, "Next crossing"))
        g.cross_sel = (g.cross_sel + 1) % nc, g.cross_focus = true, g.bank_focus = false;
    u32 k = (u32)g.cross_sel;
    bool tunnel, a_over;
    crossing_style(k, &tunnel, &a_over);
    f32 fa, fb;
    track_crossing_fractions(s, s.crossings[k], &fa, &fb);
    f32 up = (a_over ? fa : fb) * s.length, down = (a_over ? fb : fa) * s.length;
    char label[96];
    snprintf(label, sizeof(label), "Crossing %d of %d", g.cross_sel + 1, nc);
    ui::text(row, label, font::UI_BOLD, ui::SIZE_BODY, t.ink, ui::Align::Center);
    const Str kinds[] = {"Bridge", "Tunnel"};
    i32 kind = tunnel ? 1 : 0;
    if (ui::chips(ui::make_id("cross_kind"), next_row(c, 46), kinds, 2, &kind)) set_crossing_style(k, kind == 1, a_over);
    if (ui::button(ui::make_id("cross_swap"), next_row(c, 44), "Swap over / under", ui::ButtonKind::Secondary, true, ui::Icon::Refresh))
        set_crossing_style(k, tunnel, !a_over);
    char a[24], b[24];
    format_length(a, sizeof(a), up);
    format_length(b, sizeof(b), down);
    if (tunnel) snprintf(label, sizeof(label), "The road at %s goes over; the one at %s through a tunnel", a, b);
    else snprintf(label, sizeof(label), "The road at %s goes over on a bridge; the one at %s under it", a, b);
    issue_line(c, label, t.info);
    issue_line(c, "Click a crossing to pick it, click again to change it", t.faint);
}

void panel_generate(Rect* c) {
    const ui::Theme& t = ui::theme();
    section_title(c, "Generate");
    i32 from = g.doc.generator ? (i32)g.doc.generator - 1 : -1;
    u32 count = (u32)TrackGenerator::Count;
    Rect a, b;
    // One button per style in two columns, then "Another one" in the last free cell.
    for (u32 i = 0; i <= count; i += 2) {
        split2(next_row(c, 44), &a, &b);
        Rect cells[2] = {a, b};
        for (u32 k = 0; k < 2; k++) {
            u32 idx = i + k;
            if (idx < count) {
                TrackGenerator gen = (TrackGenerator)idx;
                ui::ButtonKind kind = (i32)idx == from ? ui::ButtonKind::Primary : ui::ButtonKind::Secondary;
                if (ui::button(ui::make_id("gen", (i32)idx), cells[k], generator_name(gen), kind)) generate(gen, fresh_seed());
            } else if (idx == count) {
                if (ui::button(ui::make_id("gen_again"), cells[k], "Another one", ui::ButtonKind::Secondary, from >= 0,
                               ui::Icon::Refresh))
                    generate((TrackGenerator)from, g.doc.seed + 1);
            }
        }
    }
    i32 style = from >= 0 ? from : g.last_style;
    if (style >= 0 && style < (i32)count) {
        f32 h = ui::text_wrapped(Rect(c->x, c->y, c->w, pt(200)), generator_description((TrackGenerator)style), font::UI,
                                 ui::SIZE_SMALL, t.dim);
        cut_top(c, h + pt(6));
    }
}

void panel_info(Rect* c) {
    const ui::Theme& t = ui::theme();
    section_title(c, "Info");
    const TrackShape& s = g.shape;
    if (!s.valid) {
        const char* msg = g.doc.ctrl.count == 0 ? "Nothing drawn yet."
                          : track_closed(g.doc) ? "A loop needs at least 3 points."
                                                : "A stage needs at least 2 points.";
        issue_line(c, msg, t.faint);
        return;
    }
    char buf[64];
    format_length(buf, sizeof(buf), s.length);
    info_row(c, "Length", buf);
    snprintf(buf, sizeof(buf), "%u", s.corners.count);
    info_row(c, "Corners", buf);
    if (s.corners.count) snprintf(buf, sizeof(buf), "%.0f m radius", s.min_radius);
    else snprintf(buf, sizeof(buf), "-");
    info_row(c, "Tightest corner", buf);
    format_length(buf, sizeof(buf), s.longest_straight);
    info_row(c, "Longest straight", buf);
    cut_top(c, pt(8));

    u32 tight = 0, near = 0, cross = 0;
    for (const TrackIssue& is : s.issues) {
        if (is.type == TrackIssueType::TightCorner) tight++;
        else if (is.type == TrackIssueType::NearOverlap) near++;
        else if (is.type == TrackIssueType::Crossing) cross++;
    }
    char line[128];
    if (near) {
        if (near == 1) snprintf(line, sizeof(line), "The road comes too close to itself in 1 place");
        else snprintf(line, sizeof(line), "The road comes too close to itself in %u places", near);
        issue_line(c, line, t.bad);
    }
    if (tight) {
        if (tight == 1) snprintf(line, sizeof(line), "1 corner is very tight for this width");
        else snprintf(line, sizeof(line), "%u corners are very tight for this width", tight);
        issue_line(c, line, t.warn);
    }
    if (cross) {
        u32 tunnels = 0;
        for (u32 k = 0; k < s.crossings.count; k++) {
            bool tn, ao;
            crossing_style(k, &tn, &ao);
            tunnels += tn ? 1 : 0;
        }
        u32 bridges = cross - Min(cross, tunnels);
        if (!tunnels && bridges == 1) snprintf(line, sizeof(line), "1 crossing: a bridge");
        else if (!tunnels) snprintf(line, sizeof(line), "%u crossings: bridges", bridges);
        else if (!bridges && tunnels == 1) snprintf(line, sizeof(line), "1 crossing: a tunnel");
        else if (!bridges) snprintf(line, sizeof(line), "%u crossings: tunnels", tunnels);
        else snprintf(line, sizeof(line), "%u crossings: %u bridge%s, %u tunnel%s", cross, bridges, bridges == 1 ? "" : "s", tunnels,
                      tunnels == 1 ? "" : "s");
        issue_line(c, line, t.info);
    }
    if (!near && !tight && !cross) issue_line(c, "Ready to drive: no problems found", t.good);
}

void panel_file(Rect* c) {
    const ui::Theme& t = ui::theme();
    section_title(c, "File");
    Rect row = next_row(c, 44);
    f32 gap = pt(8);
    f32 w = floorf((row.w - gap * 2) / 3.0f);
    Rect a = cut_left(&row, w);
    cut_left(&row, gap);
    Rect b = cut_left(&row, w);
    cut_left(&row, gap);
    if (ui::button(ui::make_id("save"), a, "Save", ui::ButtonKind::Secondary, g.doc.ctrl.count > 0, ui::Icon::Download))
        save_track();
    if (ui::button(ui::make_id("open"), b, "Open", ui::ButtonKind::Secondary, true, ui::Icon::Folder)) open_saved_list();
    if (ui::button(ui::make_id("new"), row, "New", ui::ButtonKind::Secondary, true, ui::Icon::Plus)) {
        push_history();
        doc_reset(&g.doc, g.doc.kind);
        g.file.clear();
        after_replace();
    }
    StrBuf note;
    if (g.file.len()) note = str_format("Saved as %s", g.file.c_str());
    else note.set("Not saved yet");
    ui::text(cut_top(c, pt(22)), note.str(), font::UI, ui::SIZE_SMALL, t.dim);
    cut_top(c, pt(4));
}

void panel_share(Rect* c) {
    section_title(c, "Share");
    if (ui::button(ui::make_id("share"), next_row(c, 44), "Share code", ui::ButtonKind::Secondary, true, ui::Icon::Share))
        open_share();
}

void panel_drive(Rect* c) {
    const ui::Theme& t = ui::theme();
    bool ok = g.shape.valid;
    if (ui::button(ui::make_id("test_drive"), next_row(c, 52), "Drive", ui::ButtonKind::Primary, ok, ui::Icon::Play)) drive_now();
    const char* car = g.doc.kind == TrackKind::Kart ? "Kart" : g.doc.kind == TrackKind::Rally ? "Rally car" : "Formula car";
    StrBuf note = ok ? str_format("%s  \xC2\xB7  Enter drives too", car) : str_copy("Draw a track first");
    ui::text(cut_top(c, pt(22)), note.str(), font::UI, ui::SIZE_SMALL, t.dim);
    cut_top(c, pt(10));
}

f32 panel_contents(Rect c) {
    f32 start = c.y;
    // A wide panel (below the canvas) gets two columns so less of it has to scroll.
    if (c.w >= pt(620)) {
        f32 gap = pt(28);
        f32 w = floorf((c.w - gap) * 0.5f);
        Rect a(c.x, c.y, w, c.h), b(c.x + w + gap, c.y, c.w - w - gap, c.h);
        panel_drive(&a);
        panel_name(&a);
        panel_edit(&a);
        panel_track(&a);
        panel_banking(&a);
        panel_crossings(&a);
        panel_info(&a);
        panel_generate(&b);
        panel_file(&b);
        panel_share(&b);
        return Max(a.y, b.y) - start;
    }
    panel_drive(&c);
    panel_name(&c);
    panel_edit(&c);
    panel_track(&c);
    panel_banking(&c);
    panel_crossings(&c);
    panel_generate(&c);
    panel_info(&c);
    panel_file(&c);
    panel_share(&c);
    return c.y - start;
}

void draw_panel(Rect r) {
    ui::panel(r);
    Rect view = rect_inset(r, pt(16), pt(10));
    Rect inner = ui::scroll_begin(ui::make_id("editor_panel"), view, g.panel_h);
    // Lay out with unlimited height: cut_top must not squash rows before the content height is known.
    Rect page(inner.x, inner.y, inner.w - pt(12), 1.0e6f);
    f32 used = panel_contents(page);
    ui::scroll_end();
    g.panel_h = used + pt(12);
}

// ---------------------------------------------------------------------------------------------
// Dialogs

Rect modal_rect(Rect area, f32 w_pt, f32 h_pt) {
    f32 w = Min(area.w - pt(24), pt(w_pt));
    f32 h = Min(area.h - pt(24), pt(h_pt));
    return rect_centered(area, w, h);
}

// Title row with a close button; returns false when the dialog was closed.
bool modal_header(Rect* in, const char* title) {
    Rect head = cut_top(in, pt(48));
    Rect close = cut_right(&head, pt(44));
    ui::text(head, title, font::DISPLAY_BOLD, 24, ui::theme().ink);
    cut_top(in, pt(8));
    if (ui::icon_button(ui::make_id("modal_close"), rect_centered(close, pt(44), pt(44)), ui::Icon::Close) ||
        ui::back_pressed()) {
        ui::close_modal();
        return false;
    }
    return true;
}

void load_saved(u32 i) {
    TrackDoc loaded;
    if (!track_store_load(g.saved[i].file.str(), &loaded)) {
        ui::toast("Could not open that track");
        return;
    }
    track_doc_sanitize(&loaded);
    push_history();
    track_doc_copy(loaded, &g.doc);
    normalize_if_needed();
    g.file.set(g.saved[i].file.str());
    after_replace();
    ui::close_modal();
}

const char* kind_name(TrackKind k) {
    switch (k) {
        case TrackKind::Circuit: return "Circuit";
        case TrackKind::Kart: return "Kart";
        case TrackKind::Rally: return "Rally";
    }
    return "";
}

void open_dialog(Rect area) {
    const ui::Theme& t = ui::theme();
    Rect r = modal_rect(area, 560, 620);
    if (!ui::modal_begin(OPEN_MODAL, r)) return;
    Rect in = rect_inset(r, pt(22), pt(16));
    // Escape first backs out of a delete question, then closes the dialog.
    if (g.confirm_delete >= 0 && ui::back_pressed()) g.confirm_delete = -1;
    if (!modal_header(&in, "Your tracks")) {
        ui::modal_end();
        return;
    }
    if (g.saved.count == 0) {
        ui::text_wrapped(in, "No saved tracks yet. Use Save to keep the track you are editing.", font::UI, ui::SIZE_BODY,
                         t.soft);
        ui::modal_end();
        return;
    }
    f32 item_h = pt(58), gap = pt(6);
    g.open_list_h = (f32)g.saved.count * (item_h + gap);
    ui::push_id("open_list");
    Rect list = ui::scroll_begin(ui::make_id("scroll"), in, g.open_list_h);
    i32 load = -1, to_delete = -1;
    for (u32 i = 0; i < g.saved.count; i++) {
        const SavedTrack& s = g.saved[i];
        Rect row = cut_top(&list, item_h);
        cut_top(&list, gap);
        row.w -= pt(12);
        Str name = s.name.len() ? s.name.str() : Str("Unnamed track");
        if (g.confirm_delete == (i32)i) {
            ui::canvas()->round_rect(row, pt(t.radius_small), color_alpha(t.bad, 0.12f));
            Rect cancel = cut_right(&row, pt(92));
            cut_right(&row, pt(8));
            Rect del = cut_right(&row, pt(92));
            StrBuf q = str_format("Delete %.*s?", (int)name.len, name.ptr);
            ui::text(rect_inset(row, pt(14), 0), q.str(), font::UI_BOLD, ui::SIZE_BODY, t.ink);
            if (ui::button(ui::make_id("del_yes", (i32)i), rect_inset(del, 0, pt(6)), "Delete", ui::ButtonKind::Danger))
                to_delete = (i32)i;
            if (ui::button(ui::make_id("del_no", (i32)i), rect_inset(cancel, 0, pt(6)), "Keep", ui::ButtonKind::Secondary))
                g.confirm_delete = -1;
            continue;
        }
        Rect del = cut_right(&row, pt(52));
        char len[32];
        format_length(len, sizeof(len), s.length_m);
        StrBuf sub = str_format("%s  \xC2\xB7  %s", kind_name(s.kind), len);
        bool current = g.file.len() && str_eq(g.file.str(), s.file.str());
        if (ui::list_item(ui::make_id("saved", (i32)i), row, name, sub.str(), current, ui::Icon::Flag)) load = (i32)i;
        if (ui::icon_button(ui::make_id("saved_del", (i32)i), rect_centered(del, pt(44), pt(44)), ui::Icon::Trash, true,
                            "Delete"))
            g.confirm_delete = (i32)i;
    }
    ui::scroll_end();
    ui::pop_id();

    if (to_delete >= 0) {
        StrBuf file = str_copy(g.saved[(u32)to_delete].file.str());
        if (track_store_delete(file.str())) {
            if (str_eq(g.file.str(), file.str())) g.file.clear();
            ui::toast("Track deleted");
        } else {
            ui::toast("Could not delete the track");
        }
        track_store_list(&g.saved);
        g.confirm_delete = -1;
    } else if (load >= 0) {
        load_saved((u32)load);
    }
    ui::modal_end();
}

// Splits the share code (no spaces) into lines that fit the width.
void wrap_share_code(f32 width) {
    if (g.share_wrap_w == width) return;
    g.share_wrap_w = width;
    g.share_lines.clear();
    Str code = g.share_code.str();
    f32 px = pt(ui::SIZE_SMALL);
    f32 x = 0;
    g.share_lines.push(0);
    for (usize i = 0; i < code.len; i++) {
        f32 adv = font::measure(font::UI, px, str_sub(code, i, 1));
        if (x + adv > width && x > 0) {
            g.share_lines.push((u32)i);
            x = 0;
        }
        x += adv;
    }
}

StrBuf without_spaces(Str s) {
    StrBuf out;
    for (usize i = 0; i < s.len; i++)
        if (s.ptr[i] != ' ' && s.ptr[i] != '\t' && s.ptr[i] != '\r' && s.ptr[i] != '\n') out.append_char(s.ptr[i]);
    return out;
}

void share_dialog(Rect area) {
    const ui::Theme& t = ui::theme();
    draw2d::Canvas* cv = ui::canvas();
    Rect r = modal_rect(area, 560, 520);
    if (!ui::modal_begin(SHARE_MODAL, r)) return;
    Rect in = rect_inset(r, pt(22), pt(16));
    if (!modal_header(&in, "Share track")) {
        ui::modal_end();
        return;
    }
    f32 h = ui::text_wrapped(Rect(in.x, in.y, in.w, pt(60)), "Send this code to a friend. They load it here with Load code.",
                             font::UI, ui::SIZE_BODY, t.soft);
    cut_top(&in, h + pt(8));

    // The code, wrapped by characters, in a small scrolling box.
    Rect box = cut_top(&in, Clamp(in.h - pt(250), pt(60), pt(140)));
    cv->round_rect(box, pt(t.radius_small), t.dark ? t.panel_alt : color_mix_white(t.panel_alt, 0.4f));
    Rect view = rect_inset(box, pt(12), pt(8));
    wrap_share_code(view.w - pt(12));
    f32 lh = ui::line_height(font::UI, ui::SIZE_SMALL);
    Rect lines = ui::scroll_begin(ui::make_id("share_code"), view, (f32)g.share_lines.count * lh);
    Str code = g.share_code.str();
    for (u32 i = 0; i < g.share_lines.count; i++) {
        usize from = g.share_lines[i];
        usize to = i + 1 < g.share_lines.count ? g.share_lines[i + 1] : code.len;
        Rect lr(lines.x, lines.y + (f32)i * lh, lines.w, lh);
        if (lr.bottom() < view.y || lr.y > view.bottom()) continue;
        ui::text(lr, str_sub(code, from, to - from), font::UI, ui::SIZE_SMALL, t.ink);
    }
    ui::scroll_end();
    cut_top(&in, pt(10));
    Rect copy_row = cut_top(&in, pt(44));
    if (ui::button(ui::make_id("copy_code"), Rect(copy_row.x, copy_row.y, Min(copy_row.w, pt(200)), copy_row.h),
                   "Copy code", ui::ButtonKind::Primary, true, ui::Icon::Share)) {
        // Headless test runs must not touch the desktop clipboard.
        if (!plat::is_headless()) plat::clipboard_set(g.share_code.str());
        ui::toast("Code copied");
    }
    ui::separator(cut_top(&in, pt(24)));

    ui::text(cut_top(&in, pt(28)), "Load a code", font::DISPLAY, 18, t.soft);
    Rect field_row = cut_top(&in, pt(46));
    Rect paste = cut_right(&field_row, pt(100));
    cut_right(&field_row, pt(8));
    if (ui::text_field(ui::make_id("share_input"), field_row, &g.share_input, 16000, "DRT1-...")) g.share_error = false;
    if (ui::button(ui::make_id("paste_code"), paste, "Paste", ui::ButtonKind::Secondary)) {
        StrBuf clip;
        if (plat::clipboard_get(&clip)) {
            g.share_input = without_spaces(clip.str());
            g.share_error = false;
        }
    }
    cut_top(&in, pt(10));
    Rect load_row = cut_top(&in, pt(44));
    StrBuf input = without_spaces(g.share_input.str());
    if (ui::button(ui::make_id("load_code"), Rect(load_row.x, load_row.y, Min(load_row.w, pt(200)), load_row.h),
                   "Load code", ui::ButtonKind::Secondary, input.len() > 0, ui::Icon::Download)) {
        TrackDoc loaded;
        if (track_from_share_code(input.str(), &loaded)) {
            track_doc_sanitize(&loaded);
            push_history();
            track_doc_copy(loaded, &g.doc);
            normalize_if_needed();
            g.file.clear();
            g.share_input.clear();
            after_replace();
            ui::close_modal();
            ui::toast("Track loaded");
        } else {
            g.share_error = true;
        }
    }
    if (g.share_error) {
        cut_top(&in, pt(6));
        ui::text(cut_top(&in, pt(24)), "That code is not a valid track", font::UI_BOLD, ui::SIZE_BODY, t.bad);
    }
    ui::modal_end();
}

void leave() {
    cancel_drag();
    autosave();
    go_back();
}

void drive_now() {
    cancel_drag();
    if (g.dirty) {
        track_build(g.doc, &g.shape);
        g.dirty = false;
    }
    if (!g.shape.valid) return;
    autosave();
    drive_open(g.doc, 0);
}

}  // namespace

bool editor_track_drivable() {
    ensure_ready();
    if (g.dirty) {
        track_build(g.doc, &g.shape);
        g.dirty = false;
    }
    return g.shape.valid;
}

void editor_drive() {
    ensure_ready();
    drive_now();
}

// Called when the game closes, so edits made in the last moments before closing are not lost.
void editor_shutdown() { autosave(); }

// ---------------------------------------------------------------------------------------------

void editor_open_generated(Str style, u32 seed) {
    ensure_ready();
    if (style.empty()) return;
    struct StyleId {
        const char* id;
        TrackGenerator gen;
    };
    const StyleId styles[] = {
        {"gp", TrackGenerator::GrandPrix}, {"flowing", TrackGenerator::Flowing}, {"technical", TrackGenerator::Technical},
        {"street", TrackGenerator::Street}, {"oval", TrackGenerator::Oval},     {"kart", TrackGenerator::Kart},
        {"rally", TrackGenerator::RallyStage},
    };
    for (const StyleId& s : styles) {
        if (str_eq_nocase(style, s.id)) {
            generate(s.gen, seed);
            return;
        }
    }
}

// Render tests: a saved track (e.g. tests/tracks/figure8.json) in the editor.
void editor_open_doc(const TrackDoc& doc) {
    ensure_ready();
    push_history();
    track_doc_copy(doc, &g.doc);
    track_doc_sanitize(&g.doc);
    normalize_if_needed();
    after_replace();
}

void screen_editor(Rect area) {
    ensure_ready();
    draw_background(area, false);
    Rect content = screen_margins(area);
    bool back = false;
    content = screen_header(content, "Track editor", &back);
    if (back || (!any_modal() && ui::back_pressed())) {
        leave();
        return;
    }

    // Layout: canvas left and panel right when wide, canvas on top when narrow or about square (a
    // canvas squeezed beside the panel would be taller than wide).
    Rect panel_rect;
    f32 pw = Clamp(content.w * 0.3f, pt(300), pt(380));
    if (content.w >= pt(900) && content.w - pw - pt(16) >= content.h * 0.95f) {
        panel_rect = cut_right(&content, pw);
        cut_right(&content, pt(16));
        g.canvas = content;
    } else {
        g.canvas = cut_top(&content, floorf(content.h * 0.58f));
        cut_top(&content, pt(12));
        panel_rect = content;
    }

    if (!any_modal()) shortcuts();
    draw_panel(panel_rect);

    CanvasOverlay o = overlay_layout(g.canvas);
    canvas_input(o);
    if (g.selected_dot >= (i32)g.doc.ctrl.count) g.selected_dot = -1;
    if (g.dirty) {
        track_build(g.doc, &g.shape);
        g.dirty = false;
    }
    if (g.fit_pending) {
        fit_view();
        g.fit_pending = false;
    }
    o = overlay_layout(g.canvas);
    draw_canvas(o);

    if (g.autosave_needed && g.drag == Drag::None && !ui::any_active() && ui::time() - g.change_time > AUTOSAVE_DELAY)
        autosave();

    open_dialog(area);
    share_dialog(area);
}
