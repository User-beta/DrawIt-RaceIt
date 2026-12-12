// Surface table and the flat test plane. See ground.h.
#include "ground.h"

namespace {

// Starting values (our own), checked against docs/research/F1-25-DRIVING.md 3.8: grass and gravel must
// cost real time, so their drag is stronger than the research table's.
const SurfaceInfo SURFACES[(u32)Surface::Count] = {
    //  grip   drag   bumps
    {1.00f, 0.00f, 0.00f},  // Asphalt
    {0.92f, 0.10f, 0.50f},  // Kerb: flat painted kerb, rumble
    {0.55f, 1.20f, 0.30f},  // Grass
    {0.45f, 5.00f, 0.60f},  // Gravel: strong slowing
    {0.70f, 0.40f, 0.40f},  // Dirt: rally stage surface (rally tyres lose less, see CarParams)
};

bool flat_sample(void*, Vec3, GroundHit* out) {
    out->height = 0;
    out->normal = Vec3(0, 1, 0);
    out->surface = Surface::Asphalt;
    return true;
}

bool flat_wall(void*, Vec3, f32, WallHit* out) {
    *out = WallHit();
    return false;
}

}  // namespace

const SurfaceInfo& surface_info(Surface s) {
    u32 i = (u32)s;
    if (i >= (u32)Surface::Count) i = (u32)Surface::Grass;
    return SURFACES[i];
}

Ground ground_flat_plane() {
    Ground g;
    g.user = nullptr;
    g.sample = flat_sample;
    g.wall = flat_wall;
    return g;
}
