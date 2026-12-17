// Banked corners: the road's bank angle at every centre-line point (TrackWorld::bank), built from the
// document's banked corners (TrackDoc::banks) and an automatic mild camber, and the real circuits'
// banking table (data/tracks/world/banking.json, sources in docs/research/CIRCUIT-BANKING.md).
//
// Sign: TrackWorld::bank[i] is an angle in radians, positive when the right side of travel is higher
// than the left. A corner's own angle (TrackBank::deg, the editor's slider, the table) is positive when
// its OUTSIDE edge is high, so a left corner (Corner::dir = +1, outside on the right) gets a positive
// world bank and a right corner a negative one.
//
// Profile (track_bank_build):
//   - Every corner of the shape gets the automatic camber: TRACK_CAMBER_DEG for tight corners, fading
//     to 0 at TRACK_CAMBER_FADE_R radius (real circuits are cambered 1-3 degrees for drainage).
//   - A banked corner replaces it: full bank over the corner's span (or at +- half for table entries),
//     with cosine ramps in and out (half the span, at least 2 m per degree, 15..80 m) so the road
//     twists smoothly (the edges climb at most ~10 %).
//   - Corners of one direction overlapping merge by their largest value; opposite ones add (an S-bend
//     twists through zero).
//   - Near a crossing of the track with itself (its ramp zones) the bank fades to 0 over 30 m, so the
//     bridge clearance and the decks stay as they were.
// The road pivots about its centre line: the centre keeps TrackWorld::height, the high edge rises by
// half_width * tan(bank) and the low edge drops as much. Kerbs lie on the same plane; the run-off
// strips continue level from the kerb's outer edge (track_world.cpp).
#pragma once

#include "track_doc.h"

struct TrackWorld;

constexpr f32 TRACK_CAMBER_DEG = 2.5f;       // automatic camber of a tight corner
constexpr f32 TRACK_CAMBER_FADE_R = 400.0f;  // ... fading to none at this radius (metres)
constexpr f32 TRACK_BANK_CROSS_FADE_M = 30.0f;

// Fills w->bank (one angle per centre-line point). Needs the world's pts, cum, s0 and level_zone.
void track_bank_build(TrackWorld* w, const TrackDoc& doc, const TrackShape& shape);

// Automatic camber of a corner in degrees (outside high).
f32 track_auto_camber_deg(const Corner& c);
// The corner a bound bank (half == 0) applies to: the corner whose apex is nearest to b.at, if within
// its half span + 30 m. -1 = none (or b.half > 0).
i32 track_bank_corner(const TrackShape& shape, const TrackBank& b);
// The bank entry of doc.banks bound to corner c, or -1.
i32 track_bank_find(const TrackDoc& doc, const TrackShape& shape, u32 corner);
// Sets corner c's bank in degrees (outside high); 0 removes it (the corner goes back to the automatic
// camber). Keeps doc.banks sanitized.
void track_bank_set(TrackDoc* doc, const TrackShape& shape, u32 corner, f32 deg);

// Real circuits: adds the table's banked corners of circuit `id` to doc->banks (as at / half entries for
// a lap of length_m). Positions in the table are metres along the circuit's layout line from its start
// line in the racing direction; they are scaled by length_m / the table's layout length. Returns the
// number added (0 for circuits not in the table or a broken file).
u32 track_banking_from_json(Str text, Str id, f32 length_m, TrackDoc* doc);
