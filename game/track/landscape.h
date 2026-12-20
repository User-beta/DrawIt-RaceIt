// The regional look of a real circuit (data/tracks/world/landscape/<id>.json, format:
// docs/CIRCUIT-DETAIL-FORMAT.md, "Landscape files"): ground colours, what untagged land is, the tree
// species, the far woods' colour, building colours and roofs, haze, water and sky. Every key is
// optional: what a file leaves out keeps the built-in look (the landscape preset of terrain.h and the
// climate region of scenery.cpp). Portable (no file access): the game reads the file and passes the text
// to landscape_parse() (track_detail_load puts the result in CircuitDetail::landscape).
//
// Colours are sRGB 0..1 here (0..255 in the file).
#pragma once

#include "../../engine/base/array.h"
#include "../../engine/base/str.h"
#include "../../engine/math/math.h"

// Ground classes a landscape file can colour ("ground" keys).
enum class LandscapeGround : u8 { Grass, Meadow, Field, ForestFloor, Scrub, Sand, Rock, Urban, Count };

// What untagged land is ("ground.untagged"): Default keeps the circuit's landscape preset.
enum class LandscapeUntagged : u8 { Default, Grass, Meadow, Forest, Scrub, Sand, Urban };

// What the track's own verges and grass run-off look like ("ground.verge"): Default = the file's grass
// (ground.grass) where it has one, else the plain lawn. Sand for desert circuits, Paved (concrete and
// asphalt) for street circuits, Gravel for stony run-off.
enum class LandscapeVerge : u8 { Default, Grass, Sand, Paved, Gravel };

// Tree species of the file ("trees.species[].kind"). The scenery draws each with the closest of its
// tree meshes, sized and tinted like the species (scenery.cpp).
enum class TreeSpecies : u8 {
    Spruce, Fir, Pine, Beech, Oak, Birch, Poplar, Plane, Palm, Cypress, Olive, Eucalyptus, Maple, Scrub, Cactus, Count
};

struct LandscapeSpecies {
    TreeSpecies kind = TreeSpecies::Beech;
    f32 share = 0;            // normalised: the shares of a file add up to 1
};

constexpr u32 LANDSCAPE_MAX_COLORS = 8;

struct Landscape {
    bool valid = false;       // a file was read (even an empty one)
    StrBuf region;

    // Ground: the average colour of each class seen from above (the texture times the tint).
    u32 ground_set = 0;       // bit per LandscapeGround
    Vec3 ground[(int)LandscapeGround::Count];
    LandscapeUntagged untagged = LandscapeUntagged::Default;
    LandscapeVerge verge = LandscapeVerge::Default;

    // Trees.
    Array<LandscapeSpecies> species;  // empty: the built-in mix
    f32 tree_density = 1;     // woods and scattered trees (1 = as built in)
    f32 tree_height = 1;      // size of the trees (1 = as built in)
    i8 clumped = -1;          // -1 built in, 0 scattered, 1 copses and hedgerows on open land

    // Crowns: near = the trees' leaves, far = the canopy of far woods (0: built in).
    bool has_canopy_near = false, has_canopy_far = false;
    Vec3 canopy_near, canopy_far;

    // Buildings.
    Vec3 walls[LANDSCAPE_MAX_COLORS];
    u32 wall_count = 0;
    Vec3 roofs[LANDSCAPE_MAX_COLORS];
    u32 roof_count = 0;
    Vec3 offices[LANDSCAPE_MAX_COLORS];     // walls of offices and towers (glass and concrete; 0: built in)
    u32 office_count = 0;
    Vec3 flat_roofs[LANDSCAPE_MAX_COLORS];  // flat roofs (0: the built-in greys)
    u32 flat_roof_count = 0;
    i8 roof_style = -1;       // -1 built in, 0 pitched, 1 flat, 2 mixed
    f32 pitched_share = -1;   // share of pitched roofs (mixed; < 0 = built in)
    f32 height_scale = 1;

    // Air, water and sky.
    f32 haze_density = 0;     // fog per metre at the start line's height (0 = built in)
    bool has_haze_color = false;
    Vec3 haze_color;
    bool has_water = false;
    Vec3 water;
    bool has_sky_tint = false;
    Vec3 sky_tint;            // multiplies the sky (1, 1, 1 = as built in)
};

// Decodes a landscape file. Unknown keys are ignored, bad values keep the built-in look; false (with a
// message) only when the text is not a JSON object.
bool landscape_parse(Str text, Landscape* out, StrBuf* error);

// Species name ("spruce") or Count when unknown.
TreeSpecies landscape_species_from_name(Str name);
// sRGB 0..1 <-> linear.
Vec3 landscape_to_linear(Vec3 srgb);
Vec3 landscape_to_srgb(Vec3 linear);
