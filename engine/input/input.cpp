#include "input.h"

#include "../base/array.h"

namespace input {

namespace {

struct State {
    Array<Event> queue;
    bool keys[(u32)Key::Count] = {};
    bool pressed[(u32)Key::Count] = {};
    bool pressed_repeat[(u32)Key::Count] = {};
    bool released[(u32)Key::Count] = {};
    u32 mods = 0;

    Vec2 mouse;
    Vec2 mouse_prev;
    bool mouse_buttons[(u32)MouseButton::Count] = {};
    bool mouse_pressed[(u32)MouseButton::Count] = {};
    bool mouse_released[(u32)MouseButton::Count] = {};
    f32 wheel = 0;
    bool focus_lost = false;
    bool touch = false;
    bool mouse_consumed = false;

    StrBuf text;

    GamepadState pads[MAX_GAMEPADS];
    u32 pad_prev_buttons[MAX_GAMEPADS] = {};
    u32 pad_buttons_at_frame[MAX_GAMEPADS] = {};
};

State g;

}  // namespace

static const char* const KEY_NAMES[(u32)Key::Count] = {
    "None", "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M", "N", "O", "P", "Q", "R", "S",
    "T", "U", "V", "W", "X", "Y", "Z", "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "F1", "F2", "F3",
    "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12", "Esc", "Enter", "Tab", "Backspace", "Delete",
    "Insert", "Home", "End", "Page Up", "Page Down", "Left", "Right", "Up", "Down", "Space", "Left Shift",
    "Right Shift", "Left Ctrl", "Right Ctrl", "Left Alt", "Right Alt", "-", "=", "[", "]", "\\", ";", "'",
    ",", ".", "/", "`", "Num 0", "Num 1", "Num 2", "Num 3", "Num 4", "Num 5", "Num 6", "Num 7", "Num 8",
    "Num 9", "Num +", "Num -", "Num *", "Num /", "Num .", "Num Enter",
};

const char* key_name(Key k) {
    u32 i = (u32)k;
    return i < (u32)Key::Count ? KEY_NAMES[i] : "?";
}

void push_event(const Event& e) { g.queue.push(e); }

void set_gamepad(u32 index, const GamepadState& state) {
    if (index < MAX_GAMEPADS) g.pads[index] = state;
}

void begin_frame() {
    memset(g.pressed, 0, sizeof(g.pressed));
    memset(g.pressed_repeat, 0, sizeof(g.pressed_repeat));
    memset(g.released, 0, sizeof(g.released));
    memset(g.mouse_pressed, 0, sizeof(g.mouse_pressed));
    memset(g.mouse_released, 0, sizeof(g.mouse_released));
    g.wheel = 0;
    g.focus_lost = false;
    g.text.clear();
    g.mouse_prev = g.mouse;
    g.mouse_consumed = false;

    for (u32 i = 0; i < MAX_GAMEPADS; i++) {
        g.pad_prev_buttons[i] = g.pad_buttons_at_frame[i];
        g.pad_buttons_at_frame[i] = g.pads[i].connected ? g.pads[i].buttons : 0;
    }

    for (const Event& e : g.queue) {
        u32 k = (u32)e.key;
        switch (e.type) {
            case EventType::KeyDown:
                if (k < (u32)Key::Count) {
                    if (!e.repeat) g.pressed[k] = true;
                    g.pressed_repeat[k] = true;
                    g.keys[k] = true;
                }
                g.mods = e.mods;
                break;
            case EventType::KeyUp:
                if (k < (u32)Key::Count) {
                    if (g.keys[k]) g.released[k] = true;
                    g.keys[k] = false;
                }
                g.mods = e.mods;
                break;
            case EventType::Char:
                if (e.codepoint >= 32 && e.codepoint != 127) g.text.append_codepoint(e.codepoint);
                break;
            case EventType::MouseMove:
                g.mouse = e.pos;
                g.touch = e.touch;
                break;
            case EventType::MouseDown:
                g.mouse = e.pos;
                g.mouse_buttons[(u32)e.button] = true;
                g.mouse_pressed[(u32)e.button] = true;
                g.touch = e.touch;
                break;
            case EventType::MouseUp:
                g.mouse = e.pos;
                g.mouse_buttons[(u32)e.button] = false;
                g.mouse_released[(u32)e.button] = true;
                g.touch = e.touch;
                break;
            case EventType::MouseWheel:
                g.wheel += e.wheel;
                break;
            case EventType::FocusLost:
                g.focus_lost = true;
                for (u32 i = 0; i < (u32)Key::Count; i++) {
                    if (g.keys[i]) g.released[i] = true;
                    g.keys[i] = false;
                }
                for (u32 i = 0; i < (u32)MouseButton::Count; i++) {
                    if (g.mouse_buttons[i]) g.mouse_released[i] = true;
                    g.mouse_buttons[i] = false;
                }
                g.mods = 0;
                break;
        }
    }
    g.queue.clear();
}

bool key_down(Key k) { return g.keys[(u32)k]; }
bool key_pressed(Key k) { return g.pressed[(u32)k]; }
bool key_pressed_repeat(Key k) { return g.pressed_repeat[(u32)k]; }
bool key_released(Key k) { return g.released[(u32)k]; }
u32 modifiers() { return g.mods; }

Vec2 mouse_pos() { return g.mouse; }
Vec2 mouse_delta() { return g.mouse - g.mouse_prev; }
bool mouse_down(MouseButton b) { return !g.mouse_consumed && g.mouse_buttons[(u32)b]; }
bool mouse_pressed(MouseButton b) { return !g.mouse_consumed && g.mouse_pressed[(u32)b]; }
bool mouse_released(MouseButton b) { return !g.mouse_consumed && g.mouse_released[(u32)b]; }
f32 wheel() { return g.mouse_consumed ? 0.0f : g.wheel; }
bool focus_lost() { return g.focus_lost; }
bool last_input_was_touch() { return g.touch; }

Str text_typed() { return g.text.str(); }

const GamepadState& gamepad(u32 index) {
    static GamepadState none;
    return index < MAX_GAMEPADS ? g.pads[index] : none;
}

void consume_gamepad_button(u32 button) {
    for (u32 i = 0; i < MAX_GAMEPADS; i++) g.pad_prev_buttons[i] |= g.pad_buttons_at_frame[i] & button;
}

bool gamepad_pressed(u32 index, u32 button) {
    if (index >= MAX_GAMEPADS) return false;
    return (g.pad_buttons_at_frame[index] & button) && !(g.pad_prev_buttons[index] & button);
}

GamepadState gamepad_any() {
    GamepadState s;
    for (u32 i = 0; i < MAX_GAMEPADS; i++) {
        const GamepadState& p = g.pads[i];
        if (!p.connected) continue;
        s.connected = true;
        s.buttons |= p.buttons;
        if (fabsf(p.lx) > fabsf(s.lx)) s.lx = p.lx;
        if (fabsf(p.ly) > fabsf(s.ly)) s.ly = p.ly;
        if (fabsf(p.rx) > fabsf(s.rx)) s.rx = p.rx;
        if (fabsf(p.ry) > fabsf(s.ry)) s.ry = p.ry;
        s.lt = Max(s.lt, p.lt);
        s.rt = Max(s.rt, p.rt);
    }
    return s;
}

bool gamepad_any_pressed(u32 button) {
    for (u32 i = 0; i < MAX_GAMEPADS; i++)
        if (gamepad_pressed(i, button)) return true;
    return false;
}

void consume_key(Key k) {
    g.pressed[(u32)k] = false;
    g.pressed_repeat[(u32)k] = false;
}

void consume_mouse() { g.mouse_consumed = true; }

}  // namespace input
