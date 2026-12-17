// Draws a track's scenery (game side, uses the 3D renderer): the chunks of scenery.h around the camera.
// Each chunk has merged static meshes (major: buildings, stands, bridges, gantry; minor: barriers,
// fences, rails, posts; draped: roads, paths, railbeds, pit lanes on the terrain) and one instance
// buffer of its trees (sorted by kind, then by 128 m cell). Meshes are built when a chunk first comes
// into range, within a small time budget per frame (nearest first), and dropped when far away.
//
// Draw distances and tree counts follow the Scenery setting (High / Medium / Low): near trees use the
// detailed model and cast shadows (the simple model in all but the nearest shadow cascade), far ones a
// simple model; minor meshes are drawn nearer than major
// ones; draped meshes are pulled towards the camera (render3d depth_pull) so coarse far terrain patches
// never cover them.
#pragma once

#include "../../engine/gfx/render3d.h"
#include "scenery.h"

// Starts over for this scenery (frees the old meshes); the scenery (and its world) must outlive the
// view. The chunks around camera are built at once so the first frame is complete.
void scenery_view_set(const Scenery* s, Vec3 camera, SceneryDensity d);
void scenery_view_clear();
// Records the draws for this frame (between render3d::begin_frame and end_frame). near_scale (0..1]
// shortens the range of the detailed trees (lower graphics settings).
void scenery_view_draw(Vec3 camera, SceneryDensity d, f32 near_scale = 1.0f);

// Where the instanced trees thin out and end for a density: the terrain's canopy of far woods
// (render3d::Environment::canopy_near / canopy_far) rises over this distance so the woods read as
// woods to the horizon.
void scenery_view_canopy(SceneryDensity d, f32* near_m, f32* far_m);

struct SceneryViewStats {
    u32 chunks_drawn = 0;
    u32 trees_drawn = 0;
    u32 draws = 0;      // draw_mesh / draw_instanced calls recorded this frame
    u32 built = 0;      // chunk meshes built this frame
    u32 kept = 0;       // chunks with meshes
};
SceneryViewStats scenery_view_stats();
