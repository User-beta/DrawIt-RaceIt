// Scenery: everything around the road that the car never touches (maps version). Built once when a
// track opens, from the circuit's detail file (real circuits) or from our own procedural kit (drawn and
// generated tracks), then turned into meshes chunk by chunk (scenery_mesh.cpp) as the camera needs them
// (game/track/scenery_view.*).
//
//   Real circuits (detail file, OpenStreetMap):
//     - buildings: extruded footprints with their height (estimated when missing), flat or pitched
//       roofs, wall look by kind (houses, flats, offices, industrial, sheds) and region (brick in the
//       north, render and terracotta around the Mediterranean, sand in the desert);
//     - grandstands: tiered seating rising away from the track, a back wall and a cantilever roof;
//     - pit buildings (garages with doors facing the pit lane), the pit lane surface and its pit wall;
//     - roads, paths, dirt tracks and railways (ballast, sleepers, rails) draped on the terrain; bridges
//       (bridge tags) rise over what is under them on a deck with parapets and piers, with ramps on the
//       ways that lead to them; tunnels are not drawn (they are under the ground);
//     - barriers of the map near the track (walls, fences, hedges, guard rails) outside the track's
//       own corridor;
//     - trees: woods filled from the land-use raster (needle / broad leaves, palms in hot climates),
//       tree rows and single trees, sparse trees in parks, gardens and on grass; bushes in scrub.
//   Every track: a start gantry with lights over the line (rally: over the start), marshal posts behind
//   the barriers of circuits, catch fences on the barriers in front of the stands and along the start
//   straight. Drawn and generated tracks (and real circuits whose map has none) get our own kit: a pit
//   building with garages and an apron along the start straight, grandstands across from it and on
//   the outside of the biggest corners, and trees from the generated land.
//
// Nothing is placed inside the track's corridor (road, kerbs, run-off and barriers: the mask below),
// on the real roads and structures that cross it (track_structures.h), or across another piece of
// scenery: no two parts cross flat (user rule, 2026-12-12). Real ways tagged as bridges pass over what
// is under them, tunnels under it.
//
// Positions are track space (x east, y north) unless noted; heights are world Y. Deterministic: the same
// world and detail always give the same scenery.
#pragma once

#include "../../engine/gfx/mesh_data.h"
#include "track_world.h"

// Graphics setting "Scenery": how many trees and how far things are drawn.
enum class SceneryDensity : u8 { High = 0, Medium = 1, Low = 2 };

constexpr f32 SCENERY_CHUNK = 256.0f;   // scenery chunk size (metres)
constexpr f32 SCENERY_MASK_CELL = 2.0f; // blocked-mask cell size (at least; larger maps use larger cells)

// Bits of Scenery::mask.
enum : u8 {
    SCENERY_CORRIDOR = 1,   // the track's corridor (plus 1 m)
    SCENERY_STRUCTURE = 2,  // an overpass, underpass or the track's own bridge abutments
    SCENERY_WAY = 4,        // a road, path or railway surface
    SCENERY_BUILT = 8,      // a building, stand or pit apron
    SCENERY_ANY = 15,       // any of the above (bits 4-5 hold the woods' leaf type: 1 needle, 2 broad, 3 mixed)
    SCENERY_TV_VIEW = 64,   // a trackside TV camera's view of the road: no trees
};

// Pine: a tall bare trunk under a broad, flattish crown (Scots, maritime, Aleppo and stone pines);
// Conifer: the spruce and fir cone.
enum class TreeKind : u8 { Broadleaf, Conifer, Palm, Bush, Pine, Count };

struct SceneryTree {
    Vec3 pos;               // world, foot of the trunk
    f32 yaw = 0;
    f32 width = 1, height = 1;  // crown width, total height (metres)
    u32 color = 0xFFFFFFFFu;    // foliage tint (sRGB, multiplied with the mesh's green)
    TreeKind kind = TreeKind::Broadleaf;
    u8 rank = 0;            // kept at a density when rank < the density's share (0..255)
    u8 pad[2] = {0, 0};
};

// Church: plain rendered walls, a steep roof and a square tower with a spire at one end (tower_c,
// tower). Tower: a round stone keep with battlements (castles such as Nurburg's).
enum class BuildingStyle : u8 { House, Apartment, Office, Industrial, Garage, Shed, Canopy, Church, Tower };

struct SceneryBuilding {
    u32 first = 0, count = 0;  // footprint in Scenery::pts (counter-clockwise in track space)
    f32 base = 0;           // world Y of the foot (a little under the lowest ground)
    f32 eave = 0;           // world Y of the wall tops
    f32 ridge = 0;          // pitched roof: rise above the eaves (0 = flat roof)
    Vec2 ridge_dir;         // pitched roof: unit direction of the ridge
    BuildingStyle style = BuildingStyle::Apartment;
    u8 pad[3] = {0, 0, 0};
    u32 wall = 0xFFFFFFFFu, roof = 0xFFFFFFFFu;  // sRGB tints
    f32 bay = 3.5f;         // facade: width of one window bay
    f32 floor_h = 3.2f;     // facade: one floor
    i32 door_edge = -1;     // garages: doors on footprint edge door_edge .. door_edge + 1
    Vec2 center;
    f32 radius = 0;
    Vec2 tower_c;           // church: centre of the tower
    f32 tower = 0;          // church: side of the tower (0 = none)
};

struct SceneryStand {
    Vec2 f0, f1;            // front edge (the track side), track space
    Vec2 back;              // unit, away from the track
    f32 depth = 10;
    f32 base = 0;           // world Y of the floor
    f32 top = 8;            // height of the top row above the floor
    bool roof = true;
    u8 pad[3] = {0, 0, 0};
    u32 seat[2] = {0xFFFFFFFFu, 0xFFFFFFFFu};
};

enum class SceneryLineKind : u8 {
    Road, Path, Dirt, Rail, PitLane,          // surfaces (draped, or lifted on a bridge / ramp)
    Wall, Fence, WoodFence, Hedge, GuardRail, // barriers of the map
    PitWall, CatchFence,                      // pit wall; catch fence on the track's barriers
    Count
};

// A piece of a line (at most ~64 m), assigned to the chunk of its middle. Points are shared with the
// next piece of the same line (it starts where this one ends).
struct SceneryLine {
    u32 first = 0, count = 0;  // points in Scenery::line_pts / line_y / line_lift
    SceneryLineKind kind = SceneryLineKind::Road;
    u8 major = 0;           // roads: 1 = main road (drawn a little above minor ones)
    u8 bridge = 0;          // 1 = a bridge deck (lifted points stand on piers; else on walls)
    u8 pad = 0;
    f32 half_w = 3;         // surfaces: half width; barriers: half thickness
    f32 height = 1;         // barriers: height
    u32 color = 0xFFFFFFFFu;
};

enum class PropKind : u8 { Gantry, MarshalPost };

struct SceneryProp {
    PropKind kind = PropKind::Gantry;
    u8 pad[3] = {0, 0, 0};
    Vec3 pos;               // world: gantry = road centre at the line; marshal post = its foot
    Vec3 right;             // world unit vector: gantry = across the road; post = away from the track
    f32 span_l = 8, span_r = 8;  // gantry: post distances left / right of pos
};

struct SceneryChunk {
    Array<u32> buildings, stands, lines, props, trees;  // indices into Scenery's arrays
};

struct Scenery {
    const TrackWorld* world = nullptr;
    bool real = false;      // built from a detail file
    u32 seed = 0;

    // Chunks over the terrain's main area.
    Vec2 origin;
    i32 cw = 0, ch = 0;
    Array<SceneryChunk> chunks;

    // Blocked mask (bits above).
    Vec2 mask_origin;
    f32 mask_cell = SCENERY_MASK_CELL;
    i32 mask_w = 0, mask_h = 0;
    Array<u8> mask;
    // Coarse blocked mask over the rest of the area (wide surroundings only; scenery_mask_at reads the
    // fine one first).
    Vec2 cmask_origin;
    f32 cmask_cell = 8;
    i32 cmask_w = 0, cmask_h = 0;
    Array<u8> cmask;

    Array<Vec2> pts;                  // building footprints
    Array<SceneryBuilding> buildings;
    Array<SceneryStand> stands;
    Array<Vec2> line_pts;
    Array<f32> line_y;                // surface (or barrier foot) height per line point, world Y
    Array<f32> line_lift;             // how far above the terrain (bridges and their ramps), metres
    Array<SceneryLine> lines;
    Array<SceneryProp> props;
    Array<SceneryTree> trees;         // rows, single trees and the kit's trees (woods: per chunk)
    Array<Vec2> keeps;                // castle keeps (the woods around them stay low: the keep shows)

    // Climate and look.
    f32 conifer_share = 0.25f;        // of the trees in woods without a leaf tag
    f32 palm_share = 0.0f;            // of the trees outside woods
    f32 wood_height = 1.0f;           // size of the woods' trees (landscape preset)
    f32 wood_width = 1.0f;
    bool clumped = false;             // trees on open land stand in copses (landscape preset)
    u32 wood_leaf_seed = 0;
    // Landscape file (landscape.h): its tree species (empty: the built-in kinds), how many trees, their
    // size and the leaves' colour (a factor on every tree's tint; 1 = as built in).
    Array<LandscapeSpecies> species;
    f32 tree_density = 1.0f;
    f32 tree_height = 1.0f;
    Vec3 crown_tint = Vec3(1, 1, 1);

    // Statistics (tests, log).
    u32 dropped_buildings = 0;        // footprints that reached into the corridor or a structure
};

// Radius of the curtain wall around a castle keep (BuildingStyle::Tower).
inline f32 scenery_keep_wall_radius(const SceneryBuilding& b) { return b.radius * 3.2f > 22.0f ? b.radius * 3.2f : 22.0f; }

// Builds the scenery for a world (detail: the circuit's detail file, or null for drawn tracks).
void scenery_build(const TrackWorld& w, const CircuitDetail* detail, Scenery* out);

// Blocked-mask bits at a point (0 outside the mask).
u8 scenery_mask_at(const Scenery& s, Vec2 q);
// Chunk of a point (clamped to the grid), and a chunk's square.
void scenery_chunk_of(const Scenery& s, Vec2 q, i32* cx, i32* cy);
void scenery_chunk_rect(const Scenery& s, i32 cx, i32 cy, Vec2* mn, Vec2* mx);

// Woods and scattered trees of a chunk (generated on demand from the land-use raster; deterministic),
// plus the chunk's fixed trees (rows, single trees). Density thins them by rank.
void scenery_chunk_trees(const Scenery& s, i32 cx, i32 cy, SceneryDensity d, Array<SceneryTree>* out);

// Meshes of a chunk: major (buildings, stands, bridges, gantry: drawn far), minor (barriers, fences,
// rails, posts: drawn near), draped (surfaces on the terrain: drawn with a depth pull).
void scenery_chunk_mesh(const Scenery& s, i32 cx, i32 cy, MeshData* major, MeshData* minor, MeshData* draped);

// Skyline of a chunk: its tall buildings (SCENERY_SKYLINE_H and up) alone, drawn beyond the major meshes'
// range (city towers on the horizon). False when the chunk has none.
constexpr f32 SCENERY_SKYLINE_H = 40.0f;
bool scenery_chunk_has_skyline(const Scenery& s, i32 cx, i32 cy);
void scenery_chunk_skyline(const Scenery& s, i32 cx, i32 cy, MeshData* out);

// Tree meshes of unit size (height 1, crown width 1), foot at the origin: lod 0 near, 1 far.
void scenery_tree_mesh(TreeKind kind, int lod, MeshData* out);
