#include "input_script.h"

#include <stdlib.h>
#include <string.h>

#include "../engine/base/log.h"
#include "../engine/input/input.h"
#include "../engine/platform.h"

namespace {

struct Coord {
    f32 v = 0;
    bool pct = false;
};

enum class Act : u8 { Move, Down, Up, Wheel, KeyDown, KeyUp, Char, Shot, FocusLost };

struct Action {
    Act type = Act::Move;
    Coord ax, ay, bx, by;    // Move / Wheel: position = lerp(a, b, t)
    f32 t = 0;
    input::MouseButton button = input::MouseButton::Left;
    input::Key key = input::Key::None;
    u32 mods = 0;
    f32 wheel = 0;
    u32 codepoint = 0;
    u32 text = 0;            // Shot: index into g.paths
};

struct Script {
    Array<Action> actions;
    Array<u32> frame_end;    // actions of frame i end at frame_end[i]
    Array<StrBuf> paths;
    u32 frame = 0;
    bool loaded = false;
    i32 shot = -1;           // index into paths for this frame
    Vec2 mouse;
};

Script g;

void end_frame() { g.frame_end.push(g.actions.count); }

Action& add(Act type) {
    Action& a = g.actions.push();
    a.type = type;
    return a;
}

Str next_word(Str* line) {
    Str s = str_trim(*line);
    usize i = 0;
    while (i < s.len && s.ptr[i] != ' ' && s.ptr[i] != '\t') i++;
    Str w(s.ptr, i);
    *line = Str(s.ptr + i, s.len - i);
    return w;
}

bool parse_coord(Str w, Coord* c) {
    if (w.len == 0) return false;
    c->pct = w.ptr[w.len - 1] == '%';
    StrBuf b(Str(w.ptr, c->pct ? w.len - 1 : w.len));
    char* end = nullptr;
    c->v = strtof(b.c_str(), &end);
    return end && *end == 0 && b.len() > 0;
}

bool parse_button(Str w, input::MouseButton* b) {
    if (w.len == 0 || str_eq_nocase(w, "left")) *b = input::MouseButton::Left;
    else if (str_eq_nocase(w, "right")) *b = input::MouseButton::Right;
    else if (str_eq_nocase(w, "middle")) *b = input::MouseButton::Middle;
    else return false;
    return true;
}

input::Key parse_key(Str w) {
    for (u32 k = 1; k < (u32)input::Key::Count; k++)
        if (str_eq_nocase(w, input::key_name((input::Key)k))) return (input::Key)k;
    if (str_eq_nocase(w, "esc") || str_eq_nocase(w, "escape")) return input::Key::Escape;
    if (str_eq_nocase(w, "del")) return input::Key::Delete;
    if (str_eq_nocase(w, "ctrl")) return input::Key::LCtrl;
    if (str_eq_nocase(w, "shift")) return input::Key::LShift;
    if (str_eq_nocase(w, "alt")) return input::Key::LAlt;
    if (w.len == 1 && w.ptr[0] >= 'a' && w.ptr[0] <= 'z') return (input::Key)((u32)input::Key::A + (u32)(w.ptr[0] - 'a'));
    if (w.len == 1 && w.ptr[0] >= '0' && w.ptr[0] <= '9') return (input::Key)((u32)input::Key::Num0 + (u32)(w.ptr[0] - '0'));
    return input::Key::None;
}

void add_move(Coord ax, Coord ay, Coord bx, Coord by, f32 t) {
    Action& a = add(Act::Move);
    a.ax = ax; a.ay = ay; a.bx = bx; a.by = by;
    a.t = t;
}

bool parse_line(Str line, u32 line_no) {
    Str cmd = next_word(&line);
    if (cmd.len == 0 || cmd.ptr[0] == '#') return true;
    Coord c[4];
    if (str_eq(cmd, "wait")) {
        StrBuf n(next_word(&line));
        i32 frames = Max(1, atoi(n.c_str()));
        for (i32 i = 0; i < frames; i++) end_frame();
    } else if (str_eq(cmd, "move")) {
        if (!parse_coord(next_word(&line), &c[0]) || !parse_coord(next_word(&line), &c[1])) return false;
        add_move(c[0], c[1], c[0], c[1], 0);
        end_frame();
    } else if (str_eq(cmd, "down") || str_eq(cmd, "up")) {
        input::MouseButton b;
        if (!parse_button(next_word(&line), &b)) return false;
        add(str_eq(cmd, "down") ? Act::Down : Act::Up).button = b;
        end_frame();
    } else if (str_eq(cmd, "click")) {
        input::MouseButton b;
        if (!parse_coord(next_word(&line), &c[0]) || !parse_coord(next_word(&line), &c[1]) || !parse_button(next_word(&line), &b)) return false;
        add_move(c[0], c[1], c[0], c[1], 0);
        end_frame();
        add(Act::Down).button = b;
        end_frame();
        add(Act::Up).button = b;
        end_frame();
    } else if (str_eq(cmd, "drag")) {
        for (int i = 0; i < 4; i++)
            if (!parse_coord(next_word(&line), &c[i])) return false;
        Str w = next_word(&line);
        i32 steps = 20;
        input::MouseButton b = input::MouseButton::Left;
        if (w.len && w.ptr[0] >= '0' && w.ptr[0] <= '9') {
            steps = Max(1, atoi(StrBuf(w).c_str()));
            w = next_word(&line);
        }
        if (!parse_button(w, &b)) return false;
        add_move(c[0], c[1], c[0], c[1], 0);
        end_frame();
        add(Act::Down).button = b;
        end_frame();
        for (i32 i = 1; i <= steps; i++) {
            add_move(c[0], c[1], c[2], c[3], (f32)i / (f32)steps);
            end_frame();
        }
        add(Act::Up).button = b;
        end_frame();
    } else if (str_eq(cmd, "path")) {
        input::MouseButton b = input::MouseButton::Left;
        Str w = next_word(&line);
        if (w.len && !(w.ptr[0] >= '0' && w.ptr[0] <= '9') && w.ptr[0] != '-' && w.ptr[0] != '.') {
            if (!parse_button(w, &b)) return false;
            w = next_word(&line);
        }
        Array<Coord> pts;
        while (w.len) {
            Coord x, y;
            if (!parse_coord(w, &x) || !parse_coord(next_word(&line), &y)) return false;
            pts.push(x);
            pts.push(y);
            w = next_word(&line);
        }
        if (pts.count < 4) return false;
        add_move(pts[0], pts[1], pts[0], pts[1], 0);
        end_frame();
        add(Act::Down).button = b;
        end_frame();
        for (u32 i = 2; i + 1 < pts.count; i += 2)
            for (int k = 1; k <= 3; k++) {
                add_move(pts[i - 2], pts[i - 1], pts[i], pts[i + 1], (f32)k / 3.0f);
                end_frame();
            }
        add(Act::Up).button = b;
        end_frame();
    } else if (str_eq(cmd, "wheel")) {
        if (!parse_coord(next_word(&line), &c[0]) || !parse_coord(next_word(&line), &c[1])) return false;
        f32 notches = (f32)atof(StrBuf(next_word(&line)).c_str());
        add_move(c[0], c[1], c[0], c[1], 0);
        end_frame();
        Action& a = add(Act::Wheel);
        a.ax = c[0]; a.ay = c[1]; a.bx = c[0]; a.by = c[1];
        a.wheel = notches;
        end_frame();
    } else if (str_eq(cmd, "key")) {
        Str combo = str_trim(line);
        u32 mods = 0;
        input::Key main = input::Key::None;
        while (combo.len) {
            usize i = 0;
            while (i < combo.len && combo.ptr[i] != '+') i++;
            Str part(combo.ptr, i);
            combo = i < combo.len ? Str(combo.ptr + i + 1, combo.len - i - 1) : Str();
            if (str_eq_nocase(part, "ctrl")) mods |= input::MODIFIER_CTRL;
            else if (str_eq_nocase(part, "shift")) mods |= input::MODIFIER_SHIFT;
            else if (str_eq_nocase(part, "alt")) mods |= input::MODIFIER_ALT;
            else main = parse_key(part);
        }
        if (main == input::Key::None) return false;
        const input::Key mod_keys[3] = {input::Key::LShift, input::Key::LCtrl, input::Key::LAlt};
        for (u32 i = 0; i < 3; i++)
            if (mods & (1u << i)) {
                Action& a = add(Act::KeyDown);
                a.key = mod_keys[i];
                a.mods = mods;
            }
        Action& d = add(Act::KeyDown);
        d.key = main;
        d.mods = mods;
        end_frame();
        Action& u = add(Act::KeyUp);
        u.key = main;
        u.mods = mods;
        for (u32 i = 0; i < 3; i++)
            if (mods & (1u << i)) {
                Action& a = add(Act::KeyUp);
                a.key = mod_keys[i];
                a.mods = 0;
            }
        end_frame();
    } else if (str_eq(cmd, "keydown") || str_eq(cmd, "keyup")) {
        // Holds a key down (or lets it go) until the matching keyup: driving needs held keys.
        input::Key k = parse_key(str_trim(line));
        if (k == input::Key::None) return false;
        add(str_eq(cmd, "keydown") ? Act::KeyDown : Act::KeyUp).key = k;
        end_frame();
    } else if (str_eq(cmd, "focuslost")) {
        add(Act::FocusLost);
        end_frame();
    } else if (str_eq(cmd, "type")) {
        Str text = str_trim(line);
        for (usize i = 0; i < text.len; i++) add(Act::Char).codepoint = (u8)text.ptr[i];  // ASCII is enough for tests
        end_frame();
    } else if (str_eq(cmd, "shot")) {
        Str path = str_trim(line);
        if (!path.len) return false;
        add(Act::Shot).text = g.paths.count;
        g.paths.push().set(path);
        end_frame();
    } else {
        LOG_ERROR("Input script line %u: unknown command", line_no);
        return false;
    }
    return true;
}

Vec2 resolve(Coord x, Coord y, f32 w, f32 h, f32 scale) {
    return Vec2(x.pct ? x.v * 0.01f * w : x.v * scale, y.pct ? y.v * 0.01f * h : y.v * scale);
}

}  // namespace

bool input_script_load(Str path) {
    StrBuf text;
    if (!plat::file_read_text(path, &text)) {
        LOG_ERROR("Input script not found: %.*s", (int)path.len, path.ptr);
        return false;
    }
    Str s = text.str();
    u32 line_no = 0;
    while (s.len) {
        usize i = 0;
        while (i < s.len && s.ptr[i] != '\n') i++;
        Str line(s.ptr, i);
        s = i < s.len ? Str(s.ptr + i + 1, s.len - i - 1) : Str();
        line_no++;
        if (!parse_line(line, line_no)) {
            LOG_ERROR("Input script line %u is not valid: %.*s", line_no, (int)line.len, line.ptr);
            return false;
        }
    }
    g.loaded = true;
    LOG_INFO("Input script: %u frames", g.frame_end.count);
    return true;
}

bool input_script_active() { return g.loaded && g.frame < g.frame_end.count; }

void input_script_step(f32 width, f32 height, f32 scale) {
    g.shot = -1;
    if (!input_script_active()) return;
    u32 begin = g.frame ? g.frame_end[g.frame - 1] : 0, end = g.frame_end[g.frame];
    g.frame++;
    for (u32 i = begin; i < end; i++) {
        const Action& a = g.actions[i];
        input::Event e;
        e.pos = g.mouse;
        switch (a.type) {
            case Act::Move: {
                Vec2 p0 = resolve(a.ax, a.ay, width, height, scale), p1 = resolve(a.bx, a.by, width, height, scale);
                g.mouse = lerp(p0, p1, a.t);
                e.type = input::EventType::MouseMove;
                e.pos = g.mouse;
                break;
            }
            case Act::Down: e.type = input::EventType::MouseDown; e.button = a.button; break;
            case Act::Up: e.type = input::EventType::MouseUp; e.button = a.button; break;
            case Act::Wheel: e.type = input::EventType::MouseWheel; e.wheel = a.wheel; break;
            case Act::KeyDown: e.type = input::EventType::KeyDown; e.key = a.key; e.mods = a.mods; break;
            case Act::KeyUp: e.type = input::EventType::KeyUp; e.key = a.key; e.mods = a.mods; break;
            case Act::Char: e.type = input::EventType::Char; e.codepoint = a.codepoint; break;
            case Act::Shot: g.shot = (i32)a.text; continue;
            case Act::FocusLost: e.type = input::EventType::FocusLost; break;
        }
        input::push_event(e);
    }
}

bool input_script_take_shot(StrBuf* path) {
    if (g.shot < 0) return false;
    path->set(g.paths[(u32)g.shot].str());
    g.shot = -1;
    return true;
}
