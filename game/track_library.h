// Built-in circuits (data/tracks/world): loaded once at start-up.
#pragma once

#include "../engine/base/str.h"
#include "../engine/math/math.h"
#include "track/circuit_detail.h"
#include "track/track_doc.h"

struct TrackInfo {
    StrBuf id, name, country, group;
    i32 round = 0;            // position in the season, 0 when not part of one
    f32 length_m = 0;         // measured along the centre line
    f32 official_length_m = 0;
    f32 width_m = 13;
    bool anticlockwise = false;
    bool figure8 = false;
    Array<Vec2> points;       // centre line in metres (x east, y north), racing order, point 0 = start line
    Array<Vec2> pit;          // pit lane, may be empty
    Vec2 min, max;            // bounds of the points
    f32 longest_straight_m = 0;
    Array<f32> cum;           // distance along the line at each point (cum[count] = length)
};

struct TrackGroup {
    StrBuf id, name;
    Array<u32> tracks;        // indices into the library, in display order
};

void track_library_load();
u32 track_count();
const TrackInfo& track_get(u32 index);
i32 track_find(Str id);
u32 track_group_count();
const TrackGroup& track_group_get(u32 index);
Str track_attribution();

// Reads data/tracks/world/detail/<id>.json (terrain, land use, scenery). False if it is missing or
// broken (the circuit then gets generated land).
bool track_detail_load(const TrackInfo& t, CircuitDetail* out);

// Adds the circuit's banked corners from data/tracks/world/banking.json (track_banking.h) to a document
// built from it (doc->length_m = the layout's length). Returns how many.
u32 track_banking_apply(const TrackInfo& t, TrackDoc* doc);
// The circuit's own tunnels from data/tracks/world/tunnels.json (track_structures.h): replaces out with
// (from, to) metres along its layout line. Returns how many.
u32 track_tunnels_apply(const TrackInfo& t, Array<Vec2>* out);

// Position and unit direction at distance s along a closed track (wraps around).
void track_sample(const TrackInfo& t, f32 s, Vec2* pos, Vec2* dir);
