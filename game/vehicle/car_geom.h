// Geometry toolkit for the procedural car models (game/vehicle/car_*.cpp). Everything is built from
// smooth parametric surfaces: lofts of superellipse cross-sections, lathes, tubes along splines and
// airfoil wings. A Surface is a grid of points (rows x columns); its normals are averaged over the
// grid (smooth where the grid is continuous, hard where two surfaces meet), and every quad can go to
// its own material and colour, so liveries and window frames get crisp edges along grid lines.
//
// Model space as in car_mesh.h: metres, +Y up, +Z forward, +X to the car's left.
#pragma once

#include "../../engine/gfx/mesh_data.h"

namespace cargeom {

// ---- Colours (RGBA8, byte 0 = red)
constexpr u32 rgb(u32 r, u32 g, u32 b) { return r | (g << 8) | (b << 16) | 0xFF000000u; }
u32 scale_rgb(u32 c, f32 k);
u32 mix_rgb(u32 a, u32 b, f32 t);
f32 luma(u32 c);  // 0..1, perceived brightness of an sRGB colour

// ---- Curves
// A keyed value: monotone cubic interpolation (no overshoot between keys), clamped at the ends.
struct Key {
    f32 t, v;
};
f32 curve(const Key* k, u32 n, f32 t);
// Catmull-Rom spline through n points; out gets `samples` points spaced evenly by arc length.
void spline(const Vec3* pts, u32 n, u32 samples, Array<Vec3>* out);

// ---- Surfaces
struct Surface {
    u32 rows = 0, cols = 0;
    bool wrap = false;          // the last column connects back to the first
    Array<Vec3> p, n;           // rows * cols
    Array<Vec2> uv;             // texture coordinates (filled by surface_uv or by hand)
    Array<u8> qpart;            // per quad (rows-1) * quad_cols(): index into the emit() part list
    Array<u32> qcol;            // per quad colour
    Array<u8> keep;             // per quad: 0 = left out (holes)
    Array<f32> ao;              // per point occlusion multiplier into the vertex alpha (1 = none)
    Array<f32> seam_u;          // per row: u of the closing column of a wrapped surface
    int orient = 0;             // normal direction for finish(): +1 as built, -1 flipped, 0 automatic
    bool flip = false;          // set by surface_normals: triangles are wound the other way

    void init(u32 r, u32 c, bool wrap_cols);
    u32 quad_cols() const { return wrap ? cols : cols - 1; }
    u32 qi(u32 r, u32 c) const { return r * quad_cols() + c; }
    Vec3& at(u32 r, u32 c) { return p[r * cols + c]; }
    Vec3 at(u32 r, u32 c) const { return p[r * cols + c]; }
    void fill_quads(u8 part, u32 color);
};

// Smooth normals from the grid. orient: +1 as built, -1 flipped, 0 automatic (pointing away from
// each row's centre, for closed rings). Coincident first / last columns are welded (smooth seam).
void surface_normals(Surface& s, int orient = 0);
// Texture coordinates from arc lengths: u along each row (across columns), v down the columns.
void surface_uv(Surface& s, f32 repeats_per_metre);

// surface_normals(s, s.orient) and surface_uv(s, repeats_per_metre).
void finish(Surface& s, f32 repeats_per_metre = 2.0f);

// Moves points along their normals (after surface_normals): positive = outwards.
void surface_offset(Surface& s, f32 d);

// One target part of an emit() call.
struct PartSpec {
    MeshMaterial material = MeshMaterial::Plain;
    bool decal_target = false;  // record the triangles for decal projection
};

struct Builder;
// Writes the kept quads into the builder's mesh; vertices are shared between quads of the same
// part and colour (so colour / material borders are crisp and smooth shading continues across).
void emit(Builder& b, const Surface& s, const PartSpec* parts, u32 part_count);
inline void emit(Builder& b, const Surface& s, MeshMaterial m, bool target = false) {
    PartSpec ps{m, target};
    emit(b, s, &ps, 1);
}

// ---- Builder
struct TargetTri {
    Vec3 p[3], n[3];
};

struct Builder {
    MeshData* md = nullptr;
    u32 color = 0xFFFFFFFFu;
    Array<TargetTri> targets;  // painted surfaces that decals can be projected onto
    u32 tri_count() const;

    MeshPart* part(MeshMaterial m) { return md->part(m); }
    // Adds one vertex to a part; returns its index.
    u32 vert(MeshPart* p, Vec3 pos, Vec3 n, Vec2 uv, u32 col, f32 ao = 1.0f);
    // Flat triangle, turned to face away from `inside`.
    void tri(MeshMaterial m, Vec3 a, Vec3 b, Vec3 c, Vec3 inside, u32 col);
    void quad(MeshMaterial m, Vec3 a, Vec3 b, Vec3 c, Vec3 d, Vec3 inside, u32 col);
    // Closes a row of a surface with a flat fan (normal from the polygon, facing away from the
    // neighbouring row). uv_scale > 0 maps planar texture coordinates.
    void cap(MeshMaterial m, const Surface& s, u32 row, u32 col, f32 uv_scale = 2.0f, bool target = false);
};

// ---- Primitives that produce surfaces

// Superellipse cross-section across the car (in the XY plane at some z). Angles: 0 = +X (car's
// left), pi/2 = top, pi = -X, 3pi/2 = bottom. The top / bottom halves have their own height,
// exponent (2 = ellipse, larger = boxier) and half width (the width blends between them).
struct Section {
    f32 z = 0;
    f32 xc = 0, yc = 0;
    f32 hw_top = 0.1f, hw_bot = 0.1f;
    f32 top = 0.1f, bot = 0.1f;
    f32 ex_top = 2.0f, ex_bot = 2.0f;
};
Vec3 section_point(const Section& s, f32 angle);
// Interpolates a section at z from keys sorted by z (monotone cubic per field).
Section section_at(const Section* keys, u32 n, f32 z);
// Angle in [a0, a1] where the section's x (axis 0) or y (axis 1) equals value (bisection; the
// coordinate must be monotone over the interval).
f32 section_solve(const Section& s, int axis, f32 value, f32 a0, f32 a1);

// How each ring of a loft is sampled: a list of feature angles (per row) with a fixed number of
// steps between neighbours, so every row has the same columns and features stay on grid lines.
struct RingPlan {
    static constexpr u32 MAX = 40;
    u32 count = 0;
    f32 angle[MAX];
    u32 steps[MAX];  // steps from feature i to i + 1
    void add(f32 a, u32 steps_to_next) {
        angle[count] = a;
        steps[count] = steps_to_next;
        count++;
    }
    u32 columns() const;  // total columns (features + steps), last feature included
};
using RingFn = void (*)(const Section& s, f32 z, void* user, RingPlan* plan);

// Lofts sections along z at the given row positions (sorted, descending or ascending). If ring is
// null, every row is a full ring with `cols` evenly spaced columns (wrapped).
void loft(Surface& out, const Section* keys, u32 nkeys, const f32* zs, u32 nrows, u32 cols, RingFn ring = nullptr,
          void* user = nullptr);
// Row positions: n evenly spaced from z0 to z1 plus the extra ones (sorted, duplicates removed).
void rows_between(Array<f32>* out, f32 z0, f32 z1, u32 n, const f32* extra = nullptr, u32 nextra = 0);

// Surface of revolution. profile: (radius, axial position) pairs; segs around; the axis runs
// through origin along `axis`; `ref` is the direction of angle 0.
void lathe(Surface& out, const Vec2* profile, u32 n, Vec3 origin, Vec3 axis, Vec3 ref, u32 segs);

// Tube along a path (points used as given); radius per point (or r0 for all if radii is null);
// sides around. `flat` squashes the section (1 = round, 0.4 = a flat aero strut) across `up`.
void tube(Surface& out, const Vec3* path, u32 n, const f32* radii, f32 r0, u32 sides, f32 flat = 1.0f,
          Vec3 up = Vec3(0, 1, 0));
// Sweep of superellipse sections along a path: radii.x across (side), radii.y towards `up`, exponent
// ex (2 = ellipse). Frames are carried along the path without twisting.
void sweep(Surface& out, const Vec3* path, u32 n, const Vec2* radii, u32 sides, f32 ex = 2.0f,
           Vec3 up = Vec3(0, 1, 0));

// Wing element: one airfoil (thickness ratio `thick`) per span station. le = leading edge position,
// chord vector points from the leading to the trailing edge, `up` is the suction side's normal
// direction. Columns: 2 * half + 1 points around the airfoil, trailing edge hard.
struct WingStation {
    Vec3 le;
    Vec3 chord;
    Vec3 up;
    f32 thick;
};
void wing(Surface& out, const WingStation* st, u32 n, u32 half);

// Flat plate with thickness from a 2D outline (any simple polygon, counter-clockwise in (u, v)).
// origin + u * x + v * y, extruded by +-thickness/2 along cross(u, v). Hard edges.
void plate(Builder& b, MeshMaterial m, u32 col, const Vec2* outline, u32 n, Vec3 origin, Vec3 u, Vec3 v,
           f32 thickness, f32 uv_scale = 2.0f, bool target = false);
// A box with rounded edges along z (superellipse section, exponent ex; larger = sharper corners)
// and flat ends.
void rounded_box(Builder& b, MeshMaterial m, u32 col, Vec3 lo, Vec3 hi, f32 ex = 6.0f, u32 cols = 20);
// Ellipsoid / sphere segment via lathe around Y: centre, radii.
void ellipsoid(Surface& out, Vec3 c, Vec3 r, u32 rings, u32 segs);

// ---- Decals: a planar grid projected onto the recorded target triangles
struct DecalSpec {
    Vec3 center;          // centre of the design plane (near the surface)
    Vec3 axis_u, axis_v;  // unit directions of the design's width / height
    Vec3 dir;             // projection direction (into the surface)
    f32 w = 0.2f, h = 0.2f;
    u32 nu = 4, nv = 4;
    bool disc = false;    // elliptical outline (polar grid) instead of a rectangle
    f32 offset = 0.003f;  // above the surface
    Vec2 uv0 = Vec2(0, 0), uv1 = Vec2(1, 1);  // texture rectangle over the design
    f32 max_jump = 0.06f; // quads whose corners hit more than this apart (depth) are dropped
};
// Returns the number of quads emitted.
u32 decal(Builder& b, MeshMaterial m, u32 col, const DecalSpec& d);

// Ray against the recorded targets (front faces only). Returns false on a miss.
bool raycast_targets(const Builder& b, Vec3 o, Vec3 dir, f32 max_t, f32* t, Vec3* n);

// ---- Ambient occlusion baked into the vertex alpha (voxelised mesh, a few hemisphere rays).
void bake_ao(MeshData* md, f32 cell, f32 max_dist, f32 strength, bool ground);

}  // namespace cargeom
