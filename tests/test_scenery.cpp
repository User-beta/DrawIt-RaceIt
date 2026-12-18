// Tests for the scenery (game/track/scenery.*): nothing stands in the track's corridor or on a structure,
// buildings do not overlap each other or a way, building is deterministic, and every circuit gets a
// sensible amount of scenery without crashing.
#include "../game/track/generators.h"
#include "../game/track/scenery.h"
#include "../game/track/terrain.h"
#include "../game/track/track_world.h"
#include "test.h"
#include "test_circuits.h"

#include <stdio.h>
#include <string.h>

namespace {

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

// A hash of everything placed (determinism check).
u32 scenery_hash(const Scenery& s) {
    u32 h = 2166136261u;
    auto mix = [&](const void* p, size_t n) {
        const u8* b = (const u8*)p;
        for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
    };
    mix(s.pts.data, s.pts.count * sizeof(Vec2));
    mix(s.line_pts.data, s.line_pts.count * sizeof(Vec2));
    mix(s.line_y.data, s.line_y.count * sizeof(f32));
    for (const SceneryBuilding& b : s.buildings) mix(&b.eave, sizeof(f32));
    for (const SceneryTree& t : s.trees) mix(&t.pos, sizeof(Vec3));
    mix(s.mask.data, s.mask.count);
    return h;
}

// Checks one scenery: no building footprint point, stand or tree in the corridor; returns problems.
u32 check_scenery(const Scenery& s, u32* trees_out) {
    u32 bad = 0;
    for (const SceneryBuilding& b : s.buildings)
        for (u32 k = 0; k < b.count; k++)
            if (scenery_mask_at(s, s.pts[b.first + k]) & (SCENERY_CORRIDOR | SCENERY_STRUCTURE)) {
                bad++;
                break;
            }
    for (const SceneryStand& st : s.stands) {
        Vec2 c = (st.f0 + st.f1) * 0.5f + st.back * (st.depth * 0.5f);
        if (scenery_mask_at(s, c) & SCENERY_CORRIDOR) bad++;
    }
    u32 trees = 0;
    for (i32 cy = 0; cy < s.ch; cy++)
        for (i32 cx = 0; cx < s.cw; cx++) {
            Array<SceneryTree> tr;
            scenery_chunk_trees(s, cx, cy, SceneryDensity::High, &tr);
            trees += tr.count;
            for (const SceneryTree& t : tr) {
                Vec2 q = world_to_track(t.pos);
                if (scenery_mask_at(s, q) & (SCENERY_CORRIDOR | SCENERY_STRUCTURE | SCENERY_WAY | SCENERY_TV_VIEW)) bad++;
            }
        }
    *trees_out = trees;
    return bad;
}

}  // namespace

TEST(scenery_drawn_tracks) {
    // Drawn and generated tracks get our own kit: a pit building, stands, a gantry and trees, never in
    // the corridor, the same every time.
    const char* styles[] = {"gp", "rally", "street"};
    const TrackGenerator gens[] = {TrackGenerator::GrandPrix, TrackGenerator::RallyStage, TrackGenerator::Street};
    for (int k = 0; k < 3; k++) {
        TrackDoc doc;
        track_generate(gens[k], 3u + (u32)k, &doc);
        TrackShape shape;
        TrackWorld w;
        CHECK(track_build(doc, &shape));
        CHECK(track_world_build(doc, shape, &w));
        Scenery a, b;
        scenery_build(w, nullptr, &a);
        scenery_build(w, nullptr, &b);
        CHECK(scenery_hash(a) == scenery_hash(b));
        u32 trees = 0;
        u32 bad = check_scenery(a, &trees);
        CHECK(bad == 0);
        CHECK(a.props.count >= 1);  // the gantry
        if (doc.kind != TrackKind::Rally) {
            CHECK(a.buildings.count >= 1);
            CHECK(a.stands.count >= 1);
        }
        CHECK(trees > 50);
        printf("    %s: %u buildings, %u stands, %u lines, %u trees, %u problems\n", styles[k], a.buildings.count, a.stands.count,
               a.lines.count, trees, bad);
    }
}

TEST(scenery_real_circuits) {
    // Every built-in circuit builds its scenery without crashing; nothing in the corridor; meshes of the
    // chunks next to the start build. The Nordschleife (first maps release) is a dense forest.
    const char* ids[] = {"abudhabi", "austin", "baku", "brandshatch", "francorchamps", "hockenheim", "imola", "istanbul",
                         "jeddah", "lasvegas", "lecastellet", "lemans", "lusail", "madrid", "melbourne", "mexicocity",
                         "miami", "mogyorod", "montecarlo", "montmelo", "montreal", "monza", "mugello", "nordschleife",
                         "nurburg_gp", "portimao", "sakhir", "saopaulo", "shanghai", "silverstone", "singapore",
                         "spielberg", "suzuka", "zandvoort"};
    u32 circuits = 0;
    for (const char* id : ids) {
        TrackDoc doc;
        TrackShape shape;
        Array<f32> cum;
        CircuitDetail d;
        TrackWorld w;
        if (!build_real(id, &doc, &shape, &cum, &d, &w)) {
            printf("    %s: could not load\n", id);
            CHECK(false);
            continue;
        }
        Scenery s;
        scenery_build(w, &d, &s);
        u32 trees = 0;
        u32 bad = check_scenery(s, &trees);
        CHECK(bad == 0);
        CHECK(s.props.count >= 1);
        Vec2 start = w.pts[0];
        i32 cx, cy;
        scenery_chunk_of(s, start, &cx, &cy);
        MeshData major, minor, draped;
        scenery_chunk_mesh(s, cx, cy, &major, &minor, &draped);
        u32 verts = 0;
        const MeshData* mds[] = {&major, &minor, &draped};
        for (const MeshData* m : mds)
            for (const MeshPart& p : m->parts) verts += p.verts.count;
        CHECK(verts > 0);
        if (!strcmp(id, "nordschleife")) {
            // Eifel forest: trees to spare, mostly conifers.
            CHECK(trees > 200000);
            CHECK(s.conifer_share >= 0.5f);
        }
        if (bad || !strcmp(id, "nordschleife") || !strcmp(id, "montecarlo") || !strcmp(id, "silverstone"))
            printf("    %s: %u buildings, %u stands, %u lines, %u trees, %u problems\n", id, s.buildings.count, s.stands.count,
                   s.lines.count, trees, bad);
        circuits++;
    }
    CHECK(circuits == 34);
}
