// Draws a track world's terrain (game side, uses the 3D renderer): the quadtree patches of
// terrain_mesh.h chosen by distance to the camera (detail where you are, coarse far away), built when
// first needed within a small time budget per frame (the coarser parent is drawn until its children
// are ready) and dropped when unused, plus the far ring. Terrain receives shadows but casts none.
#pragma once

#include "../../engine/gfx/render3d.h"
#include "track_world.h"

// Starts over for this world (frees the old meshes). The world must outlive the view (or call
// terrain_view_clear before it goes away). camera: where the first frame looks from; the patches
// around it are built at once so the first frame is complete.
void terrain_view_set(const TrackWorld* world, Vec3 camera, render3d::Quality q);
void terrain_view_clear();
// Records the draws for this frame (between render3d::begin_frame and end_frame).
void terrain_view_draw(Vec3 camera, render3d::Quality q);
// Patches drawn and built in the last frame, patches kept (for the developer overlay and tests).
void terrain_view_stats(u32* drawn, u32* built, u32* kept);
