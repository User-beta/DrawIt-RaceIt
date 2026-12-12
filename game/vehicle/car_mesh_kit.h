// Internal toolkit for the car models (car_mesh_*.cpp): smooth parametric surfaces with proper
// normals, lofts of cross-sections, tubes along curves, lathed shapes, airfoils, surface decals
// (roundels, number boards, digits) and a baked ambient-occlusion pass. Everything is our own code.
//
// The basic primitive is a surface P(u, v) sampled on a grid of parameter values. Normals come from
// the surface itself (finite differences), so curved parts shade smoothly; different surfaces meet
// at hard edges. Each grid cell gets its look (material + colour) from a callback, which is how the
// liveries paint stripes and bands: the parameter lists include the stripe edges, so colour changes
// fall exactly on grid lines and stay crisp.
#pragma once

#include "car_mesh.h"

namespace carkit {

// ---- Colours (RGBA8, byte 0 = red; the alpha byte of mesh vertices carries baked occlusion)

inline u32 rgb(u32 r, u32 g, u32 b) { return r | (g << 8) | (b << 16) | 0xFF000000u; }
u32 mix(u32 a, u32 b, f32 t);
u32 scale(u32 c, f32 k);  // brightness, clamped
f32 luma(u32 c);          // 0..1, perceptual-ish

// ---- A non-owning reference to a callable (no allocation). Only pass it down, never store it.

template <class Sig> struct Fn;
template <class R, class... A> struct Fn<R(A...)> {
    void* obj;
    R (*call)(void*, A...);
    template <class F>
    Fn(const F& f) : obj((void*)&f), call([](void* o, A... a) -> R { return (*(const F*)o)(a...); }) {}
    R operator()(A... a) const { return call(obj, a...); }
};

// ---- Looks

struct Look {
    MeshMaterial mat = MeshMaterial::CarPlastic;
    u32 color = 0xFFFFFFFFu;
    bool hole = false;  // leave this cell out
};
inline Look L(MeshMaterial m, u32 c) {
    Look l;
    l.mat = m;
    l.color = c | 0xFF000000u;
    return l;
}
inline Look HOLE() {
    Look l;
    l.hole = true;
    return l;
}
// Looks are asked for at a cell centre: (u, v) parameters and the model-space point.
using LookFn = Fn<Look(f32 u, f32 v, Vec3 p)>;
struct Solid {
    Look l;
    Look operator()(f32, f32, Vec3) const { return l; }
};
inline Solid S(MeshMaterial m, u32 c) { return Solid{L(m, c)}; }

// ---- Parameter lists: sorted values in 0..1 (or any range) with breakpoints merged in.

struct Params {
    Array<f32> v;
    Params& range(f32 a, f32 b, u32 segments);  // a..b inclusive, segments + 1 values
    Params& at(f32 x);
    Params& done();  // sorts and removes near-duplicates
    u32 count() const { return v.count; }
};
// Uniform 0..1 with extra breakpoints.
Params uniform(u32 segments);

// ---- Cross-sections

// A superellipse section: centre (cx, cy); half-width and height above / below the centre, and the
// exponent (2 = ellipse, larger = boxier) blend smoothly from the bottom to the top. v = 0 is the
// bottom centre, 0.25 the +a side, 0.5 the top, 0.75 the -a side.
struct SE {
    f32 cx, cy, wt, wb, ht, hb, nt, nb;
};
Vec2 se_point(const SE& e, f32 v);

struct SEKey {
    f32 s;  // position along the loft axis (metres)
    SE e;
};
SE se_at(const SEKey* keys, u32 n, f32 s);  // monotone cubic interpolation of every field

// Generic keyed values: rows of `stride` floats, the first is the key position. Monotone cubic.
f32 key_interp(const f32* rows, u32 n, u32 stride, u32 field, f32 s);

// Which way a loft runs: section coordinates (a, b) and the axis position s map to model space.
enum class Axis : u8 { Z /* (a, b, s) */, X /* (s, b, a) */, Y /* (a, s, b) */ };
inline Vec3 axis_map(Axis ax, f32 a, f32 b, f32 s) {
    switch (ax) {
        case Axis::X: return Vec3(s, b, a);
        case Axis::Y: return Vec3(a, s, b);
        default: return Vec3(a, b, s);
    }
}

// An airfoil (NACA-style thickness on a parabolic camber line), closed at the trailing edge.
// v = 0..0.5 runs over the top from the trailing to the leading edge, 0.5..1 back underneath.
// Returns chord units: x 0 (leading edge) .. 1 (trailing edge), y up.
Vec2 airfoil(f32 v, f32 thickness, f32 camber);

// Wing keys along the span (x): leading edge z and y, chord, angle (radians, + = trailing edge
// up), thickness and camber (chord fractions).
struct WingKey {
    f32 x, z_le, y_le, chord, angle, thick, camber;
};

// Profile point for lathed shapes around the X axis.
struct ProfPt {
    f32 x, r;
};

// ---- Surface emission

enum : u32 {
    WRAP = 1u << 0,     // v is closed (v = 1 meets v = 0)
    FLIP = 1u << 1,     // turn normals around (open surfaces)
    MIRROR = 1u << 2,   // also emit the copy mirrored to -x
    CAP0 = 1u << 3,     // close the u = first ring (wrapped surfaces) with a fan
    CAP1 = 1u << 4,     // close the u = last ring
    NOAUTO = 1u << 5,   // wrapped surfaces: keep the parametric orientation (no auto outward)
    INWARD = 1u << 6,   // wrapped surfaces: normals point into the loft (cavities)
};

struct Grid {
    u32 nu = 0, nv = 0;
    Array<Vec3> p, n;
    Array<f32> lu, lv;  // arc lengths (metres) along u and v, for texture coordinates
    Array<f32> us, vs;
    Vec3& P(u32 i, u32 j) { return p[i * nv + j]; }
    Vec3& N(u32 i, u32 j) { return n[i * nv + j]; }
};

struct AoOccluder {  // a solid cylinder along X (a wheel) for the occlusion bake
    Vec3 c;
    f32 radius, half_width;
};

struct Kit {
    MeshData* md = nullptr;
    f32 detail = 1.0f;  // segment count multiplier (level of detail)
    f32 lift = 0.0025f; // decal offset above the surface

    u32 seg(f32 n, u32 lo = 2) const { return Max(lo, (u32)(n * detail + 0.5f)); }

    // Emits a finished grid (positions, normals, arc lengths). Looks are evaluated per cell.
    void emit(Grid& g, LookFn look, u32 flags);
    // Samples eval(u, v) on the parameter grid, computes normals and emits.
    void surface(const Params& us, const Params& vs, Fn<Vec3(f32, f32)> eval, LookFn look, u32 flags,
                 const Vec3* inside = nullptr);
    // A superellipse loft along an axis between s0 and s1 (segments along / around).
    void loft(const SEKey* keys, u32 nk, Axis ax, const Params& us, const Params& vs, LookFn look, u32 flags);
    Vec3 loft_eval(const SEKey* keys, u32 nk, Axis ax, f32 s, f32 v) const;
    // A wing along the span between the first and last key (x), mirrored with MIRROR.
    void wing(const WingKey* keys, u32 nk, u32 span_segs, u32 around, LookFn look, u32 flags);
    // A tube through points (Catmull-Rom path). aspect > 1 flattens it into an aero section whose
    // long axis lies along `major` (projected across the path). closed: the path is a loop.
    void tube(const Vec3* pts, u32 n, f32 r0, f32 r1, u32 sides, LookFn look, u32 flags, f32 aspect = 1.0f,
              Vec3 major = Vec3(0, 0, 0), bool closed = false, u32 segs_per_span = 0);
    // An ellipsoid with axes ax, ay, az (unit, orthogonal) and radii r.
    void ellipsoid(Vec3 c, Vec3 r, LookFn look, u32 nu, u32 nv, u32 flags, Vec3 ax = Vec3(1, 0, 0),
                   Vec3 ay = Vec3(0, 1, 0), Vec3 az = Vec3(0, 0, 1));
    // A lathed band around the X axis through the profile, smooth across its points.
    // UVs: u = around * u_repeats, v = v0..v1 along the profile.
    void lathe(const ProfPt* pts, u32 n, u32 segs, LookFn look, f32 u_repeats = 1.0f, f32 v0 = 0, f32 v1 = 1);
    // A rounded box: superellipse sections along `ax` from s0 to s1 (flat end caps).
    void rbox(Vec3 c, Vec3 half, f32 roundness, Look l, u32 flags, Axis ax = Axis::Z);
    // A flat-shaded box.
    void box(Vec3 lo, Vec3 hi, Look l, u32 flags = 0);
    // A flat quad (a, b, c, d around), facing `outward`.
    void quad(Vec3 a, Vec3 b, Vec3 c, Vec3 d, Vec3 outward, Look l, u32 flags = 0);

    // ---- Decals: 2D shapes (metres) mapped onto a surface by a function returning point and normal.
    using Map = Fn<bool(f32 a, f32 b, Vec3* p, Vec3* n)>;
    void decal_disc(Map map, Vec2 c, f32 r_in, f32 r_out, Look l, f32 lift_mul = 1.0f, u32 flags = 0);
    void decal_rrect(Map map, Vec2 c, Vec2 half, f32 radius, Look l, f32 lift_mul = 1.0f, u32 flags = 0);
    void decal_strip(Map map, const Vec2* pts, u32 n, f32 width, bool closed, Look l, f32 lift_mul = 1.0f,
                     u32 flags = 0);
    // A number (any digits) with its centre at c and digit height h, in our own stroke font.
    void decal_number(Map map, Vec2 c, f32 h, i32 number, Look l, f32 lift_mul = 2.0f, u32 flags = 0);

    // ---- Low-level emission of one triangle with per-vertex normals (winding follows the normals).
    void tri_n(MeshMaterial m, u32 color, const Vec3* p, const Vec3* n, const f32* uv);
};

// Projects onto a loft: finds the point on the section at axis position s whose a (top: x across)
// or b (side: height) coordinate is the target, on the given half.
bool loft_project_top(Fn<Vec3(f32, f32)> eval, f32 s, f32 a_target, Vec3* p, Vec3* n);
bool loft_project_side(Fn<Vec3(f32, f32)> eval, f32 s, f32 b_target, f32 side, Vec3* p, Vec3* n);

// Bakes ambient occlusion into the vertex alpha of every part (255 = open). Occupancy voxels of
// `cell` metres; rays up to max_dist; ground: the plane y = ground_y blocks rays too.
void bake_ao(MeshData* md, f32 cell, f32 max_dist, bool ground, f32 ground_y, const AoOccluder* occ, u32 nocc,
             f32 strength = 1.0f);

// Texture repeat (metres) per car material; must match proctex::metres_per_repeat.
f32 repeat_of(MeshMaterial m);

// Triangle count of a mesh.
u32 tri_count(const MeshData& md);

}  // namespace carkit
