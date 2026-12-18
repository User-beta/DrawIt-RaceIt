// A drawn track: the document the editor changes, saves and shares, and the pipeline that turns it
// into an evenly spaced centre line with corners, crossings and warnings.
//
// Coordinates are metres, x east and y north (y up). The pipeline:
//   control points -> centripetal Catmull-Rom (closed, or open for rally stages)
//   -> smoothing (doc.smoothing) -> uniform scale about the control centroid so the length matches
//   doc.length_m -> even resample at TRACK_SPACING_M -> curvature, corners, crossings, warnings.
// track_normalize() writes that scale back into the control points, so after it the control points
// are in real metres and the editor can draw them over the built line.
#pragma once

#include "../../engine/base/array.h"
#include "../../engine/base/str.h"
#include "../../engine/math/math.h"
#include "../../engine/math/spline.h"

enum class TrackKind : u8 { Circuit, Kart, Rally };  // Rally = open stage from A to B

constexpr f32 TRACK_SPACING_M = 2.0f;
constexpr u32 TRACK_MAX_CTRL = 400;
constexpr u32 TRACK_MAX_CROSSINGS = 32;      // more makes the shape invalid (a scribble, not a track)
constexpr f32 TRACK_MAX_COORD = 100000.0f;  // metres from the origin; the share-code range
constexpr u32 TRACK_NAME_MAX = 40;  // bytes of UTF-8
constexpr u32 TRACK_MAX_BANKS = 64;          // banked corners per document
constexpr f32 TRACK_BANK_MAX_DEG = 35.0f;    // steepest bank a document can hold (real or drawn)
constexpr f32 TRACK_BANK_EDIT_MAX_DEG = 30.0f;  // the editor's slider

// A banked corner (game/track/track_banking.h builds the per-point profile from these).
//   at:   lap fraction 0..1 (of the A-to-B distance on rally stages) of the corner's apex. With half 0
//         it binds to the shape's corner whose apex is nearest (drawn tracks: the editor's corner list).
//   deg:  bank in degrees, positive = the outside edge of the corner is high (normal banking),
//         negative = off-camber. 0 = the corner keeps the automatic mild camber.
//   half: > 0 = full bank over at +- half metres along the lap, whatever corner is there (real
//         circuits, data/tracks/world/banking.json), instead of the bound corner's span.
struct TrackBank {
    f32 at = 0;
    f32 deg = 0;
    f32 half = 0;
};

// The structure at one crossing of the line with itself, as chosen in the editor. Crossings without an
// entry are bridges with the default leg on top (the later one in the lap, or what a real circuit's data
// says). The entry finds its crossing again by the lap fractions of the two passes (the nearest
// crossing within TRACK_CROSS_MATCH), so it survives small edits of the shape.
//   at_a, at_b: lap fractions 0..1 (of the A-to-B distance on rally stages) of the two passes, at_a < at_b.
//   tunnel:     0 = an open bridge carries the upper leg, 1 = the lower leg goes through a tunnel.
//   over:       which leg goes over: 0 = the default, 1 = the pass at at_a, 2 = the pass at at_b.
struct TrackCrossChoice {
    f32 at_a = 0, at_b = 0;
    u8 tunnel = 0;
    u8 over = 0;
};
constexpr f32 TRACK_CROSS_MATCH = 0.02f;  // |d at_a| + |d at_b| at most this to match a crossing

struct TrackLimits {
    f32 min_length, max_length, default_length;
    f32 min_width, max_width, default_width;
};
TrackLimits track_limits(TrackKind kind);
// Circuit 300-7000 m (3000), width 8-20 m (12). Kart 300-1500 m (900), width 6-12 m (8).
// Rally 1000-8000 m (4000), width 5-10 m (7).

struct TrackDoc {
    StrBuf name;
    TrackKind kind = TrackKind::Circuit;
    Array<Vec2> ctrl;          // closed loop for Circuit / Kart (no repeated point), open A->B for Rally
    f32 length_m = 3000;
    f32 width_m = 12;
    f32 smoothing = 0.35f;     // 0..1
    u8 generator = 0;          // 0 = drawn by hand, else (u8)TrackGenerator + 1; information only
    u32 seed = 0;
    u8 terrain = 0;            // TerrainStyle (terrain.h): 0 = rolling hills (seeded by `seed`), 1 = flat
    Array<TrackBank> banks;    // banked corners, sorted by `at` (empty = automatic camber only)
    Array<TrackCrossChoice> crossings;  // bridge or tunnel per crossing, sorted by at_a (empty = defaults)
};

inline bool track_closed(const TrackDoc& d) { return d.kind != TrackKind::Rally; }
void track_doc_copy(const TrackDoc& src, TrackDoc* dst);
bool track_doc_equal(const TrackDoc& a, const TrackDoc& b);  // every field, control points exactly
// Clamps length / width / smoothing into the kind's limits and the name to TRACK_NAME_MAX bytes (on a
// UTF-8 character boundary); drops control points beyond TRACK_MAX_CTRL. Banks: non-finite or zero
// entries are dropped, at is wrapped into 0..1, deg clamped to +-TRACK_BANK_MAX_DEG, half to 0..2000 m,
// sorted by at, at most TRACK_MAX_BANKS.
void track_doc_sanitize(TrackDoc* doc);
// Only the banks part of track_doc_sanitize (real circuits are longer than a drawn track may be).
void track_banks_sanitize(Array<TrackBank>* banks);
// Crossing choices: non-finite entries dropped, fractions wrapped into 0..1 and ordered (at_a < at_b;
// `over` follows its pass), tunnel 0/1, over 0..2, default entries (bridge, default leg) dropped,
// sorted by at_a, at most TRACK_MAX_CROSSINGS.
void track_crossings_sanitize(Array<TrackCrossChoice>* list);

enum class TrackIssueType : u8 {
    TooFewPoints,   // fewer than 3 control points (2 for rally): nothing can be built
    TightCorner,    // radius below the kind's minimum for this width (warning)
    NearOverlap,    // two parts of the road closer than about a road width without crossing (warning)
    Crossing,       // the line crosses itself: becomes a bridge (information)
    TooManyCrossings,  // more than TRACK_MAX_CROSSINGS crossings: the shape is not valid
};
struct TrackIssue {
    TrackIssueType type;
    f32 s = 0;      // distance along the line
    Vec2 pos;
};

struct Corner {
    // s_start is in 0..length; on a loop a corner that crosses the start line has s_apex / s_end
    // past the length (track_shape_sample wraps them).
    f32 s_start = 0, s_apex = 0, s_end = 0;
    f32 min_radius = 0;   // metres
    i8 dir = 0;           // +1 left, -1 right
};

struct TrackShape {
    bool closed = true;
    bool valid = false;        // false only when nothing could be built (TooFewPoints)
    Array<Vec2> pts;           // even centre line, pts[0] = start line (closed) or start (rally)
    Array<f32> cum;            // cum[i] = distance at pts[i]; closed lines also have cum[count] = length
    Array<f32> curv;           // signed curvature per point, 1/m
    f32 length = 0;
    Vec2 min, max;             // bounds of pts
    f32 scale = 1;             // control points -> metres: p' = pivot + (p - pivot) * scale
    Vec2 pivot;
    Array<Corner> corners;     // in order along the line
    Array<Crossing> crossings;
    bool too_many_crossings = false;
    Array<TrackIssue> issues;
    f32 min_radius = 0;
    f32 longest_straight = 0;  // longest run with |curvature| < 1/400 m
};

// Lap fractions of a crossing's two passes (fa < fb: seg_a comes first).
void track_crossing_fractions(const TrackShape& shape, const Crossing& c, f32* fa, f32* fb);
// The document's choice for shape.crossings[k] (index into doc.crossings), or -1 (defaults).
i32 track_cross_find(const TrackDoc& doc, const TrackShape& shape, u32 k);
// Sets crossing k's structure (tunnel 0/1, over 0..2 as in TrackCrossChoice); default values remove
// the entry.
void track_cross_set(TrackDoc* doc, const TrackShape& shape, u32 k, u8 tunnel, u8 over);

// Builds the shape. Deterministic: the same document always gives bit-identical output.
bool track_build(const TrackDoc& doc, TrackShape* out);
// Builds and multiplies the control points by out.scale about out.pivot. Returns false if nothing
// could be built.
bool track_normalize(TrackDoc* doc);
// Position and unit direction at distance s along the shape (wraps for closed lines, clamps for open).
void track_shape_sample(const TrackShape& s, f32 dist, Vec2* pos, Vec2* dir);

// A freehand stroke (metres, as drawn, at least a few points) to control points: RDP with an epsilon of
// about 1.5 % of the stroke's bounding size, at most TRACK_MAX_CTRL points. For closed kinds the stroke
// is closed (a last point near the first is merged); rally keeps it open. Returns false if the stroke
// is too short or too small to be a track.
bool track_from_stroke(const Vec2* pts, u32 n, TrackKind kind, Array<Vec2>* ctrl);
// Drive the other way: reverses the control points; closed loops keep ctrl[0] as the start. Banked
// corners move with their corners (at -> 1 - at), crossing choices with their crossings.
void track_reverse(TrackDoc* doc);

// Files (.drawit, JSON): {"format":"drawit-track","version":1,"name","kind":"circuit|kart|rally",
// "length","width","smoothing","generator","seed","terrain":"hills|flat" (optional, default hills),
// "banks":[[at,deg],[at,deg,half],...] (optional, default none), "crossings":[[at_a,at_b,"bridge|tunnel",
// over],...] (optional, default none), "points":[[x,y],...]}. Numbers use the
// shortest exact text, so save + load gives an equal document.
void track_to_json(const TrackDoc& doc, StrBuf* out);
bool track_from_json(Str text, TrackDoc* doc);

// Share codes "DRT1-...". A flat terrain adds one trailing byte (hilly tracks keep the old codes); banked
// corners add the terrain byte (0 or 1), a count and per corner at (1/10000), deg (1/2) and half (1 m).
// Crossing choices add the terrain byte, the bank count (may be 0) and banks, then a count and per
// crossing at_a and at_b (1/10000) and a byte (bit 0 tunnel, bits 1-2 over); old codes stay valid.
// Values are quantized (length to 1 m, width to 0.1 m, smoothing to 1/100, points to 0.1 m as delta
// svarints), so a decoded document re-encodes to exactly the same code.
void track_to_share_code(const TrackDoc& doc, StrBuf* out);
bool track_from_share_code(Str code, TrackDoc* doc);

// Undo / redo of whole documents (at most `limit` steps back).
struct TrackHistory {
    Array<TrackDoc*> undo, redo;
    u32 limit = 100;
    ~TrackHistory();
    void clear();
    void push(const TrackDoc& before);     // call before changing the document; clears redo
    bool can_undo() const { return undo.count > 0; }
    bool can_redo() const { return redo.count > 0; }
    bool undo_step(TrackDoc* doc);         // doc becomes the previous state; the current one goes to redo
    bool redo_step(TrackDoc* doc);
};
