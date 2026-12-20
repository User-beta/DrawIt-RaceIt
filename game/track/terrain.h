// Terrain: the ground around a track, one height function shared by the physics (Ground queries in
// track_world.cpp) and the terrain meshes (terrain_mesh.*), so what you see is what the car drives on.
//
//   height(q) = lerp(base(q), carve(q), carve_weight(q))
//
// base: the land without the track.
//   - Real circuits: the circuit's Copernicus height grid (detail file, 30 m) through a smooth bicubic
//     filter; beyond the data area it fades over ~900 m into generated hills that start from the
//     heights at the edge (sea stays at sea level).
//   - Drawn and generated tracks: rolling hills from seeded value noise (TrackDoc::terrain = Hills), or a
//     flat plane at 0 (Flat).
//   - Every map: a far ring of hills and mountains rises beyond the main area (amplitude matched to the
//     landscape: the real relief, or modest hills for drawn tracks); fog ties it to the sky.
// carve: the track's own ground. Every 4 m sample near the road stores the height the terrain must have
//   there (just under the road, kerbs and run-off strips, then meeting their outer edge) and a weight
//   that is 1 up to 6 m past the run-off and fades over 16-100 m (longer where the road is far above or
//   below the land, so banks stay gentle). Inside a run-off strip the lowest strip wins (under a bridge
//   the lower road keeps its ground; the upper road rests on an embankment with an underpass). Underpasses
//   of real roads and railways cut trenches into it (terrain_apply_cuts).
// Land use (meshes only): a raster of classes from the detail file (land use, woods, water, car parks,
// run-off, roads, railways, building footprints) or from noise for drawn tracks. Cells the map leaves
// untagged take the class of a coarse 25 m raster over the whole main area: the wide surroundings'
// classes where the file has them, else the circuit's landscape preset (TerrainLandscape: the Eifel's
// forested hills, temperate meadows and fields, Mediterranean scrub, desert sand, tropical green), so
// untagged land is never bare grass.
// Wide surroundings (detail files with a "wide" section, the Nordschleife): a coarse height grid out to
// ~7 km takes over from the 30 m grid near its edge, and the main area grows to cover it.
//
// Positions are track space (metres, x east, y north); heights are world Y. Deterministic.
#pragma once

#include "../../engine/base/array.h"
#include "../../engine/math/math.h"
#include "circuit_detail.h"

enum class TerrainStyle : u8 { Hills = 0, Flat = 1 };

enum class TerrainMode : u8 { Flat, Hills, Real };

// What untagged land looks like around a real circuit (terrain_landscape_for).
enum class TerrainLandscape : u8 {
    Temperate,      // meadows and fields, a few woods away from the track
    ForestHills,    // the Eifel and the Ardennes: woods on the slopes and hills, meadows in between
    Mediterranean,  // dry grass and scrub, some pines
    Desert,         // sand and a little scrub
    Tropical,       // lush grass and woods
    Urban,          // houses, yards and works with some grass between (landscape files: "untagged": "urban")
};

// Land-use classes for texturing (terrain_mesh.cpp maps them to textures and tints).
enum class TerrainLand : u8 {
    Grass, Meadow, Farmland, Residential, Industrial, Paved, Sand, Forest, Scrub, Water, Rock, Gravel, Count
};

constexpr f32 TERRAIN_CARVE_CELL = 4.0f;     // carve sample spacing
constexpr i32 TERRAIN_CARVE_TILE = 64;       // samples per carve tile side
constexpr f32 TERRAIN_UNDER_ROAD = 0.06f;    // the terrain stays this far under road and run-off

struct TrackTerrain {
    TerrainMode mode = TerrainMode::Flat;
    u32 seed = 0;
    f32 hill_amp = 0;       // rolling hills (generated tracks; real: beyond the data area)
    f32 hill_scale = 700;   // their main wavelength, metres
    f32 far_amp = 0;        // the background ring's height
    Vec2 center;            // centre of the main area (track space)
    f32 far_from = 0;       // the far ring starts this far from the centre ...
    f32 far_to = 0;         // ... and reaches its full height here
    Vec2 area_min, area_max;  // main area (track space): terrain meshes in chunks; the far ring beyond

    // Real grid, in the detail file's frame (circuit_track_to_detail with pivot and scale).
    Vec2 pivot;
    f32 scale = 1;
    Vec2 grid_origin;
    f32 grid_step = 30;
    i32 cols = 0, rows = 0;
    Array<f32> grid_h;
    Vec2 data_min, data_max;  // detail frame
    f32 edge_h = 0;           // mean height along the data area's edge
    f32 relief = 0;           // grid max - min
    bool has_sea = false;
    f32 sea_h = 0;            // sea level relative to the start line (when has_sea)

    // Carve samples, in tiles of TERRAIN_CARVE_TILE^2; tile_index = -1 where nothing is carved.
    Vec2 carve_origin;
    i32 tiles_w = 0, tiles_h = 0;
    Array<i32> tile_index;
    Array<f32> carve;         // per sample: target height, weight

    // Land use raster (meshes only).
    Vec2 land_origin;         // detail frame for real circuits (see circuit_detail_to_track), else track space
    f32 land_cell = 6;
    i32 land_w = 0, land_h = 0;
    Array<u8> land;           // TerrainLand per cell (TerrainLand::Count = untagged: see coarse_land)

    // Real circuits: the landscape preset and the coarse land raster over the whole main area (detail
    // frame): wide-surroundings classes where known, else the preset's default. Leaf: 0 none, 1 needle,
    // 2 broad, 3 mixed (woods only).
    TerrainLandscape landscape = TerrainLandscape::Temperate;
    // Landscape file (landscape.h): ground colours as tints of the textures (sRGB 0..1, bit per
    // TerrainLand in ground_set; terrain_set_ground_colors) and the share of needle trees in the woods
    // (< 0: the preset's).
    u32 ground_set = 0;
    Vec3 ground_tint[(int)TerrainLand::Count];
    f32 ground_dirt[(int)TerrainLand::Count] = {};    // dirt and gravel texture weights that reach the colour
    f32 ground_gravel[(int)TerrainLand::Count] = {};  // (with ground_set)
    f32 needle_share = -1;
    LandscapeVerge verge = LandscapeVerge::Default;  // the track's verges (landscape file)
    Vec2 coarse_origin;
    f32 coarse_cell = 25;
    i32 coarse_w = 0, coarse_h = 0;
    Array<u8> coarse_land, coarse_leaf;

    // Wide surroundings' height grid (detail frame; canopy removed), when the file has one.
    Vec2 wide_origin;
    f32 wide_step = 60;
    i32 wide_cols = 0, wide_rows = 0;
    Array<f32> wide_h;
    Vec2 wide_min, wide_max;  // detail frame
};

// Base height (no carve) and full height at track-space point q.
f32 terrain_base_height(const TrackTerrain& t, Vec2 q);
f32 terrain_height(const TrackTerrain& t, Vec2 q);
// Carve weight at q (0 = untouched land, 1 = the track's own ground).
f32 terrain_carve_weight(const TrackTerrain& t, Vec2 q);
// World-space unit normal at q from central differences over +-step metres.
Vec3 terrain_normal(const TrackTerrain& t, Vec2 q, f32 step = 1.0f);
// Land class at q (raster, or noise outside it / for drawn tracks).
TerrainLand terrain_land(const TrackTerrain& t, Vec2 q);
// Leaf type of the woods at q: 0 unknown, 1 needle, 2 broad, 3 mixed (from the wide surroundings or the
// landscape preset; drawn tracks: 0).
u8 terrain_leaf(const TrackTerrain& t, Vec2 q);
// The landscape preset of a real circuit (its id first: the Nordschleife and the Nurburgring GP circuit
// are Eifel forest, Francorchamps the Ardennes; else from the latitude and longitude).
TerrainLandscape terrain_landscape_for(const CircuitDetail* d);
// The circuit's landscape file over the preset: what untagged land is, the ground colours and the woods'
// needle share (terrain_setup_base calls it for real circuits).
void terrain_apply_landscape(TrackTerrain* t, const Landscape& l);
// Ground colours of a landscape file -> texture tints (terrain_mesh.cpp: it knows the textures' mix).
void terrain_set_ground_colors(TrackTerrain* t, const Landscape& l);
// The average colour a land class shows (sRGB 0..1: its textures times its tint) under the terrain's
// landscape; what a landscape file's "ground" colours describe.
Vec3 terrain_ground_color(const TrackTerrain& t, TerrainLand c);

// Value noise in 0..1 (seeded, deterministic) and fractal sums; shared with scenery placement.
f32 terrain_noise(u32 seed, Vec2 p);
f32 terrain_fbm(u32 seed, Vec2 p, u32 octaves);

// ---- Building (track_world_build calls these; see track_world.cpp)

// Inputs for a real circuit: its detail file and the layout's distances (track_h belongs to the layout
// file's points, which the track pipeline thins and rescales).
struct TrackLand {
    const CircuitDetail* detail = nullptr;
    Vec2 pivot;               // shape.pivot / shape.scale of the shape built from the layout
    f32 scale = 1;
    const f32* layout_cum = nullptr;  // layout_count + 1 distances (cum[count] = layout length)
    u32 layout_count = 0;
    // The circuit's own tunnels: (from, to) metres along the layout's line (data/tracks/world/tunnels.json,
    // track_tunnels_from_json in track_structures.h).
    const Vec2* tunnels = nullptr;
    u32 tunnel_count = 0;
};

struct TrackWorld;
// Base terrain from the land (real) or the document's style (seed for hills). bounds: track bounds.
void terrain_setup_base(TrackTerrain* t, TerrainMode mode, u32 seed, Vec2 bmin, Vec2 bmax, const TrackLand* land);
// Carve samples and land use (land_use false: keep the land-use rasters of an earlier call); needs the
// world's heights, sides and parts (bridge decks do not raise the land under them).
void terrain_build_track(TrackWorld* w, const TrackLand* land, bool land_use = true);

// A trench for an underpass's ramps (track_structures.cpp): carve samples within `half` metres of the
// segment a-b are lowered to at most lerp(ha, hb, t) (t: the projection on a-b) with full weight.
// Samples where keep(user, q) is true are left alone (the track's own ground). Tiles are added where
// the carve had none; samples outside the carve area are skipped.
struct TerrainCut {
    Vec2 a, b;
    f32 ha = 0, hb = 0;
    f32 half = 0;
    bool square = false;  // flat ends at a and b (bridge decks), else round
};
void terrain_apply_cuts(TrackTerrain* t, const TerrainCut* cuts, u32 count, bool (*keep)(void* user, Vec2 q), void* user);
