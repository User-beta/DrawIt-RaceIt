// Tests for banked corners (game/track/track_banking.h): the bank profile along the lap (smooth, signed
// so the outside is high, the real table at Zandvoort), the road surface and its normal on a bank, the
// documents (files, share codes, reverse) and the Standard handling's use of a bank.
#include "../game/track/track_banking.h"
#include "../game/track/terrain.h"
#include "../game/track/track_world.h"
#include "../game/vehicle/car.h"
#include "test.h"
#include "test_circuits.h"

#include <stdio.h>

namespace {

// A drawn loop: a rounded rectangle driven anticlockwise (every corner a left).
void make_loop(TrackDoc* doc) {
    *doc = TrackDoc();
    doc->kind = TrackKind::Circuit;
    doc->length_m = 2400;
    doc->width_m = 12;
    doc->smoothing = 0.2f;
    doc->terrain = 1;  // flat land: heights are 0, only the bank tilts the road
    const Vec2 pts[] = {{0, 0}, {400, 0}, {500, 100}, {500, 300}, {400, 400}, {0, 400}, {-100, 300}, {-100, 100}};
    for (Vec2 p : pts) doc->ctrl.push(p);
}

bool build(const TrackDoc& doc, TrackShape* shape, TrackWorld* w) {
    return track_build(doc, shape) && track_world_build(doc, *shape, w);
}

// Largest change of the bank between neighbours, per metre (degrees).
f32 max_bank_rate_deg(const TrackWorld& w) {
    f32 worst = 0;
    u32 n = w.pts.count;
    for (u32 i = 0; i + 1 < n + (w.closed ? 1 : 0); i++) {
        u32 j = (i + 1) % n;
        f32 ds = w.cum[i + 1] - w.cum[i];
        if (ds > 0.0f) worst = Max(worst, fabsf(w.bank[j] - w.bank[i]) * RAD_TO_DEG / ds);
    }
    return worst;
}

f32 bank_deg_at(const TrackWorld& w, f32 s) { return track_bank_at(w, s) * RAD_TO_DEG; }

// Ground normal from the ground's own heights (central differences in world X and Z).
Vec3 numeric_normal(const Ground& g, Vec3 p) {
    const f32 e = 0.05f;
    GroundHit a, b, c, d;
    g.sample(g.user, p + Vec3(e, 0, 0), &a);
    g.sample(g.user, p - Vec3(e, 0, 0), &b);
    g.sample(g.user, p + Vec3(0, 0, e), &c);
    g.sample(g.user, p - Vec3(0, 0, e), &d);
    return normalize(Vec3(-(a.height - b.height) / (2 * e), 1.0f, -(c.height - d.height) / (2 * e)));
}

}  // namespace

TEST(bank_profile_zandvoort_table) {
    // The real table: Tarzan (T1, a right) slightly banked at 4 deg, Hugenholtzbocht (T3, a left) at 18 deg
    // and the Arie Luyendykbocht (T14, a right) at 18 deg, outside high; the rest of the lap only the mild
    // camber; no sudden twists.
    TrackDoc doc;
    Array<f32> cum;
    CircuitDetail d;
    if (!test_load_circuit("zandvoort", &doc, &cum, &d)) {
        printf("    zandvoort: data not found, skipped\n");
        return;
    }
    CHECK(doc.banks.count == 3);
    TrackShape shape;
    TrackWorld w;
    CHECK(build(doc, &shape, &w));
    CHECK(w.bank.count == w.pts.count);
    f32 t3 = bank_deg_at(w, 700), t14 = bank_deg_at(w, 3600);
    printf("    zandvoort: T3 %.2f deg, T14 %.2f deg, steepest twist %.2f deg/m\n", (double)t3, (double)t14,
           (double)max_bank_rate_deg(w));
    // Left corner: outside on the right, so the right side is higher (positive); right corner: negative.
    CHECK_NEAR(t3, 18.0f, 0.3f);
    CHECK_NEAR(t14, -18.0f, 0.3f);
    CHECK_NEAR(bank_deg_at(w, 230), -4.0f, 0.3f);  // Tarzan
    // Full bank over the table's span (the auto camber of the corner does not add to it).
    for (f32 s = 640; s <= 760; s += 10) CHECK_NEAR(bank_deg_at(w, s), 18.0f, 0.3f);
    // The main straight and the rest: never more than the automatic camber.
    for (f32 s = 3900; s < 4250; s += 5) CHECK(fabsf(bank_deg_at(w, s)) <= TRACK_CAMBER_DEG + 0.01f);
    for (f32 s = 1000; s < 3300; s += 5) CHECK(fabsf(bank_deg_at(w, s)) <= TRACK_CAMBER_DEG + 0.01f);
    CHECK(max_bank_rate_deg(w) < 2.2f);
    // The high edge is the outside: at T3 the road's right edge is well above its left edge.
    Vec3 p, f, r;
    track_frame(w, 700, &p, &f, &r);
    Ground g = track_world_ground(&w);
    GroundHit hl, hr;
    g.sample(g.user, p - r * (w.half_width - 0.5f) + Vec3(0, 3, 0), &hl);
    g.sample(g.user, p + r * (w.half_width - 0.5f) + Vec3(0, 3, 0), &hr);
    f32 want = 2.0f * (w.half_width - 0.5f) * tanf(18.0f * DEG_TO_RAD);
    CHECK(hl.surface == Surface::Asphalt && hr.surface == Surface::Asphalt);
    CHECK_NEAR(hr.height - hl.height, want, 0.1f);
}

TEST(bank_profile_drawn_corners) {
    TrackDoc doc;
    make_loop(&doc);
    TrackShape shape;
    TrackWorld w;
    CHECK(build(doc, &shape, &w));
    CHECK(shape.corners.count >= 4);
    // Automatic camber only: every corner a left, so the bank is >= 0 and at most the camber.
    f32 lo = 1e9f, hi = -1e9f;
    for (f32 b : w.bank) lo = Min(lo, b * RAD_TO_DEG), hi = Max(hi, b * RAD_TO_DEG);
    CHECK(lo >= 0.0f && hi > 0.5f && hi <= TRACK_CAMBER_DEG + 1e-3f);

    // Bank the second corner 25 deg (the editor's slider).
    track_bank_set(&doc, shape, 1, 25.0f);
    CHECK(doc.banks.count == 1 && track_bank_find(doc, shape, 1) == 0);
    CHECK(build(doc, &shape, &w));
    const Corner& c = shape.corners[1];
    f32 mid = (c.s_start + c.s_end) * 0.5f;
    CHECK_NEAR(bank_deg_at(w, mid), 25.0f, 0.05f);
    CHECK(bank_deg_at(w, shape.corners[2].s_apex) <= TRACK_CAMBER_DEG + 1e-3f);
    CHECK(max_bank_rate_deg(w) < 2.2f);

    // The road surface: height and normal agree (the normal is the gradient of the heights) across the
    // banked road, on its kerbs' tops and in the ramps in and out.
    Ground g = track_world_ground(&w);
    u32 checked = 0, bad = 0;
    f32 worst = 1;
    for (f32 s = c.s_start - 40.0f; s <= c.s_end + 40.0f; s += 7.0f) {
        Vec3 p, f, r;
        track_frame(w, s, &p, &f, &r);
        for (f32 lat = -w.half_width + 0.3f; lat <= w.half_width - 0.3f; lat += 1.7f) {
            Vec3 q = p + r * lat + Vec3(0, 5, 0);
            GroundHit h;
            g.sample(g.user, q, &h);
            Vec3 nn = numeric_normal(g, q);
            checked++;
            worst = Min(worst, dot(h.normal, nn));
            if (dot(h.normal, nn) < 0.9995f) bad++;
        }
    }
    printf("    drawn loop, 25 deg corner: %u road normals checked, %u off, worst %.2f deg apart\n", checked, bad,
           (double)(acosf(Clamp(worst, -1.0f, 1.0f)) * RAD_TO_DEG));
    CHECK(checked > 100 && bad == 0);
    // At full bank the normal leans 25 deg towards the inside (left of travel).
    Vec3 p, f, r;
    track_frame(w, mid, &p, &f, &r);
    GroundHit h;
    g.sample(g.user, p + Vec3(0, 3, 0), &h);
    CHECK_NEAR(acosf(Clamp(h.normal.y, -1.0f, 1.0f)) * RAD_TO_DEG, 25.0f, 0.5f);
    CHECK(dot(h.normal, r) < -0.4f);

    // Off-camber (negative): the inside is high.
    track_bank_set(&doc, shape, 1, -6.0f);
    CHECK(build(doc, &shape, &w));
    CHECK_NEAR(bank_deg_at(w, mid), -6.0f, 0.05f);
    // 0 removes the corner's entry (back to the automatic camber).
    track_bank_set(&doc, shape, 1, 0.0f);
    CHECK(doc.banks.count == 0);
}

TEST(bank_documents_round_trip) {
    TrackDoc doc;
    make_loop(&doc);
    TrackShape shape;
    CHECK(track_build(doc, &shape));
    // No banks: the share code has no trailing bank part (old codes decode to no banks).
    StrBuf plain;
    track_to_share_code(doc, &plain);
    TrackDoc back;
    CHECK(track_from_share_code(plain.str(), &back) && back.banks.count == 0);
    track_bank_set(&doc, shape, 0, 12.5f);
    track_bank_set(&doc, shape, 2, 30.0f);
    TrackBank given;
    given.at = 0.75f;
    given.deg = -3.0f;
    given.half = 40.0f;
    doc.banks.push(given);
    track_doc_sanitize(&doc);
    CHECK(doc.banks.count == 3);
    // Files keep them exactly.
    StrBuf text;
    track_to_json(doc, &text);
    TrackDoc loaded;
    CHECK(track_from_json(text.str(), &loaded));
    CHECK(track_doc_equal(doc, loaded));
    // Share codes keep them (quantized), and re-encode to the same code.
    StrBuf code, code2;
    track_to_share_code(doc, &code);
    CHECK(!str_eq(code.str(), plain.str()));
    TrackDoc decoded;
    CHECK(track_from_share_code(code.str(), &decoded));
    CHECK(decoded.banks.count == 3);
    for (u32 i = 0; i < 3 && i < decoded.banks.count; i++) {
        CHECK_NEAR(decoded.banks[i].at, doc.banks[i].at, 1e-4f);
        CHECK(decoded.banks[i].deg == doc.banks[i].deg);
        CHECK(decoded.banks[i].half == doc.banks[i].half);
    }
    track_to_share_code(decoded, &code2);
    CHECK(str_eq(code.str(), code2.str()));
    // A flat-terrain track without banks keeps its old one-byte tail.
    TrackDoc flat;
    make_loop(&flat);
    StrBuf fc;
    track_to_share_code(flat, &fc);
    TrackDoc fd;
    CHECK(track_from_share_code(fc.str(), &fd) && fd.terrain == 1 && fd.banks.count == 0);

    // Driving the other way: the banked corner is the same piece of road.
    TrackDoc rev;
    track_doc_copy(doc, &rev);
    rev.banks.resize(1);  // the 12.5 deg corner
    Vec2 before, dir;
    i32 k = track_bank_corner(shape, rev.banks[0]);
    CHECK(k >= 0);
    track_shape_sample(shape, shape.corners[(u32)k].s_apex, &before, &dir);
    track_reverse(&rev);
    TrackShape rshape;
    CHECK(track_build(rev, &rshape));
    i32 rk = track_bank_corner(rshape, rev.banks[0]);
    CHECK(rk >= 0);
    Vec2 after;
    if (rk >= 0) track_shape_sample(rshape, rshape.corners[(u32)rk].s_apex, &after, &dir);
    CHECK(distance(before, after) < 30.0f);
}

namespace {

// Ground whose normal leans `bank` radians towards +X (the left of a car facing +Z at heading 0).
struct LeanGround {
    f32 bank;
};
bool lean_sample(void* user, Vec3, GroundHit* out) {
    f32 b = ((LeanGround*)user)->bank;
    out->height = 0;
    out->normal = Vec3(sinf(b), cosf(b), 0);
    out->surface = Surface::Asphalt;
    return true;
}

// Heading turned in 0.6 s of full left lock from 150 km/h, and the largest body slip.
f32 left_turn(f32 bank, f32* max_slip) {
    LeanGround lg{bank};
    Ground g = ground_flat_plane();
    g.user = &lg;
    g.sample = lean_sample;
    CarState s;
    car_reset(&s, CarClass::Formula, Vec3(0, 0, 0), 0, g);
    CarInput in;
    in.throttle = 1;
    // Speed up straight (no steering: the lean does not matter), then turn.
    for (u32 t = 0; t < 120 * 30 && s.speed_kmh < 150; t++) car_step(&s, CarClass::Formula, Handling::Standard, Assists(), in, g);
    f32 h0 = car_heading(s);
    in.throttle = 0.5f;
    in.steer = -1;
    *max_slip = 0;
    for (u32 t = 0; t < 72; t++) {
        car_step(&s, CarClass::Formula, Handling::Standard, Assists(), in, g);
        *max_slip = Max(*max_slip, fabsf(car_body_slip(s)));
    }
    f32 d = car_heading(s) - h0;
    while (d > PI) d -= TAU;
    while (d < -PI) d += TAU;
    return d;
}

}  // namespace

TEST(bank_standard_turns_harder) {
    // Standard handling: a bank leaning into the turn adds to the lateral budget (the car turns
    // harder), off-camber takes a little away; never a spin.
    f32 slip_flat, slip_bank, slip_off;
    f32 flat = left_turn(0.0f, &slip_flat);
    f32 banked = left_turn(19.0f * DEG_TO_RAD, &slip_bank);
    f32 off = left_turn(-6.0f * DEG_TO_RAD, &slip_off);
    printf("    Formula Standard, 0.6 s full lock at 150 km/h: flat %.1f deg, 19 deg bank %.1f deg, 6 deg off-camber %.1f deg\n",
           (double)(flat * RAD_TO_DEG), (double)(banked * RAD_TO_DEG), (double)(off * RAD_TO_DEG));
    CHECK(flat > 0.0f);  // a left turn
    CHECK(banked > flat * 1.08f);
    CHECK(off < flat && off > flat * 0.85f);
    CHECK(Max(slip_flat, Max(slip_bank, slip_off)) < 25.0f * DEG_TO_RAD);
}

TEST(bank_terrain_meets_edges) {
    // The land stays under the banked road and kerbs (it may not poke through at the low inside edge of
    // a banked corner) and meets the run-off's outer edge on both sides, real land at Zandvoort.
    TrackDoc doc;
    Array<f32> cum;
    CircuitDetail d;
    if (!test_load_circuit("zandvoort", &doc, &cum, &d)) {
        printf("    zandvoort: data not found, skipped\n");
        return;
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
    CHECK(track_world_build(doc, shape, &w, &land));
    Ground g = track_world_ground(&w);
    u32 checked = 0, poke = 0;
    f32 worst = -1e30f, worst_s = 0;
    for (u32 i = 0; i < w.pts.count; i++) {
        Vec2 r(w.dir[i].y, -w.dir[i].x);
        for (int sd = 0; sd < 2; sd++) {
            const f32 offs[] = {0.0f, w.half_width * 0.5f, w.half_width, w.half_width + TRACK_KERB_W * 0.5f, w.half_width + TRACK_KERB_W};
            for (f32 d : offs) {
                Vec2 q = w.pts[i] + r * ((sd ? 1.0f : -1.0f) * d);
                GroundHit h;
                Vec3 p = track_to_world(q);
                p.y = w.height[i] + 10.0f;
                if (!g.sample(g.user, p, &h) || h.surface == Surface::Grass) continue;
                f32 over = terrain_height(w.terrain, q) - (h.height - (h.surface == Surface::Kerb ? TRACK_KERB_H : 0.0f));
                checked++;
                if (over > -0.01f) poke++;
                if (over > worst) worst = over, worst_s = w.cum[i] - w.s0;
            }
        }
    }
    printf("    zandvoort: %u road/kerb samples, %u with land above, worst %.2f m at %.0f m\n", checked, poke,
           (double)worst, (double)worst_s);
    CHECK(checked > 1000 && poke == 0);
}
