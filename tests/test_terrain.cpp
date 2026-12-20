// Tests for the circuit detail decoder, track elevation, the terrain and its meshes.
#include "../engine/io/json.h"
#include "../game/track/circuit_detail.h"
#include "../game/track/generators.h"
#include "../game/track/terrain.h"
#include "../game/track/terrain_mesh.h"
#include "../game/track/track_world.h"
#include "../game/vehicle/autopilot.h"
#include "../game/vehicle/car.h"
#include "test.h"
#include "test_circuits.h"

#include <stdio.h>
#include <time.h>

namespace {

f32 max_grade(const TrackWorld& w) {
    f32 g = 0;
    for (u32 k = 0; k < w.segment_count(); k++) {
        u32 j = k + 1 < w.pts.count ? k + 1 : 0;
        g = Max(g, fabsf(w.height[j] - w.height[k]) / Max(w.cum[k + 1] - w.cum[k], 0.01f));
    }
    return g;
}

// The terrain meets the run-off's outer edge and stays under the road (every 10th point). Beside an
// underpass's trench (track_structures.h) the land is cut on purpose: those edge samples are skipped.
bool near_trench(const TrackWorld& w, Vec2 q) {
    for (const TrackStructure& s : w.structures) {
        if (s.kind != TrackStructKind::Underpass) continue;
        for (u32 k = 0; k < s.count; k += 2)
            if (distance(w.struct_pts[s.first + k].p, q) < s.half_w + 16.0f) return true;
    }
    return false;
}

void check_terrain_meets_road(const TrackWorld& w, u32* bad_edge, u32* bad_under) {
    *bad_edge = *bad_under = 0;
    for (u32 i = 0; i < w.pts.count; i += 10) {
        Vec2 r(w.dir[i].y, -w.dir[i].x);
        f32 h_under = terrain_height(w.terrain, w.pts[i]);
        if (h_under > w.height[i] - 0.02f) (*bad_under)++;
        // Bridge decks span open ground and tunnels are covered: the land does not meet their edges.
        if (i < w.part.count && w.part[i] != (u8)TrackPart::Ground) continue;
        for (int sd = 0; sd < 2; sd++) {
            const TrackSide& t = w.side[sd][i];
            if (t.limit < t.outer + 8.0f) continue;  // another road right there
            Vec2 q = w.pts[i] + r * ((sd ? 1.0f : -1.0f) * (t.outer + 0.5f));
            if (near_trench(w, q)) continue;
            if (fabsf(terrain_height(w.terrain, q) - t.edge_h) > 0.25f) (*bad_edge)++;
        }
    }
}

}  // namespace

TEST(detail_parse_encodings) {
    const char* text =
        "{\"format\":\"drawit-circuit-detail\",\"version\":1,\"id\":\"x\",\"name\":\"X\",\"attribution\":\"A\","
        "\"area\":[-10,-20,30,40],\"geometry_encoding\":\"dm-delta\","
        "\"elevation\":{\"start_line_m\":100.5,\"sea_level_m\":-28,\"grid\":{\"x0\":-10,\"y0\":-20,\"step\":30,\"cols\":3,\"rows\":2,"
        "\"encoding\":\"dm-row-delta\",\"h\":[10,5,-20,-30,0,1]},\"track_h\":[0,1.5,-2]},"
        "\"track\":{\"track_bridges\":[{\"s0\":5,\"s1\":20,\"t\":\"bridge\"}],"
        "\"crossings\":[{\"s\":7,\"x\":1,\"y\":2,\"kind\":\"over\",\"what\":\"road\",\"t\":\"primary\"}]},"
        "\"buildings\":[{\"p\":[0,0,100,0,0,100],\"h\":12.5,\"holes\":[[10,10,5,0,0,5]]}],"
        "\"roads\":[{\"p\":[1,2,3,4],\"t\":\"tertiary\",\"w\":7,\"bridge\":1}],"
        "\"landuse\":[{\"p\":[0,0,50,0,0,50],\"t\":\"grass\"},{\"p\":[0,0,10,0,10,10,0,10],\"t\":\"pier\"}],"
        "\"trees\":{\"areas\":[],\"rows\":[],\"points\":[10,20,5,5]},\"water\":{\"areas\":[],\"lines\":[],\"coast\":[]}}";
    CircuitDetail d;
    StrBuf err;
    CHECK(circuit_detail_parse(Str(text), &d, &err));
    CHECK(d.valid && str_eq(d.attribution.str(), "A"));
    CHECK(d.start_line_m == 100.5f && d.sea_level_m == -28.0f);
    CHECK(d.has_grid && d.cols == 3 && d.rows == 2);
    // Rows of decimetre deltas: 10, 15, -5 / -30, -30, -29 -> metres.
    CHECK_NEAR(d.grid_h[0], 1.0f, 1e-5f);
    CHECK_NEAR(d.grid_h[1], 1.5f, 1e-5f);
    CHECK_NEAR(d.grid_h[2], -0.5f, 1e-5f);
    CHECK_NEAR(d.grid_h[3], -3.0f, 1e-5f);
    CHECK_NEAR(d.grid_h[5], -2.9f, 1e-5f);
    CHECK_NEAR(circuit_detail_grid_height(d, Vec2(5, -20)), 1.25f, 1e-4f);
    CHECK(d.track_h.count == 3 && d.track_h[1] == 1.5f);
    CHECK(d.track_bridges.count == 1 && str_eq(circuit_detail_type(d, d.track_bridges[0].type), "bridge"));
    CHECK(d.crossings.count == 1 && d.crossings[0].over);
    u32 buildings = 0, roads = 0, polys = 0, lines = 0;
    for (const DetailShape& s : d.shapes) {
        if (s.layer == DetailLayer::Building) {
            buildings++;
            CHECK(s.count == 3 && s.hole_count == 1 && s.h == 12.5f);
            CHECK(d.pts[s.first + 1] == Vec2(10.0f, 0.0f) && d.pts[s.first + 2] == Vec2(10.0f, 10.0f));
            const DetailRing& r = d.rings[s.hole_first];
            CHECK(r.count == 3 && d.pts[r.first] == Vec2(1.0f, 1.0f));
        }
        if (s.layer == DetailLayer::Road) {
            roads++;
            CHECK(s.bridge == 1 && s.w == 7.0f && d.pts[s.first + 1] == Vec2(0.4f, 0.6f));
        }
        if (s.layer == DetailLayer::Landuse) (s.area ? polys : lines)++;
    }
    CHECK(buildings == 1 && roads == 1 && polys == 1 && lines == 1);
    CHECK(d.tree_points.count == 2);
    CHECK(!circuit_detail_parse(Str("{\"format\":\"drawit-track\"}"), &d, &err));
}

TEST(terrain_hills_and_flat) {
    // Generated tracks stand on rolling hills by default: the road follows them, gently.
    TrackDoc doc;
    track_generate(TrackGenerator::GrandPrix, 3, &doc);
    TrackShape shape;
    TrackWorld w;
    CHECK(track_build(doc, &shape) && track_world_build(doc, shape, &w));
    CHECK(w.terrain.mode == TerrainMode::Hills);
    f32 lo = 1e30f, hi = -1e30f;
    for (f32 h : w.height) {
        lo = Min(lo, h);
        hi = Max(hi, h);
    }
    printf("    GP seed 3 on hills: road %.1f..%.1f m, steepest %.1f %%\n", (f64)lo, (f64)hi, (f64)(max_grade(w) * 100.0f));
    CHECK(hi - lo > 2.0f);
    CHECK(max_grade(w) <= 0.12f + 0.066f);
    u32 bad_edge, bad_under;
    check_terrain_meets_road(w, &bad_edge, &bad_under);
    CHECK(bad_edge == 0 && bad_under == 0);
    // Off the track the ground query is the terrain (with a normal that matches its slope).
    GroundHit gh;
    Vec2 far = w.pts[0] + Vec2(w.dir[0].y, -w.dir[0].x) * (w.side[1][0].outer + 60.0f);
    Vec3 p = track_to_world(far);
    p.y = 1000.0f;
    CHECK(track_world_sample(w, p, &gh));
    CHECK_NEAR(gh.height, terrain_height(w.terrain, far), 1e-4f);
    CHECK(gh.surface == Surface::Grass && gh.normal.y > 0.8f);
    // Flat: everything at 0.
    doc.terrain = (u8)TerrainStyle::Flat;
    TrackWorld f;
    CHECK(track_world_build(doc, shape, &f));
    bool zero = true;
    for (f32 h : f.height) zero = zero && h == 0.0f;
    CHECK(zero == (f.levels.count == 0));
    CHECK(terrain_height(f.terrain, far) == 0.0f);
    // Saved and shared.
    StrBuf js, code;
    track_to_json(doc, &js);
    TrackDoc back;
    CHECK(track_from_json(js.str(), &back) && back.terrain == 1);
    track_to_share_code(doc, &code);
    CHECK(track_from_share_code(code.str(), &back) && back.terrain == 1);
    doc.terrain = 0;
    track_to_share_code(doc, &code);
    CHECK(track_from_share_code(code.str(), &back) && back.terrain == 0);
}

TEST(terrain_real_circuits) {
    // Spa-Francorchamps and the Nordschleife with their real heights: the road follows the detail file,
    // the gradient stays capped and the terrain meets the run-off.
    const char* ids[] = {"francorchamps", "nordschleife", "suzuka", "montecarlo"};
    for (const char* id : ids) {
        TrackDoc doc;
        Array<f32> cum;
        CircuitDetail d;
        if (!test_load_circuit(id, &doc, &cum, &d)) {
            printf("    %s: data not found, skipped\n", id);
            continue;
        }
        TrackShape shape;
        CHECK(track_build(doc, &shape));
        TrackLand land;
        land.detail = &d;
        land.pivot = shape.pivot;
        land.scale = shape.scale;
        land.layout_cum = cum.data;
        land.layout_count = cum.count - 1;
        TrackWorld w;
        clock_t t0 = clock();
        CHECK(track_world_build(doc, shape, &w, &land));
        f64 ms = (f64)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC;
        CHECK(w.terrain.mode == TerrainMode::Real);
        f32 lo = 1e30f, hi = -1e30f;
        for (f32 h : w.height) {
            lo = Min(lo, h);
            hi = Max(hi, h);
        }
        f32 dlo = 1e30f, dhi = -1e30f;
        for (f32 h : d.track_h) {
            dlo = Min(dlo, h);
            dhi = Max(dhi, h);
        }
        u32 bad_edge, bad_under;
        check_terrain_meets_road(w, &bad_edge, &bad_under);
        printf("    %s: road %.1f..%.1f m (file %.1f..%.1f), steepest %.1f %%, %u crossings, terrain misses %u / %u, %.0f ms\n", id,
               (f64)lo, (f64)hi, (f64)dlo, (f64)dhi, (f64)(max_grade(w) * 100.0f), w.levels.count, bad_edge, bad_under, ms);
        CHECK(fabsf(lo - dlo) < 6.0f && fabsf(hi - dhi) < 6.0f);
        CHECK(max_grade(w) <= 0.20f + 0.066f);
        CHECK(bad_edge <= w.pts.count / 200 && bad_under == 0);
        for (const TrackLevelCrossing& lc : w.levels) CHECK(lc.h_over - lc.h_under >= TRACK_BRIDGE_CLEARANCE - 0.01f);
        // The start line is where the file's heights start (0).
        CHECK(fabsf(track_height_at(w, 0.0f)) < 2.0f);
    }
}

TEST(terrain_patch_meshes) {
    TrackDoc doc;
    track_generate(TrackGenerator::Flowing, 2, &doc);
    TrackShape shape;
    TrackWorld w;
    CHECK(track_build(doc, &shape) && track_world_build(doc, shape, &w));
    TerrainLayout L;
    terrain_layout(w.terrain, &L);
    CHECK(L.levels >= 3 && L.root_size >= (w.terrain.area_max.x - w.terrain.area_min.x));
    // A leaf on the start line and the far ring: finite, up-facing, on the height function.
    Vec2 c = w.pts[0];
    f32 leaf = L.root_size / (f32)(1 << (L.levels - 1));
    i32 lx = (i32)floorf((c.x - L.origin.x) / leaf), ly = (i32)floorf((c.y - L.origin.y) / leaf);
    MeshData m;
    terrain_patch_build(w, L, L.levels - 1, lx, ly, &m);
    CHECK(m.parts.count == 1 && m.parts[0].material == MeshMaterial::Terrain);
    const MeshPart& p = m.parts[0];
    CHECK(p.verts.count == (u32)((TERRAIN_PATCH_CELLS + 1) * (TERRAIN_PATCH_CELLS + 1) + 4 * (TERRAIN_PATCH_CELLS + 1)));
    bool ok = true;
    for (u32 i = 0; i < (u32)((TERRAIN_PATCH_CELLS + 1) * (TERRAIN_PATCH_CELLS + 1)); i++) {
        const MeshVertex& v = p.verts[i];
        ok = ok && isfinite(v.pos.y) && v.normal.y > 0.0f &&
             fabsf(v.pos.y - terrain_height(w.terrain, world_to_track(v.pos))) < 1e-3f;
    }
    CHECK(ok);
    u32 up = 0;
    for (u32 t = 0; t + 2 < (u32)(TERRAIN_PATCH_CELLS * TERRAIN_PATCH_CELLS * 6); t += 3) {
        Vec3 a = p.verts[p.indices[t]].pos, b = p.verts[p.indices[t + 1]].pos, cc = p.verts[p.indices[t + 2]].pos;
        up += cross(b - a, cc - a).y > 0.0f ? 1 : 0;
    }
    CHECK(up == (u32)(TERRAIN_PATCH_CELLS * TERRAIN_PATCH_CELLS * 2));
    MeshData far;
    terrain_far_build(w, L, &far);
    CHECK(far.parts.count == 1 && far.parts[0].indices.count > 1000);
    f32 top = -1e30f;
    for (const MeshVertex& v : far.parts[0].verts) top = Max(top, v.pos.y);
    printf("    far ring: %u vertices, highest %.0f m\n", far.parts[0].verts.count, (f64)top);
    CHECK(top > 50.0f);
}

TEST(terrain_car_climbs_and_crests) {
    // Standard ground following on a hilly track: the car stays on the road surface (no sinking, no
    // floating beyond the crest pop), and is never long in the air.
    TrackDoc doc;
    track_generate(TrackGenerator::GrandPrix, 3, &doc);
    TrackShape shape;
    TrackWorld w;
    CHECK(track_build(doc, &shape) && track_world_build(doc, shape, &w));
    Ground g = track_world_ground(&w);
    Vec3 pos;
    f32 heading;
    track_grid_slot(w, 0, &pos, &heading);
    CarState s;
    car_reset(&s, CarClass::Formula, pos, heading, g);
    CHECK_NEAR(s.pos.y - car_params(CarClass::Formula).cog_height, pos.y, 0.05f);
    Autopilot ap;
    Array<Vec2> line;
    for (Vec2 q : w.pts) {
        Vec3 wp = track_to_world(q);
        line.push(Vec2(wp.x, wp.z));
    }
    autopilot_init(&ap, line.data, line.count, w.closed, w.width, CarClass::Formula);
    autopilot_plan(&ap);
    f32 worst_sink = 0, worst_float = 0, max_air = 0, climbed = 0, last_y = s.pos.y, lo = 1e30f, hi = -1e30f;
    for (u32 tick = 0; tick < 120 * 40; tick++) {
        CarInput in = autopilot_drive(&ap, s);
        car_step(&s, CarClass::Formula, Handling::Standard, ap.assists, in, g);
        GroundHit gh;
        g.sample(g.user, s.pos, &gh);
        worst_sink = Max(worst_sink, gh.height + car_params(CarClass::Formula).cog_height - 0.05f - s.pos.y);
        worst_float = Max(worst_float, s.pos.y - gh.height - car_params(CarClass::Formula).cog_height);
        lo = Min(lo, gh.height);
        hi = Max(hi, gh.height);
        max_air = Max(max_air, s.air_time);
        climbed += fabsf(s.pos.y - last_y);
        last_y = s.pos.y;
    }
    printf("    hills drive: ground %.1f..%.1f m, up and down %.1f m, worst sink %.3f m, float %.3f m, longest air %.2f s, %.0f km/h\n",
           (f64)lo, (f64)hi, (f64)climbed, (f64)worst_sink, (f64)worst_float, (f64)max_air, (f64)s.speed_kmh);
    CHECK(hi - lo > 2.0f && climbed > hi - lo);
    CHECK(worst_float < 0.5f);
    CHECK(worst_sink < 0.05f);
    CHECK(max_air < 1.0f);
}

TEST(landscape_file) {
    const char* text =
        "{\"region\": \"Test hills\", \"ground\": {\"grass\": [60, 110, 40], \"urban\": [150, 140, 130], \"untagged\": \"forest\"},"
        " \"trees\": {\"species\": [{\"kind\": \"spruce\", \"share\": 0.6}, {\"kind\": \"beech\", \"share\": 0.3},"
        " {\"kind\": \"baobab\", \"share\": 0.5}, {\"kind\": \"spruce\", \"share\": 0.1}], \"density\": 1.2, \"clumped\": true},"
        " \"canopy\": {\"far\": [40, 60, 30]}, \"buildings\": {\"walls\": [[200, 200, 190], [1, 2]], \"roof_style\": \"mixed\","
        " \"pitched_share\": 0.4}, \"haze\": {\"density\": 0.0002, \"color\": [200, 210, 230]}, \"water\": [30, 50, 60],"
        " \"unknown\": 5}";
    Landscape l;
    StrBuf err;
    CHECK(landscape_parse(text, &l, &err));
    CHECK(l.valid && str_eq(l.region.str(), "Test hills"));
    CHECK(l.ground_set == ((1u << (int)LandscapeGround::Grass) | (1u << (int)LandscapeGround::Urban)));
    CHECK(l.untagged == LandscapeUntagged::Forest);
    CHECK(l.species.count == 2);  // the unknown kind is skipped, spruce twice adds up
    if (l.species.count == 2) {
        CHECK(l.species[0].kind == TreeSpecies::Spruce);
        CHECK_NEAR(l.species[0].share, 0.7f, 1e-4f);
        CHECK_NEAR(l.species[0].share + l.species[1].share, 1.0f, 1e-4f);
    }
    CHECK_NEAR(l.tree_density, 1.2f, 1e-5f);
    CHECK(l.clumped == 1 && l.has_canopy_far && !l.has_canopy_near);
    CHECK(l.wall_count == 1 && l.roof_count == 0 && l.roof_style == 2);
    CHECK_NEAR(l.pitched_share, 0.4f, 1e-5f);
    CHECK(l.has_haze_color && l.has_water && !l.has_sky_tint);
    Landscape bad;
    CHECK(!landscape_parse("[1, 2]", &bad, &err));

    // Ground colours are what the land shows: the terrain turns them into tints that give them back.
    TrackTerrain t;
    t.mode = TerrainMode::Real;
    terrain_apply_landscape(&t, l);
    CHECK(t.landscape == TerrainLandscape::ForestHills);
    CHECK(t.needle_share > 0.69f && t.needle_share < 0.71f);
    Vec3 g = terrain_ground_color(t, TerrainLand::Grass);
    CHECK_NEAR(g.x, 60.0f / 255.0f, 0.01f);
    CHECK_NEAR(g.y, 110.0f / 255.0f, 0.01f);
    CHECK_NEAR(g.z, 40.0f / 255.0f, 0.01f);
    Vec3 u = terrain_ground_color(t, TerrainLand::Residential);
    CHECK_NEAR(u.x, 150.0f / 255.0f, 0.01f);

    // The shipped landscape files parse (every built-in circuit has one).
    const char* ids[] = {"abudhabi", "austin",     "baku",         "brandshatch", "francorchamps", "hockenheim", "imola",
                         "istanbul", "jeddah",     "lasvegas",     "lecastellet", "lemans",        "lusail",     "madrid",
                         "melbourne", "mexicocity", "miami",       "mogyorod",    "montecarlo",    "montmelo",   "montreal",
                         "monza",    "mugello",    "nordschleife", "nurburg_gp",  "portimao",      "sakhir",     "saopaulo",
                         "shanghai", "silverstone", "singapore",   "spielberg",   "suzuka",        "zandvoort"};
    for (const char* id : ids) {
        StrBuf path = str_format("%s/data/tracks/world/landscape/%s.json", DRAWIT_SOURCE_DIR, id);
        StrBuf file;
        CHECK(test_read_file(path.c_str(), &file));
        Landscape fl;
        bool ok = landscape_parse(file.str(), &fl, &err) && fl.ground_set && fl.species.count;
        if (!ok) printf("    landscape %s: %s\n", id, err.c_str());
        CHECK(ok);
    }

    // Verges, office and flat-roof colours.
    Landscape street;
    CHECK(landscape_parse("{\"ground\": {\"grass\": [90, 100, 60], \"verge\": \"paved\"},"
                          " \"buildings\": {\"offices\": [[60, 70, 80], [120, 120, 125]], \"flat_roofs\": [[150, 60, 40]]}}",
                          &street, &err));
    CHECK(street.verge == LandscapeVerge::Paved && street.office_count == 2 && street.flat_roof_count == 1);
    Landscape desert;
    CHECK(landscape_parse("{\"verge\": \"sand\"}", &desert, &err) && desert.verge == LandscapeVerge::Sand);
    TrackTerrain vt;
    vt.mode = TerrainMode::Real;
    terrain_apply_landscape(&vt, street);
    u32 vc = 0, vb = 0;
    CHECK(terrain_verge_look(vt, &vc, &vb));
    CHECK(((vb >> 16) & 255u) > 200u);  // paved: mostly the asphalt texture
    TrackTerrain plain;
    plain.mode = TerrainMode::Real;
    CHECK(!terrain_verge_look(plain, &vc, &vb));  // no file: the plain lawn

    // Light, dry ground beyond the grass texture's own colour: more earth in the mix, a brighter tint.
    Landscape dry;
    CHECK(landscape_parse("{\"ground\": {\"meadow\": [196, 178, 120]}}", &dry, &err));
    TrackTerrain d;
    d.mode = TerrainMode::Real;
    terrain_apply_landscape(&d, dry);
    Vec3 m = terrain_ground_color(d, TerrainLand::Meadow);
    CHECK_NEAR(m.x, 196.0f / 255.0f, 0.02f);
    CHECK_NEAR(m.y, 178.0f / 255.0f, 0.02f);
    CHECK_NEAR(m.z, 120.0f / 255.0f, 0.02f);
    CHECK(d.landscape == TerrainLandscape::Temperate);  // no "untagged": the preset stays
}
