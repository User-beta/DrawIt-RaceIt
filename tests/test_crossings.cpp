// Tests for grade separation (user rule, 2026-12-12: "when map parts collide, make tunnels or bridges.
// Dont cross eachother"): the track over itself, and real roads, railways, paths and pit lanes that
// cross a circuit (track_structures.h).
#include "../game/track/generators.h"
#include "../game/track/terrain.h"
#include "../game/track/track_mesh.h"
#include "../game/track/track_structures.h"
#include "../game/track/track_world.h"
#include "../game/vehicle/ground.h"
#include "test.h"
#include "test_circuits.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

// Closed drawn shapes with crossings: a figure-8 (1), a trefoil (3) and a limacon with an inner loop (1).
void make_shape(int which, f32 scale, f32 turn, TrackDoc* doc) {
    doc->kind = TrackKind::Circuit;
    doc->width_m = 12;
    doc->smoothing = 0.35f;
    doc->ctrl.clear();
    const u32 N = 28;
    for (u32 i = 0; i < N; i++) {
        f32 t = TAU * ((f32)i + 0.3f) / (f32)N;
        Vec2 p;
        if (which == 0) p = Vec2(400 * cosf(t), 200 * sinf(2 * t));
        else if (which == 1) p = Vec2(sinf(t) + 2 * sinf(2 * t), cosf(t) - 2 * cosf(2 * t)) * 160.0f;
        else p = Vec2(cosf(t), sinf(t)) * (180.0f + 300.0f * cosf(t));
        p = p * scale;
        doc->ctrl.push(Vec2(p.x * cosf(turn) - p.y * sinf(turn), p.x * sinf(turn) + p.y * cosf(turn)));
    }
    f32 len = 0;
    for (u32 i = 0; i < N; i++) len += distance(doc->ctrl[i], doc->ctrl[(i + 1) % N]);
    doc->length_m = Clamp(len, 1500.0f, 6800.0f);
}

f32 along(const TrackWorld& w, u32 i, u32 j) {
    f32 d = fabsf(w.cum[i] - w.cum[j]);
    return w.closed ? Min(d, w.length - d) : d;
}

// Smallest height difference between two different parts of the road where one passes over the other
// (centre lines closer than half the road width: one runs on the other's road); 1e30 when none do.
f32 min_overlap_gap(const TrackWorld& w, u32* pairs) {
    f32 gap = 1e30f;
    *pairs = 0;
    u32 n = w.pts.count;
    for (u32 i = 0; i < n; i++)
        for (u32 j = i + 1; j < n; j++) {
            if (fabsf(w.pts[i].x - w.pts[j].x) > w.width || fabsf(w.pts[i].y - w.pts[j].y) > w.width) continue;
            if (distance(w.pts[i], w.pts[j]) >= w.half_width) continue;
            if (along(w, i, j) < 3.0f * w.width) continue;  // the same stretch of road
            (*pairs)++;
            if (fabsf(w.height[i] - w.height[j]) < gap && getenv("DRAWIT_TEST_VERBOSE"))
                printf("      overlap s %.0f / %.0f at %.1f m apart, heights %.2f / %.2f\n", (f64)(w.cum[i] - w.s0), (f64)(w.cum[j] - w.s0),
                       (f64)distance(w.pts[i], w.pts[j]), (f64)w.height[i], (f64)w.height[j]);
            gap = Min(gap, fabsf(w.height[i] - w.height[j]));
        }
    return gap;
}

// Steepest grade inside the crossings' ramp zones and anywhere.
void grades(const TrackWorld& w, f32* zone, f32* all) {
    *zone = *all = 0;
    for (u32 k = 0; k < w.segment_count(); k++) {
        u32 j = k + 1 < w.pts.count ? k + 1 : 0;
        f32 g = fabsf(w.height[j] - w.height[k]) / Max(w.cum[k + 1] - w.cum[k], 0.01f);
        *all = Max(*all, g);
        if (w.level_zone[k] || w.level_zone[j]) *zone = Max(*zone, g);
    }
}

Array<Vec2> g_tunnels;  // build_real's tunnels (the world keeps no pointer to them)

bool build_real(const char* id, TrackDoc* doc, TrackShape* shape, Array<f32>* cum, CircuitDetail* d, TrackWorld* w) {
    if (!test_load_circuit(id, doc, cum, d)) return false;
    if (!track_build(*doc, shape)) return false;
    test_load_tunnels(id, &g_tunnels);
    TrackLand land;
    land.detail = d;
    land.pivot = shape->pivot;
    land.scale = shape->scale;
    land.layout_cum = cum->data;
    land.layout_count = cum->count - 1;
    land.tunnels = g_tunnels.data;
    land.tunnel_count = g_tunnels.count;
    return track_world_build(*doc, *shape, w, &land);
}

// The span (deck or tunnel) that contains point i, or null.
const TrackSpan* span_of(const TrackWorld& w, u32 i) {
    u32 n = w.pts.count;
    for (const TrackSpan& sp : w.spans) {
        u32 off = (i + n - sp.first) % n;
        if (!w.closed && i < sp.first) continue;
        if (off < sp.count) return &sp;
    }
    return nullptr;
}

u32 nearest_point(const TrackWorld& w, f32 s) {
    u32 best = 0;
    f32 bd = 1e30f;
    for (u32 i = 0; i < w.pts.count; i++) {
        f32 d = fabsf(w.cum[i] - w.s0 - s);
        if (w.closed) d = Min(d, w.length - d);
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}

// No flat crossing (user, 2026-12-12 / 2026-12-16): every crossing of the line with itself has its
// clearance, a deck on the upper leg (bridge) or a tunnel on the lower one, wherever two legs overlap
// their surfaces are at least 4 m apart, the land under a bridge stays down at the lower road (no
// embankment in the gap) and the physics finds each road on its own level. Returns the problems.
u32 check_no_flat_crossing(const TrackWorld& w, const TrackShape& shape, const char* what) {
    u32 bad = 0;
    auto fail = [&](const char* why, u32 k) {
        if (bad < 3) printf("      %s: crossing %u: %s\n", what, k, why);
        bad++;
    };
    if (w.levels.count != shape.crossings.count) fail("crossing count", 0);
    Ground g = track_world_ground(const_cast<TrackWorld*>(&w));
    for (u32 k = 0; k < w.levels.count; k++) {
        const TrackLevelCrossing& lc = w.levels[k];
        if (lc.h_over - lc.h_under < TRACK_BRIDGE_CLEARANCE - 0.01f) fail("clearance", k);
        bool bridge = lc.style == TrackCrossStyle::Bridge;
        u32 c = nearest_point(w, bridge ? lc.s_over : lc.s_under);
        const TrackSpan* sp = span_of(w, c);
        if (!sp || sp->part != (bridge ? TrackPart::Deck : TrackPart::Tunnel) || sp->level != k + 1) {
            fail(bridge ? "no deck" : "no tunnel", k);
            continue;
        }
        // Each road on its own level at the crossing.
        GroundHit h;
        Vec3 at = track_to_world(lc.pos);
        at.y = lc.h_under + 0.4f;
        if (!g.sample(g.user, at, &h) || fabsf(h.height - lc.h_under) > 0.3f) fail("lower road", k);
        at.y = lc.h_over + 0.4f;
        if (!g.sample(g.user, at, &h) || fabsf(h.height - lc.h_over) > 0.3f) fail("upper road", k);
        u32 lo = nearest_point(w, lc.s_under);
        Vec2 r(w.dir[lo].y, -w.dir[lo].x);
        for (f32 e = -w.half_width - TRACK_KERB_W; e <= w.half_width + TRACK_KERB_W; e += 1.0f) {
            Vec2 q = w.pts[lo] + r * e;
            f32 th = terrain_height(w.terrain, q);
            if (bridge) {
                // The gap under the deck is open: the land stays at the lower road, the deck's underside
                // high above it.
                if (th > w.height[lo] + 0.5f) {
                    fail("land in the gap", k);
                    break;
                }
                if (lc.h_over - TRACK_DECK_T - w.height[lo] < 5.0f) {
                    fail("deck too low", k);
                    break;
                }
            } else {
                // Under the ceiling, the walls and roof hold the land above.
                f32 ceil;
                Vec3 p = track_to_world(q);
                p.y = w.height[lo] + 1.0f;
                if (!track_world_ceiling(w, p, 0.0f, &ceil) || ceil > lc.h_over - 1.0f || ceil < w.height[lo] + 5.0f) {
                    fail("tunnel ceiling", k);
                    break;
                }
            }
        }
    }
    u32 pairs;
    f32 gap = min_overlap_gap(w, &pairs);
    if (pairs && gap < 4.0f) fail("overlap gap", 0);
    return bad;
}

}  // namespace

TEST(crossing_drawn_tracks_grade_separated) {
    // Every crossing of a drawn track: one road over the other, no two road surfaces within 4 m of each
    // other where they overlap, and gentle ramps (TRACK_RAMP_GRADE in the ramp zones), on hills and flat.
    u32 worlds = 0, crossings = 0;
    f32 worst_gap = 1e30f, worst_zone = 0;
    for (int which = 0; which < 3; which++)
        for (u32 seed = 1; seed <= 6; seed++) {
            TrackDoc doc;
            make_shape(which, 0.8f + 0.1f * (f32)seed, 0.4f * (f32)seed, &doc);
            doc.seed = seed * 977u;
            doc.terrain = seed == 6 ? (u8)TerrainStyle::Flat : (u8)TerrainStyle::Hills;
            TrackShape shape;
            TrackWorld w;
            CHECK(track_build(doc, &shape));
            if (!shape.valid) continue;
            CHECK(track_world_build(doc, shape, &w));
            worlds++;
            CHECK(shape.crossings.count >= 1);
            if (!shape.crossings.count) printf("    shape %d seed %u: no crossing\n", which, seed);
            CHECK(w.levels.count == shape.crossings.count);
            crossings += w.levels.count;
            for (const TrackLevelCrossing& lc : w.levels) CHECK(lc.h_over - lc.h_under >= TRACK_BRIDGE_CLEARANCE - 0.01f);
            u32 pairs;
            f32 gap = min_overlap_gap(w, &pairs);
            CHECK(pairs > 0 && gap >= 4.0f);
            CHECK(check_no_flat_crossing(w, shape, "drawn") == 0);
            f32 zone, all;
            grades(w, &zone, &all);
            CHECK(zone <= TRACK_RAMP_GRADE + 0.002f);
            CHECK(all <= 0.12f + 0.002f);
            worst_gap = Min(worst_gap, gap);
            worst_zone = Max(worst_zone, zone);
            if (gap < 4.0f || zone > TRACK_RAMP_GRADE + 0.002f)
                printf("    shape %d seed %u: gap %.2f m, ramp grade %.1f %%\n", which, seed, (f64)gap, (f64)(zone * 100));
        }
    printf("    %u drawn tracks, %u crossings: smallest gap %.2f m, steepest ramp %.1f %%\n", worlds, crossings, (f64)worst_gap,
           (f64)(worst_zone * 100.0f));
    CHECK(worlds >= 15);
}

TEST(crossing_real_circuits_structures) {
    // Every built-in circuit: what crosses it passes over or under with room to spare, ramps stay within
    // their grades, the trenches leave the track's ground alone, and building is deterministic.
    const char* ids[] = {"abudhabi", "austin", "baku", "brandshatch", "francorchamps", "hockenheim", "imola", "istanbul",
                         "jeddah", "lasvegas", "lecastellet", "lemans", "lusail", "madrid", "melbourne", "mexicocity",
                         "miami", "mogyorod", "montecarlo", "montmelo", "montreal", "monza", "mugello", "nordschleife",
                         "nurburg_gp", "portimao", "sakhir", "saopaulo", "shanghai", "silverstone", "singapore",
                         "spielberg", "suzuka", "zandvoort"};
    u32 total = 0, circuits = 0;
    for (const char* id : ids) {
        TrackDoc doc;
        TrackShape shape;
        Array<f32> cum;
        CircuitDetail d;
        TrackWorld w;
        if (!build_real(id, &doc, &shape, &cum, &d, &w)) {
            printf("    %s: data not found, skipped\n", id);
            continue;
        }
        circuits++;
        // A second build gives the same structures.
        TrackWorld w2;
        TrackLand land;
        land.detail = &d;
        land.pivot = shape.pivot;
        land.scale = shape.scale;
        land.layout_cum = cum.data;
        land.layout_count = cum.count - 1;
        land.tunnels = g_tunnels.data;
        land.tunnel_count = g_tunnels.count;
        CHECK(track_world_build(doc, shape, &w2, &land));
        const TrackStructStats& st = w.struct_stats;
        CHECK(w2.structures.count == w.structures.count && w2.struct_pts.count == w.struct_pts.count);
        bool same = w2.struct_pts.count == w.struct_pts.count;
        for (u32 i = 0; same && i < w.struct_pts.count; i++)
            same = w.struct_pts[i].h == w2.struct_pts[i].h && w.struct_pts[i].p.x == w2.struct_pts[i].p.x;
        CHECK(same);
        u32 over = 0, under = 0, bad_gap = 0, bad_grade = 0;
        for (const TrackStructure& s : w.structures) {
            (s.kind == TrackStructKind::Overpass ? over : under)++;
            f32 grade = s.what == TrackStructWhat::Railway ? 0.06f
                        : s.what == TrackStructWhat::Path ? (s.kind == TrackStructKind::Overpass ? 0.55f : 0.12f)
                                                          : 0.10f;
            for (u32 k = 0; k < s.count; k++) {
                const TrackStructPoint& q = w.struct_pts[s.first + k];
                f32 lo, hi;
                if (track_corridor_heights(w, q.p, &lo, &hi)) {
                    // Over the corridor: deck surface at least 4 m above every track surface (barrier tops
                    // included), or the floor at least 4 m below.
                    bool bad = (s.kind == TrackStructKind::Overpass ? q.h - hi < 4.0f : lo - q.h < 4.0f) || !q.level;
                    if (bad && !bad_gap)
                        printf("      %s %u/%u level %u h %.2f lo %.2f hi %.2f at (%.0f, %.0f) what %d\n",
                               s.kind == TrackStructKind::Overpass ? "over" : "under", k, s.count, q.level, (f64)q.h, (f64)lo, (f64)hi,
                               (f64)q.p.x, (f64)q.p.y, (int)s.what);
                    if (bad) bad_gap++;
                }
                if (k + 1 < s.count) {
                    const TrackStructPoint& r = w.struct_pts[s.first + k + 1];
                    f32 g = fabsf(r.h - q.h) / TRACK_STRUCT_STEP;  // points are this far apart along the line
                    if (!q.level && !r.level && g > grade + 0.02f) {
                        if (!bad_grade) printf("      grade %.3f at %u/%u: %.2f -> %.2f\n", (f64)g, k, s.count, (f64)q.h, (f64)r.h);
                        bad_grade++;
                    }
                }
            }
        }
        CHECK(bad_gap == 0);
        CHECK(bad_grade == 0);
        // The trenches leave the track's ground alone.
        u32 bad_under = 0;
        for (u32 i = 0; i < w.pts.count; i += 5)
            if (terrain_height(w.terrain, w.pts[i]) > w.height[i] - 0.02f) bad_under++;
        CHECK(bad_under == 0);
        // Nothing is left crossing flat: every crossing is a structure, or the line only meets the track
        // (junctions, gates, street crossings), runs along it, or is a deep tunnel.
        CHECK(st.intersections == st.covered + st.met + st.along + st.deep);
        printf("    %-13s %2u over, %2u under (crossings %u: %u in structures, %u meet, %u along, %u deep)\n", id, over, under,
               st.intersections, st.covered, st.met, st.along, st.deep);
        if (bad_gap || bad_grade) printf("      gap misses %u, grade misses %u\n", bad_gap, bad_grade);
        total += w.structures.count;
        if (getenv("DRAWIT_TEST_VERBOSE"))
            for (u32 k = 0; k < w.structures.count; k++) {
                const TrackStructure& t = w.structures[k];
                printf("      #%u %s %s s %.0f, %u points, half width %.1f%s\n", k, t.kind == TrackStructKind::Overpass ? "over" : "under",
                       t.what == TrackStructWhat::Road ? "road" : t.what == TrackStructWhat::Path ? "path" : t.what == TrackStructWhat::Railway ? "rail" : "pit",
                       (f64)t.s, t.count, (f64)t.half_w, t.open ? ", open (on a bridge of the track)" : "");
            }
        // The track over itself where it crosses (Suzuka).
        u32 pairs;
        f32 gap = min_overlap_gap(w, &pairs);
        if (pairs) CHECK(gap >= 4.0f);
        CHECK(check_no_flat_crossing(w, shape, id) == 0);
        // Its own tunnels and bridges (Monaco's tunnel; bridges over roads, railways and valleys).
        u32 decks = 0, tunnels = 0;
        for (const TrackSpan& sp : w.spans) (sp.part == TrackPart::Deck ? decks : tunnels)++;
        if (!strcmp(id, "montecarlo")) CHECK(tunnels >= 1);
        if (!strcmp(id, "nordschleife")) CHECK(decks >= 3);
        if (decks || tunnels) printf("      %s: %u bridges, %u tunnels\n", id, decks, tunnels);
        if (getenv("DRAWIT_TEST_VERBOSE"))
            for (const TrackSpan& sp : w.spans)
                printf("        %s at %.0f m, %.0f m long, floor %.1f, road %.1f\n", sp.part == TrackPart::Deck ? "bridge" : "tunnel",
                       (f64)(w.cum[sp.first] - w.s0), (f64)(sp.count > 1 ? w.cum[Min(sp.first + sp.count - 1, w.pts.count - 1)] - w.cum[sp.first] : 0.0f),
                       (f64)sp.floor, (f64)w.height[sp.first]);
        // The mesh builds and stays finite.
        MeshData md;
        track_mesh_build(w, &md);
        bool finite = true;
        for (const MeshPart& p : md.parts)
            for (const MeshVertex& v : p.verts) finite = finite && isfinite(v.pos.x) && isfinite(v.pos.y) && isfinite(v.pos.z);
        CHECK(finite);
    }
    printf("    %u circuits, %u structures\n", circuits, total);
}

TEST(crossing_never_flat_generated_and_drawn) {
    // Building a track can never produce a flat crossing: every generator style (a few seeds each) and
    // random hand-drawn figure-8s with random choices (bridge or tunnel, either leg over).
    u32 worlds = 0, crossings = 0, tunnels = 0, bad = 0;
    for (u32 gi = 0; gi < (u32)TrackGenerator::Count; gi++)
        for (u32 seed = 1; seed <= 3; seed++) {
            TrackDoc doc;
            track_generate((TrackGenerator)gi, seed * 31u, &doc);
            TrackShape shape;
            TrackWorld w;
            if (!track_build(doc, &shape) || !shape.valid) continue;
            CHECK(track_world_build(doc, shape, &w));
            worlds++;
            crossings += w.levels.count;
            bad += check_no_flat_crossing(w, shape, generator_name((TrackGenerator)gi));
        }
    u32 rng = 12345;
    auto rnd = [&]() {
        rng = rng * 1664525u + 1013904223u;
        return (f32)(rng >> 8) * (1.0f / 16777216.0f);
    };
    for (u32 k = 0; k < 10; k++) {
        TrackDoc doc;
        doc.kind = k == 9 ? TrackKind::Kart : TrackKind::Circuit;
        doc.width_m = doc.kind == TrackKind::Kart ? 8.0f : 10.0f + rnd() * 8.0f;
        doc.smoothing = 0.2f + rnd() * 0.4f;
        doc.seed = 100 + k;
        doc.terrain = rnd() < 0.3f ? (u8)TerrainStyle::Flat : (u8)TerrainStyle::Hills;
        // A wobbly figure-8 (a lemniscate with noise), turned and stretched at random.
        f32 ax = 250.0f + rnd() * 250.0f, ay = 120.0f + rnd() * 150.0f, turn = rnd() * TAU;
        const u32 N = 24;
        for (u32 i = 0; i < N; i++) {
            f32 t = TAU * (f32)i / (f32)N;
            Vec2 p(ax * cosf(t) * (1.0f + 0.08f * (rnd() - 0.5f)), ay * sinf(2.0f * t) * (1.0f + 0.15f * (rnd() - 0.5f)));
            doc.ctrl.push(Vec2(p.x * cosf(turn) - p.y * sinf(turn), p.x * sinf(turn) + p.y * cosf(turn)));
        }
        f32 len = 0;
        for (u32 i = 0; i < N; i++) len += distance(doc.ctrl[i], doc.ctrl[(i + 1) % N]);
        TrackLimits lim = track_limits(doc.kind);
        doc.length_m = Clamp(len, lim.min_length, lim.max_length);
        TrackShape shape;
        if (!track_normalize(&doc) || !track_build(doc, &shape) || !shape.valid) continue;
        for (u32 c = 0; c < shape.crossings.count; c++) track_cross_set(&doc, shape, c, rnd() < 0.5f ? 1 : 0, (u8)(rnd() * 3.0f));
        TrackWorld w;
        CHECK(track_world_build(doc, shape, &w));
        worlds++;
        crossings += w.levels.count;
        for (const TrackLevelCrossing& lc : w.levels) tunnels += lc.style == TrackCrossStyle::Tunnel ? 1 : 0;
        // The choices reach the world: tunnel or bridge as set, and the chosen leg on top.
        for (u32 c = 0; c < shape.crossings.count && c < w.levels.count; c++) {
            i32 e = track_cross_find(doc, shape, c);
            bool tunnel = e >= 0 && doc.crossings[(u32)e].tunnel;
            CHECK((w.levels[c].style == TrackCrossStyle::Tunnel) == tunnel);
            if (e >= 0 && doc.crossings[(u32)e].over) {
                f32 fa, fb;
                track_crossing_fractions(shape, shape.crossings[c], &fa, &fb);
                f32 want = (doc.crossings[(u32)e].over == 1 ? fa : fb) * shape.length;
                CHECK(fabsf(w.levels[c].s_over - want) < 1.0f);
            }
        }
        bad += check_no_flat_crossing(w, shape, "figure-8");
    }
    printf("    %u tracks, %u crossings (%u tunnels): %u problems\n", worlds, crossings, tunnels, bad);
    CHECK(bad == 0);
    CHECK(worlds >= 25 && tunnels >= 2);
}

TEST(crossing_tunnel_inside) {
    // A figure-8 with a tunnel: the lower road's barriers are the tunnel's walls, the ceiling is above the
    // road and under the upper road, cameras find it, and the chase camera's spot above the car is under it.
    TrackDoc doc;
    make_shape(0, 1.0f, 0.3f, &doc);
    doc.terrain = (u8)TerrainStyle::Flat;
    TrackShape shape;
    CHECK(track_normalize(&doc) && track_build(doc, &shape) && shape.crossings.count == 1);
    track_cross_set(&doc, shape, 0, 1, 0);
    CHECK(doc.crossings.count == 1);
    TrackWorld w;
    CHECK(track_world_build(doc, shape, &w));
    CHECK(w.levels.count == 1 && w.levels[0].style == TrackCrossStyle::Tunnel);
    const TrackLevelCrossing& lc = w.levels[0];
    u32 lo = nearest_point(w, lc.s_under);
    CHECK(track_in_tunnel(w, lo));
    f32 ceil = 0;
    Vec3 p = track_to_world(w.pts[lo]);
    p.y = w.height[lo] + 3.5f;
    CHECK(track_world_ceiling(w, p, 0.0f, &ceil));
    CHECK_NEAR(ceil, w.height[lo] + TRACK_TUNNEL_HEADROOM, 0.2f);
    // The upper road is not in a tunnel; nor is a point far from the crossing.
    p.y = lc.h_over + 2.0f;
    CHECK(!track_world_ceiling(w, p, 0.0f, &ceil));
    u32 far = nearest_point(w, lc.s_under + w.length * 0.25f);
    p = track_to_world(w.pts[far]);
    p.y = w.height[far] + 2.0f;
    CHECK(!track_world_ceiling(w, p, 0.0f, &ceil));
    // Barriers close to the road in the tunnel (its walls).
    CHECK(w.side[0][lo].wall > 0.0f && w.side[0][lo].wall <= w.half_width + TRACK_KERB_W + TRACK_TUNNEL_SIDE + 0.01f);
    CHECK(w.side[1][lo].wall > 0.0f && w.side[1][lo].wall <= w.half_width + TRACK_KERB_W + TRACK_TUNNEL_SIDE + 0.01f);
    // The mesh has the tunnel's lights.
    MeshData md;
    track_mesh_build(w, &md);
    bool lamps = false;
    for (const MeshPart& mp : md.parts) lamps = lamps || (mp.material == MeshMaterial::Lamp && mp.indices.count > 0);
    CHECK(lamps);
    // Swapping the legs puts the other pass in the tunnel.
    track_cross_set(&doc, shape, 0, 1, 1);
    TrackWorld w2;
    CHECK(track_world_build(doc, shape, &w2));
    CHECK(fabsf(w2.levels[0].s_under - lc.s_over) < 1.0f);
    CHECK(check_no_flat_crossing(w2, shape, "swapped") == 0);
}

TEST(crossing_choices_files_and_codes) {
    // The editor's crossing choices are saved in track files and share codes; files and codes without
    // them stay as they were (every crossing a bridge, the later leg over).
    TrackDoc doc;
    make_shape(1, 1.0f, 0.2f, &doc);  // a trefoil: three crossings
    TrackShape shape;
    CHECK(track_normalize(&doc) && track_build(doc, &shape) && shape.crossings.count == 3);
    StrBuf plain_code, plain_json;
    track_to_share_code(doc, &plain_code);
    track_to_json(doc, &plain_json);
    CHECK(!strstr(plain_json.c_str(), "crossings"));
    track_cross_set(&doc, shape, 0, 1, 0);  // tunnel
    track_cross_set(&doc, shape, 2, 0, 1);  // bridge, the first pass over
    CHECK(doc.crossings.count == 2);
    CHECK(track_cross_find(doc, shape, 1) < 0);
    track_cross_set(&doc, shape, 1, 0, 0);  // default: no entry
    CHECK(doc.crossings.count == 2);
    {
        // A choice no crossing finds any more (the line was edited) is dropped on the next change.
        TrackDoc ed;
        track_doc_copy(doc, &ed);
        TrackCrossChoice stale;
        stale.at_a = 0.01f;
        stale.at_b = 0.02f;
        stale.tunnel = 1;
        ed.crossings.push(stale);
        track_crossings_sanitize(&ed.crossings);
        CHECK(ed.crossings.count == 3);
        track_cross_set(&ed, shape, 1, 1, 0);
        CHECK(ed.crossings.count == 3 && track_cross_find(ed, shape, 1) >= 0);
        for (const TrackCrossChoice& c : ed.crossings) CHECK(c.at_a != 0.01f);
    }

    StrBuf text;
    track_to_json(doc, &text);
    TrackDoc back;
    CHECK(track_from_json(text.str(), &back) && track_doc_equal(doc, back));
    TrackDoc old;
    CHECK(track_from_json(plain_json.str(), &old) && old.crossings.count == 0);

    StrBuf code, code2;
    track_to_share_code(doc, &code);
    CHECK(!str_eq(code.str(), plain_code.str()));
    TrackDoc dec;
    CHECK(track_from_share_code(code.str(), &dec) && dec.crossings.count == 2 && dec.banks.count == 0);
    track_to_share_code(dec, &code2);
    CHECK(str_eq(code.str(), code2.str()));
    TrackShape s2;
    CHECK(track_build(dec, &s2) && s2.crossings.count == 3);
    i32 e0 = track_cross_find(dec, s2, 0), e2 = track_cross_find(dec, s2, 2);
    CHECK(e0 >= 0 && dec.crossings[(u32)e0].tunnel == 1 && dec.crossings[(u32)e0].over == 0);
    CHECK(e2 >= 0 && dec.crossings[(u32)e2].tunnel == 0 && dec.crossings[(u32)e2].over == 1);
    // The code without choices is the old one and decodes to none.
    TrackDoc none;
    CHECK(track_from_share_code(plain_code.str(), &none) && none.crossings.count == 0);
    // With banks too.
    TrackBank b;
    b.at = 0.3f;
    b.deg = 12.0f;
    dec.banks.push(b);
    track_to_share_code(dec, &code);
    TrackDoc both;
    CHECK(track_from_share_code(code.str(), &both) && both.banks.count == 1 && both.crossings.count == 2);

    // Driving the other way keeps each choice with its crossing (twice gives the same document back).
    TrackDoc rev;
    track_doc_copy(doc, &rev);
    track_reverse(&rev);
    TrackShape rs;
    CHECK(track_build(rev, &rs) && rs.crossings.count == 3);
    u32 tunnels = 0;
    for (u32 k = 0; k < rs.crossings.count; k++) {
        i32 e = track_cross_find(rev, rs, k);
        if (e >= 0 && rev.crossings[(u32)e].tunnel) {
            tunnels++;
            CHECK(distance(rs.crossings[k].pos, shape.crossings[0].pos) < 5.0f);
        }
    }
    CHECK(tunnels == 1);
    track_reverse(&rev);
    CHECK(rev.crossings.count == doc.crossings.count);
    for (u32 i = 0; i < rev.crossings.count && i < doc.crossings.count; i++) {
        CHECK_NEAR(rev.crossings[i].at_a, doc.crossings[i].at_a, 1e-5f);
        CHECK(rev.crossings[i].over == doc.crossings[i].over && rev.crossings[i].tunnel == doc.crossings[i].tunnel);
    }
}

TEST(crossing_tunnel_fixture) {
    // tests/tracks/figure8_tunnel.json (render tests: a tunnel from inside) is the figure-8 fixture with
    // its crossing made a tunnel: the choice finds the crossing and the world has the tunnel.
    StrBuf text;
    StrBuf path = str_format("%s/tests/tracks/figure8_tunnel.json", DRAWIT_SOURCE_DIR);
    CHECK(test_read_file(path.c_str(), &text));
    TrackDoc doc;
    CHECK(track_from_json(text.str(), &doc));
    track_doc_sanitize(&doc);
    TrackShape shape;
    CHECK(track_build(doc, &shape) && shape.crossings.count == 1);
    f32 fa, fb;
    track_crossing_fractions(shape, shape.crossings[0], &fa, &fb);
    printf("    figure-8 crossing at %.4f / %.4f of the lap\n", (f64)fa, (f64)fb);
    i32 e = track_cross_find(doc, shape, 0);
    CHECK(e >= 0 && doc.crossings[(u32)e].tunnel == 1);
    TrackWorld w;
    CHECK(track_world_build(doc, shape, &w));
    CHECK(w.levels.count == 1 && w.levels[0].style == TrackCrossStyle::Tunnel);
    printf("    tunnel at %.0f m (under), road over at %.0f m\n", (f64)w.levels[0].s_under, (f64)w.levels[0].s_over);
    CHECK(check_no_flat_crossing(w, shape, "fixture") == 0);
}
