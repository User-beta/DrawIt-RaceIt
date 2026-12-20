// Real-circuit detail (data/tracks/world/detail/<id>.json, format: docs/CIRCUIT-DETAIL-FORMAT.md):
// elevation, the circuit's own features and its surroundings, decoded into flat arrays. Portable (no
// file access): the game reads the file and passes the text to circuit_detail_parse().
//
// Coordinates stay in the detail file's frame (metres, x east, y north: the same frame as the
// circuit's layout file). The driven track is the layout's line rebuilt by the track pipeline, which
// scales it a little about a pivot so its length matches; circuit_detail_to_track() applies the same
// transform so that everything lines up with the road (use the shape's pivot and scale).
#pragma once

#include "../../engine/base/array.h"
#include "../../engine/base/str.h"
#include "../../engine/math/math.h"
#include "landscape.h"

enum class DetailLayer : u8 {
    Building, Grandstand, Parking, Road, Railway, WaterArea, WaterLine, Coast, TreeArea, TreeRow, Landuse,
    PitLane, PitBuilding, Kerb, Runoff, Barrier, Count
};

// Land classes of the wide surroundings' raster ("wide.land" in the file).
enum class DetailLand : u8 {
    Unknown, Grass, Meadow, Farmland, Residential, Industrial, Paved, Scrub, Water, Rock, Sand,
    ForestNeedle, ForestBroad, ForestMixed, ForestUnknown, Count
};

struct DetailRing {
    u32 first = 0, count = 0;  // points in CircuitDetail::pts
};

// One polygon or line. Rings of a polygon are not closed (the last point joins the first).
struct DetailShape {
    DetailLayer layer = DetailLayer::Landuse;
    bool area = false;      // polygon (true) or open line
    u8 bridge = 0, tunnel = 0;
    i8 level = 0;           // OpenStreetMap layer tag
    u16 type = 0;           // "t" (index into CircuitDetail::types; 0 = none)
    u16 sub = 0;            // "surface" (run-off, paths, parking), "leaf" (woods) or "roof" (buildings: the
                            // roof shape), same table
    f32 h = 0;              // height in metres (buildings, grandstands, barriers, pit buildings), 0 = unknown
    f32 w = 0;              // width in metres (roads, water lines), 0 = unknown
    u16 lanes = 0;
    u16 hole_count = 0;
    u32 first = 0, count = 0;  // outer ring / line points in CircuitDetail::pts
    u32 hole_first = 0;        // holes: rings hole_first .. hole_first + hole_count - 1
};

struct DetailSpan {
    f32 s0 = 0, s1 = 0;     // along the layout's line from the start line (s1 may pass the lap length)
    u16 type = 0;           // bridge, tunnel, covered
};

struct DetailCrossing {
    f32 s = 0;
    Vec2 pos;
    bool over = false;      // passes over the track (false: under it)
    u16 what = 0;           // road, railway, water, pit, bridge
    u16 type = 0;
};

struct CircuitDetail {
    bool valid = false;
    StrBuf id, name, attribution;
    Vec2 area_min, area_max;  // the rectangle covered
    f64 lat = 0, lon = 0;     // the frame's origin (degrees): climate and building style of the scenery

    // Elevation (metres relative to the start line).
    f32 start_line_m = 0;     // height of the start line above sea level (the EGM2008 geoid)
    f32 sea_level_m = 0;      // the sea's own level on that datum ("sea_level_m": the Caspian is at -28 m)
    bool has_grid = false;
    Vec2 grid_origin;         // south-west sample
    f32 grid_step = 30;
    i32 cols = 0, rows = 0;
    Array<f32> grid_h;        // cols * rows, row by row from the south, west to east
    f32 grid_min = 0, grid_max = 0;
    Array<f32> track_h;       // height of every point of the layout file's line (same count and order)
    Array<f32> pit_h;

    Array<DetailSpan> track_bridges;
    Array<DetailCrossing> crossings;

    Array<StrBuf> types;      // types[0] = "" (none)
    Array<Vec2> pts;
    Array<DetailRing> rings;  // holes of polygons
    Array<DetailShape> shapes;
    Array<Vec2> tree_points;  // single trees

    // Wide surroundings (optional "wide" section, e.g. the Nordschleife: 7 km around the track). Its
    // buildings, roads and railways are appended to shapes (buildings as 4-point footprints).
    bool has_wide = false;
    Vec2 wide_min, wide_max;  // the rectangle covered
    Vec2 wide_grid_origin;    // south-west sample of the coarse height grid (canopy already removed)
    f32 wide_grid_step = 60;
    i32 wide_cols = 0, wide_rows = 0;
    Array<f32> wide_h;        // metres relative to the start line, row by row from the south
    Vec2 wide_land_origin;    // south-west corner of the land raster
    f32 wide_land_cell = 25;
    i32 wide_land_w = 0, wide_land_h = 0;
    Array<u8> wide_land;      // DetailLand per cell, row by row from the south
    u32 wide_buildings = 0, wide_roads = 0;  // how many of the shapes came from the wide section

    // The regional look (data/tracks/world/landscape/<id>.json, a separate file: track_detail_load reads
    // it; circuit_detail_parse leaves it empty).
    Landscape landscape;
};

// Decodes the file text. False (with a message) when it is not a detail file of a known version.
bool circuit_detail_parse(Str text, CircuitDetail* out, StrBuf* error);

Str circuit_detail_type(const CircuitDetail& d, u16 type);
// Index of a type string (0 when the file has no such value): compare shapes against it cheaply.
u16 circuit_detail_find_type(const CircuitDetail& d, Str type);
// Height of the grid at a point of the detail frame (bilinear, clamped at the edges); 0 without a grid.
f32 circuit_detail_grid_height(const CircuitDetail& d, Vec2 p);

// Land class of the wide raster at a detail-frame point (Unknown outside it or without one).
DetailLand circuit_detail_wide_land(const CircuitDetail& d, Vec2 p);

// Detail frame -> track space of a shape built from the circuit's layout (see track_doc.h).
inline Vec2 circuit_detail_to_track(Vec2 p, Vec2 pivot, f32 scale) { return pivot + (p - pivot) * scale; }
inline Vec2 circuit_track_to_detail(Vec2 q, Vec2 pivot, f32 scale) {
    return scale != 0.0f ? pivot + (q - pivot) / scale : q;
}
