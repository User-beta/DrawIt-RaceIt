#include "draw2d.h"

Color color_alpha(Color c, f32 alpha_mul) {
    u32 a = (u32)(Clamp((f32)color_a(c) * alpha_mul, 0.0f, 255.0f) + 0.5f);
    return (c & 0x00FFFFFFu) | (a << 24);
}

Color color_lerp(Color a, Color b, f32 t) {
    t = saturate(t);
    auto ch = [t](u32 x, u32 y) { return (u32)((f32)x + ((f32)y - (f32)x) * t + 0.5f); };
    return rgba8(ch(color_r(a), color_r(b)), ch(color_g(a), color_g(b)), ch(color_b(a), color_b(b)),
                 ch(color_a(a), color_a(b)));
}

Color color_mix_white(Color c, f32 t) { return color_lerp(c, (c & 0xFF000000u) | 0x00FFFFFFu, t); }

namespace draw2d {

namespace {

struct Globals {
    f32 inv_width, inv_height, pad0, pad1;
};

struct State {
    gfx::Pipeline pipeline;
    gfx::Texture white;
    gfx::Buffer vb, ib, cb;
    usize vb_size = 0, ib_size = 0;
};

State g;

}  // namespace

void init() {
    gfx::PipelineDesc d;
    d.shader = "ui2d";
    d.stride = sizeof(Vertex);
    d.attrs[0] = {"POSITION", 0, gfx::VertexFormat::Float2, (u16)offsetof(Vertex, x)};
    d.attrs[1] = {"TEXCOORD", 0, gfx::VertexFormat::Float2, (u16)offsetof(Vertex, u)};
    d.attrs[2] = {"COLOR", 0, gfx::VertexFormat::UByte4Norm, (u16)offsetof(Vertex, color)};
    d.attrs[3] = {"TEXCOORD", 1, gfx::VertexFormat::Float2, (u16)offsetof(Vertex, lx)};
    d.attrs[4] = {"TEXCOORD", 2, gfx::VertexFormat::Float4, (u16)offsetof(Vertex, hx)};
    d.attrs[5] = {"TEXCOORD", 3, gfx::VertexFormat::Float1, (u16)offsetof(Vertex, mode)};
    d.attr_count = 6;
    d.blend = gfx::Blend::Premultiplied;
    d.cull = gfx::Cull::None;
    d.depth = gfx::Depth::None;
    d.scissor = true;
    g.pipeline = gfx::pipeline_create(d);

    gfx::TextureDesc td;
    td.width = td.height = 2;
    td.format = gfx::Format::RGBA8;
    u32 white[4] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    g.white = gfx::texture_create(td, white);
    g.cb = gfx::buffer_create(gfx::BufferType::Constant, gfx::Usage::Dynamic, sizeof(Globals), nullptr);
}

void shutdown() {
    gfx::pipeline_destroy(g.pipeline);
    gfx::texture_destroy(g.white);
    gfx::buffer_destroy(g.vb);
    gfx::buffer_destroy(g.ib);
    gfx::buffer_destroy(g.cb);
    g = State();
}

void Canvas::begin(f32 w, f32 h) {
    verts.clear();
    indices.clear();
    cmds.clear();
    clip_stack.clear();
    width = w;
    height = h;
    alpha = 1.0f;
    Cmd& c = cmds.push();
    c.clip = Rect(0, 0, w, h);
}

Cmd& Canvas::current_cmd() { return cmds.last(); }

Rect Canvas::current_clip() const { return clip_stack.count ? clip_stack[clip_stack.count - 1] : Rect(0, 0, width, height); }

void Canvas::use_texture(gfx::Texture tex) {
    Cmd& c = current_cmd();
    if (c.texture.id == tex.id) return;
    if (c.index_count == 0 || c.texture.id == 0) {
        c.texture = tex;
        return;
    }
    Cmd n;
    n.first_index = (u32)indices.count;
    n.texture = tex;
    n.clip = c.clip;
    cmds.push(n);
}

void Canvas::push_clip(Rect r) {
    Rect cur = current_clip();
    Rect n = rect_intersect(cur, r);
    clip_stack.push(n);
    Cmd& c = current_cmd();
    if (c.index_count == 0) {
        c.clip = n;
    } else {
        Cmd nc;
        nc.first_index = (u32)indices.count;
        nc.texture = c.texture;
        nc.clip = n;
        cmds.push(nc);
    }
}

void Canvas::pop_clip() {
    if (clip_stack.count) clip_stack.pop();
    Rect cur = current_clip();
    Cmd& c = current_cmd();
    if (c.index_count == 0) {
        c.clip = cur;
    } else {
        Cmd nc;
        nc.first_index = (u32)indices.count;
        nc.texture = c.texture;
        nc.clip = cur;
        cmds.push(nc);
    }
}

void Canvas::quad_shape(Vec2 center, Vec2 ax, Vec2 half, f32 radius, f32 param, f32 pad, Color top, Color bottom,
                        Mode mode) {
    if (alpha < 1.0f) {
        top = color_alpha(top, alpha);
        bottom = color_alpha(bottom, alpha);
    }
    if (color_a(top) == 0 && color_a(bottom) == 0) return;
    Vec2 ay = perp(ax);  // +90 degrees: with y down this points "down" for ax = (1, 0)
    f32 ex = half.x + pad, ey = half.y + pad;
    u32 base = verts.count;
    const f32 sx[4] = {-1, 1, 1, -1};
    const f32 sy[4] = {-1, -1, 1, 1};
    for (int i = 0; i < 4; i++) {
        Vec2 local(sx[i] * ex, sy[i] * ey);
        Vec2 p = center + ax * local.x + ay * local.y;
        Vertex& v = verts.push();
        v.x = p.x;
        v.y = p.y;
        v.u = 0;
        v.v = 0;
        v.color = sy[i] < 0 ? top : bottom;
        v.lx = local.x;
        v.ly = local.y;
        v.hx = half.x;
        v.hy = half.y;
        v.radius = radius;
        v.param = param;
        v.mode = (f32)mode;
    }
    u32 idx[6] = {base, base + 1, base + 2, base, base + 2, base + 3};
    indices.push_many(idx, 6);
    current_cmd().index_count += 6;
}

void Canvas::rect(Rect r, Color c) {
    if (r.w <= 0 || r.h <= 0) return;
    quad_shape(r.center(), Vec2(1, 0), Vec2(r.w * 0.5f, r.h * 0.5f), 0.0f, 0.0f, 0.0f, c, c, MODE_FILL);
}

void Canvas::rect_gradient(Rect r, Color top, Color bottom, f32 radius) {
    if (r.w <= 0 || r.h <= 0) return;
    radius = Min(radius, Min(r.w, r.h) * 0.5f);
    quad_shape(r.center(), Vec2(1, 0), Vec2(r.w * 0.5f, r.h * 0.5f), radius, 0.0f, radius > 0 ? 1.0f : 0.0f, top,
               bottom, MODE_FILL);
}

void Canvas::round_rect(Rect r, f32 radius, Color c) {
    if (r.w <= 0 || r.h <= 0) return;
    radius = Min(radius, Min(r.w, r.h) * 0.5f);
    quad_shape(r.center(), Vec2(1, 0), Vec2(r.w * 0.5f, r.h * 0.5f), radius, 0.0f, 1.0f, c, c, MODE_FILL);
}

void Canvas::round_rect_stroke(Rect r, f32 radius, f32 w, Color c) {
    if (r.w <= 0 || r.h <= 0) return;
    radius = Min(radius, Min(r.w, r.h) * 0.5f);
    quad_shape(r.center(), Vec2(1, 0), Vec2(r.w * 0.5f, r.h * 0.5f), radius, w, 1.0f, c, c, MODE_STROKE);
}

void Canvas::shadow(Rect r, f32 radius, f32 blur, Color c) {
    if (r.w <= 0 || r.h <= 0) return;
    radius = Min(radius, Min(r.w, r.h) * 0.5f);
    quad_shape(r.center(), Vec2(1, 0), Vec2(r.w * 0.5f, r.h * 0.5f), radius, Max(blur, 0.5f), blur + 1.0f, c, c,
               MODE_SHADOW);
}

void Canvas::circle(Vec2 center, f32 radius, Color c) {
    if (radius <= 0) return;
    quad_shape(center, Vec2(1, 0), Vec2(radius, radius), radius, 0.0f, 1.0f, c, c, MODE_FILL);
}

void Canvas::circle_stroke(Vec2 center, f32 radius, f32 w, Color c) {
    if (radius <= 0) return;
    quad_shape(center, Vec2(1, 0), Vec2(radius, radius), radius, w, 1.0f, c, c, MODE_STROKE);
}

void Canvas::line(Vec2 a, Vec2 b, f32 w, Color c) {
    Vec2 d = b - a;
    f32 len = length(d);
    Vec2 ax = len > 1e-6f ? d / len : Vec2(1, 0);
    f32 hw = w * 0.5f;
    quad_shape((a + b) * 0.5f, ax, Vec2(len * 0.5f + hw, hw), hw, 0.0f, 1.0f, c, c, MODE_FILL);
}

void Canvas::rotated_rect(Vec2 center, Vec2 axis_x, Vec2 half, f32 radius, Color c) {
    radius = Min(radius, Min(half.x, half.y));
    quad_shape(center, axis_x, half, radius, 0.0f, 1.0f, c, c, MODE_FILL);
}

void Canvas::polyline(const Vec2* pts, u32 count, f32 w, Color c, bool closed) {
    if (count < 2) return;
    for (u32 i = 0; i + 1 < count; i++) line(pts[i], pts[i + 1], w, c);
    if (closed) line(pts[count - 1], pts[0], w, c);
}

void Canvas::triangle(Vec2 a, Vec2 b, Vec2 c, Color color) {
    if (alpha < 1.0f) color = color_alpha(color, alpha);
    u32 base = verts.count;
    Vec2 p[3] = {a, b, c};
    for (int i = 0; i < 3; i++) {
        Vertex& v = verts.push();
        memset(&v, 0, sizeof(v));
        v.x = p[i].x;
        v.y = p[i].y;
        v.color = color;
        v.mode = (f32)MODE_SOLID;
    }
    u32 idx[3] = {base, base + 1, base + 2};
    indices.push_many(idx, 3);
    current_cmd().index_count += 3;
}

void Canvas::image(gfx::Texture tex, Rect r, Vec2 uv0, Vec2 uv1, Color tint) {
    if (alpha < 1.0f) tint = color_alpha(tint, alpha);
    use_texture(tex);
    u32 base = verts.count;
    const f32 xs[4] = {r.x, r.x + r.w, r.x + r.w, r.x};
    const f32 ys[4] = {r.y, r.y, r.y + r.h, r.y + r.h};
    const f32 us[4] = {uv0.x, uv1.x, uv1.x, uv0.x};
    const f32 vs[4] = {uv0.y, uv0.y, uv1.y, uv1.y};
    for (int i = 0; i < 4; i++) {
        Vertex& v = verts.push();
        memset(&v, 0, sizeof(v));
        v.x = xs[i];
        v.y = ys[i];
        v.u = us[i];
        v.v = vs[i];
        v.color = tint;
        v.mode = (f32)MODE_IMAGE;
    }
    u32 idx[6] = {base, base + 1, base + 2, base, base + 2, base + 3};
    indices.push_many(idx, 6);
    current_cmd().index_count += 6;
}

void Canvas::glyph(gfx::Texture atlas, Rect r, Vec2 uv0, Vec2 uv1, Color c) {
    if (alpha < 1.0f) c = color_alpha(c, alpha);
    use_texture(atlas);
    u32 base = verts.count;
    const f32 xs[4] = {r.x, r.x + r.w, r.x + r.w, r.x};
    const f32 ys[4] = {r.y, r.y, r.y + r.h, r.y + r.h};
    const f32 us[4] = {uv0.x, uv1.x, uv1.x, uv0.x};
    const f32 vs[4] = {uv0.y, uv0.y, uv1.y, uv1.y};
    for (int i = 0; i < 4; i++) {
        Vertex& v = verts.push();
        memset(&v, 0, sizeof(v));
        v.x = xs[i];
        v.y = ys[i];
        v.u = us[i];
        v.v = vs[i];
        v.color = c;
        v.mode = (f32)MODE_TEXT;
    }
    u32 idx[6] = {base, base + 1, base + 2, base, base + 2, base + 3};
    indices.push_many(idx, 6);
    current_cmd().index_count += 6;
}

void render(const Canvas& cv) {
    if (cv.indices.count == 0) return;
    usize vbytes = cv.verts.bytes();
    usize ibytes = cv.indices.bytes();
    if (vbytes > g.vb_size) {
        gfx::buffer_destroy(g.vb);
        g.vb_size = Max(vbytes * 2, (usize)64 * 1024);
        g.vb = gfx::buffer_create(gfx::BufferType::Vertex, gfx::Usage::Dynamic, g.vb_size, nullptr);
    }
    if (ibytes > g.ib_size) {
        gfx::buffer_destroy(g.ib);
        g.ib_size = Max(ibytes * 2, (usize)32 * 1024);
        g.ib = gfx::buffer_create(gfx::BufferType::Index32, gfx::Usage::Dynamic, g.ib_size, nullptr);
    }
    gfx::buffer_update(g.vb, cv.verts.data, vbytes);
    gfx::buffer_update(g.ib, cv.indices.data, ibytes);
    Globals gl = {1.0f / Max(cv.width, 1.0f), 1.0f / Max(cv.height, 1.0f), 0, 0};
    gfx::buffer_update(g.cb, &gl, sizeof(gl));

    gfx::set_viewport(0, 0, cv.width, cv.height);
    gfx::bind_pipeline(g.pipeline);
    gfx::bind_vertex_buffer(g.vb);
    gfx::bind_index_buffer(g.ib);
    gfx::bind_constants(0, g.cb);
    for (const Cmd& c : cv.cmds) {
        if (c.index_count == 0) continue;
        i32 x0 = (i32)floorf(c.clip.x), y0 = (i32)floorf(c.clip.y);
        i32 x1 = (i32)ceilf(c.clip.right()), y1 = (i32)ceilf(c.clip.bottom());
        if (x1 <= x0 || y1 <= y0) continue;
        gfx::set_scissor(x0, y0, x1 - x0, y1 - y0);
        gfx::bind_texture(0, c.texture.id ? c.texture : g.white, gfx::Filter::Linear, gfx::Wrap::Clamp);
        gfx::draw_indexed(c.index_count, c.first_index, 0);
    }
}

}  // namespace draw2d
