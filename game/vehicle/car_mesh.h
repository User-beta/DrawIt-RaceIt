// Car models: our own designs, generated in code at start-up (no model or texture files). Bodies are
// smooth surfaces (lofted cross-sections, lathes, swept tubes, airfoil wings) with procedural
// liveries, race numbers, drivers, and baked ambient occlusion in the vertex alpha.
//
// Model space: metres, +Y up, the car faces +Z, and the origin is on the ground below the middle of
// the wheelbase. Seen from the driver's seat, +X is on the left (forward x up = -X points right).
//
// The body mesh has no wheels. The wheel mesh is one wheel centred at the origin with its axle along
// X: radius 1 and width 1 (X from -0.5 to 0.5), symmetric, so the same mesh serves both sides. Place
// each wheel with  translate(wheel_pos) * rotate_y(steer) * rotate_x(spin) * scale(width, radius, radius).
// The wheel carries the tyre, rim, spokes, hub nut and brake disc (they all turn with the wheel).
//
// Visual dimensions (the physics has its own numbers; the integrator lines them up). The width is
// over the wheels and bodywork without mirrors (the rally car's mirrors add 0.15 m):
//                     length  width  height  wheelbase  track f/r    wheel radius f/r  wheel width f/r
//   0 Formula         5.60    2.00   1.00    3.60       1.60/1.60    0.36/0.36         0.30/0.40
//   1 Kart            1.90    1.39   0.86    1.05       1.05/1.20    0.14/0.14         0.13/0.19
//   2 Rally           4.10    1.85   1.49    2.50       1.56/1.56    0.32/0.32         0.22/0.22
#pragma once

#include "../../engine/gfx/mesh_data.h"

enum CarMeshClass : int { CAR_FORMULA = 0, CAR_KART = 1, CAR_RALLY = 2, CAR_CLASS_COUNT = 3 };

struct CarMeshDims {
    f32 length, width, height;
    f32 wheelbase;
    f32 track_front, track_rear;  // distance between the left and right wheel centres
    f32 wheel_radius_front, wheel_radius_rear;
    f32 wheel_width_front, wheel_width_rear;
};

// Out-of-range classes give the Formula car.
const CarMeshDims& car_mesh_dims(int car_class);
// Model-space centre of a wheel: 0 front left, 1 front right, 2 rear left, 3 rear right.
Vec3 car_mesh_wheel_pos(int car_class, int wheel);
// Fills body (painted with paint_rgba: RGBA8, byte 0 = red) and wheel. Both are cleared first.
// The livery is car_livery_from_paint(paint_rgba, car_class); the brake calipers are part of the
// body (they do not steer).
void car_mesh_build(int car_class, u32 paint_rgba, MeshData* body, MeshData* wheel);

// ---- Liveries: our own colour schemes (no real teams), applied procedurally.
enum CarLiveryPattern : u8 {
    LIVERY_PLAIN,           // one colour with trim details
    LIVERY_STRIPES,         // twin stripes over the top, nose to tail
    LIVERY_SPLIT,           // nose and tail in the accent colour
    LIVERY_FLASH,           // a band along the sides with pinstripes
    LIVERY_BANDS,           // bands across the car
    LIVERY_PATTERN_COUNT
};

struct CarLivery {
    u32 base = 0xFF2850D0u;    // main paint (RGBA8, byte 0 = red)
    u32 accent = 0xFFFFFFFFu;  // stripes, bands, flaps
    u32 trim = 0xFF202020u;    // pinstripes, details
    u32 number_bg = 0xFFFFFFFFu;  // roundel / number board
    u32 rim = 0xFF5A5A5Au;     // wheel rims
    u32 helmet = 0xFF20C8F0u;
    u32 helmet2 = 0xFF202020u; // helmet stripe
    u32 suit = 0xFF2850D0u;    // race suit (kart driver, arms)
    u8 pattern = LIVERY_STRIPES;
    u8 number = 7;             // race number, 0..99
};

constexpr int CAR_LIVERY_SCHEMES = 8;
CarLivery car_livery_scheme(int scheme);  // wraps around
const char* car_livery_name(int scheme);
// A livery around a chosen paint colour (accents picked to suit it), as used by car_mesh_build.
CarLivery car_livery_from_paint(u32 paint_rgba, int car_class);

// ---- The full set: body, wheel, steering hubs and a cheaper level of detail.
struct CarMeshSet {
    MeshData body;       // without the brake calipers (they are in hub[])
    MeshData wheel;      // as in car_mesh_build
    // Per wheel (0 front left, 1 front right, 2 rear left, 3 rear right): brake caliper, upright and
    // brake duct, in metres around the wheel centre. They steer but do not spin:
    //   translate(wheel_pos) * rotate_y(steer)
    MeshData hub[4];
    MeshData body_lod;   // for distant cars and ghosts (calipers included, no hubs needed)
    MeshData wheel_lod;
};
struct CarMeshStats {
    u32 body = 0, wheel = 0, hubs = 0, body_lod = 0, wheel_lod = 0;  // triangles
    u32 full() const { return body + 4 * wheel + hubs; }               // the whole car, as drawn
    u32 lod() const { return body_lod + 4 * wheel_lod; }
};
void car_mesh_build_set(int car_class, const CarLivery& livery, CarMeshSet* out);
CarMeshStats car_mesh_stats(const CarMeshSet& set);
