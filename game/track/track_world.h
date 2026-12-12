// The 3D track world built from a track document: the layout of road, kerbs, run-off and barriers
// (one source of truth for the ground queries, the meshes, timing and the AI), track-space queries
// (world position <-> distance along the lap) and the start grid.
//
// Coordinates and handedness
// --------------------------
// The track's 2D points are metres with x east and y north (y up); the editor flips y when it draws,
// so on screen north is up. The 3D world is right-handed with +Y up. Mapping the track point (x, y)
// to world (x, 0, y) would mirror the layout (seen from above with +X to the right, +Z points down
// the screen), so every left corner of the editor would become a right corner in 3D. We therefore
// map
//     track (x, y)  ->  world (x, 0, -y)        world (X, Y, Z)  ->  track (X, -Z)
// Seen from above (camera looking down -Y with +X to the right) world -Z is "up the screen", so the
// 3D layout looks exactly like the editor: a loop drawn clockwise is driven clockwise, and a left
// corner in the editor (positive curvature) is a left corner for the driver.
//   - "Right of travel" in track space is (dir.y, -dir.x); in the world it is cross(forward, +Y).
//   - Heading (the physics' convention): 0 = facing +Z, positive turns towards +X, so the forward
//     vector is (sin h, 0, cos h). A positive heading change is a left turn.
//
// Layout (see track_world.cpp for the numbers): the road is doc.width_m wide (asphalt, dirt for
// rally). Kerbs (1.2 m, red / white, slightly raised) run on both edges through every corner
// (circuit and kart; rally roads have none). Run-off is grass, with gravel traps on the outside of
// slow and medium corners on circuits. Barriers stand at the run-off distance (circuit 12 m, more
// on the outside of corners; kart 4 m; rally 5 m). Wherever another part of the road comes close
// (hairpins, crossings of figure-8 and rally layouts) everything is limited to the half-way line
// between the two roads, so barriers and kerbs are cut where they would lie on the other road and
// cars can drive straight through a crossing. Rally stages are open: the road goes on for 30 m
// behind A and 60 m past B (a run-out) and a barrier closes both ends.
#pragma once

#include "../../engine/base/array.h"
#include "../vehicle/ground.h"
#include "track_doc.h"

inline Vec3 track_to_world(Vec2 p) { return Vec3(p.x, 0.0f, -p.y); }
inline Vec2 world_to_track(Vec3 p) { return Vec2(p.x, -p.z); }
inline Vec3 track_dir_to_world(Vec2 d) { return Vec3(d.x, 0.0f, -d.y); }

// Layout constants shared by the mesh, the ground queries and the tests.
constexpr f32 TRACK_KERB_W = 1.2f;       // kerb width beyond the road edge
constexpr f32 TRACK_KERB_H = 0.04f;      // kerb top above the road
constexpr f32 TRACK_KERB_RAMP = 0.25f;   // the kerb rises over this width from the road edge
constexpr f32 TRACK_WALL_H = 1.0f;       // barrier height
constexpr f32 TRACK_WALL_T = 0.3f;       // barrier thickness (the collision line is the track face)
constexpr f32 TRACK_RALLY_BACK = 30.0f;  // road behind A on rally stages
constexpr f32 TRACK_RALLY_RUNOUT = 60.0f;  // road past B on rally stages

// Layout of one side of the road at one centre-line point. Offsets are distances from the centre
// line in metres, measured along that side's normal.
struct TrackSide {
    f32 limit = 0;    // free space: half-way to any other part of the road (or a cap of ~40 m)
    f32 fold = 0;     // local radius on this side (offset curves fold over beyond it), same cap
    f32 runoff = 0;   // wanted barrier distance before the limit is applied
    f32 wall = 0;     // barrier track face; 0 = no barrier here
    f32 outer = 0;    // grass / gravel reach (the mesh's run-off strip ends here)
    u8 kerb = 0;      // kerb visible here
    u8 gravel = 0;    // gravel trap visible here (from gravel_from to outer)
    u8 line = 0;      // painted edge line visible here
    u8 pad = 0;
};

struct TrackWallSeg {
    Vec2 a, b;    // track face (the collision line), track space
    Vec2 a2, b2;  // back face, TRACK_WALL_T further out
    u8 cap_a = 0, cap_b = 0;  // a barrier run starts at a / ends at b (the mesh closes the box there)
    u8 pad[2] = {0, 0};       // no uninitialised bytes (worlds are compared bit for bit)
};

// Uniform grid over items (vertex or segment indices), cells in row-major order.
struct TrackGrid {
    Vec2 origin;
    f32 cell = 8;
    i32 w = 0, h = 0;
    Array<u32> start;  // w * h + 1 offsets into items
    Array<u32> items;
};

struct TrackWorld {
    TrackKind kind = TrackKind::Circuit;
    bool closed = true;
    f32 length = 0;        // lap length (closed) or A-to-B distance (rally), metres
    f32 width = 12;
    f32 half_width = 6;
    f32 gravel_from = 0;   // gravel starts this far from the centre line
    f32 s0 = 0;            // internal distance of the start line (rally: the 30 m behind A)
    u32 first = 0;         // internal index of the start point (pts[first] = shape.pts[0])

    // Internal centre line: the shape's points, for rally with the straight extensions behind A and
    // past B. cum has count + 1 entries for loops (cum[count] = length). Lap distance s = cum - s0.
    Array<Vec2> pts;
    Array<f32> cum;
    Array<Vec2> dir;       // unit travel direction per point (track space)
    Array<f32> lift;       // mesh-only lift of the road near crossings (the later road is on top)
    Array<TrackSide> side[2];  // [0] = left, [1] = right of travel
    Array<TrackWallSeg> walls;

    TrackGrid vgrid;       // centre-line vertices
    TrackGrid wgrid;       // wall segments
    Vec2 min, max;         // bounds of everything (track space)
    f32 reach = 0;         // farthest run-off from the centre line

    u32 segment_count() const { return closed ? pts.count : (pts.count ? pts.count - 1 : 0); }
};

// Builds the world. Needs a valid shape built from this document. Deterministic.
bool track_world_build(const TrackDoc& doc, const TrackShape& shape, TrackWorld* out);

// The ground interface for the physics (game/vehicle/ground.h). The world must outlive it.
// sample: surface, height (0, kerbs up to TRACK_KERB_H) and normal at world XZ; false when farther
// from the track than any run-off (flat grass). wall: deepest barrier contact of a circle.
Ground track_world_ground(TrackWorld* world);
bool track_world_sample(const TrackWorld& w, Vec3 p, GroundHit* out);
bool track_world_wall(const TrackWorld& w, Vec3 p, f32 radius, WallHit* out);

struct TrackPos {
    f32 s = 0;          // distance along the lap: loops 0..length; rally may be < 0 (behind A) or > length
    f32 lateral = 0;    // signed distance from the centre line, + = right of travel
    u32 index = 0;      // internal segment index; pass it back as the hint next tick
    bool on_road = false;  // |lateral| <= half width
};

constexpr u32 TRACK_NO_HINT = ~0u;
// Nearest point of the centre line. With a hint (last tick's index) only the nearby part of the lap
// is searched, so at a crossing the car stays on the road it is driving on; without one (or if the
// car moved far away) the whole track is searched.
TrackPos track_locate(const TrackWorld& w, Vec3 p, u32 hint_index);

// World position on the centre line (y = 0), unit forward and right vectors at lap distance s.
// Loops wrap s; rally clamps to the extended road and continues straight beyond it.
void track_frame(const TrackWorld& w, f32 s, Vec3* pos, Vec3* forward, Vec3* right);

// Start grid: two by two, staggered, behind the line (slot 0 = pole, on the left of the road, 6 m
// behind; every next slot 8 m further back on the other side). Rally: single file on the centre,
// 12 m apart. pos is on the ground (y = 0); heading as described above.
void track_grid_slot(const TrackWorld& w, u32 slot, Vec3* pos, f32* heading);

inline f32 track_world_length(const TrackWorld& w) { return w.length; }
inline bool track_world_closed(const TrackWorld& w) { return w.closed; }
