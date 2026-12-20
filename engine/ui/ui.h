// Immediate-mode interface toolkit. Widgets are called every frame with an explicit rectangle
// (see the cut_* layout helpers in math.h). Sizes passed as "pt" are scaled by ui::scale().
#pragma once

#include "../gfx/draw2d.h"
#include "font.h"

namespace ui {

typedef u64 Id;

struct Theme {
    Color bg_top, bg_bottom, grid;
    Color panel, panel_alt, raised, line, line_soft;
    Color ink, soft, dim, faint;
    Color accent, accent_ink, accent2;
    Color good, warn, bad, info;
    Color shadow;
    bool dark = true;
    f32 radius = 12.0f;        // pt
    f32 radius_small = 8.0f;   // pt
};

enum class Align : u8 { Left, Center, Right };
enum class ButtonKind : u8 { Primary, Secondary, Ghost, Danger };
enum class Icon : u8 {
    None, Back, Close, Check, Gear, Play, Pencil, Flag, Plus, Minus, Trash, Folder, Info, Download, Car,
    Trophy, Power, Chevron, Keyboard, Gamepad, Sound, Display, Refresh, Globe,
    Undo, Redo, Share, Pan, Dots, Fit,
};
enum class Sound : u8 { Click, Toggle, Back, Tick };

// Standard text sizes in pt.
constexpr f32 SIZE_SMALL = 12.5f;
constexpr f32 SIZE_BODY = 15.0f;
constexpr f32 SIZE_LABEL = 15.0f;
constexpr f32 SIZE_HEADING = 24.0f;
constexpr f32 SIZE_TITLE = 44.0f;
constexpr f32 ROW_HEIGHT = 48.0f;  // touch friendly

void set_theme(const Theme& t);
const Theme& theme();
void set_sound_hook(void (*hook)(Sound s));

void begin_frame(draw2d::Canvas* cv, f32 width_px, f32 height_px, f32 scale, f32 dt);
void end_frame();

f32 scale();
inline f32 pt(f32 v) { return v * scale(); }
draw2d::Canvas* canvas();
f32 time();  // seconds since start, for animations
f32 dt();

// ---- Ids
Id make_id(Str label);
Id make_id(Str label, i32 index);
void push_id(Id id);
void push_id(Str label);
void pop_id();

// ---- Text
f32 text_width(font::FontId f, f32 size_pt, Str s);
f32 line_height(font::FontId f, f32 size_pt);
// Draws one line inside r (vertically centered).
void text(Rect r, Str s, font::FontId f, f32 size_pt, Color c, Align align = Align::Left);
// Draws wrapped text from the top of r; returns the height used.
f32 text_wrapped(Rect r, Str s, font::FontId f, f32 size_pt, Color c, Align align = Align::Left);

// ---- Interaction
struct Interaction {
    bool hovered = false;    // pointer over it (and nothing blocks it)
    bool held = false;       // pressed and still held
    bool started = false;    // pressed this frame
    bool clicked = false;    // released over it
    Vec2 drag;               // pointer movement since the press
};
Interaction interact(Id id, Rect r, bool enabled = true);
bool is_active(Id id);
bool any_active();
// Animated value per id (0..1 style), smoothed toward target.
f32 anim(Id id, f32 target, f32 rate = 16.0f);

// ---- Widgets
bool button(Id id, Rect r, Str label, ButtonKind kind = ButtonKind::Secondary, bool enabled = true,
            Icon icon = Icon::None);
bool icon_button(Id id, Rect r, Icon icon, bool enabled = true, Str tooltip = Str());
bool menu_button(Id id, Rect r, Icon icon, Str title, Str subtitle, bool primary, bool enabled = true);
bool toggle(Id id, Rect r, Str label, bool* value, bool enabled = true);
bool slider(Id id, Rect r, Str label, f32* value, f32 min, f32 max, f32 step, Str value_text,
            bool enabled = true);
bool chips(Id id, Rect r, const Str* options, u32 count, i32* selected, bool enabled = true);
bool text_field(Id id, Rect r, StrBuf* text, u32 max_chars, Str placeholder, bool enabled = true);
bool list_item(Id id, Rect r, Str title, Str subtitle, bool selected, Icon icon = Icon::None);
void panel(Rect r, bool with_shadow = true);
void separator(Rect r);
void progress_bar(Rect r, f32 t);
void badge(Rect r, Str label, Color fill, Color ink);
void icon(Icon ic, Rect r, Color c, f32 stroke_pt = 2.0f);
// A label on the left of a row and the remaining rect for a control on the right.
Rect row_label(Rect row, Str label, f32 label_width_pt);

// ---- Scrolling
// Returns the rectangle to lay content out in (already offset by the scroll position).
Rect scroll_begin(Id id, Rect view, f32 content_height);
void scroll_end();
// Moves a scroll view by dy pixels (keyboard and controller scrolling); clamped at its next scroll_begin.
void scroll_by(Id id, f32 dy);

// ---- Modal dialogs: everything drawn before modal_begin stops receiving input while it is open.
void open_modal(Id id);
void close_modal();
bool modal_is_open(Id id);
bool modal_begin(Id id, Rect panel_rect);  // returns false when this modal is not open
void modal_end();

// ---- Toasts (short messages at the top of the screen)
void toast(Str message);
void draw_toasts();

// Escape key or gamepad B, unless a text field or modal took it.
bool back_pressed();
bool text_input_active();

}  // namespace ui
