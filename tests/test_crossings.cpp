// Tests for grade separation (user rule, 2026-12-12: "when map parts collide, make tunnels or bridges.
// Dont cross eachother"): the track over itself, and real roads, railways, paths and pit lanes that
// cross a circuit (track_structures.h).
#include "../game/track/terrain.h"
#include "../game/track/track_mesh.h"
#include "../game/track/track_structures.h"
#include "../game/track/track_world.h"
#include "../game/vehicle/ground.h"
#include "test.h"
#include "test_circuits.h"

#include <stdio.h>
#include <stdlib.h>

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

bool build_real(const char* id, TrackDoc* doc, TrackShape* shape, Array<f32>* cum, CircuitDetail* d, TrackWorld* w) {
    if (!test_load_circuit(id, doc, cum, d)) return false;
    if (!track_build(*doc, shape)) return false;
    TrackLand land;
    land.detail = d;
    land.pivot = shape->pivot;
    land.scale = shape->scale;
    land.layout_cum = cum->data;
    land.layout_count = cum->count - 1;
    return track_world_build(*doc, *shape, w, &land);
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
                printf("      #%u %s %s s %.0f, %u points, half width %.1f\n", k, t.kind == TrackStructKind::Overpass ? "over" : "under",
                       t.what == TrackStructWhat::Road ? "road" : t.what == TrackStructWhat::Path ? "path" : t.what == TrackStructWhat::Railway ? "rail" : "pit",
                       (f64)t.s, t.count, (f64)t.half_w);
            }
        // The track over itself where it crosses (Suzuka).
        u32 pairs;
        f32 gap = min_overlap_gap(w, &pairs);
        if (pairs) CHECK(gap >= 4.0f);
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
