// Grade separation: nothing crosses a track flat (user rule, 2026-12-12: "when map parts collide, make
// tunnels or bridges. Dont cross eachother").
//
// The track over itself (figure-8s, Suzuka) is handled by the heights (track_world.cpp: one leg rises,
// the other dips, TRACK_BRIDGE_CLEARANCE apart); this module adds its concrete abutments.
//
// Real circuits: every road, path, railway and pit lane of the detail file that crosses the centre line
// becomes a structure along its own line:
//   - Overpass: a deck over the whole track corridor (road, kerbs, run-off and barriers, plus a margin),
//     abutments or piers just outside it, parapets, and ramps down to the land (stairs for footpaths).
//   - Underpass: the line dips under the corridor in a trench with retaining walls, under a portal on
//     each side (the opening shows a short dark tunnel); its ramps climb back to the land. The terrain
//     is cut for the trench and the tunnel (terrain_apply_cuts); under the corridor the track's own road
//     and run-off meshes cover the cut (the physics drives on them there, never on the terrain).
// Which way: the line's own bridge / tunnel / layer tags; else the track's (a track bridge has the line
// under it, a track tunnel has it over); else footpaths go over (footbridges) and the rest under.
// Not made into structures (counted in TrackWorld::struct_stats): lines that only meet the track (junctions,
// gates, street crossings: they stop at the corridor), lines running along it (street circuits: the
// track is the road), crossings at less than 25 degrees (pit entries and exits merging), deep tunnels
// (portals far from the track), subways, water, other layouts of the circuit (raceway) and things that
// are not built (construction, proposed, platforms).
// Clearance: deck underside 5.4 m above the highest track surface under it; underpass ceiling 4.8 m
// (roads), 3.3 m (paths), 5.8 m (railways), 4.2 m (pit lanes) below the lowest one, under 1 m of cover.
// Ramp grades: roads and pit lanes 10 %, railways 6 %, path ramps 12 %, footbridge stairs 55 %.
//
// Structures are scenery: the physics drives on the track and the terrain (a car never reaches them).
// Deterministic.
#pragma once

#include "../../engine/gfx/mesh_data.h"
#include "track_world.h"

constexpr f32 TRACK_STRUCT_STEP = 2.0f;  // structure points are this far apart along their line

// Finds the crossings in the detail file and fills w->structures / struct_pts; cuts the underpass
// trenches into the terrain; counts in w->struct_stats. track_world_build calls it after the terrain
// carve (land may be null: drawn tracks have no structures).
void track_structures_build(TrackWorld* w, const TrackLand* land);

// Surface of the track corridor under / over a structure point: the highest and lowest track surface
// within the corridor at q (false when q is outside every corridor).
bool track_corridor_heights(const TrackWorld& w, Vec2 q, f32* lowest, f32* highest);
// True when q is within margin metres of any leg's corridor (its run-off or barrier, whichever is wider).
bool track_in_corridor(const TrackWorld& w, Vec2 q, f32 margin);

// Adds the structures' parts to out (Plain concrete, road surfaces, Terrain lids) and the abutments of
// the track's own crossings.
void track_structures_mesh(const TrackWorld& w, MeshData* out);
