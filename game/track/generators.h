// Track generators: our own procedural layouts, deterministic for (style, seed).
#pragma once

#include "track_doc.h"

enum class TrackGenerator : u8 { GrandPrix, Flowing, Technical, Street, Oval, Kart, RallyStage, Count };

const char* generator_name(TrackGenerator g);         // "Grand prix", "Flowing", ...
const char* generator_description(TrackGenerator g);  // one short sentence for the interface

// Replaces doc's kind, control points, length, width, smoothing, generator and seed (the name is kept).
// The result, built with track_build, must be valid, at the target length and free of Crossing and
// NearOverlap issues; the generator retries internally with derived seeds until it is (bounded, with a
// simple always-valid fallback shape per style).
// Styles: GrandPrix (3.6-5.4 km, width 12-14, one long straight, a hairpin, mixed corners),
// Flowing (fast sweepers, few points, more smoothing), Technical (many slow corners), Street (city
// blocks: mostly right-angle corners, low smoothing, width 10-11), Oval (two straights and two long
// turns, possibly a dogleg; 1.5-2.5 km), Kart (Kart kind, 600-1200 m, width 8, tight and twisty),
// RallyStage (Rally kind, open, 3-6 km, width 7, winding A-to-B road).
void track_generate(TrackGenerator g, u32 seed, TrackDoc* doc);
