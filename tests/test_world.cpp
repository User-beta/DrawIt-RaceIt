// Tests for the track world (layout, ground and track-space queries), track meshes, lap timing and
// ghosts.
#include "../game/race/drive_session.h"
#include "../game/race/ghost.h"
#include "../game/race/timing.h"
#include "../engine/io/sharecode.h"
#include "../game/unlock_code.h"
#include "../game/vehicle/autopilot.h"
#include "../game/track/generators.h"
#include "../game/track/track_mesh.h"
#include "../game/track/track_world.h"
#include "test.h"

#include <stdio.h>
#include <string.h>

namespace {

bool finite3(Vec3 v) { return isfinite(v.x) && isfinite(v.y) && isfinite(v.z); }
bool finite2v(Vec2 v) { return isfinite(v.x) && isfinite(v.y); }

// Lap-distance difference with wrapping on loops.
f32 s_diff(const TrackWorld& w, f32 a, f32 b) {
    f32 d = a - b;
    if (w.closed) {
        d = fmodf(d, w.length);
        if (d > w.length * 0.5f) d -= w.length;
        if (d < -w.length * 0.5f) d += w.length;
    }
    return fabsf(d);
}

bool build_world(TrackDoc* doc, TrackShape* shape, TrackWorld* world) {
    if (!track_build(*doc, shape)) return false;
    return track_world_build(*doc, *shape, world);
}

void make_figure8(TrackDoc* doc) {
    doc->kind = TrackKind::Circuit;
    doc->length_m = 3000;
    doc->width_m = 12;
    doc->ctrl.clear();
    for (u32 i = 0; i < 16; i++) {
        f32 a = TAU * ((f32)i + 0.3f) / 16.0f;
        doc->ctrl.push(Vec2(400 * cosf(a), 200 * sinf(2 * a)));
    }
}

void make_circle(TrackDoc* doc, f32 radius, bool ccw) {
    doc->kind = TrackKind::Circuit;
    doc->width_m = 12;
    doc->length_m = TAU * radius;
    doc->smoothing = 0.0f;
    doc->ctrl.clear();
    for (u32 i = 0; i < 24; i++) {
        f32 a = TAU * (f32)i / 24.0f * (ccw ? 1.0f : -1.0f);
        doc->ctrl.push(Vec2(radius * cosf(a), radius * sinf(a)));
    }
}

// Common checks of a built world: finite data, the road free of barriers, sane surfaces.
void check_world(const TrackWorld& w, const char* what) {
    bool ok = true;
    for (u32 i = 0; i < w.pts.count; i++) {
        ok = ok && finite2v(w.pts[i]) && finite2v(w.dir[i]);
        for (int sd = 0; sd < 2; sd++) {
            const TrackSide& t = w.side[sd][i];
            ok = ok && isfinite(t.limit) && isfinite(t.wall) && isfinite(t.outer) && isfinite(t.fold);
            // A barrier never stands on the road or the kerb.
            if (t.wall > 0.0f) ok = ok && t.wall >= w.half_width + 1.5f;
        }
    }
    CHECK(ok);
    CHECK(w.walls.count > 0);
    // No barrier anywhere across the road: a circle as wide as the road, centred on the centre line
    // every metre, touches nothing (also at crossings, where barriers are cut).
    Ground g = track_world_ground((TrackWorld*)&w);
    u32 contacts = 0, not_road = 0;
    f32 lo = w.closed ? 0.0f : -TRACK_RALLY_BACK + w.half_width + 0.5f;  // clear of the end barriers
    f32 hi = w.closed ? w.length : w.length + TRACK_RALLY_RUNOUT - w.half_width - 0.5f;
    for (f32 s = lo; s < hi; s += 1.0f) {
        Vec3 p, f, r;
        track_frame(w, s, &p, &f, &r);
        WallHit wh;
        if (g.wall(g.user, p, w.half_width - 0.05f, &wh)) {
            if (contacts < 3) printf("    %s: barrier on the road at s=%.1f\n", what, (double)s);
            contacts++;
        }
        GroundHit gh;
        g.sample(g.user, p, &gh);
        Surface want = w.kind == TrackKind::Rally ? Surface::Dirt : Surface::Asphalt;
        // On the road at its own height (track_frame gives the road height; at a crossing p.y picks
        // this road's layer).
        if (gh.surface != want || fabsf(gh.height - p.y) > 1e-3f) {
            if (not_road < 2) printf("    %s: s=%.1f surface %d height %.3f road %.3f\n", what, (double)s, (int)gh.surface, (double)gh.height, (double)p.y);
            not_road++;
        }
    }
    CHECK(contacts == 0);
    CHECK(not_road == 0);
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// World

TEST(world_all_generators) {
    for (u32 gi = 0; gi < (u32)TrackGenerator::Count; gi++) {
        for (u32 seed = 1; seed <= 3; seed++) {
            TrackDoc doc;
            track_generate((TrackGenerator)gi, seed * 7919u, &doc);
            TrackShape shape;
            TrackWorld w;
            bool built = build_world(&doc, &shape, &w);
            CHECK(built);
            if (!built) continue;
            CHECK(w.closed == (doc.kind != TrackKind::Rally));
            CHECK(fabsf(w.length - shape.length) < 1e-3f);
            check_world(w, generator_name((TrackGenerator)gi));
            // Grid slots are on the road and finite.
            for (u32 slot = 0; slot < (doc.kind == TrackKind::Rally ? 2u : 20u); slot++) {
                Vec3 p;
                f32 h;
                track_grid_slot(w, slot, &p, &h);
                CHECK(finite3(p) && isfinite(h));
                TrackPos tp = track_locate(w, p, TRACK_NO_HINT);
                CHECK(tp.on_road);
            }
        }
    }
}

TEST(world_layout_features) {
    // A grand prix layout has kerbs, gravel and wider run-off on the outside of fast corners.
    TrackDoc doc;
    track_generate(TrackGenerator::GrandPrix, 3, &doc);
    TrackShape shape;
    TrackWorld w;
    CHECK(build_world(&doc, &shape, &w));
    u32 kerbs = 0, gravel = 0, walls = 0;
    for (int sd = 0; sd < 2; sd++)
        for (const TrackSide& t : w.side[sd]) {
            kerbs += t.kerb;
            gravel += t.gravel;
            walls += t.wall > 0.0f ? 1 : 0;
        }
    CHECK(kerbs > 0 && gravel > 0 && walls > w.pts.count);
    // Surfaces seen from a point beside a kerb / in a gravel trap.
    Ground g = track_world_ground(&w);
    bool saw_kerb = false, saw_gravel = false, saw_grass = false;
    for (u32 i = 0; i < w.pts.count; i += 3)
        for (int sd = 0; sd < 2; sd++) {
            const TrackSide& t = w.side[sd][i];
            Vec2 rdir = Vec2(w.dir[i].y, -w.dir[i].x) * (sd ? 1.0f : -1.0f);
            GroundHit h;
            if (t.kerb) {
                g.sample(g.user, track_to_world(w.pts[i] + rdir * (w.half_width + 0.6f)), &h);
                saw_kerb = saw_kerb || (h.surface == Surface::Kerb && h.height > 0.0f);
            }
            if (t.gravel) {
                g.sample(g.user, track_to_world(w.pts[i] + rdir * (w.gravel_from + 0.5f)), &h);
                saw_gravel = saw_gravel || h.surface == Surface::Gravel;
            }
            g.sample(g.user, track_to_world(w.pts[i] + rdir * (w.half_width + 3.0f)), &h);
            saw_grass = saw_grass || h.surface == Surface::Grass;
        }
    CHECK(saw_kerb && saw_gravel && saw_grass);
    // Walls stop a car that drives across the run-off.
    WallHit wh;
    bool hit = false;
    for (u32 i = 0; i < w.pts.count && !hit; i += 5) {
        const TrackSide& t = w.side[1][i];
        if (t.wall <= 0.0f) continue;
        Vec2 rdir(w.dir[i].y, -w.dir[i].x);
        Vec3 p = track_to_world(w.pts[i] + rdir * (t.wall - 0.5f));
        hit = g.wall(g.user, p, 1.0f, &wh);
        if (hit) {
            CHECK_NEAR(length(wh.push), 0.5f, 0.05f);
            // The normal points back to the track (towards the centre line).
            Vec3 to_centre = track_to_world(w.pts[i]) - p;
            CHECK(dot(wh.normal, to_centre) > 0.0f);
            CHECK(fabsf(wh.normal.y) < 1e-6f);
        }
    }
    CHECK(hit);
}

TEST(world_handedness) {
    // An anticlockwise circle (x east, y north) turns left: in 3D the driver must turn left too.
    for (int ccw = 0; ccw < 2; ccw++) {
        TrackDoc doc;
        make_circle(&doc, 200, ccw != 0);
        TrackShape shape;
        TrackWorld w;
        CHECK(build_world(&doc, &shape, &w));
        Vec3 p0, f0, r0, p1, f1, r1;
        track_frame(w, 100, &p0, &f0, &r0);
        track_frame(w, 110, &p1, &f1, &r1);
        f32 turn = cross(f0, f1).y;  // > 0: turning left (towards the driver's left, +Y up)
        CHECK(ccw ? turn > 0.0f : turn < 0.0f);
        // Right = forward x up.
        Vec3 r = cross(f0, Vec3(0, 1, 0));
        CHECK_NEAR(dot(r, r0), 1.0f, 1e-4f);
        // Seen from above with +X right and -Z up, the 3D loop has the same winding as the 2D one:
        // the 2D point (x, y) is drawn at screen (x, y) = world (x, -z).
        CHECK_NEAR(world_to_track(track_to_world(Vec2(3, 4))).y, 4.0f, 0);
        // Lateral sign: a point on the right side gives positive lateral.
        TrackPos tp = track_locate(w, p0 + r0 * 2.0f, TRACK_NO_HINT);
        CHECK_NEAR(tp.lateral, 2.0f, 0.05f);
        // Grid heading matches the physics convention: forward = (sin h, 0, cos h).
        Vec3 gp, gf, gr;
        f32 h;
        track_grid_slot(w, 0, &gp, &h);
        track_frame(w, -6.0f, nullptr, &gf, &gr);
        CHECK_NEAR(sinf(h), gf.x, 1e-4f);
        CHECK_NEAR(cosf(h), gf.z, 1e-4f);
        // Slot 0 is ahead of slot 1, both behind the line.
        Vec3 gp1;
        track_grid_slot(w, 1, &gp1, &h);
        TrackPos a = track_locate(w, gp, TRACK_NO_HINT), b = track_locate(w, gp1, TRACK_NO_HINT);
        CHECK(a.s > w.length - 10.0f && b.s < a.s - 6.0f);
        CHECK(a.lateral < 0.0f && b.lateral > 0.0f);
    }
}

TEST(world_locate_round_trip) {
    TrackDoc doc;
    track_generate(TrackGenerator::Technical, 11, &doc);
    TrackShape shape;
    TrackWorld w;
    CHECK(build_world(&doc, &shape, &w));
    u32 hint = TRACK_NO_HINT, bad = 0;
    for (f32 s = 0; s < w.length; s += 1.7f) {
        Vec3 p, f, r;
        track_frame(w, s, &p, &f, &r);
        f32 lat = 3.0f * sinf(s * 0.01f);
        TrackPos tp = track_locate(w, p + r * lat, hint);
        hint = tp.index;
        if (s_diff(w, tp.s, s) > 0.5f || fabsf(tp.lateral - lat) > 0.3f || !tp.on_road) bad++;
        // Without a hint the answer is the same away from crossings.
        TrackPos g = track_locate(w, p + r * lat, TRACK_NO_HINT);
        if (s_diff(w, g.s, s) > 0.5f) bad++;
    }
    CHECK(bad == 0);
}

TEST(world_figure8_crossing) {
    TrackDoc doc;
    make_figure8(&doc);
    TrackShape shape;
    TrackWorld w;
    CHECK(build_world(&doc, &shape, &w));
    CHECK(shape.crossings.count == 1);
    check_world(w, "figure 8");
    const Crossing& c = shape.crossings[0];
    f32 sa = shape.cum[c.seg_a] + c.t_a * (shape.cum[c.seg_a + 1] - shape.cum[c.seg_a]);
    f32 sb = shape.cum[c.seg_b] + c.t_b * (shape.cum[c.seg_b + 1] - shape.cum[c.seg_b]);
    // Drive through the crossing on each road with hints: the position stays on that road.
    f32 starts[2] = {sa, sb};
    u32 bad = 0;
    for (int road = 0; road < 2; road++) {
        u32 hint = TRACK_NO_HINT;
        for (f32 s = starts[road] - 40.0f; s < starts[road] + 40.0f; s += 0.8f) {
            Vec3 p, f, r;
            track_frame(w, s, &p, &f, &r);
            TrackPos tp = track_locate(w, p + r * 1.5f, hint);
            hint = tp.index;
            if (s_diff(w, tp.s, s) > 0.5f) bad++;
        }
    }
    CHECK(bad == 0);
    // No flat crossing (user, 2026-12-12): one road goes over the other with the full clearance, and
    // each keeps its edge lines; the layer under a query follows its height.
    CHECK(w.levels.count == 1);
    const TrackLevelCrossing& lc = w.levels[0];
    CHECK(lc.h_over - lc.h_under >= TRACK_BRIDGE_CLEARANCE - 0.01f);
    CHECK_NEAR(track_height_at(w, lc.s_over), lc.h_over, 1e-3f);
    Ground g = track_world_ground(&w);
    GroundHit h;
    Vec3 at = track_to_world(c.pos);
    at.y = lc.h_under + 0.4f;
    g.sample(g.user, at, &h);
    CHECK(h.surface == Surface::Asphalt && fabsf(h.height - lc.h_under) < 0.05f);
    at.y = lc.h_over + 0.4f;
    g.sample(g.user, at, &h);
    CHECK(h.surface == Surface::Asphalt && fabsf(h.height - lc.h_over) < 0.05f);
    u32 near_lines = 0, near_pts = 0;
    for (u32 i = 0; i < w.pts.count; i++) {
        if (distance(w.pts[i], c.pos) > w.half_width * 0.5f) continue;
        near_pts++;
        near_lines += w.side[0][i].line + w.side[1][i].line;
    }
    CHECK(near_pts > 0 && near_lines == 2 * near_pts);
    // A barrier of the lower road does not touch a car on the bridge.
    WallHit wh;
    at.y = lc.h_over + 0.4f;
    CHECK(!g.wall(g.user, at, w.half_width - 0.5f, &wh));
    // The later road is drawn on top.
    f32 lift_b = 0, lift_a = 0;
    for (u32 i = 0; i < w.pts.count; i++) {
        if (s_diff(w, w.cum[i], sb) < 2.0f) lift_b = Max(lift_b, w.lift[i]);
        if (s_diff(w, w.cum[i], sa) < 2.0f) lift_a = Max(lift_a, w.lift[i]);
    }
    CHECK(lift_b > 0.0f && lift_a == 0.0f);
}

TEST(world_rally_ends) {
    TrackDoc doc;
    track_generate(TrackGenerator::RallyStage, 5, &doc);
    TrackShape shape;
    TrackWorld w;
    CHECK(build_world(&doc, &shape, &w));
    CHECK(!w.closed);
    // The road goes on behind A and past B, then a barrier closes it.
    Ground g = track_world_ground(&w);
    Vec3 p, f, r;
    WallHit wh;
    track_frame(w, -TRACK_RALLY_BACK + 0.5f, &p, &f, &r);
    CHECK(g.wall(g.user, p, 1.0f, &wh) && dot(wh.normal, f) > 0.9f);
    track_frame(w, w.length + TRACK_RALLY_RUNOUT - 0.5f, &p, &f, &r);
    CHECK(g.wall(g.user, p, 1.0f, &wh) && dot(wh.normal, f) < -0.9f);
    // Beyond B locate keeps counting.
    track_frame(w, w.length + 20.0f, &p, &f, &r);
    TrackPos tp = track_locate(w, p, TRACK_NO_HINT);
    CHECK_NEAR(tp.s, w.length + 20.0f, 0.5f);
    track_frame(w, -10.0f, &p, &f, &r);
    tp = track_locate(w, p, TRACK_NO_HINT);
    CHECK_NEAR(tp.s, -10.0f, 0.5f);
}

TEST(world_deterministic) {
    TrackDoc doc;
    track_generate(TrackGenerator::Street, 9, &doc);
    TrackShape shape;
    TrackWorld a, b;
    CHECK(build_world(&doc, &shape, &a));
    CHECK(track_world_build(doc, shape, &b));
    CHECK(a.walls.count == b.walls.count && memcmp(a.walls.data, b.walls.data, a.walls.bytes()) == 0);
    for (int sd = 0; sd < 2; sd++)
        CHECK(a.side[sd].count == b.side[sd].count && memcmp(a.side[sd].data, b.side[sd].data, a.side[sd].bytes()) == 0);
}

TEST(world_query_speed) {
    // 20 cars x 4 wheels x 120 Hz for 10 simulated seconds, plus wall queries: must be quick.
    TrackDoc doc;
    track_generate(TrackGenerator::GrandPrix, 21, &doc);
    TrackShape shape;
    TrackWorld w;
    CHECK(build_world(&doc, &shape, &w));
    Ground g = track_world_ground(&w);
    u32 hits = 0;
    for (u32 q = 0; q < 20 * 4 * 1200; q++) {
        Vec3 p, f, r;
        track_frame(w, (f32)q * 0.37f, &p, &f, &r);
        p += r * (((f32)(q % 29) - 14.0f) * 1.3f);
        GroundHit gh;
        WallHit wh;
        g.sample(g.user, p, &gh);
        hits += g.wall(g.user, p, 1.0f, &wh) ? 1 : 0;
    }
    CHECK(hits < 20 * 4 * 1200);
}

// ---------------------------------------------------------------------------------------------
// Mesh

TEST(mesh_sanity) {
    TrackDoc docs[3];
    track_generate(TrackGenerator::GrandPrix, 4, &docs[0]);
    make_figure8(&docs[1]);
    track_generate(TrackGenerator::RallyStage, 2, &docs[2]);
    for (TrackDoc& doc : docs) {
        TrackShape shape;
        TrackWorld w;
        CHECK(build_world(&doc, &shape, &w));
        MeshData m;
        track_mesh_build(w, &m);
        bool ok = true, road_up = true, has_road = false, has_barrier = false, has_line = false;
        for (const MeshPart& part : m.parts) {
            ok = ok && part.indices.count % 3 == 0 && part.verts.count > 0;
            for (const MeshVertex& v : part.verts)
                ok = ok && finite3(v.pos) && finite3(v.normal) && isfinite(v.u) && isfinite(v.v) &&
                     fabsf(length(v.normal) - 1.0f) < 1e-3f;
            for (u32 idx : part.indices) ok = ok && idx < part.verts.count;
            bool road = part.material == MeshMaterial::Asphalt || part.material == MeshMaterial::Dirt;
            has_road = has_road || road;
            has_barrier = has_barrier || part.material == MeshMaterial::Barrier;
            has_line = has_line || part.material == MeshMaterial::Line;
            if (road || part.material == MeshMaterial::Grass || part.material == MeshMaterial::Line) {
                // Up, tilted by the grade (and the run-off's cross slope).
                for (const MeshVertex& v : part.verts) road_up = road_up && v.normal.y > 0.9f;
                // Every triangle faces up (counter-clockwise seen from above).
                for (u32 t = 0; t + 2 < part.indices.count; t += 3) {
                    Vec3 a = part.verts[part.indices[t]].pos, b = part.verts[part.indices[t + 1]].pos,
                         c = part.verts[part.indices[t + 2]].pos;
                    road_up = road_up && cross(b - a, c - a).y > 0.0f;
                }
            }
        }
        CHECK(ok);
        CHECK(road_up);
        CHECK(has_road && has_barrier && has_line);
    }
}

// ---------------------------------------------------------------------------------------------
// Timing

namespace {

struct TimingRig {
    TrackWorld world;
    LapTimer timer;
    u32 tick = 0;
    void init(bool rally) {
        TrackDoc doc;
        TrackShape shape;
        if (rally) track_generate(TrackGenerator::RallyStage, 1, &doc);
        else make_circle(&doc, 160, true);
        track_build(doc, &shape);
        track_world_build(doc, shape, &world);
        lap_timer_init(&timer, world);
        tick = 1000;
    }
    void at(f32 s, f32 lateral = 0) {
        TrackPos p;
        p.s = s;
        if (world.closed) {
            p.s = fmodf(s, world.length);
            if (p.s < 0) p.s += world.length;
        }
        p.lateral = lateral;
        p.on_road = fabsf(lateral) <= world.half_width;
        lap_timer_update(&timer, tick, p);
        tick++;
    }
    // Drive from s0 to s1 at `speed` metres per tick; returns the events seen.
    u8 drive(f32 s0, f32 s1, f32 speed, f32 lateral = 0) {
        u8 ev = 0;
        f32 dir = s1 >= s0 ? 1.0f : -1.0f;
        u32 steps = (u32)(fabsf(s1 - s0) / speed + 0.5f);
        for (u32 k = 0; k <= steps; k++) {
            at(s0 + dir * speed * (f32)k, lateral);
            ev |= timer.events;
        }
        return ev;
    }
};

}  // namespace

TEST(timing_ms_from_ticks) {
    CHECK(ticks_to_ms(0) == 0);
    CHECK(ticks_to_ms(120) == 1000);
    CHECK(ticks_to_ms(1) == 8);
    CHECK(ticks_to_ms(3) == 25);
    CHECK(ticks_to_ms(120 * 3600) == 3600000);
}

TEST(timing_laps_and_sectors) {
    TimingRig rig;
    rig.init(false);
    f32 L = rig.world.length;
    // Flying start: nothing counts before the line.
    rig.drive(L - 50, L - 1, 1.0f);
    CHECK(rig.timer.state == LapState::Waiting && rig.timer.laps == 0);
    u8 ev = rig.drive(L - 0.5f, L + 2, 1.0f);  // over the line
    CHECK(ev & LAP_EVENT_STARTED);
    CHECK(rig.timer.state == LapState::Running);
    u32 start = rig.timer.lap_start_tick;
    // One full lap at 1 m / tick.
    ev = rig.drive(L + 3, 2 * L + 2, 1.0f);
    CHECK(ev & LAP_EVENT_COMPLETED);
    CHECK(rig.timer.laps == 1);
    CHECK(rig.timer.last_valid);
    u32 lap_ticks = rig.timer.lap_start_tick - start;
    CHECK(rig.timer.last_ms == ticks_to_ms(rig.timer.lap_start_tick) - ticks_to_ms(start));
    CHECK(lap_ticks >= (u32)L - 2 && lap_ticks <= (u32)L + 2);
    CHECK(rig.timer.last_sector_ms[0] + rig.timer.last_sector_ms[1] + rig.timer.last_sector_ms[2] == rig.timer.last_ms);
    CHECK(rig.timer.last_sector_ms[0] > 0 && rig.timer.last_sector_ms[1] > 0 && rig.timer.last_sector_ms[2] > 0);
    CHECK(rig.timer.best_ms == rig.timer.last_ms);
    // Second lap slower (0.8 m / tick): live delta grows positive, best stays.
    u32 best = rig.timer.best_ms;
    rig.drive(2 * L + 3, 2 * L + L * 0.5f, 0.8f);
    CHECK(rig.timer.has_delta && rig.timer.delta_ms > 0);
    i32 d_half = rig.timer.delta_ms;
    CHECK(d_half > (i32)(best * 0.25f * 0.5f * 0.5f));
    rig.drive(2 * L + L * 0.5f + 0.8f, 3 * L + 2, 0.8f);
    CHECK(rig.timer.laps == 2 && rig.timer.best_ms == best && rig.timer.last_ms > best);
}

TEST(timing_backwards_over_line) {
    TimingRig rig;
    rig.init(false);
    f32 L = rig.world.length;
    rig.drive(L - 20, L + 10, 1.0f);  // start lap 1
    CHECK(rig.timer.state == LapState::Running && rig.timer.laps == 0);
    // Back over the line and forwards again: no lap.
    u8 ev = rig.drive(L + 10, L - 15, 1.0f);
    ev |= rig.drive(L - 15, L + 20, 1.0f);
    CHECK(!(ev & LAP_EVENT_COMPLETED) && rig.timer.laps == 0);
    // Drive to 3/4 of the lap, reverse all the way back behind the line, cross it forwards: no lap.
    rig.drive(L + 20, L + L * 0.75f, 1.0f);
    CHECK(rig.timer.next == 2);
    ev = rig.drive(L + L * 0.75f, L - 10, 1.0f);
    CHECK(rig.timer.next == 0 && rig.timer.behind);
    ev |= rig.drive(L - 10, L + 30, 1.0f);
    CHECK(!(ev & LAP_EVENT_COMPLETED) && rig.timer.laps == 0);
    // Pure backwards laps never count either.
    ev = rig.drive(L + 30, -L + 40, 1.0f);
    CHECK(!(ev & LAP_EVENT_COMPLETED) && rig.timer.laps == 0 && rig.timer.behind);
    // Forwards: the first lap only brings the car back to the line, then one lap per lap.
    ev = rig.drive(-L + 40, 2 * L + 5, 1.0f);
    CHECK(rig.timer.laps == 2);
}

TEST(timing_track_limits) {
    // Going off never invalidates a lap (user, 2026-12-12); the physics slow the car instead.
    TimingRig rig;
    rig.init(false);
    f32 L = rig.world.length;
    f32 hw = rig.world.half_width;
    rig.drive(L - 5, L + 50, 1.0f);
    rig.drive(L + 51, L + 110, 1.0f, hw + 0.5f);
    rig.drive(L + 111, L + 170, 1.0f, hw + 5.0f);
    u8 ev = rig.drive(L + 171, L + 351, 1.0f, hw + 5.0f);  // 1.5 s fully off
    CHECK(!(ev & LAP_EVENT_INVALIDATED));
    CHECK(rig.timer.lap_valid);
    rig.drive(L + 352, 2 * L + 5, 1.0f);
    CHECK(rig.timer.laps == 1 && rig.timer.last_valid && rig.timer.best_ms == rig.timer.last_ms);
    CHECK(rig.timer.best_sector_ms[0] > 0 && rig.timer.best_sector_ms[2] > 0);
}

TEST(timing_standing_start) {
    TimingRig rig;
    rig.init(false);
    f32 L = rig.world.length;
    rig.at(L - 6);
    lap_timer_start(&rig.timer, rig.tick);
    u32 start = rig.tick;
    u8 ev = rig.drive(L - 6, L + 30, 0.5f);  // crossing the line right after the start is not a lap
    CHECK(!(ev & LAP_EVENT_COMPLETED) && rig.timer.laps == 0);
    rig.drive(L + 30.5f, 2 * L + 1, 0.5f);
    CHECK(rig.timer.laps == 1);
    CHECK(rig.timer.last_ms == ticks_to_ms(rig.timer.lap_start_tick) - ticks_to_ms(start));
}

TEST(timing_rally_run) {
    TimingRig rig;
    rig.init(true);
    f32 L = rig.world.length;
    CHECK(!rig.timer.closed);
    rig.drive(-10, -1, 1.0f);
    CHECK(rig.timer.state == LapState::Waiting);
    u8 ev = rig.drive(-0.5f, L / 3 + 1, 1.5f);
    CHECK((ev & LAP_EVENT_STARTED) && (ev & LAP_EVENT_SECTOR));
    ev = rig.drive(L / 3 + 2, L + 5, 1.5f);
    CHECK((ev & LAP_EVENT_FINISHED) && (ev & LAP_EVENT_COMPLETED));
    CHECK(rig.timer.state == LapState::Finished && rig.timer.laps == 1);
    u32 run = rig.timer.last_ms;
    CHECK(run > 0 && rig.timer.current_ms == run && rig.timer.best_ms == run);
    CHECK(rig.timer.last_sector_ms[0] + rig.timer.last_sector_ms[1] + rig.timer.last_sector_ms[2] == run);
    // Time stops at B.
    rig.drive(L + 6, L + 40, 1.0f);
    CHECK(rig.timer.current_ms == run && rig.timer.laps == 1);
}

// ---------------------------------------------------------------------------------------------
// Ghost

namespace {

GhostFrame pose_at(f32 s) {
    GhostFrame f;
    f.pos = Vec3(s, 0.5f, -s * 0.5f);
    f.rot = quat_axis_angle(Vec3(0, 1, 0), s * 0.01f);
    f.steer = 0.1f * sinf(s * 0.05f);
    f.wheel_spin = wrap_angle(s * 3.0f);
    return f;
}

}  // namespace

TEST(ghost_record_and_play) {
    TimingRig rig;
    rig.init(false);
    f32 L = rig.world.length;
    GhostRecorder rec;
    ghost_recorder_init(&rec, 1234, 2);
    // Two laps, the second faster; then a slower third.
    f32 speeds[3] = {1.0f, 1.25f, 0.9f};
    f32 s = L - 10;
    u32 best_changes = 0;
    for (int lap = 0; lap < 3; lap++) {
        f32 end = L * (f32)(lap + 2) + 1;
        while (s < end) {
            rig.at(s);
            ghost_recorder_update(&rec, rig.timer, rig.tick - 1, pose_at(s));
            best_changes += rec.best_changed ? 1 : 0;
            s += lap == 0 ? speeds[0] : speeds[lap];
        }
    }
    CHECK(rig.timer.laps == 3);
    CHECK(best_changes == 2);
    CHECK(rec.best.lap_ms == rig.timer.best_ms && rec.best.track_hash == 1234 && rec.best.car_class == 2);
    // About lap seconds * 30 frames.
    u32 expect = rec.best.lap_ms * GHOST_HZ / 1000;
    CHECK(rec.best.frames.count + 2 >= expect && rec.best.frames.count <= expect + 2);
    // Frame k is the pose k * 4 ticks into the lap; halfway between frames interpolates.
    GhostFrame a = rec.best.frames[10], b = rec.best.frames[11], m;
    CHECK(ghost_sample(rec.best, 10.5f / (f32)GHOST_HZ, &m));
    CHECK_NEAR(m.pos.x, (a.pos.x + b.pos.x) * 0.5f, 1e-3f);
    CHECK_NEAR(m.steer, (a.steer + b.steer) * 0.5f, 1e-4f);
    Quat half = quat_slerp(a.rot, b.rot, 0.5f);
    CHECK_NEAR(fabsf(m.rot.x * half.x + m.rot.y * half.y + m.rot.z * half.z + m.rot.w * half.w), 1.0f, 1e-5f);
    // Ends clamp.
    CHECK(ghost_sample(rec.best, -1.0f, &m) && m.pos == rec.best.frames[0].pos);
    CHECK(ghost_sample(rec.best, 1e6f, &m) && m.pos == rec.best.frames.last().pos);
}

TEST(ghost_bytes_round_trip) {
    Ghost g;
    g.track_hash = 0xDEADBEEFu;
    g.car_class = 3;
    g.lap_ms = 83456;
    for (u32 i = 0; i < 100; i++) g.frames.push(pose_at((f32)i * 2.0f));
    Array<u8> bytes;
    ghost_write(g, &bytes);
    CHECK(bytes.count == 27 + 100 * 36);
    Ghost r;
    CHECK(ghost_read(bytes.data, bytes.count, &r));
    CHECK(r.track_hash == g.track_hash && r.car_class == 3 && r.lap_ms == 83456);
    CHECK(r.frames.count == 100 && memcmp(r.frames.data, g.frames.data, g.frames.bytes()) == 0);
    // Damage is detected.
    bytes[30] ^= 1;
    CHECK(!ghost_read(bytes.data, bytes.count, &r));
    bytes[30] ^= 1;
    CHECK(!ghost_read(bytes.data, bytes.count - 1, &r));
    CHECK(!ghost_read(bytes.data, 10, &r));
    CHECK(ghost_read(bytes.data, bytes.count, &r));
    // Track hash: crc32 of the share code, different for different tracks.
    TrackDoc a, b;
    track_generate(TrackGenerator::Kart, 1, &a);
    track_generate(TrackGenerator::Kart, 2, &b);
    CHECK(ghost_track_hash(a) == ghost_track_hash(a));
    CHECK(ghost_track_hash(a) != ghost_track_hash(b));
}

// ---------------------------------------------------------------------------------------------
// Out lap, New lap, ghost world versions, the hidden-handling code

TEST(timing_out_lap) {
    TimingRig rig;
    rig.init(false);
    f32 L = rig.world.length;
    rig.at(L - 6);
    lap_timer_start(&rig.timer, rig.tick, true);
    CHECK(rig.timer.state == LapState::Running && rig.timer.out_lap);
    // Over the line right after the start, back over it and on again: still the out lap.
    u8 ev = rig.drive(L - 6, L + 30, 0.5f);
    ev |= rig.drive(L + 30, L - 10, 0.5f);
    ev |= rig.drive(L - 10, L + L * 0.5f, 0.5f);
    CHECK(!(ev & LAP_EVENT_COMPLETED) && rig.timer.out_lap && rig.timer.laps == 0);
    CHECK(rig.timer.current_ms == 0 && !rig.timer.has_delta);
    CHECK(rig.timer.sector_ms[0] == 0);  // the out lap has no sector times
    // At the line the first timed lap starts: no lap counted, no time, no best.
    ev = rig.drive(L + L * 0.5f + 0.5f, 2 * L + 2, 0.5f);
    CHECK((ev & LAP_EVENT_STARTED) && !(ev & LAP_EVENT_COMPLETED));
    CHECK(!rig.timer.out_lap && rig.timer.laps == 0 && rig.timer.last_ms == 0 && rig.timer.best_ms == 0);
    u32 start = rig.timer.lap_start_tick;
    CHECK(rig.timer.current_ms > 0);
    // Lap 1 is timed from that crossing.
    ev = rig.drive(2 * L + 2.5f, 3 * L + 1, 1.0f);
    CHECK((ev & LAP_EVENT_COMPLETED) && rig.timer.laps == 1 && rig.timer.last_valid);
    CHECK(rig.timer.last_ms == ticks_to_ms(rig.timer.lap_start_tick) - ticks_to_ms(start));
    CHECK(rig.timer.best_ms == rig.timer.last_ms);
    // Rally stages have no out lap: the run is timed from the start.
    TimingRig rally;
    rally.init(true);
    rally.at(-4);
    lap_timer_start(&rally.timer, rally.tick, true);
    CHECK(rally.timer.state == LapState::Running && !rally.timer.out_lap);
}

TEST(timing_new_lap) {
    TimingRig rig;
    rig.init(false);
    f32 L = rig.world.length;
    rig.drive(L - 5, 2 * L + 2, 1.0f);  // flying start, lap 1
    CHECK(rig.timer.laps == 1);
    u32 best = rig.timer.best_ms, last = rig.timer.last_ms;
    rig.drive(2 * L + 3, 2 * L + L * 0.6f, 1.0f);  // part of lap 2 ...
    CHECK(rig.timer.next == 1 && rig.timer.current_ms > 0);
    // ... dropped: the car is put 80 m before the line.
    lap_timer_new_lap(&rig.timer, rig.tick, L - 80);
    CHECK(rig.timer.state == LapState::Running && rig.timer.out_lap && rig.timer.next == 2);
    CHECK(rig.timer.laps == 1 && rig.timer.best_ms == best && rig.timer.last_ms == last && rig.timer.last_valid);
    CHECK(rig.timer.lap_valid && rig.timer.sector_ms[0] == 0 && rig.timer.sector_ms[1] == 0);
    // The jump itself crosses nothing; the next crossing starts a timed lap (not a completed one).
    u8 ev = rig.drive(3 * L - 80, 3 * L - 1, 1.0f);
    CHECK(!(ev & (LAP_EVENT_COMPLETED | LAP_EVENT_STARTED)) && rig.timer.out_lap);
    ev = rig.drive(3 * L - 0.5f, 3 * L + 3, 1.0f);
    CHECK((ev & LAP_EVENT_STARTED) && !(ev & LAP_EVENT_COMPLETED));
    CHECK(!rig.timer.out_lap && rig.timer.laps == 1);
    // A full timed lap after it counts normally (faster: the new best).
    ev = rig.drive(3 * L + 4, 4 * L + 2, 1.25f);
    CHECK((ev & LAP_EVENT_COMPLETED) && (ev & LAP_EVENT_NEW_BEST) && rig.timer.laps == 2 && rig.timer.best_ms < best);
    // Rally stages: nothing happens.
    TimingRig rally;
    rally.init(true);
    rally.drive(-5, 50, 1.0f);
    u8 next = rally.timer.next;
    u32 start = rally.timer.lap_start_tick;
    lap_timer_new_lap(&rally.timer, rally.tick, 20);
    CHECK(!rally.timer.out_lap && rally.timer.next == next && rally.timer.lap_start_tick == start);
}

TEST(ghost_skips_out_lap) {
    TimingRig rig;
    rig.init(false);
    f32 L = rig.world.length;
    GhostRecorder rec;
    ghost_recorder_init(&rec, 77, 0, 0);
    rig.at(L - 6);
    lap_timer_start(&rig.timer, rig.tick, true);
    ghost_recorder_update(&rec, rig.timer, rig.tick, pose_at(L - 6));
    CHECK(!rec.recording);
    f32 s = L - 5;
    bool recorded_on_out_lap = false;
    while (s < 2 * L + 1) {
        rig.at(s);
        ghost_recorder_update(&rec, rig.timer, rig.tick - 1, pose_at(s));
        if (rig.timer.out_lap && rec.recording) recorded_on_out_lap = true;
        s += 1.0f;
    }
    CHECK(!recorded_on_out_lap && rec.recording && rec.best.lap_ms == 0);
    while (s < 3 * L + 1) {
        rig.at(s);
        ghost_recorder_update(&rec, rig.timer, rig.tick - 1, pose_at(s));
        s += 1.0f;
    }
    CHECK(rig.timer.laps == 1 && rec.best.lap_ms == rig.timer.last_ms);
    CHECK(rec.best.world_version == GHOST_WORLD_VERSION && rec.best.track_hash == 77);
    ghost_recorder_drop(&rec);
    CHECK(!rec.recording && rec.current.frames.count == 0 && rec.best.lap_ms > 0);
}

TEST(ghost_world_version_filter) {
    Ghost g;
    g.track_hash = 0x1234u;
    g.car_class = 1;
    g.handling = 0;
    g.lap_ms = 60000;
    for (u32 i = 0; i < 20; i++) g.frames.push(pose_at((f32)i));
    CHECK(g.world_version == GHOST_WORLD_VERSION);
    CHECK(ghost_matches(g, 0x1234u, 1, 0));
    CHECK(!ghost_matches(g, 0x1235u, 1, 0));
    CHECK(!ghost_matches(g, 0x1234u, 2, 0));
    CHECK(!ghost_matches(g, 0x1234u, 1, 1));  // a Formula handling ghost never plays in Standard
    Array<u8> bytes;
    ghost_write(g, &bytes);
    Ghost r;
    CHECK(ghost_read(bytes.data, bytes.count, &r) && r.world_version == GHOST_WORLD_VERSION && r.handling == 0);
    CHECK(ghost_matches(r, 0x1234u, 1, 0));
    g.world_version = 0;
    CHECK(!ghost_matches(g, 0x1234u, 1, 0));
    // A version 1 file (0.1.7 and older, maybe driven on a flat map) still reads, but never matches.
    Array<u8> v1;
    ByteWriter w(&v1);
    const u8 magic[4] = {'D', 'R', 'G', 'H'};
    w.bytes(magic, 4);
    w.u16_(1);
    w.u32_(0x1234u);
    w.u8_(1);
    w.u32_(60000);
    w.u8_((u8)GHOST_HZ);
    w.u32_(1);
    for (int i = 0; i < 9; i++) w.u32_(i == 6 ? 0x3F800000u : 0u);  // rot.w = 1
    w.u32_(crc32(v1.data, v1.count));
    CHECK(ghost_read(v1.data, v1.count, &r));
    CHECK(r.world_version == 0 && r.lap_ms == 60000 && r.frames.count == 1);
    CHECK(!ghost_matches(r, 0x1234u, 1, 0));
}

namespace {

// A 1 km circle as a drivable track, the session and an autopilot on it.
struct SessionRig {
    DriveTrack track;
    DriveSession s;
    Autopilot ap;
    bool init() {
        TrackDoc doc;
        make_circle(&doc, 160, true);
        if (!drive_track_build(doc, &track)) return false;
        drive_session_start(&s, &track, Handling::Standard, Assists(), 0);
        Array<Vec2> line;
        for (Vec2 p : track.world.pts) {
            Vec3 wp = track_to_world(p);
            line.push(Vec2(wp.x, wp.z));
        }
        autopilot_init(&ap, line.data, line.count, true, track.world.width, s.car);
        autopilot_plan(&ap);
        return true;
    }
    u8 run(u32 ticks) {
        u8 ev = 0;
        for (u32 i = 0; i < ticks; i++) {
            CarInput in;
            if (s.phase == DrivePhase::Running) in = autopilot_drive(&ap, s.state);
            drive_session_step(&s, in);
            ev |= s.events;
        }
        return ev;
    }
};

}  // namespace

TEST(session_out_lap_and_new_lap) {
    static SessionRig rig;  // large
    CHECK(rig.init());
    f32 L = rig.track.world.length;
    // The countdown, then the out lap from the grid: untimed, no ghost recording.
    rig.run(DRIVE_GO_TICK + 240);
    CHECK(rig.s.phase == DrivePhase::Running && rig.s.timer.out_lap && !rig.s.ghost.recording);
    // New lap: the car rolls from a short way before the line.
    CHECK(drive_session_new_lap(&rig.s));
    f32 back = drive_new_lap_distance(rig.track.world);
    CHECK(back >= 60.0f && back <= 180.0f);
    CHECK(fabsf(rig.s.pos.s - (L - back)) < 2.0f);
    f32 v = length(rig.s.state.vel);
    CHECK(v >= 8.0f && v < car_top_speed(rig.s.car, Handling::Standard));
    CHECK(rig.s.timer.out_lap && rig.s.timer.laps == 0 && rig.s.state.gear >= 1);
    // It keeps rolling (no stop) and the line starts lap 1.
    u8 ev = 0;
    u32 t = 0;
    while (rig.s.timer.out_lap && t++ < 120 * 30) ev |= rig.run(1);
    CHECK(!rig.s.timer.out_lap && (ev & LAP_EVENT_STARTED) && !(ev & LAP_EVENT_COMPLETED));
    CHECK(t < (u32)(back / 6.0f * 120.0f));  // reached the line at over 6 m/s on average
    CHECK(rig.s.ghost.recording && rig.s.timer.laps == 0);
    // A whole timed lap, then New lap in the middle of lap 2: lap 1 stays, nothing invalid.
    t = 0;
    while (rig.s.timer.laps < 1 && t++ < 120 * 120) rig.run(1);
    CHECK(rig.s.timer.laps == 1 && rig.s.timer.last_valid && rig.s.ghost.best.lap_ms == rig.s.timer.last_ms);
    u32 best = rig.s.timer.best_ms;
    rig.run(120 * 5);
    CHECK(drive_session_new_lap(&rig.s));
    CHECK(rig.s.timer.out_lap && rig.s.timer.laps == 1 && rig.s.timer.best_ms == best && rig.s.timer.lap_valid);
    CHECK(!rig.s.ghost.recording && rig.s.ghost.best.lap_ms == best);
    // New lap during the countdown skips it.
    drive_session_start(&rig.s, &rig.track, Handling::Standard, Assists(), 0);
    rig.run(10);
    CHECK(rig.s.phase == DrivePhase::Countdown && drive_session_new_lap(&rig.s));
    CHECK(rig.s.phase == DrivePhase::Running && rig.s.timer.out_lap);
}

TEST(session_ghost_fits_world) {
    static SessionRig rig;
    CHECK(rig.init());
    // A ghost driven on this world: frames at the car's height over the road.
    Ghost g;
    g.track_hash = rig.track.hash;
    g.car_class = (u8)rig.track.car;
    g.lap_ms = 50000;
    const f32 cog = car_params(rig.track.car).cog_height;
    for (u32 i = 0; i < 200; i++) {
        Vec3 p;
        track_frame(rig.track.world, rig.track.world.length * (f32)i / 200.0f, &p, nullptr, nullptr);
        GhostFrame f;
        f.pos = p + Vec3(0, cog, 0);
        g.frames.push(f);
    }
    CHECK(drive_ghost_usable(rig.track, Handling::Standard, g));
    CHECK(!drive_ghost_usable(rig.track, Handling::FormulaBeta, g));
    // The same ghost floating 4 m up (a world that changed under it): left out.
    for (GhostFrame& f : g.frames) f.pos.y += 4.0f;
    CHECK(!drive_ghost_usable(rig.track, Handling::Standard, g));
    // ... and an old world version even where the heights happen to fit.
    for (GhostFrame& f : g.frames) f.pos.y -= 4.0f;
    g.world_version = 0;
    CHECK(!drive_ghost_usable(rig.track, Handling::Standard, g));
    // drive_session_start drops an unusable ghost put there before the start.
    ghost_copy(g, &rig.s.ghost.best);
    drive_session_start(&rig.s, &rig.track, Handling::Standard, Assists(), 0);
    CHECK(rig.s.ghost.best.lap_ms == 0);
    g.world_version = GHOST_WORLD_VERSION;
    ghost_copy(g, &rig.s.ghost.best);
    drive_session_start(&rig.s, &rig.track, Handling::Standard, Assists(), 0);
    CHECK(rig.s.ghost.best.lap_ms == 50000);
}

TEST(session_pos_at_crossing) {
    // "New lap" places the car by lap distance: on a figure-8 every spot, the crossing included, must
    // be located on its own road.
    TrackDoc doc;
    make_figure8(&doc);
    TrackShape shape;
    TrackWorld w;
    CHECK(build_world(&doc, &shape, &w));
    CHECK(w.closed && w.levels.count == 1);
    u32 bad = 0;
    for (f32 s = 0.0f; s < w.length; s += 1.0f)
        if (s_diff(w, drive_track_pos_at(w, s).s, s) > 0.5f) bad++;
    CHECK(bad == 0);
}

TEST(unlock_code_775544) {
    auto feed = [](UnlockCode* u, const char* text, f32 t0, f32 step) {
        bool done = false;
        for (u32 i = 0; text[i]; i++) done |= unlock_code_feed(u, (u8)text[i], t0 + step * (f32)i);
        return done;
    };
    UnlockCode u;
    CHECK(feed(&u, "775544", 1.0f, 0.2f));
    CHECK(u.matched == 0);  // starts over after the code
    CHECK(!feed(&u, "77554", 10.0f, 0.2f));
    CHECK(unlock_code_feed(&u, '4', 10.0f + 5 * 0.2f));
    // Too slow: a gap over a second breaks it.
    CHECK(!feed(&u, "775544", 20.0f, 1.2f));
    u = UnlockCode();
    CHECK(!feed(&u, "775", 30.0f, 0.3f));
    CHECK(!feed(&u, "544", 31.8f, 0.3f));  // 1.2 s after the 5
    // Wrong digits, letters and repeats.
    u = UnlockCode();
    CHECK(!feed(&u, "775545", 40.0f, 0.1f));
    u = UnlockCode();
    CHECK(!feed(&u, "77a5544", 50.0f, 0.1f));
    u = UnlockCode();
    CHECK(feed(&u, "7775544", 60.0f, 0.1f));    // an extra 7 at the start still works
    u = UnlockCode();
    CHECK(feed(&u, "12775544", 70.0f, 0.1f));   // other digits before it
    u = UnlockCode();
    CHECK(feed(&u, "77577775544", 80.0f, 0.1f));
    // Typed text, several digits in one frame (number row or numpad both arrive as text).
    u = UnlockCode();
    CHECK(!unlock_code_feed_text(&u, "775", 3, 90.0f));
    CHECK(unlock_code_feed_text(&u, "544", 3, 90.5f));
}
