#include "font.h"

#include "../base/hashmap.h"
#include "../base/log.h"
#include "../platform.h"

namespace font {

namespace {

constexpr i32 ATLAS_SIZE = 2048;
constexpr i32 PAD = 1;

struct Glyph {
    bool valid = false;
    f32 advance = 0;
    f32 x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // bitmap box relative to the pen on the baseline
    f32 u0 = 0, v0 = 0, u1 = 0, v1 = 0;
};

struct Shelf {
    i32 y = 0, height = 0, x = 0;
};

struct FaceInfo {
    plat::FontFace* face = nullptr;
};

struct State {
    FaceInfo faces[FONT_COUNT];
    plat::FontFace* fallback = nullptr;
    gfx::Texture atlas;
    Array<Shelf> shelves;
    i32 next_shelf_y = 0;
    bool full = false;
    HashMap64<Glyph> glyphs;
    plat::GlyphImage scratch;
    Array<u8> padded;
};

State g;

u64 glyph_key(FontId f, i32 px, u32 cp) { return ((u64)f << 56) | ((u64)(u32)px << 32) | (u64)cp; }

i32 quantize(f32 px) { return Clamp((i32)(px + 0.5f), 4, 400); }

bool atlas_alloc(i32 w, i32 h, i32* ox, i32* oy) {
    w += PAD * 2;
    h += PAD * 2;
    if (w > ATLAS_SIZE || h > ATLAS_SIZE) return false;
    for (Shelf& s : g.shelves) {
        if (h <= s.height && h >= s.height * 3 / 4 && s.x + w <= ATLAS_SIZE) {
            *ox = s.x;
            *oy = s.y;
            s.x += w;
            return true;
        }
    }
    if (g.next_shelf_y + h > ATLAS_SIZE) return false;
    Shelf& s = g.shelves.push();
    s.y = g.next_shelf_y;
    s.height = h;
    s.x = w;
    g.next_shelf_y += h;
    *ox = 0;
    *oy = s.y;
    return true;
}

void atlas_reset() {
    g.glyphs.clear();
    g.shelves.clear();
    g.next_shelf_y = 0;
    g.full = false;
    Array<u8> zero;
    zero.resize(ATLAS_SIZE * ATLAS_SIZE);
    memset(zero.data, 0, zero.bytes());
    gfx::texture_update(g.atlas, 0, 0, ATLAS_SIZE, ATLAS_SIZE, zero.data, ATLAS_SIZE);
}

const Glyph* get_glyph(FontId f, i32 px, u32 cp) {
    u64 key = glyph_key(f, px, cp);
    if (Glyph* found = g.glyphs.find(key)) return found;

    Glyph gl;
    plat::FontFace* face = g.faces[f].face;
    if (face && !plat::font_has_glyph(face, cp) && g.fallback && plat::font_has_glyph(g.fallback, cp)) face = g.fallback;
    if (face && plat::font_glyph(face, cp, (f32)px, &g.scratch)) {
        gl.valid = true;
        gl.advance = g.scratch.advance;
        i32 w = g.scratch.width, h = g.scratch.height;
        if (w > 0 && h > 0) {
            i32 ax, ay;
            if (!atlas_alloc(w, h, &ax, &ay)) {
                g.full = true;
                return nullptr;  // not cached: tried again after the reset next frame
            }
            i32 pw = w + PAD * 2, ph = h + PAD * 2;
            g.padded.resize((u32)(pw * ph));
            memset(g.padded.data, 0, g.padded.bytes());
            for (i32 y = 0; y < h; y++) memcpy(&g.padded[(u32)((y + PAD) * pw + PAD)], &g.scratch.coverage[(u32)(y * w)], (usize)w);
            gfx::texture_update(g.atlas, ax, ay, pw, ph, g.padded.data, pw);
            gl.x0 = (f32)g.scratch.left;
            gl.y0 = (f32)g.scratch.top;
            gl.x1 = gl.x0 + (f32)w;
            gl.y1 = gl.y0 + (f32)h;
            gl.u0 = (f32)(ax + PAD) / ATLAS_SIZE;
            gl.v0 = (f32)(ay + PAD) / ATLAS_SIZE;
            gl.u1 = (f32)(ax + PAD + w) / ATLAS_SIZE;
            gl.v1 = (f32)(ay + PAD + h) / ATLAS_SIZE;
        }
    }
    Glyph* slot = g.glyphs.insert(key);
    *slot = gl;
    return slot;
}

f32 digit_advance(FontId f, i32 px) {
    f32 best = 0;
    for (u32 c = '0'; c <= '9'; c++) {
        const Glyph* gl = get_glyph(f, px, c);
        if (gl && gl->advance > best) best = gl->advance;
    }
    return best;
}

}  // namespace

void init() {
    struct Spec {
        const char* family;
        i32 weight;
        i32 stretch;
    };
    const Spec specs[FONT_COUNT] = {
        {"Segoe UI", 400, 5},
        {"Segoe UI", 600, 5},
        {"Bahnschrift", 600, 3},
        {"Bahnschrift", 700, 5},
    };
    for (u32 i = 0; i < FONT_COUNT; i++) {
        g.faces[i].face = plat::font_load(specs[i].family, specs[i].weight, specs[i].stretch, false);
        if (!g.faces[i].face) {
            LOG_WARN("Font %s %d not found, using Segoe UI", specs[i].family, specs[i].weight);
            g.faces[i].face = plat::font_load("Segoe UI", specs[i].weight, 5, false);
        }
    }
    g.fallback = plat::font_load("Segoe UI Symbol", 400, 5, false);

    gfx::TextureDesc td;
    td.width = td.height = ATLAS_SIZE;
    td.format = gfx::Format::R8;
    g.atlas = gfx::texture_create(td, nullptr);
    atlas_reset();
}

void shutdown() {
    gfx::texture_destroy(g.atlas);
    g.atlas = gfx::Texture();
    g.glyphs.clear();
}

void begin_frame() {
    if (g.full) {
        LOG_INFO("Glyph atlas full, starting over");
        atlas_reset();
    }
}

gfx::Texture atlas_texture() { return g.atlas; }

Metrics metrics(FontId f, f32 px) {
    Metrics m;
    plat::FontFace* face = g.faces[f].face;
    if (!face) return m;
    plat::FontMetrics fm = plat::font_metrics(face, (f32)quantize(px));
    m.ascent = fm.ascent;
    m.descent = fm.descent;
    m.line_height = fm.ascent + fm.descent + fm.line_gap;
    return m;
}

f32 measure(FontId f, f32 px, Str text, bool tabular) {
    i32 q = quantize(px);
    f32 tab = tabular ? digit_advance(f, q) : 0;
    f32 w = 0;
    usize i = 0;
    while (i < text.len) {
        u32 cp = utf8_next(text, &i);
        if (cp == '\n') break;
        if (tabular && cp >= '0' && cp <= '9') {
            w += tab;
            continue;
        }
        const Glyph* gl = get_glyph(f, q, cp);
        if (gl) w += gl->advance;
    }
    return w;
}

f32 draw(draw2d::Canvas* cv, FontId f, f32 px, Vec2 pos, Color color, Str text, bool tabular) {
    i32 q = quantize(px);
    plat::FontMetrics fm = g.faces[f].face ? plat::font_metrics(g.faces[f].face, (f32)q) : plat::FontMetrics();
    f32 baseline = roundf(pos.y + fm.ascent);
    f32 pen = pos.x;
    f32 tab = tabular ? digit_advance(f, q) : 0;
    usize i = 0;
    while (i < text.len) {
        u32 cp = utf8_next(text, &i);
        if (cp == '\n') break;
        const Glyph* gl = get_glyph(f, q, cp);
        if (!gl) continue;
        f32 advance = gl->advance;
        f32 offset = 0;
        if (tabular && cp >= '0' && cp <= '9') {
            offset = (tab - gl->advance) * 0.5f;
            advance = tab;
        }
        if (gl->valid && gl->x1 > gl->x0) {
            f32 x = roundf(pen + offset);
            Rect r(x + gl->x0, baseline + gl->y0, gl->x1 - gl->x0, gl->y1 - gl->y0);
            cv->glyph(g.atlas, r, Vec2(gl->u0, gl->v0), Vec2(gl->u1, gl->v1), color);
        }
        pen += advance;
    }
    return pen - pos.x;
}

void wrap(FontId f, f32 px, Str text, f32 max_width, Array<Str>* lines) {
    lines->clear();
    usize line_start = 0;
    while (line_start <= text.len) {
        // Find the end of this paragraph line.
        isize nl = str_find(text, '\n', line_start);
        usize para_end = nl >= 0 ? (usize)nl : text.len;
        usize start = line_start;
        while (true) {
            Str rest = str_sub(text, start, para_end - start);
            if (measure(f, px, rest) <= max_width || rest.len == 0) {
                lines->push(rest);
                break;
            }
            // Longest prefix that fits, broken at a space.
            usize best_break = 0;
            usize i = 0;
            while (i < rest.len) {
                usize next = i;
                utf8_next(rest, &next);
                if (rest.ptr[i] == ' ') {
                    if (measure(f, px, str_sub(rest, 0, i)) <= max_width) best_break = i;
                    else break;
                }
                i = next;
            }
            if (best_break == 0) {
                // No space fits: break inside the word.
                usize cut = 0;
                i = 0;
                while (i < rest.len) {
                    usize next = i;
                    utf8_next(rest, &next);
                    if (measure(f, px, str_sub(rest, 0, next)) > max_width) break;
                    cut = next;
                    i = next;
                }
                if (cut == 0) {
                    usize next = 0;
                    utf8_next(rest, &next);
                    cut = next;
                }
                lines->push(str_sub(rest, 0, cut));
                start += cut;
            } else {
                lines->push(str_sub(rest, 0, best_break));
                start += best_break + 1;
            }
        }
        if (nl < 0) break;
        line_start = (usize)nl + 1;
    }
}

usize hit_index(FontId f, f32 px, Str text, f32 x) {
    i32 q = quantize(px);
    f32 pen = 0;
    usize i = 0;
    while (i < text.len) {
        usize next = i;
        u32 cp = utf8_next(text, &next);
        const Glyph* gl = get_glyph(f, q, cp);
        f32 adv = gl ? gl->advance : 0;
        if (x < pen + adv * 0.5f) return i;
        pen += adv;
        i = next;
    }
    return text.len;
}

}  // namespace font
