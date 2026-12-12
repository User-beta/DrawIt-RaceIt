// Internal to the car models (car_mesh.cpp, car_formula.cpp, car_kart.cpp, car_rally.cpp): the build
// context, the livery painter, feature-aligned rings and shared parts (helmets, numbers, mirrors).
#pragma once

#include "car_geom.h"
#include "car_mesh.h"

namespace carparts {

using namespace cargeom;

constexpr u32 WHITE = 0xFFFFFFFFu;

struct CarCtx {
    const CarLivery* liv = nullptr;
    int cls = CAR_FORMULA;
    bool lod = false;  // the cheaper level of detail: fewer rows / columns, small parts left out
    // Grid resolution: full, or about a third for the LOD (never below lo).
    u32 n(u32 full, u32 lo = 3) const { return lod ? Max(lo, (full + 2) / 3) : full; }
};

// ---- Livery painter: colour of a painted surface at a point (quad centre and normal).
struct Painter {
    u32 base = WHITE, accent = WHITE, trim = WHITE;
    // Stripes over the top: accent where x0 <= |x| <= x1 (and the surface faces up).
    bool stripes = false;
    f32 sx0 = 0, sx1 = 0;
    f32 stripe_z0 = -100, stripe_z1 = 100;
    // Side flash: accent where y0 <= y <= y1 on the sides, with trim lines of width pin outside.
    bool flash = false;
    f32 fy0 = 0, fy1 = 0, pin = 0;
    f32 flash_z0 = -100, flash_z1 = 100;
    // Bands across the car: colour where z0 <= z <= z1 (later bands win).
    struct Band {
        f32 z0, z1;
        u32 col;
    };
    Band bands[6];
    u32 nbands = 0;
    void band(f32 z0, f32 z1, u32 c) {
        if (nbands < 6) bands[nbands++] = Band{z0, z1, c};
    }

    u32 paint(Vec3 p, Vec3 n) const;
    // Values the grids must have rows / columns on for crisp edges.
    u32 z_breaks(f32* out, u32 max) const;
    u32 x_features(f32* out, u32 max) const;  // |x| on the top
    u32 y_features(f32* out, u32 max) const;  // y on the sides
};
Painter make_painter(const CarCtx& c);  // colours and pattern; the car sets the positions

// Colours every quad of s from the painter (quad centre and averaged normal).
void paint_surface(Surface& s, const Painter& pt);

// ---- Rings with features on grid lines (see RingPlan). The ring runs from the top centre over
// the right side (-X), the bottom and the left side back to the top, mirrored about the section's
// centre; an optional opening on the top leaves out |x - xc| < gap(z).
struct FeatRing {
    f32 xs[8];
    u32 nx = 0;  // |x - xc| features on the top half
    f32 ys[12];
    u32 ny = 0;  // absolute y features on the sides
    f32 (*gap)(f32 z, void* user) = nullptr;
    void* gap_user = nullptr;
    // Per-row y features (absolute), e.g. window lines that move along the car.
    u32 (*row_ys)(const Section& s, f32 z, void* user, f32* out, u32 max) = nullptr;
    void* row_user = nullptr;
    u32 half_cols = 16;  // columns from the top centre to the bottom centre
    u32 steps[RingPlan::MAX];
    bool ready = false;
};
// Sets the step counts from a representative section (call before loft()).
void featring_setup(FeatRing& r, const Section& rep, f32 z);
void featring_fn(const Section& s, f32 z, void* user, RingPlan* plan);

// ---- Shared parts
// Helmet centred at c (driver looks along +Z), size = half height (about 0.14). Visor in a dark
// chrome; the shell in the livery helmet colours.
void build_helmet(Builder& b, const CarCtx& c, Vec3 centre, f32 size, f32 yaw = 0.0f);
// Race number on a roundel (disc) or a board (rounded rectangle) projected onto the recorded target
// surfaces. centre: on / near the surface; u, v: the design's right and up; dir: into the surface.
void build_number(Builder& b, const CarCtx& c, int number, Vec3 centre, Vec3 u, Vec3 v, Vec3 dir, f32 height,
                  bool roundel, u32 bg);
// Door / wing mirror: housing (paint) on a stalk from `root`, glass facing -Z.
void build_mirror(Builder& b, const CarCtx& c, Vec3 root, Vec3 centre, Vec3 half, u32 col);
// An inlet: the loft's end ring at `row` becomes a lip and a dark duct going `depth` into the part.
void build_inlet(Builder& b, const CarCtx& c, const Surface& s, u32 row, f32 depth, f32 lip, MeshMaterial lip_mat,
                 u32 lip_col);
// Simple helpers
// Closes row `row` of s with a flat fan whose normal points along `toward`.
void cap_toward(Builder& b, MeshMaterial m, const Surface& s, u32 row, Vec3 toward, u32 col);
void emit_tube(Builder& b, MeshMaterial m, u32 col, const Vec3* pts, u32 n, f32 r, u32 sides, bool caps,
               u32 samples = 0, f32 flat = 1.0f, Vec3 up = Vec3(0, 1, 0));
void emit_surface(Builder& b, Surface& s, MeshMaterial m, u32 col, f32 uv_per_m = 2.0f, bool target = false);

// ---- The cars
void build_formula(Builder& b, const CarCtx& c);
void build_kart(Builder& b, const CarCtx& c);
void build_rally(Builder& b, const CarCtx& c);

}  // namespace carparts
