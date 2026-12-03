// Batched 2D drawing for the interface and the track editor: anti-aliased rounded rectangles,
// circles, lines, shadows, images and text glyphs, all in pixel coordinates (top-left origin).
#pragma once

#include "../math/math.h"
#include "gfx.h"

// Packed color: byte 0 = red ... byte 3 = alpha.
typedef u32 Color;

constexpr Color rgba8(u32 r, u32 g, u32 b, u32 a = 255) { return r | (g << 8) | (b << 16) | (a << 24); }
// From 0xRRGGBBAA.
constexpr Color hex(u32 rrggbbaa) {
    return rgba8((rrggbbaa >> 24) & 0xFF, (rrggbbaa >> 16) & 0xFF, (rrggbbaa >> 8) & 0xFF, rrggbbaa & 0xFF);
}
inline u32 color_r(Color c) { return c & 0xFF; }
inline u32 color_g(Color c) { return (c >> 8) & 0xFF; }
inline u32 color_b(Color c) { return (c >> 16) & 0xFF; }
inline u32 color_a(Color c) { return (c >> 24) & 0xFF; }
Color color_alpha(Color c, f32 alpha_mul);
Color color_lerp(Color a, Color b, f32 t);
Color color_mix_white(Color c, f32 t);  // t = 0: c, t = 1: white

namespace draw2d {

struct Vertex {
    f32 x, y;
    f32 u, v;
    Color color;
    f32 lx, ly;                       // position in the shape's own frame, relative to its center
    f32 hx, hy, radius, param;        // half size, corner radius, stroke width or blur
    f32 mode;
};

enum Mode : u32 { MODE_IMAGE = 0, MODE_FILL = 1, MODE_STROKE = 2, MODE_TEXT = 3, MODE_SHADOW = 4, MODE_SOLID = 5 };

struct Cmd {
    u32 first_index = 0;
    u32 index_count = 0;
    gfx::Texture texture;
    Rect clip;
};

struct Canvas {
    Array<Vertex> verts;
    Array<u32> indices;
    Array<Cmd> cmds;
    Array<Rect> clip_stack;
    f32 width = 0, height = 0;
    f32 alpha = 1.0f;  // multiplies every color (for fading whole screens)

    void begin(f32 w, f32 h);

    void rect(Rect r, Color c);
    void rect_gradient(Rect r, Color top, Color bottom, f32 radius = 0);
    void round_rect(Rect r, f32 radius, Color c);
    void round_rect_stroke(Rect r, f32 radius, f32 width, Color c);
    void shadow(Rect r, f32 radius, f32 blur, Color c);
    void circle(Vec2 center, f32 radius, Color c);
    void circle_stroke(Vec2 center, f32 radius, f32 width, Color c);
    void line(Vec2 a, Vec2 b, f32 width, Color c);   // round caps
    void polyline(const Vec2* pts, u32 count, f32 width, Color c, bool closed);
    void triangle(Vec2 a, Vec2 b, Vec2 c, Color color);  // not anti-aliased
    // Rectangle rotated so that its x axis points along axis_x (unit length).
    void rotated_rect(Vec2 center, Vec2 axis_x, Vec2 half, f32 radius, Color c);
    void image(gfx::Texture tex, Rect r, Vec2 uv0, Vec2 uv1, Color tint);
    void glyph(gfx::Texture atlas, Rect r, Vec2 uv0, Vec2 uv1, Color c);

    void push_clip(Rect r);  // intersected with the current clip
    void pop_clip();
    Rect current_clip() const;

  private:
    void use_texture(gfx::Texture tex);
    void quad_shape(Vec2 center, Vec2 axis_x, Vec2 half, f32 radius, f32 param, f32 pad, Color top, Color bottom,
                    Mode mode);
    Cmd& current_cmd();
};

void init();
void shutdown();
// Draws the canvas into the current render pass (viewport = whole target).
void render(const Canvas& canvas);

}  // namespace draw2d
