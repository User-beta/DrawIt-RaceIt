// What a car can ask about the world under and around it. The track world (game/track/track_world.*)
// implements it; the vehicle physics (game/vehicle/*) only sees this interface, so the physics can be
// tested on a flat plane without any track.
//
// Coordinates: metres, right-handed, +Y up. The track's 2D points (x, y) map to world (x, 0, -y)
// (track_to_world in game/track/track_world.h; mapping to (x, 0, y) would mirror every layout), and
// the ground height is world.y = 0 in Phase 4 (no elevation yet).
#pragma once

#include "../../engine/math/math.h"

enum class Surface : u8 { Asphalt, Kerb, Grass, Gravel, Dirt, Count };

// Grip multiplier and rolling drag per surface (shared so physics, AI and sounds agree).
struct SurfaceInfo {
    f32 grip;          // multiplies tyre friction (asphalt = 1)
    f32 rolling_drag;  // extra deceleration in m/s^2 at speed (grass and gravel slow the car)
    f32 bumpiness;     // 0..1, for camera shake / rumble / sound
};
const SurfaceInfo& surface_info(Surface s);

struct GroundHit {
    f32 height = 0;                 // world Y of the ground at that XZ
    Vec3 normal = Vec3(0, 1, 0);
    Surface surface = Surface::Grass;
};

struct WallHit {
    Vec3 push = Vec3(0, 0, 0);      // move the body by this to get out of the wall (zero = no contact)
    Vec3 normal = Vec3(0, 0, 0);    // wall normal, pointing back towards the track
};

struct Ground {
    void* user = nullptr;
    // Ground under world XZ of p (p.y is a hint for the layer; ignored in Phase 4). Returns false if
    // outside the world (treat as flat grass at height 0).
    bool (*sample)(void* user, Vec3 p, GroundHit* out) = nullptr;
    // Barrier contact for a circle of this radius around p (XZ). Returns true on contact.
    bool (*wall)(void* user, Vec3 p, f32 radius, WallHit* out) = nullptr;
};

// A flat, endless grass-free asphalt plane with no walls (tests and the physics sandbox).
Ground ground_flat_plane();
