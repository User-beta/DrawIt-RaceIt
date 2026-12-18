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
// between the two roads, so barriers and kerbs are cut where they would lie on the other road.
// Rally stages are open: the road goes on for 30 m behind A and 60 m past B (a run-out) and a barrier
// closes both ends.
//
// Elevation (maps version): every centre-line point has a height (world Y). Real circuits take the
// heights of their detail file (track_h, Copernicus DEM); drawn and generated tracks follow rolling
// generated hills (TrackDoc::terrain = Hills, the default) or stay at 0 (Flat). The profile is smoothed
// (a vertical curve) and its gradient capped (20 % real, 12 % generated). No two parts cross flat: at
// every crossing of the line with itself one road goes over the other with at least
// TRACK_BRIDGE_CLEARANCE between the road surfaces (the later road, or the one the detail file marks as
// a bridge, goes up; the other goes down; on drawn and generated tracks no grade in the ramp zones
// exceeds TRACK_RAMP_GRADE). Each crossing is a bridge (default) or a tunnel (TrackDoc::crossings):
//   - Bridge: the upper leg crosses on an open deck (TrackPart::Deck) wherever its deck would come near
//     the lower leg's corridor: the run-off narrows to a barrier at the deck's edge, the land under the
//     deck stays at the lower level (it is not carved up to the upper road; the deck's footprint is cut
//     down to the lower road), with abutments at both ends and piers outside the lower corridor.
//   - Tunnel: the lower leg runs through a tunnel (TrackPart::Tunnel) under the upper leg's corridor:
//     walls just behind its barriers, a ceiling TRACK_TUNNEL_HEADROOM above the road, lights, portals;
//     the upper leg keeps its run-off on the ground on top.
// Real circuits also get their own bridges (the detail file's bridge spans, and wherever the track
// crosses over a road or railway: structures that are not tagged as tunnels) as decks, valley bridges
// reaching on while the land stays well below the road, and their own tunnels (TrackLand::tunnels) as
// tunnels. The structures' meshes are in track_structures.h; real roads, railways, paths and pit lanes
// that cross the circuit get overpasses and underpasses there too. Near a crossing the two legs ignore
// each other for the free space, so the upper road keeps its kerbs and barriers (railings) and the lower
// one its barriers through the underpass. Banking (track_banking.h): the road is a plane across, tilted
// about the centre line by the point's bank angle (corners: an automatic mild camber, or the document's
// / the real circuit's banked corners); kerbs lie on that plane, and the run-off strip slopes linearly
// from the kerb's outer edge to its outer edge height (edge_h: the banked kerb edge's height, or half-way
// to the other road where two strips meet). Terrain (terrain.h) carries on from there.
#pragma once

#include "../../engine/base/array.h"
#include "../vehicle/ground.h"
#include "terrain.h"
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
constexpr f32 TRACK_BRIDGE_CLEARANCE = 7.0f;  // road surface to road surface at a crossing (5.5 m headroom + deck)
constexpr f32 TRACK_RAMP_GRADE = 0.10f;  // drawn and generated tracks: steepest grade in a crossing's ramp zone
constexpr f32 TRACK_TUNNEL_HEADROOM = 5.5f;  // road to tunnel ceiling
constexpr f32 TRACK_DECK_T = 1.2f;       // bridge deck: road surface to the underside
constexpr f32 TRACK_DECK_RAIL = 0.6f;    // deck barrier this far beyond the kerb's outer edge
constexpr f32 TRACK_TUNNEL_SIDE = 1.0f;  // tunnel barrier this far beyond the kerb's outer edge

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
    f32 edge_h = 0;   // height (world Y) of the run-off at `outer`; the strip slopes to it from the kerb
};

struct TrackWallSeg {
    Vec2 a, b;    // track face (the collision line), track space
    Vec2 a2, b2;  // back face, TRACK_WALL_T further out
    u8 cap_a = 0, cap_b = 0;  // a barrier run starts at a / ends at b (the mesh closes the box there)
    u8 pad[2] = {0, 0};       // no uninitialised bytes (worlds are compared bit for bit)
    f32 ya = 0, yb = 0;       // height of the barrier's foot at a and b (world Y)
};

// Where a point of the line is (TrackWorld::part).
enum class TrackPart : u8 { Ground = 0, Deck = 1, Tunnel = 2 };
enum class TrackCrossStyle : u8 { Bridge = 0, Tunnel = 1 };

// A place where the line crosses itself: one leg goes over the other.
struct TrackLevelCrossing {
    Vec2 pos;                 // track space
    f32 s_over = 0, s_under = 0;  // lap distances of the upper and the lower road
    f32 h_over = 0, h_under = 0;  // road heights there
    f32 reach = 0;            // the ramps reach this far along each leg (metres)
    TrackCrossStyle style = TrackCrossStyle::Bridge;
    u8 pad[3] = {0, 0, 0};
};

// A run of points on a bridge deck or in a tunnel.
struct TrackSpan {
    TrackPart part = TrackPart::Deck;
    u8 own = 0;              // 1 = the circuit's own bridge / tunnel (real data), 0 = at a crossing
    u16 level = 0;           // 1 + index into TrackWorld::levels (crossings), else 0
    u32 first = 0, count = 0;  // points first .. first + count - 1 (wrapping on loops)
    f32 floor = 0;           // crossings' decks: the lower road's level (the land under the deck is cut to it)
};

// Something that crosses a real circuit on another level (track_structures.h): a road, path,
// railway or pit lane on a bridge over the track (Overpass) or in an underpass below it (Underpass).
enum class TrackStructKind : u8 { Overpass, Underpass };
enum class TrackStructWhat : u8 { Road, Path, Railway, PitLane };

// One point of a structure's centre line (about every 2 m), from the start of one ramp to the end of
// the other.
struct TrackStructPoint {
    Vec2 p;                // track space
    f32 h = 0;             // its surface (deck top or underpass floor), world Y
    f32 ground[2] = {0, 0};  // the land's own height beside it, at the walls (left, right of its direction)
    u8 level = 0;          // 1 = the level part over / under the track's corridor (between abutments)
    u8 pad[3] = {0, 0, 0};
};

struct TrackStructure {
    TrackStructKind kind = TrackStructKind::Overpass;
    TrackStructWhat what = TrackStructWhat::Road;
    u8 open = 0;           // underpass under a bridge of the track (open to the sky beside the deck)
    u8 pad = 0;
    f32 half_w = 3;        // half width of its carriageway / path / track bed
    f32 s = 0;             // lap distance where it crosses the centre line (the first one)
    Vec2 pos;              // and that point (track space)
    f32 track_h = 0;       // road height of the track there
    u32 first = 0, count = 0;  // its points in TrackWorld::struct_pts
};

// What the crossing search found (track_structures.cpp).
struct TrackStructStats {
    u32 intersections = 0;  // places where a candidate line crosses the centre line
    u32 structures = 0;     // structures made (one may cover several intersections)
    u32 covered = 0;        // intersections inside a structure's level part
    u32 met = 0;            // lines that end at the corridor (junctions, gates, street crossings)
    u32 along = 0;          // lines running along the track, or crossing at a shallow angle
    u32 deep = 0;           // tunnels whose portals are far from the track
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
    Array<f32> height;     // road height (world Y) per point, on the centre line
    Array<f32> bank;       // bank angle per point, radians, + = right of travel higher (track_banking.h)
    Array<u16> level_zone; // per point: 1 + index into levels where a crossing's ramps are, else 0
    Array<u8> level_leg;   // per point in a zone: 1 = the upper road, 2 = the lower road
    Array<TrackLevelCrossing> levels;
    Array<u8> part;        // per point: TrackPart (ground, bridge deck, tunnel)
    Array<TrackSpan> spans;
    Array<TrackSide> side[2];  // [0] = left, [1] = right of travel
    Array<TrackWallSeg> walls;

    TrackGrid vgrid;       // centre-line vertices
    TrackGrid wgrid;       // wall segments
    Vec2 min, max;         // bounds of everything (track space)
    f32 reach = 0;         // farthest run-off from the centre line
    TrackTerrain terrain;  // the land around the track (terrain.h)
    Array<TrackStructure> structures;      // real roads, railways, paths and pit lanes crossing it
    Array<TrackStructPoint> struct_pts;
    TrackStructStats struct_stats;

    u32 segment_count() const { return closed ? pts.count : (pts.count ? pts.count - 1 : 0); }
};

// Builds the world. Needs a valid shape built from this document. Deterministic. land: the real
// circuit's detail (elevation, land use); null for drawn tracks (doc.terrain picks hills or flat).
bool track_world_build(const TrackDoc& doc, const TrackShape& shape, TrackWorld* out, const TrackLand* land = nullptr);

// Height of the banked road plane above (or below) the centre line at distance d on one side of point
// i; the plane runs on under the kerb, so d is clamped to the kerb's outer edge.
inline f32 track_bank_rise(const TrackWorld& w, u32 i, int side, f32 d) {
    if (i >= w.bank.count || w.bank[i] == 0.0f) return 0.0f;
    f32 e = Min(d, w.half_width + TRACK_KERB_W);
    return (side ? e : -e) * tanf(w.bank[i]);
}
// Bank angle (radians, + = right higher) at lap distance s, linear between points.
f32 track_bank_at(const TrackWorld& w, f32 s);
// Height of one side's ground at distance d from the centre-line point i: the banked road (and the
// kerb's foot) up to the kerb's outer edge, then the run-off sloping to edge_h at outer, edge_h beyond.
f32 track_side_height(const TrackWorld& w, u32 i, int side, f32 d);
// Road height at lap distance s (loops wrap; rally clamps to the extended road).
f32 track_height_at(const TrackWorld& w, f32 s);

// The ground interface for the physics (game/vehicle/ground.h). The world must outlive it.
// sample: surface, height and normal at world XZ. On the road, kerbs and run-off it is the road's
// cross-section at its height; everywhere else the terrain (always true). Where roads lie above each
// other (a crossing), p.y picks the layer: the highest road surface at most 1.5 m above p.y (cars pass
// their centre of mass, cameras their eye). wall: deepest barrier contact of a circle whose height
// p.y is within the barrier's height range (barriers of the other layer at a crossing are ignored).
Ground track_world_ground(TrackWorld* world);
bool track_world_sample(const TrackWorld& w, Vec3 p, GroundHit* out);
bool track_world_wall(const TrackWorld& w, Vec3 p, f32 radius, WallHit* out);
// Ceiling (world Y) over p when p is inside one of the track's tunnels (or within `beyond` metres past
// a portal), else false. Cameras stay under it.
bool track_world_ceiling(const TrackWorld& w, Vec3 p, f32 beyond, f32* ceiling);
inline bool track_in_tunnel(const TrackWorld& w, u32 i) {
    return i < w.part.count && w.part[i] == (u8)TrackPart::Tunnel;
}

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

// World position on the centre line (y = road height), unit forward and right vectors at lap distance s
// (forward stays horizontal).
// Loops wrap s; rally clamps to the extended road and continues straight beyond it.
void track_frame(const TrackWorld& w, f32 s, Vec3* pos, Vec3* forward, Vec3* right);

// Start grid: two by two, staggered, behind the line (slot 0 = pole, on the left of the road, 6 m
// behind; every next slot 8 m further back on the other side). Rally: single file on the centre,
// 12 m apart. pos is on the road (y = road height); heading as described above.
void track_grid_slot(const TrackWorld& w, u32 slot, Vec3* pos, f32* heading);

// Trackside TV camera spots (the drive screen's TV camera; the scenery keeps their view of the road
// clear): every `spacing` metres along the lap, on alternating sides (side +1 = right of travel), just
// behind the barrier, 4.5 m up (never inside a bank).
struct TrackTvSpot {
    Vec3 pos;
    f32 s = 0, side = 1;
};
f32 track_tv_spacing(const TrackWorld& w);
void track_tv_spots(const TrackWorld& w, Array<TrackTvSpot>* out);

inline f32 track_world_length(const TrackWorld& w) { return w.length; }
inline bool track_world_closed(const TrackWorld& w) { return w.closed; }
