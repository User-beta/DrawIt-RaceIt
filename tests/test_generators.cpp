// Tests for the track generators: every style gives clean, deterministic layouts in its ranges.
#include "../game/track/generators.h"
#include "test.h"

#include <stdio.h>
#include <time.h>

// Test hooks in generators.cpp (not in the public header).
bool track_generate_fallback(TrackGenerator g, u32 seed, TrackDoc* doc);
u32 track_generate_counted(TrackGenerator g, u32 seed, TrackDoc* doc);

namespace {

const u32 SEEDS = 40;
const u32 STYLE_COUNT = (u32)TrackGenerator::Count;

struct Expect {
    TrackKind kind;
    f32 len_lo, len_hi;
    f32 width_lo, width_hi;
    bool tight_ok;
};

// What each style promises (circuits may be up to 7 km).
Expect expect_for(TrackGenerator g) {
    switch (g) {
        case TrackGenerator::GrandPrix: return {TrackKind::Circuit, 3600, 5400, 12, 14, false};
        case TrackGenerator::Flowing: return {TrackKind::Circuit, 3000, 5000, 12, 14, false};
        case TrackGenerator::Technical: return {TrackKind::Circuit, 2400, 3600, 10, 12, false};
        case TrackGenerator::Street: return {TrackKind::Circuit, 2000, 3400, 10, 11, true};
        case TrackGenerator::Oval: return {TrackKind::Circuit, 1500, 2500, 14, 18, false};
        case TrackGenerator::Kart: return {TrackKind::Kart, 600, 1200, 8, 8, true};
        default: return {TrackKind::Rally, 3000, 6000, 7, 7, false};
    }
}

f32 kind_min_radius(TrackKind kind, f32 width) {
    switch (kind) {
        case TrackKind::Kart: return Max(6.0f, 1.0f * width);
        case TrackKind::Rally: return Max(10.0f, 1.5f * width);
        default: return Max(15.0f, 1.5f * width);
    }
}

// Every rule a generated (or fallback) document must meet.
bool doc_ok(TrackGenerator g, const TrackDoc& doc) {
    Expect e = expect_for(g);
    if (doc.kind != e.kind) return false;
    if (doc.generator != (u8)((u32)g + 1)) return false;
    if (doc.length_m < e.len_lo - 0.5f || doc.length_m > e.len_hi + 0.5f) return false;
    if (doc.width_m < e.width_lo || doc.width_m > e.width_hi) return false;
    TrackLimits lim = track_limits(doc.kind);
    if (doc.length_m < lim.min_length || doc.length_m > lim.max_length) return false;
    if (doc.width_m < lim.min_width || doc.width_m > lim.max_width) return false;

    TrackShape sh;
    if (!track_build(doc, &sh) || !sh.valid) return false;
    if (sh.closed != (e.kind != TrackKind::Rally)) return false;
    if (fabsf(sh.length - doc.length_m) >= 0.01f * doc.length_m) return false;
    for (const TrackIssue& is : sh.issues) {
        if (is.type == TrackIssueType::Crossing || is.type == TrackIssueType::NearOverlap) return false;
        if (is.type == TrackIssueType::TightCorner && !e.tight_ok) return false;
    }
    f32 floor_r = 0.8f * kind_min_radius(doc.kind, doc.width_m);
    for (const Corner& c : sh.corners) {
        if (c.min_radius < floor_r) return false;
    }
    return true;
}

// Total turn of a corner in degrees (curvature summed over its points).
f32 corner_turn_deg(const TrackShape& sh, const Corner& c) {
    f32 sum = 0.0f;
    for (u32 i = 0; i < sh.pts.count; i++) {
        f32 s = sh.cum[i];
        if (sh.closed && s < c.s_start) s += sh.length;
        if (s < c.s_start || s > c.s_end) continue;
        f32 ds = i + 1 < sh.cum.count ? sh.cum[i + 1] - sh.cum[i] : 0.0f;
        sum += sh.curv[i] * ds;
    }
    return fabsf(sum) * (180.0f / PI);
}

// Hairpins: corners of radius 30 m or less that turn at least 130 degrees.
u32 count_hairpins(const TrackShape& sh) {
    u32 n = 0;
    for (const Corner& c : sh.corners) {
        if (c.min_radius <= 30.0f && corner_turn_deg(sh, c) >= 130.0f) n++;
    }
    return n;
}

}  // namespace

TEST(generator_names) {
    for (u32 i = 0; i < STYLE_COUNT; i++) {
        TrackGenerator g = (TrackGenerator)i;
        CHECK(generator_name(g) && generator_name(g)[0]);
        CHECK(generator_description(g) && generator_description(g)[0]);
    }
}

TEST(generator_every_style_valid) {
    u32 fallbacks[STYLE_COUNT] = {};
    u32 attempts[STYLE_COUNT] = {};
    u32 worst[STYLE_COUNT] = {};
    clock_t start = clock();
    for (u32 i = 0; i < STYLE_COUNT; i++) {
        TrackGenerator g = (TrackGenerator)i;
        for (u32 seed = 1; seed <= SEEDS; seed++) {
            TrackDoc doc;
            doc.name.set("Keep me");
            u32 used = track_generate_counted(g, seed, &doc);
            if (used == 0) {
                fallbacks[i]++;
            } else {
                attempts[i] += used;
                worst[i] = Max(worst[i], used);
            }
            bool ok = doc_ok(g, doc);
            if (!ok) printf("    %s seed %u is not clean\n", generator_name(g), seed);
            CHECK(ok);
            CHECK(doc.seed == seed);
            CHECK(str_eq(doc.name, "Keep me"));
        }
    }
    f64 ms = 1000.0 * (f64)(clock() - start) / CLOCKS_PER_SEC / (f64)(STYLE_COUNT * SEEDS);
    printf("    average %.2f ms per generation\n", ms);
    for (u32 i = 0; i < STYLE_COUNT; i++) {
        u32 ok = SEEDS - fallbacks[i];
        printf("    %-12s attempts avg %.1f, worst %u, fallbacks %u/%u\n", generator_name((TrackGenerator)i),
               ok ? (f64)attempts[i] / ok : 0.0, worst[i], fallbacks[i], SEEDS);
    }
    CHECK(ms < 30.0);
}

TEST(generator_deterministic) {
    for (u32 i = 0; i < STYLE_COUNT; i++) {
        for (u32 seed = 1; seed <= 5; seed++) {
            TrackDoc a, b;
            track_generate((TrackGenerator)i, seed * 7919u, &a);
            track_generate((TrackGenerator)i, seed * 7919u, &b);
            CHECK(track_doc_equal(a, b));
        }
    }
}

TEST(generator_seeds_differ) {
    for (u32 i = 0; i < STYLE_COUNT; i++) {
        u32 same = 0;
        TrackDoc prev;
        for (u32 seed = 1; seed <= 20; seed++) {
            TrackDoc d;
            track_generate((TrackGenerator)i, seed, &d);
            if (seed > 1) {
                d.seed = prev.seed;  // compare the layouts, not the seed field
                if (track_doc_equal(d, prev)) same++;
            }
            track_doc_copy(d, &prev);
        }
        CHECK(same <= 2);
    }
}

TEST(generator_start_on_straight) {
    // Closed styles put the start line on a straight bit of road.
    for (u32 i = 0; i < STYLE_COUNT; i++) {
        TrackGenerator g = (TrackGenerator)i;
        if (g == TrackGenerator::RallyStage) continue;
        u32 on_straight = 0;
        for (u32 seed = 1; seed <= 20; seed++) {
            TrackDoc d;
            track_generate(g, seed, &d);
            TrackShape sh;
            CHECK(track_build(d, &sh));
            bool inside = true;
            for (const Corner& c : sh.corners) {
                if (c.s_end > sh.length) inside = false;  // a corner runs over the start line
            }
            if (inside && fabsf(sh.curv[0]) < 1.0f / 150.0f) on_straight++;
        }
        CHECK(on_straight >= 18);
    }
}

TEST(generator_fallback_shapes) {
    for (u32 i = 0; i < STYLE_COUNT; i++) {
        TrackGenerator g = (TrackGenerator)i;
        TrackDoc doc;
        bool ok = track_generate_fallback(g, 99, &doc);
        if (!ok) printf("    fallback for %s is not clean\n", generator_name(g));
        CHECK(ok);
        CHECK(doc_ok(g, doc));
        CHECK(doc.seed == 99);
    }
}

TEST(generator_grand_prix_character) {
    // A modern circuit: 10-18 corners, one or two hairpins, a straight of 700 m or more and a fast
    // sweeper.
    u32 corners = 0, fewest = 1000, hairpin_and_straight = 0, sweeper = 0;
    for (u32 seed = 1; seed <= SEEDS; seed++) {
        TrackDoc d;
        track_generate(TrackGenerator::GrandPrix, seed, &d);
        TrackShape sh;
        CHECK(track_build(d, &sh));
        corners += sh.corners.count;
        fewest = Min(fewest, sh.corners.count);
        u32 hairpins = count_hairpins(sh);
        if (hairpins >= 1 && hairpins <= 2 && sh.longest_straight >= 700.0f) hairpin_and_straight++;
        for (const Corner& c : sh.corners) {
            if (c.min_radius >= 150.0f) {
                sweeper++;
                break;
            }
        }
    }
    f32 avg = (f32)corners / (f32)SEEDS;
    printf("    corners avg %.1f (fewest %u), hairpin + long straight %u/%u, sweeper %u/%u\n", avg, fewest,
           hairpin_and_straight, SEEDS, sweeper, SEEDS);
    CHECK(avg >= 10.0f && avg <= 18.0f);
    CHECK(fewest >= 8);
    CHECK(hairpin_and_straight * 10 >= SEEDS * 9);
    CHECK(sweeper * 4 >= SEEDS * 3);
}

TEST(generator_rally_character) {
    // Twisty: 2-4 corners per km on average, a hairpin in roughly half of the stages.
    f32 per_km = 0.0f;
    u32 with_hairpin = 0;
    for (u32 seed = 1; seed <= SEEDS; seed++) {
        TrackDoc d;
        track_generate(TrackGenerator::RallyStage, seed, &d);
        TrackShape sh;
        CHECK(track_build(d, &sh));
        per_km += (f32)sh.corners.count / (sh.length / 1000.0f);
        if (count_hairpins(sh) > 0) with_hairpin++;
    }
    per_km /= (f32)SEEDS;
    printf("    corners per km %.2f, stages with a hairpin %u/%u\n", per_km, with_hairpin, SEEDS);
    CHECK(per_km >= 2.0f && per_km <= 4.0f);
    CHECK(with_hairpin * 5 >= SEEDS && with_hairpin * 5 <= SEEDS * 4);
}
