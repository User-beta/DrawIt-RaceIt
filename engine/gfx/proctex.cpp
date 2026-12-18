#include "proctex.h"

namespace proctex {

namespace {

// ---- Hashing and tileable noise. Everything works on integer lattices that wrap at a period, so
// the textures tile; the results only depend on the inputs (no global state).

u32 hash3(u32 x, u32 y, u32 seed) {
    u32 h = x * 0x8da6b343u + y * 0xd8163841u + seed * 0xcb1ab31fu + 0x9e3779b9u;
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    h *= 0x297a2d39u;
    h ^= h >> 15;
    return h;
}

f32 hashf(u32 x, u32 y, u32 seed) { return (f32)(hash3(x, y, seed) >> 8) * (1.0f / 16777216.0f); }

i32 wrapi(i32 a, i32 p) {
    a %= p;
    return a < 0 ? a + p : a;
}

f32 fade(f32 t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); }

// Value noise in 0..1 at texture position (u, v) in 0..1, with px x py lattice cells per tile.
f32 vnoise2(f32 u, f32 v, i32 px, i32 py, u32 seed) {
    f32 x = u * (f32)px, y = v * (f32)py;
    f32 fx = floorf(x), fy = floorf(y);
    i32 ix = (i32)fx, iy = (i32)fy;
    f32 tx = fade(x - fx), ty = fade(y - fy);
    i32 x0 = wrapi(ix, px), x1 = wrapi(ix + 1, px);
    i32 y0 = wrapi(iy, py), y1 = wrapi(iy + 1, py);
    f32 a = hashf((u32)x0, (u32)y0, seed), b = hashf((u32)x1, (u32)y0, seed);
    f32 c = hashf((u32)x0, (u32)y1, seed), d = hashf((u32)x1, (u32)y1, seed);
    return lerpf(lerpf(a, b, tx), lerpf(c, d, tx), ty);
}

f32 vnoise(f32 u, f32 v, i32 period, u32 seed) { return vnoise2(u, v, period, period, seed); }

// Fractal sum of octaves (period doubles each octave), normalised to 0..1.
f32 fbm(f32 u, f32 v, i32 period, i32 octaves, u32 seed, f32 gain = 0.5f) {
    f32 sum = 0, amp = 1, norm = 0;
    for (i32 o = 0; o < octaves; o++) {
        sum += vnoise(u, v, period, seed + (u32)o * 101u) * amp;
        norm += amp;
        amp *= gain;
        period *= 2;
    }
    return sum / norm;
}

// Tileable cellular noise: one jittered point per cell on a cells x cells grid.
struct Cell {
    f32 f1, f2;  // distance to the nearest and second nearest point, in cell units
    u32 id;      // hash of the nearest point's cell
};

Cell worley(f32 u, f32 v, i32 cells, u32 seed) {
    f32 x = u * (f32)cells, y = v * (f32)cells;
    i32 ix = (i32)floorf(x), iy = (i32)floorf(y);
    Cell r = {1e9f, 1e9f, 0};
    for (i32 dy = -1; dy <= 1; dy++) {
        for (i32 dx = -1; dx <= 1; dx++) {
            i32 cx = ix + dx, cy = iy + dy;
            u32 wx = (u32)wrapi(cx, cells), wy = (u32)wrapi(cy, cells);
            f32 px = (f32)cx + 0.1f + 0.8f * hashf(wx, wy, seed);
            f32 py = (f32)cy + 0.1f + 0.8f * hashf(wx, wy, seed + 7u);
            f32 d = sqrtf(square(px - x) + square(py - y));
            if (d < r.f1) {
                r.f2 = r.f1;
                r.f1 = d;
                r.id = hash3(wx, wy, seed + 13u);
            } else if (d < r.f2) {
                r.f2 = d;
            }
        }
    }
    return r;
}

u32 pack(Vec3 c) {
    auto ch = [](f32 x) { return (u32)(saturate(x) * 255.0f + 0.5f); };
    return ch(c.x) | (ch(c.y) << 8) | (ch(c.z) << 16) | 0xFF000000u;
}

// Per-pixel grain in -0.5..0.5 (does not depend on the texture position in 0..1 so it stays crisp).
f32 grain(i32 x, i32 y, u32 seed) { return hashf((u32)x, (u32)y, seed) - 0.5f; }

// ---- The materials. Each returns the sRGB colour of pixel (x, y); u, v are the pixel centre in 0..1.

Vec3 asphalt(i32 x, i32 y, f32 u, f32 v) {
    f32 patches = fbm(u, v, 3, 4, 11u) - 0.5f;
    f32 mid = fbm(u, v, 20, 3, 23u) - 0.5f;
    f32 g = grain(x, y, 31u) * 0.11f;
    f32 l = 0.335f + patches * 0.10f + mid * 0.05f + g;
    f32 h = hashf((u32)x, (u32)y, 37u);
    if (h > 0.986f) l += 0.16f;        // light aggregate
    else if (h < 0.012f) l -= 0.09f;   // pits
    return Vec3(l * 0.99f, l, l * 1.03f);
}

Vec3 grass(i32 x, i32 y, f32 u, f32 v) {
    f32 t = smoothstep(0.25f, 0.75f, fbm(u, v, 4, 5, 41u));
    Vec3 dark(0.24f, 0.39f, 0.13f), light(0.32f, 0.47f, 0.17f);
    Vec3 c = lerp(dark, light, t);
    // Blade detail: short streaks (stretched noise) plus per-pixel grain.
    f32 blades = vnoise2(u, v + vnoise(u, v, 8, 47u) * 0.05f, 128, 32, 43u) - 0.5f;
    f32 g = grain(x, y, 53u);
    c = c * (1.0f + blades * 0.12f + g * 0.14f);
    f32 h = hashf((u32)x, (u32)y, 59u);
    if (h > 0.993f) c = lerp(c, Vec3(0.62f, 0.60f, 0.30f), 0.6f);  // dry tips
    return c;
}

Vec3 gravel(i32 x, i32 y, f32 u, f32 v) {
    Cell c = worley(u, v, 22, 61u);
    f32 edge = smoothstep(0.0f, 0.16f, c.f2 - c.f1);
    f32 tone = (f32)(c.id >> 8) * (1.0f / 16777216.0f);
    Vec3 stone = lerp(Vec3(0.55f, 0.52f, 0.47f), Vec3(0.76f, 0.71f, 0.62f), tone);
    f32 dome = 1.0f - saturate(c.f1 * 1.2f) * 0.25f;  // pebbles a little lighter in the middle
    Vec3 gap(0.30f, 0.28f, 0.25f);
    Vec3 col = lerp(gap, stone * dome, edge);
    return col * (1.0f + grain(x, y, 67u) * 0.10f);
}

Vec3 dirt(i32 x, i32 y, f32 u, f32 v) {
    f32 n = fbm(u, v, 4, 5, 71u);
    f32 damp = smoothstep(0.55f, 0.75f, fbm(u, v, 3, 3, 73u));
    Vec3 c = lerp(Vec3(0.47f, 0.36f, 0.25f), Vec3(0.40f, 0.30f, 0.20f), n);
    c = lerp(c, Vec3(0.30f, 0.22f, 0.15f), damp * 0.6f);
    c = c * (1.0f + grain(x, y, 79u) * 0.12f);
    f32 h = hashf((u32)x, (u32)y, 83u);
    if (h > 0.990f) c = Vec3(0.60f, 0.56f, 0.50f);  // small stones
    return c;
}

Vec3 kerb(i32 x, i32 y, f32 u, f32 v) {
    Vec3 red(0.76f, 0.11f, 0.09f), white(0.90f, 0.90f, 0.88f);
    Vec3 c = v < 0.5f ? red : white;
    // Slightly darker edges at both ends of each block and along both sides of the strip.
    f32 bv = v < 0.5f ? v * 2.0f : (v - 0.5f) * 2.0f;
    f32 edge = Min(smoothstep(0.0f, 0.05f, bv), smoothstep(0.0f, 0.05f, 1.0f - bv));
    f32 side = Min(smoothstep(0.0f, 0.08f, u), smoothstep(0.0f, 0.08f, 1.0f - u));
    c = c * (0.86f + 0.14f * edge) * (0.80f + 0.20f * side);
    f32 grime = fbm(u, v, 6, 4, 89u) - 0.5f;
    c = c * (1.0f + grime * 0.12f + grain(x, y, 97u) * 0.05f);
    return c;
}

Vec3 barrier(i32 x, i32 y, f32 u, f32 v) {
    // u is the height on the barrier here, so the texture row (y) runs along the barrier.
    f32 h = u;
    f32 along = v;
    if (h < 0.55f) {
        // Tyre stack: three rows of tyres seen from the front, rounded top and bottom.
        f32 row = h / 0.55f * 3.0f;
        f32 fr = row - floorf(row);
        f32 round = sinf(fr * PI);
        f32 tyre_x = along * 12.0f;
        f32 tx = tyre_x - floorf(tyre_x);
        f32 gap = smoothstep(0.0f, 0.06f, tx) * smoothstep(0.0f, 0.06f, 1.0f - tx);
        f32 l = 0.05f + 0.07f * round * gap;
        return Vec3(l, l, l * 1.05f) * (1.0f + grain(x, y, 101u) * 0.2f);
    }
    // Guard rail: two corrugations, a lighter top edge and a post at v = 0.
    f32 r = (h - 0.55f) / 0.45f;
    f32 wave = 0.5f + 0.5f * cosf(r * TAU * 2.0f);
    f32 l = 0.48f + 0.20f * wave;
    if (r > 0.94f) l = 0.72f;
    f32 post = smoothstep(0.03f, 0.045f, along) * smoothstep(0.03f, 0.045f, 1.0f - along);
    l *= 0.55f + 0.45f * post;
    f32 stain = fbm(u, v, 4, 3, 103u) - 0.5f;
    l *= 1.0f + stain * 0.15f + grain(x, y, 107u) * 0.04f;
    return Vec3(l * 0.97f, l * 0.99f, l * 1.02f);
}

Vec3 line_paint(i32 x, i32 y, f32 u, f32 v) {
    f32 wear = smoothstep(0.62f, 0.80f, fbm(u, v, 4, 4, 113u));
    f32 l = 0.93f - wear * 0.22f + grain(x, y, 127u) * 0.05f;
    return Vec3(l, l, l * 0.98f);
}

// Car materials return the alpha (mask) through *a.

Vec3 car_body(i32 x, i32 y, f32 u, f32 v, f32* a) {
    // Faint orange peel in the clear coat and sparse metallic flakes in the alpha.
    f32 peel = fbm(u, v, 16, 3, 131u) - 0.5f;
    f32 l = 0.965f + peel * 0.025f + grain(x, y, 133u) * 0.012f;
    f32 h = hashf((u32)x, (u32)y, 135u);
    *a = h > 0.80f ? (h - 0.80f) / 0.20f : 0.0f;
    return Vec3(l, l, l);
}

Vec3 car_dark(i32 x, i32 y, f32 u, f32 v) {
    f32 l = 0.105f + (fbm(u, v, 8, 3, 137u) - 0.5f) * 0.012f + grain(x, y, 139u) * 0.016f;
    return Vec3(l, l, l * 1.04f);
}

Vec3 car_carbon(i32 x, i32 y, i32 size, f32* a) {
    // Twill weave: 2x2 diagonal steps of fibre tows, 16 tows per texture.
    i32 cell = Max(1, size / 16);
    i32 cx = x / cell, cy = y / cell;
    bool along = (((cx + cy) / 2) & 1) == 0;  // which way this tow's fibres run
    f32 fx = (f32)(x % cell) / (f32)cell, fy = (f32)(y % cell) / (f32)cell;
    f32 across = along ? fy : fx;
    f32 shade = 0.70f + 0.30f * sinf(across * PI);
    f32 fibre = 1.0f + grain(along ? x / 1 : y, along ? y / 3 : x / 3, 141u) * 0.10f;
    f32 l = (along ? 0.075f : 0.055f) * shade * fibre;
    *a = (along ? 0.85f : 0.35f) * shade;
    return Vec3(l, l * 1.01f, l * 1.07f);
}

Vec3 car_glass(i32 x, i32 y, f32 u, f32 v) {
    f32 l = 0.11f + 0.03f * (fbm(u, v, 2, 3, 143u) - 0.5f);
    return Vec3(l * 0.9f, l, l * 1.15f);
}

Vec3 car_metal(i32 x, i32 y, f32 u, f32 v) {
    // Brushed: streaks run along u (constant along x, varying with y).
    f32 streak = vnoise2(u * 0.02f, v, 1, 96, 151u) - 0.5f;
    f32 fine = grain(x / 8, y, 153u);
    f32 l = 0.80f + streak * 0.10f + fine * 0.05f;
    return Vec3(l, l, l * 1.01f);
}

Vec3 car_rubber(i32 x, i32 y, f32 u, f32 v) {
    bool treaded = v >= 0.5f;
    f32 lv = (v - (treaded ? 0.5f : 0.0f)) * 2.0f;  // 0..1 across the tyre
    f32 l = 0.085f;
    const f32 SIDE = 0.22f;
    if (lv < SIDE || lv > 1.0f - SIDE) {
        // Sidewall: 0 at the bead (rim) .. 1 at the shoulder.
        f32 sw = lv < SIDE ? lv / SIDE : (1.0f - lv) / SIDE;
        sw = 1.0f - sw;  // 0 at the shoulder side .. 1 at the bead
        l = 0.080f;
        auto band = [&](f32 a, f32 b, f32 soft) { return smoothstep(a - soft, a, sw) * (1.0f - smoothstep(b, b + soft, sw)); };
        l += 0.035f * band(0.20f, 0.24f, 0.02f);                       // thin raised ring
        f32 block = band(0.34f, 0.60f, 0.015f) *                       // long raised blocks around
                    smoothstep(0.04f, 0.06f, u) * (1.0f - smoothstep(0.44f, 0.46f, u));
        f32 small = band(0.40f, 0.54f, 0.015f) *
                    smoothstep(0.56f, 0.58f, u) * (1.0f - smoothstep(0.64f, 0.66f, u));
        f32 tick = band(0.40f, 0.54f, 0.015f) *
                   smoothstep(0.74f, 0.75f, u) * (1.0f - smoothstep(0.90f, 0.91f, u)) * (sw < 0.40f + (u - 0.74f) * 0.9f ? 1.0f : 0.0f);
        l += 0.022f * Max(block, Max(small, tick));  // subtle: strong blocks read as noise at a distance
        l += 0.020f * band(0.80f, 0.86f, 0.02f);                       // bead ring
    } else {
        f32 t = (lv - SIDE) / (1.0f - 2.0f * SIDE);  // 0..1 across the tread
        if (!treaded) {
            // Slick: worn, with faint streaks around the tyre and darker shoulders.
            f32 streak = vnoise2(u * 0.05f, t, 1, 64, 161u) - 0.5f;
            l = 0.095f + streak * 0.012f - 0.02f * (1.0f - smoothstep(0.0f, 0.12f, Min(t, 1.0f - t)));
        } else {
            // Gravel tyre: staggered blocks with deep grooves.
            f32 rows = 4.0f, around = 5.0f;
            f32 ry = t * rows;
            i32 row = (i32)floorf(ry);
            f32 fy = ry - (f32)row;
            f32 ux = u * around + ((row & 1) ? 0.5f : 0.0f);
            f32 fx = ux - floorf(ux);
            f32 gx = Min(fx, 1.0f - fx), gy = Min(fy, 1.0f - fy);
            f32 in_block = smoothstep(0.08f, 0.13f, gx) * smoothstep(0.08f, 0.14f, gy);
            l = lerpf(0.030f, 0.105f, in_block);
            l += in_block * 0.015f * (1.0f - Min(gx, gy) * 2.0f);  // worn block edges a little lighter
        }
    }
    l *= 1.0f + grain(x, y, 167u) * 0.10f;
    return Vec3(l, l, l * 1.03f);
}

Vec3 car_light(i32 x, i32 y, f32 u, f32 v) {
    // Small round reflector cells, 8 x 8 per repeat, offset every other row.
    f32 cy = v * 8.0f;
    i32 row = (i32)floorf(cy);
    f32 cx = u * 8.0f + ((row & 1) ? 0.5f : 0.0f);
    f32 dx = cx - floorf(cx) - 0.5f, dy = cy - (f32)row - 0.5f;
    f32 d = sqrtf(dx * dx + dy * dy) * 2.0f;
    f32 l = 0.80f + 0.20f * (1.0f - saturate(d)) - 0.10f * smoothstep(0.85f, 1.0f, d);
    return Vec3(l, l, l);
}

Vec3 car_suit(i32 x, i32 y, f32 u, f32 v) {
    f32 weave = ((x + y) & 1) ? 0.03f : -0.03f;
    f32 l = 0.90f + weave + (fbm(u, v, 8, 3, 171u) - 0.5f) * 0.06f + grain(x, y, 173u) * 0.04f;
    return Vec3(l, l, l);
}

// ---- Race number digits for CarDecal

struct Seg {
    Vec2 a, b;
};

void add_line(Array<Seg>* s, Vec2 a, Vec2 b) { s->push(Seg{a, b}); }

void add_polyline(Array<Seg>* s, const Vec2* p, u32 n) {
    for (u32 i = 0; i + 1 < n; i++) add_line(s, p[i], p[i + 1]);
}

void add_arc(Array<Seg>* s, Vec2 c, Vec2 r, f32 a0, f32 a1) {
    const u32 n = 20;
    Vec2 prev;
    for (u32 i = 0; i <= n; i++) {
        f32 a = (a0 + (a1 - a0) * (f32)i / (f32)n) * DEG_TO_RAD;
        Vec2 p(c.x + r.x * cosf(a), c.y + r.y * sinf(a));
        if (i) add_line(s, prev, p);
        prev = p;
    }
}

// Strokes of a digit in a unit box (x right, y up).
void digit_strokes(int d, Array<Seg>* s) {
    switch (d) {
        case 0: add_arc(s, Vec2(0.5f, 0.5f), Vec2(0.34f, 0.42f), 0, 360); break;
        case 1: {
            const Vec2 p[] = {Vec2(0.26f, 0.72f), Vec2(0.56f, 0.92f), Vec2(0.56f, 0.08f)};
            add_polyline(s, p, 3);
        } break;
        case 2: {
            add_arc(s, Vec2(0.5f, 0.68f), Vec2(0.32f, 0.24f), 165, -35);
            Vec2 e(0.5f + 0.32f * cosf(-35 * DEG_TO_RAD), 0.68f + 0.24f * sinf(-35 * DEG_TO_RAD));
            const Vec2 p[] = {e, Vec2(0.16f, 0.08f), Vec2(0.86f, 0.08f)};
            add_polyline(s, p, 3);
        } break;
        case 3:
            add_arc(s, Vec2(0.5f, 0.715f), Vec2(0.30f, 0.205f), 155, -90);
            add_arc(s, Vec2(0.5f, 0.295f), Vec2(0.33f, 0.215f), 90, -155);
            break;
        case 4: {
            const Vec2 p[] = {Vec2(0.68f, 0.08f), Vec2(0.68f, 0.92f), Vec2(0.12f, 0.30f), Vec2(0.88f, 0.30f)};
            add_polyline(s, p, 4);
        } break;
        case 5: {
            Vec2 c(0.48f, 0.33f), r(0.34f, 0.25f);
            Vec2 st(c.x + r.x * cosf(130 * DEG_TO_RAD), c.y + r.y * sinf(130 * DEG_TO_RAD));
            const Vec2 p[] = {Vec2(0.80f, 0.92f), Vec2(0.27f, 0.92f), st};
            add_polyline(s, p, 3);
            add_arc(s, c, r, 130, -150);
        } break;
        case 6:
            add_arc(s, Vec2(0.5f, 0.30f), Vec2(0.33f, 0.23f), 0, 360);
            add_arc(s, Vec2(0.53f, 0.47f), Vec2(0.36f, 0.45f), 75, 195);
            break;
        case 7: {
            const Vec2 p[] = {Vec2(0.14f, 0.92f), Vec2(0.86f, 0.92f), Vec2(0.42f, 0.08f)};
            add_polyline(s, p, 3);
        } break;
        case 8:
            add_arc(s, Vec2(0.5f, 0.715f), Vec2(0.28f, 0.205f), 0, 360);
            add_arc(s, Vec2(0.5f, 0.285f), Vec2(0.33f, 0.225f), 0, 360);
            break;
        default:
            add_arc(s, Vec2(0.5f, 0.70f), Vec2(0.33f, 0.23f), 0, 360);
            add_arc(s, Vec2(0.47f, 0.53f), Vec2(0.36f, 0.45f), 255, 375);
            break;
    }
}

constexpr f32 GLYPH_H = DECAL_GLYPH_H;
constexpr f32 GLYPH_ASPECT = DECAL_GLYPH_ASPECT;
constexpr f32 STROKE = DECAL_STROKE;

f32 seg_dist(Vec2 p, Vec2 a, Vec2 b) {
    Vec2 ab = b - a;
    f32 t = Clamp(dot(p - a, ab) / Max(dot(ab, ab), 1e-12f), 0.0f, 1.0f);
    return length(p - (a + ab * t));
}

void car_decal(i32 size, Image* out) {
    i32 cw = size / 5, ch = size / 4;
    for (u32 i = 0; i < out->pixels.count; i++) out->pixels[i] = 0xFFFFFFFFu;
    Array<Seg> segs;
    for (int row = 0; row < 4; row++) {
        bool dark = row >= 2;
        for (int col = 0; col < 5; col++) {
            int d = (row % 2) * 5 + col;
            segs.clear();
            digit_strokes(d, &segs);
            f32 gh = GLYPH_H * (f32)ch;
            f32 left = (f32)(col * cw) + ((f32)cw - GLYPH_ASPECT * gh) * 0.5f;
            f32 bottom = (f32)(row * ch) + (f32)ch - ((f32)ch - gh) * 0.5f;
            for (Seg& sg : segs) {
                sg.a.x *= GLYPH_ASPECT;
                sg.b.x *= GLYPH_ASPECT;
            }
            f32 aa = 0.8f / gh;
            for (i32 py = row * ch; py < (row + 1) * ch; py++) {
                for (i32 px = col * cw; px < (col + 1) * cw; px++) {
                    Vec2 g(((f32)px + 0.5f - left) / gh, (bottom - ((f32)py + 0.5f)) / gh);
                    f32 dmin = 1e9f;
                    for (const Seg& sg : segs) dmin = Min(dmin, seg_dist(g, sg.a, sg.b));
                    f32 ink = 1.0f - smoothstep(STROKE * 0.5f - aa, STROKE * 0.5f + aa, dmin);
                    f32 l = dark ? ink : 1.0f - ink;
                    if (dark) l = lerpf(0.06f, 1.0f, l);
                    else l = lerpf(0.04f, 1.0f, l);
                    out->pixels[(u32)(py * size + px)] = pack(Vec3(l, l, l));
                }
            }
        }
    }
}

}  // namespace


// ---- Scenery materials

Vec3 foliage(i32 x, i32 y, f32 u, f32 v) {
    // Overlapping leaves: small cells, each a leaf with its own shade, dark gaps between them.
    Cell a = worley(u, v, 26, 401u);
    Cell b = worley(u + 0.37f, v + 0.11f, 17, 409u);
    f32 shade_a = 0.78f + 0.30f * ((f32)(a.id >> 8) * (1.0f / 16777216.0f));
    f32 shade_b = 0.70f + 0.30f * ((f32)(b.id >> 8) * (1.0f / 16777216.0f));
    f32 ea = smoothstep(0.0f, 0.22f, a.f2 - a.f1), eb = smoothstep(0.0f, 0.22f, b.f2 - b.f1);
    f32 l = Max(shade_a * (0.55f + 0.45f * ea), shade_b * (0.50f + 0.50f * eb) * 0.92f);
    l *= 0.86f + 0.28f * fbm(u, v, 4, 3, 419u);
    l *= 1.0f + grain(x, y, 421u) * 0.10f;
    f32 warm = fbm(u, v, 3, 2, 431u);
    return Vec3(l * (0.92f + warm * 0.12f), l, l * (0.86f + (1.0f - warm) * 0.08f));
}

// One bay (u) by one floor (v, 0 = the floor's top) with a window; alpha = 1 on the glass.
Vec3 facade(i32 x, i32 y, f32 u, f32 v, f32* alpha) {
    f32 wall = 0.84f + (fbm(u, v, 4, 3, 503u) - 0.5f) * 0.06f + grain(x, y, 509u) * 0.035f;
    Vec3 c(wall, wall * 0.985f, wall * 0.96f);
    // The floor slab: a slightly darker band at the top of every floor.
    if (v < 0.05f) c = c * 0.86f;
    *alpha = 0.0f;
    const f32 u0 = 0.18f, u1 = 0.82f, v0 = 0.24f, v1 = 0.80f, fr = 0.022f;
    if (u > u0 - fr && u < u1 + fr && v > v0 - fr && v < v1 + fr) {
        bool glass = u > u0 && u < u1 && v > v0 && v < v1 && fabsf(u - 0.5f) > 0.012f && fabsf(v - 0.46f) > 0.010f;
        if (glass) {
            // Dark glass, lighter towards the top (the sky it reflects), a faint diagonal sheen.
            f32 t = (v - v0) / (v1 - v0);
            f32 g = 0.13f + 0.10f * (1.0f - t) + 0.05f * smoothstep(0.35f, 0.5f, fabsf(fmodf(u + v, 1.0f) - 0.5f));
            c = Vec3(g * 0.85f, g * 0.95f, g * 1.12f);
            *alpha = 1.0f;
        } else {
            c = Vec3(0.70f, 0.70f, 0.69f);  // frame and mullions
        }
    } else if (u > u0 - 0.04f && u < u1 + 0.04f && v >= v1 + fr && v < v1 + fr + 0.035f) {
        c = Vec3(0.90f, 0.89f, 0.86f);  // sill
    } else if (u > u0 - fr && u < u1 + fr && v > v1 + fr + 0.035f && v < v1 + fr + 0.08f) {
        c = c * 0.90f;  // the sill's shadow and streaks below it
    }
    return c;
}

Vec3 cladding(i32 x, i32 y, f32 u, f32 v) {
    // Ribs along v: a trapezoid profile 10 times per repeat, lit from one side.
    f32 r = fmodf(u * 10.0f, 1.0f);
    f32 lit = r < 0.18f ? 0.84f : r < 0.30f ? 1.02f : r < 0.68f ? 0.92f : r < 0.80f ? 0.80f : 0.88f;
    f32 panel = (fmodf(v * 2.0f, 1.0f) < 0.012f) ? 0.80f : 1.0f;  // panel joints
    f32 dirt = 1.0f - 0.10f * fbm(u, v, 3, 3, 601u);
    f32 l = 0.80f * lit * panel * dirt + grain(x, y, 607u) * 0.03f;
    return Vec3(l, l, l * 1.01f);
}

Vec3 roof_tiles(i32 x, i32 y, f32 u, f32 v) {
    // Rows of tiles along u (one row = 1/10 of the repeat), staggered, each with its own shade.
    f32 rowf = v * 10.0f;
    i32 row = (i32)floorf(rowf);
    f32 rv = rowf - (f32)row;
    f32 colf = u * 12.0f + ((row & 1) ? 0.5f : 0.0f);
    i32 col = (i32)floorf(colf);
    f32 cu = colf - (f32)col;
    f32 shade = 0.80f + 0.22f * hashf((u32)wrapi(col, 12), (u32)wrapi(row, 10), 701u);
    f32 l = shade * (0.78f + 0.22f * rv);           // each tile darker at its top edge (the overlap)
    if (rv < 0.08f) l *= 0.62f;                     // the shadow line under the row above
    if (cu < 0.04f || cu > 0.96f) l *= 0.82f;       // the joints
    l *= 1.0f + grain(x, y, 709u) * 0.06f;
    l *= 0.92f + 0.10f * fbm(u, v, 3, 2, 719u);    // weathering
    return Vec3(l, l, l);
}

Vec3 railbed(i32 x, i32 y, f32 u, f32 v) {
    Cell c = worley(u, v, 48, 801u);
    f32 tone = (f32)(c.id >> 8) * (1.0f / 16777216.0f);
    f32 edge = smoothstep(0.0f, 0.14f, c.f2 - c.f1);
    Vec3 stone = lerp(Vec3(0.40f, 0.38f, 0.35f), Vec3(0.58f, 0.55f, 0.50f), tone);
    Vec3 col = lerp(Vec3(0.20f, 0.19f, 0.17f), stone, edge);
    // Five sleepers per repeat, across the bed between u 0.12 and 0.88.
    f32 sv = fmodf(v * 5.0f, 1.0f);
    if (u > 0.12f && u < 0.88f && sv > 0.30f && sv < 0.70f) {
        f32 w = 0.46f + 0.06f * fbm(u, v, 8, 2, 811u) + grain(x, y, 813u) * 0.04f;
        col = Vec3(w * 0.95f, w * 0.92f, w * 0.88f);
        if (sv < 0.33f || sv > 0.67f) col = col * 0.75f;
    }
    // Rust-brown stain where the rails run (u 0.28 and 0.72).
    f32 stain = Max(1.0f - fabsf(u - 0.28f) * 14.0f, 1.0f - fabsf(u - 0.72f) * 14.0f);
    if (stain > 0.0f) col = lerp(col, col * Vec3(0.85f, 0.70f, 0.55f), stain * 0.5f);
    return col;
}

Vec3 concrete(i32 x, i32 y, f32 u, f32 v) {
    f32 l = 0.80f + (fbm(u, v, 4, 4, 901u) - 0.5f) * 0.10f + grain(x, y, 907u) * 0.05f;
    f32 stain = smoothstep(0.62f, 0.80f, fbm(u, v * 0.5f, 3, 3, 911u));
    l *= 1.0f - stain * 0.10f;
    if (hashf((u32)x, (u32)y, 919u) > 0.994f) l *= 0.75f;  // pores
    return Vec3(l, l * 0.99f, l * 0.97f);
}

i32 default_size(MeshMaterial m) {
    switch (m) {
        case MeshMaterial::Asphalt:
        case MeshMaterial::Grass:
        case MeshMaterial::CarDecal: return 512;
        case MeshMaterial::Foliage:
        case MeshMaterial::Facade:
        case MeshMaterial::Railbed:
        case MeshMaterial::Concrete: return 256;
        case MeshMaterial::Cladding:
        case MeshMaterial::Roof: return 128;
        case MeshMaterial::Gravel:
        case MeshMaterial::Dirt:
        case MeshMaterial::Kerb:
        case MeshMaterial::Barrier:
        case MeshMaterial::CarBody:
        case MeshMaterial::CarCarbon:
        case MeshMaterial::CarRubber: return 256;
        case MeshMaterial::Line:
        case MeshMaterial::CarDark:
        case MeshMaterial::CarMetal:
        case MeshMaterial::CarLight:
        case MeshMaterial::CarSuit: return 128;
        case MeshMaterial::CarGlass:
        case MeshMaterial::CarChrome: return 32;
        case MeshMaterial::Terrain:  // unused: the renderer binds the ground textures instead
        case MeshMaterial::Plain:
        case MeshMaterial::Lamp:
        case MeshMaterial::Count: break;
    }
    return 8;
}

f32 metres_per_repeat(MeshMaterial m) {
    switch (m) {
        case MeshMaterial::Asphalt: return 6.0f;
        case MeshMaterial::Kerb: return 2.0f;   // one red + one white block
        case MeshMaterial::Grass: return 8.0f;
        case MeshMaterial::Gravel: return 3.0f;
        case MeshMaterial::Dirt: return 6.0f;
        case MeshMaterial::Barrier: return 4.0f;  // along; across = the barrier height
        case MeshMaterial::Line: return 4.0f;
        case MeshMaterial::CarBody:
        case MeshMaterial::CarDark:
        case MeshMaterial::CarMetal: return 0.5f;
        case MeshMaterial::CarCarbon: return 0.16f;
        case MeshMaterial::CarSuit: return 0.25f;
        case MeshMaterial::CarLight: return 0.1f;
        case MeshMaterial::Foliage: return 2.5f;
        case MeshMaterial::Facade: return 3.5f;   // one bay; one floor is about 3.2 m
        case MeshMaterial::Cladding: return 2.0f;
        case MeshMaterial::Roof: return 3.0f;
        case MeshMaterial::Railbed: return 3.0f;  // along; across = the bed's width (3.2 m)
        case MeshMaterial::Concrete: return 4.0f;
        case MeshMaterial::CarGlass:
        case MeshMaterial::CarChrome:
        case MeshMaterial::CarRubber:
        case MeshMaterial::CarDecal:
        case MeshMaterial::Terrain:
        case MeshMaterial::Plain:
        case MeshMaterial::Lamp:
        case MeshMaterial::Count: break;
    }
    return 1.0f;
}

void generate(MeshMaterial m, i32 size, Image* out) {
    size = Clamp(size, 8, 2048);
    out->width = out->height = size;
    out->pixels.resize((u32)(size * size));
    if (m == MeshMaterial::CarDecal) {
        car_decal(size, out);
        return;
    }
    f32 inv = 1.0f / (f32)size;
    for (i32 y = 0; y < size; y++) {
        for (i32 x = 0; x < size; x++) {
            // Texture u runs along x and v along y (rows), matching the sampler's convention.
            f32 u = ((f32)x + 0.5f) * inv, v = ((f32)y + 0.5f) * inv;
            Vec3 c(1, 1, 1);
            f32 a = 1.0f;
            switch (m) {
                case MeshMaterial::Asphalt: c = asphalt(x, y, u, v); break;
                case MeshMaterial::Kerb: c = kerb(x, y, u, v); break;
                case MeshMaterial::Grass: c = grass(x, y, u, v); break;
                case MeshMaterial::Gravel: c = gravel(x, y, u, v); break;
                case MeshMaterial::Dirt: c = dirt(x, y, u, v); break;
                case MeshMaterial::Barrier: c = barrier(x, y, u, v); break;
                case MeshMaterial::Line: c = line_paint(x, y, u, v); break;
                case MeshMaterial::CarBody: c = car_body(x, y, u, v, &a); break;
                case MeshMaterial::CarDark: c = car_dark(x, y, u, v); break;
                case MeshMaterial::CarGlass: c = car_glass(x, y, u, v); break;
                case MeshMaterial::CarCarbon: c = car_carbon(x, y, size, &a); break;
                case MeshMaterial::CarMetal: c = car_metal(x, y, u, v); break;
                case MeshMaterial::CarChrome: c = Vec3(0.95f, 0.95f, 0.96f); break;
                case MeshMaterial::CarRubber: c = car_rubber(x, y, u, v); break;
                case MeshMaterial::CarLight: c = car_light(x, y, u, v); break;
                case MeshMaterial::CarSuit: c = car_suit(x, y, u, v); break;
                case MeshMaterial::Foliage: c = foliage(x, y, u, v); break;
                case MeshMaterial::Facade: c = facade(x, y, u, v, &a); break;
                case MeshMaterial::Cladding: c = cladding(x, y, u, v); break;
                case MeshMaterial::Roof: c = roof_tiles(x, y, u, v); break;
                case MeshMaterial::Railbed: c = railbed(x, y, u, v); break;
                case MeshMaterial::Concrete: c = concrete(x, y, u, v); break;
                case MeshMaterial::Plain:
                case MeshMaterial::Lamp:
                case MeshMaterial::Terrain:
                case MeshMaterial::CarDecal:
                case MeshMaterial::Count: break;
            }
            u32 px = pack(c);
            px = (px & 0x00FFFFFFu) | ((u32)(saturate(a) * 255.0f + 0.5f) << 24);
            out->pixels[(u32)(y * size + x)] = px;
        }
    }
}

}  // namespace proctex
