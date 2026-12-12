// Tests for track documents: the build pipeline, strokes, files, share codes and undo history.
#include "../game/track/track_doc.h"
#include "test.h"

#include <stdio.h>
#include <string.h>

namespace {

void make_circle(Array<Vec2>* out, u32 n, f32 radius) {
    out->clear();
    for (u32 i = 0; i < n; i++) {
        f32 a = TAU * (f32)i / (f32)n;
        out->push(Vec2(radius * cosf(a), radius * sinf(a)));
    }
}

// Long thin loop: two straights `gap` metres apart joined by hairpins.
void make_thin_loop(Array<Vec2>* out, f32 gap) {
    out->clear();
    const Vec2 pts[] = {{0, 0},           {600, 0},          {1200, 0},          {1200 + gap * 0.5f, gap * 0.5f},
                        {1200, gap},      {600, gap},        {0, gap},           {-gap * 0.5f, gap * 0.5f}};
    out->push_many(pts, ARRAY_COUNT(pts));
}

u32 count_issues(const TrackShape& s, TrackIssueType type) {
    u32 n = 0;
    for (const TrackIssue& is : s.issues) n += is.type == type ? 1 : 0;
    return n;
}

template <class T> bool same_bits(const Array<T>& a, const Array<T>& b) {
    return a.count == b.count && (a.count == 0 || memcmp(a.data, b.data, a.bytes()) == 0);
}

bool shapes_identical(const TrackShape& a, const TrackShape& b) {
    return same_bits(a.pts, b.pts) && same_bits(a.cum, b.cum) && same_bits(a.curv, b.curv) &&
           same_bits(a.corners, b.corners) && same_bits(a.crossings, b.crossings) &&
           same_bits(a.issues, b.issues) && memcmp(&a.length, &b.length, 4) == 0 &&
           memcmp(&a.scale, &b.scale, 4) == 0 && memcmp(&a.min_radius, &b.min_radius, 4) == 0 &&
           memcmp(&a.longest_straight, &b.longest_straight, 4) == 0;
}

void make_doc(TrackDoc* d, TrackKind kind, f32 length, f32 width) {
    d->kind = kind;
    d->length_m = length;
    d->width_m = width;
}

// The values a share code keeps.
void quantize(const TrackDoc& src, TrackDoc* dst) {
    track_doc_copy(src, dst);
    dst->length_m = (f32)floor(src.length_m + 0.5);
    dst->width_m = (f32)(floor(src.width_m * 10.0 + 0.5) / 10.0);
    dst->smoothing = (f32)(floor(src.smoothing * 100.0 + 0.5) / 100.0);
    for (u32 i = 0; i < dst->ctrl.count; i++) {
        Vec2 p = src.ctrl[i];
        dst->ctrl[i] = Vec2((f32)(floor(p.x * 10.0 + 0.5) / 10.0), (f32)(floor(p.y * 10.0 + 0.5) / 10.0));
    }
}

void make_share_doc(TrackDoc* d) {
    d->name.set("Kis k\xC3\xB6r 7");
    make_doc(d, TrackKind::Kart, 912.4f, 7.37f);
    d->smoothing = 0.437f;
    d->generator = 2;
    d->seed = 987654321u;
    make_circle(&d->ctrl, 9, 123.456f);
    d->ctrl[3] = Vec2(-4000.04f, 2500.06f);
}

}  // namespace

TEST(track_circle_builds) {
    TrackDoc doc;
    make_doc(&doc, TrackKind::Circuit, 3000, 12);
    make_circle(&doc.ctrl, 12, 100);
    TrackShape s;
    CHECK(track_build(doc, &s));
    CHECK(s.valid && s.closed);
    CHECK_NEAR(s.length, 3000, 3);
    CHECK(s.cum.count == s.pts.count + 1);
    CHECK(s.cum[s.pts.count] == s.length);
    f32 worst = 0;
    for (u32 i = 0; i < s.pts.count; i++) {
        worst = Max(worst, fabsf(distance(s.pts[i], s.pts[(i + 1) % s.pts.count]) - TRACK_SPACING_M));
    }
    CHECK(worst < 0.05f);
    CHECK(s.crossings.count == 0);
    CHECK(count_issues(s, TrackIssueType::Crossing) == 0);
    CHECK(count_issues(s, TrackIssueType::NearOverlap) == 0);
    CHECK(count_issues(s, TrackIssueType::TightCorner) == 0);
    CHECK(s.corners.count == 0);  // radius ~477 m stays below the corner threshold
    CHECK(s.min_radius > 350 && s.min_radius < 3000 / TAU);  // 12 spline spans are not a perfect circle
    CHECK_NEAR(s.pivot.x, 0, 1e-3);
    CHECK(s.max.x - s.min.x > 900 && s.max.x - s.min.x < 1000);

    TrackShape again;
    CHECK(track_build(doc, &again));
    CHECK(shapes_identical(s, again));
}

TEST(track_figure8_one_crossing) {
    TrackDoc doc;
    make_doc(&doc, TrackKind::Circuit, 3000, 12);
    for (u32 i = 0; i < 16; i++) {
        f32 a = TAU * ((f32)i + 0.3f) / 16.0f;
        doc.ctrl.push(Vec2(400 * cosf(a), 200 * sinf(2 * a)));
    }
    TrackShape s;
    CHECK(track_build(doc, &s));
    CHECK(s.crossings.count == 1);
    CHECK(count_issues(s, TrackIssueType::Crossing) == 1);
    CHECK(count_issues(s, TrackIssueType::NearOverlap) == 0);
    // The crossing sits at the middle of the 8, near the pivot.
    CHECK(s.crossings.count == 1 && distance(s.crossings[0].pos, s.pivot) < 30);
}

TEST(track_hairpin_is_tight) {
    TrackDoc doc;
    make_doc(&doc, TrackKind::Circuit, 2475, 12);
    doc.smoothing = 0;
    make_thin_loop(&doc.ctrl, 24);
    TrackShape s;
    CHECK(track_build(doc, &s));
    CHECK(count_issues(s, TrackIssueType::TightCorner) == 2);
    CHECK(count_issues(s, TrackIssueType::NearOverlap) == 0);
    CHECK(s.corners.count == 2);
    for (const Corner& c : s.corners) {
        CHECK(c.dir == 1);  // the loop runs anticlockwise
        CHECK(c.min_radius < 18);
        CHECK(c.s_start <= c.s_apex && c.s_apex <= c.s_end && c.s_start >= 0 && c.s_start < s.length);
    }
    CHECK(s.longest_straight > 1000);
    CHECK(s.min_radius < 18);
}

TEST(track_parallel_straights_overlap) {
    TrackDoc doc;
    make_doc(&doc, TrackKind::Circuit, 2430, 12);
    make_thin_loop(&doc.ctrl, 10);
    TrackShape s;
    CHECK(track_build(doc, &s));
    CHECK(s.valid);
    CHECK(count_issues(s, TrackIssueType::NearOverlap) == 1);
    CHECK(count_issues(s, TrackIssueType::Crossing) == 0);
    for (u32 i = 1; i < s.issues.count; i++) CHECK(s.issues[i - 1].s <= s.issues[i].s);
}

TEST(track_too_few_points) {
    TrackDoc doc;
    doc.ctrl.push(Vec2(0, 0));
    doc.ctrl.push(Vec2(0, 0));
    doc.ctrl.push(Vec2(100, 50));
    doc.ctrl.push(Vec2(0, 0));  // equals the first: dropped for a loop
    TrackShape s;
    CHECK(!track_build(doc, &s));
    CHECK(!s.valid && s.pts.count == 0);
    CHECK(s.issues.count == 1 && s.issues[0].type == TrackIssueType::TooFewPoints);
    CHECK(!track_normalize(&doc));

    doc.kind = TrackKind::Rally;  // two distinct points are enough for a stage
    doc.length_m = 2000;
    doc.ctrl.pop();
    CHECK(track_build(doc, &s));
    CHECK(s.valid && !s.closed);
}

TEST(track_normalize_gives_unit_scale) {
    TrackDoc doc;
    make_doc(&doc, TrackKind::Circuit, 3500, 12);
    const Vec2 pts[] = {{10, 5}, {60, 0}, {90, 30}, {80, 70}, {40, 60}, {30, 90}, {-10, 80}, {-20, 40}};
    doc.ctrl.push_many(pts, ARRAY_COUNT(pts));
    TrackShape before;
    CHECK(track_build(doc, &before));
    CHECK(before.scale > 5);
    CHECK(track_normalize(&doc));
    TrackShape after;
    CHECK(track_build(doc, &after));
    CHECK_NEAR(after.scale, 1, 0.005);
    CHECK_NEAR(after.length, 3500, 3.5);
    CHECK(distance(after.pivot, before.pivot) < 0.5f);

    // Without smoothing the line passes through the control points, so after normalizing they lie
    // on the built line in metres.
    TrackDoc sharp;
    make_doc(&sharp, TrackKind::Circuit, 3500, 12);
    sharp.smoothing = 0;
    sharp.ctrl.push_many(pts, ARRAY_COUNT(pts));
    CHECK(track_normalize(&sharp));
    CHECK(track_build(sharp, &after));
    CHECK_NEAR(after.scale, 1, 0.005);
    for (u32 i = 0; i < sharp.ctrl.count; i++) {
        f32 t, d2;
        polyline_nearest(after.pts.data, after.pts.count, true, sharp.ctrl[i], &t, &d2);
        CHECK(d2 < 0.25f);
    }
}

TEST(track_rally_open_line) {
    TrackDoc doc;
    make_doc(&doc, TrackKind::Rally, 4000, 7);
    const Vec2 pts[] = {{0, 0}, {1000, 200}, {2000, -100}, {3000, 300}};
    doc.ctrl.push_many(pts, ARRAY_COUNT(pts));
    TrackShape s;
    CHECK(track_build(doc, &s));
    CHECK(s.valid && !s.closed);
    CHECK_NEAR(s.length, 4000, 4);
    CHECK(s.cum.count == s.pts.count);
    CHECK(s.cum[s.cum.count - 1] == s.length);
    Vec2 a = s.pivot + (pts[0] - s.pivot) * s.scale;
    Vec2 b = s.pivot + (pts[3] - s.pivot) * s.scale;
    CHECK(distance(s.pts[0], a) < 0.01f);
    CHECK(distance(s.pts.last(), b) < 0.01f);
    CHECK(s.crossings.count == 0);

    Vec2 pos, dir;
    track_shape_sample(s, -50, &pos, &dir);  // clamps to the start
    CHECK(distance(pos, s.pts[0]) < 1e-3f);
    track_shape_sample(s, s.length + 50, &pos, &dir);
    CHECK(distance(pos, s.pts.last()) < 1e-3f);
    track_shape_sample(s, 1001, &pos, &dir);
    CHECK(distance(pos, lerp(s.pts[500], s.pts[501], 0.5f)) < 0.05f);
    CHECK_NEAR(length(dir), 1, 1e-4);
}

TEST(track_shape_sample_wraps) {
    TrackDoc doc;
    make_circle(&doc.ctrl, 12, 100);
    TrackShape s;
    CHECK(track_build(doc, &s));
    Vec2 p0, d0, p1, d1;
    track_shape_sample(s, 10, &p0, &d0);
    track_shape_sample(s, 10 + s.length, &p1, &d1);
    CHECK(distance(p0, p1) < 0.01f);
    track_shape_sample(s, 10 - s.length, &p1, &d1);
    CHECK(distance(p0, p1) < 0.01f);
    CHECK(dot(d0, d1) > 0.999f);
    track_shape_sample(s, 0, &p0, &d0);
    CHECK(p0 == s.pts[0]);
    CHECK(d0.y > 0.99f);  // anticlockwise circle starting at +x heads north
}

TEST(track_stroke_noisy_circle) {
    Array<Vec2> stroke;
    for (u32 i = 0; i < 300; i++) {
        f32 a = TAU * (f32)i / 290.0f;  // runs a little past the start
        f32 r = 300.0f + 4.0f * sinf((f32)i * 1.7f) + 3.0f * cosf((f32)i * 0.9f);
        stroke.push(Vec2(500 + r * cosf(a), 400 + r * sinf(a)));
    }
    Array<Vec2> ctrl;
    CHECK(track_from_stroke(stroke.data, stroke.count, TrackKind::Circuit, &ctrl));
    CHECK(ctrl.count >= 4 && ctrl.count <= TRACK_MAX_CTRL);
    CHECK(distance(ctrl.last(), ctrl[0]) > 0.015f * 850);
    TrackDoc doc;
    doc.ctrl.copy_from(ctrl);
    TrackShape s;
    CHECK(track_build(doc, &s));
    CHECK(s.valid && s.crossings.count == 0);

    Array<Vec2> open;
    CHECK(track_from_stroke(stroke.data, 150, TrackKind::Rally, &open));
    CHECK(open.count >= 2 && open[0] == stroke[0] && open.last() == stroke[149]);

    CHECK(!track_from_stroke(stroke.data, 7, TrackKind::Circuit, &ctrl));
    Array<Vec2> tiny;
    for (u32 i = 0; i < 20; i++) tiny.push(Vec2(0.01f * (f32)i, 0.02f * (f32)i));
    CHECK(!track_from_stroke(tiny.data, tiny.count, TrackKind::Circuit, &ctrl));
    Array<Vec2> line;
    for (u32 i = 0; i < 20; i++) line.push(Vec2(10.0f * (f32)i, 0));
    CHECK(!track_from_stroke(line.data, line.count, TrackKind::Circuit, &ctrl));  // no loop in a line
}

TEST(track_reverse_twice) {
    TrackDoc doc;
    make_circle(&doc.ctrl, 7, 50);
    TrackDoc orig;
    track_doc_copy(doc, &orig);
    track_reverse(&doc);
    CHECK(doc.ctrl[0] == orig.ctrl[0] && doc.ctrl[1] == orig.ctrl[6] && doc.ctrl[6] == orig.ctrl[1]);
    track_reverse(&doc);
    CHECK(track_doc_equal(doc, orig));

    doc.kind = orig.kind = TrackKind::Rally;
    track_reverse(&doc);
    CHECK(doc.ctrl[0] == orig.ctrl[6] && doc.ctrl[6] == orig.ctrl[0]);
    track_reverse(&doc);
    CHECK(track_doc_equal(doc, orig));
}

TEST(track_sanitize_and_limits) {
    TrackLimits k = track_limits(TrackKind::Kart);
    CHECK(k.min_length == 300 && k.max_length == 1500 && k.default_width == 8);
    TrackDoc doc;
    doc.kind = TrackKind::Kart;
    doc.length_m = 5000;
    doc.width_m = NAN;
    doc.smoothing = -1;
    // 39 ASCII bytes then a 2-byte character: the cut must not split it.
    doc.name.set("123456789012345678901234567890123456789\xC3\xA9xyz");
    for (u32 i = 0; i < TRACK_MAX_CTRL + 20; i++) doc.ctrl.push(Vec2((f32)i, 0));
    track_doc_sanitize(&doc);
    CHECK(doc.length_m == 1500 && doc.width_m == 8 && doc.smoothing == 0);
    CHECK(doc.name.len() == 39);
    CHECK(doc.ctrl.count == TRACK_MAX_CTRL);
}

TEST(track_json_round_trip) {
    TrackDoc doc;
    doc.name.set("Test \"ring\" \xC5\x91");
    make_doc(&doc, TrackKind::Circuit, 3123.25f, 11.3f);
    doc.smoothing = 0.37f;
    doc.generator = 3;
    doc.seed = 4000000000u;
    make_circle(&doc.ctrl, 11, 333.3f);
    doc.ctrl[2] = Vec2(1.0f / 3.0f, -1e-7f);
    StrBuf text;
    track_to_json(doc, &text);
    TrackDoc back;
    CHECK(track_from_json(text.str(), &back));
    CHECK(track_doc_equal(doc, back));

    TrackDoc empty;
    empty.kind = TrackKind::Rally;
    empty.length_m = 2000;
    empty.width_m = 7;
    track_to_json(empty, &text);
    CHECK(track_from_json(text.str(), &back));
    CHECK(track_doc_equal(empty, back));

    const char* bad[] = {
        "",
        "[]",
        "{\"format\":\"other\",\"version\":1,\"kind\":\"kart\",\"length\":900,\"width\":8,\"smoothing\":0,"
        "\"points\":[]}",
        "{\"format\":\"drawit-track\",\"version\":2,\"kind\":\"kart\",\"length\":900,\"width\":8,"
        "\"smoothing\":0,\"points\":[]}",
        "{\"format\":\"drawit-track\",\"version\":1,\"kind\":\"boat\",\"length\":900,\"width\":8,"
        "\"smoothing\":0,\"points\":[]}",
        "{\"format\":\"drawit-track\",\"version\":1,\"kind\":\"kart\",\"length\":\"900\",\"width\":8,"
        "\"smoothing\":0,\"points\":[]}",
        "{\"format\":\"drawit-track\",\"version\":1,\"kind\":\"kart\",\"length\":900,\"width\":8,"
        "\"smoothing\":0,\"points\":[[1,2,3]]}",
        "{\"format\":\"drawit-track\",\"version\":1,\"kind\":\"kart\",\"length\":900,\"width\":8,"
        "\"smoothing\":0,\"points\":[[1,\"2\"]]}",
        "{\"format\":\"drawit-track\",\"version\":1,\"kind\":\"kart\",\"length\":900,\"width\":8,"
        "\"smoothing\":0,\"seed\":-1,\"points\":[]}",
        "{\"format\":\"drawit-track\",\"version\":1,\"kind\":\"kart\",\"length\":1e300,\"width\":8,"
        "\"smoothing\":0,\"points\":[]}",
    };
    for (const char* b : bad) CHECK(!track_from_json(b, &back));

    // Loading clamps values into the kind's limits.
    CHECK(track_from_json("{\"format\":\"drawit-track\",\"version\":1,\"kind\":\"kart\",\"length\":90000,"
                          "\"width\":1,\"smoothing\":3,\"points\":[[1,2],[3,4]]}",
                          &back));
    CHECK(back.length_m == 1500 && back.width_m == 6 && back.smoothing == 1 && back.ctrl.count == 2);
}

TEST(track_share_code_round_trip) {
    TrackDoc doc;
    make_share_doc(&doc);
    StrBuf code;
    track_to_share_code(doc, &code);
    CHECK(str_starts_with(code.str(), "DRT1-"));

    TrackDoc back, quant;
    CHECK(track_from_share_code(code.str(), &back));
    quantize(doc, &quant);
    CHECK(track_doc_equal(back, quant));

    StrBuf code2;
    track_to_share_code(back, &code2);
    CHECK(str_eq(code.str(), code2.str()));

    // Decoding the same code twice gives the same document; codes survive surrounding spaces.
    StrBuf spaced("  ");
    spaced.append(code.str());
    spaced.append("\n");
    TrackDoc again;
    CHECK(track_from_share_code(spaced.str(), &again));
    CHECK(track_doc_equal(again, back));
}

TEST(track_share_code_rejects_garbage) {
    TrackDoc doc;
    make_share_doc(&doc);
    StrBuf code;
    track_to_share_code(doc, &code);
    TrackDoc out;
    CHECK(!track_from_share_code("", &out));
    CHECK(!track_from_share_code("DRT1-", &out));
    CHECK(!track_from_share_code("DRT1-AAAA", &out));
    CHECK(!track_from_share_code("hello world", &out));

    StrBuf wrong_prefix("DRT2");
    wrong_prefix.append(str_sub(code.str(), 4));
    CHECK(!track_from_share_code(wrong_prefix.str(), &out));

    // Every single changed character must be caught (checksum, format or bounds).
    for (usize i = 5; i < code.len(); i++) {
        StrBuf bad(code.str());
        char c = bad.buf[(u32)i];
        bad.buf[(u32)i] = c == 'A' ? 'B' : 'A';
        CHECK(!track_from_share_code(bad.str(), &out));
    }
    StrBuf cut(code.str());
    cut.truncate(code.len() - 3);
    CHECK(!track_from_share_code(cut.str(), &out));
}

TEST(track_history_undo_redo) {
    TrackHistory h;
    TrackDoc doc;
    doc.seed = 1;
    h.push(doc);
    doc.seed = 2;
    h.push(doc);
    doc.seed = 3;
    CHECK(h.can_undo() && !h.can_redo());

    CHECK(h.undo_step(&doc) && doc.seed == 2);
    CHECK(h.undo_step(&doc) && doc.seed == 1);
    CHECK(!h.undo_step(&doc) && doc.seed == 1);
    CHECK(h.redo_step(&doc) && doc.seed == 2);
    CHECK(h.redo_step(&doc) && doc.seed == 3);
    CHECK(!h.redo_step(&doc));

    CHECK(h.undo_step(&doc) && doc.seed == 2);
    h.push(doc);  // a new change clears redo
    doc.seed = 9;
    CHECK(!h.can_redo());
    CHECK(h.undo_step(&doc) && doc.seed == 2);

    // The limit drops the oldest steps.
    h.clear();
    h.limit = 3;
    for (u32 i = 0; i < 6; i++) {
        doc.seed = i;
        h.push(doc);
    }
    doc.seed = 6;
    CHECK(h.undo.count == 3);
    u32 steps = 0;
    while (h.undo_step(&doc)) steps++;
    CHECK(steps == 3 && doc.seed == 3);
}

TEST(track_smoothing_rounds_corners) {
    const Vec2 square[] = {{0, 0}, {300, 0}, {600, 0}, {600, 300}, {600, 600}, {300, 600}, {0, 600}, {0, 300}};
    f32 radius[3];
    const f32 amount[3] = {0.0f, 0.35f, 1.0f};
    for (u32 k = 0; k < 3; k++) {
        TrackDoc doc;
        doc.smoothing = amount[k];
        doc.ctrl.push_many(square, ARRAY_COUNT(square));
        TrackShape s;
        CHECK(track_build(doc, &s));
        CHECK(s.corners.count == 4 && s.crossings.count == 0);
        CHECK_NEAR(s.length, 3000, 3);
        radius[k] = s.min_radius;
    }
    CHECK(radius[0] * 1.2f < radius[1] && radius[1] * 1.2f < radius[2]);
    CHECK(radius[2] < 300);  // still a rounded square, not a circle (r = 477)
}

TEST(track_small_loop_is_one_corner) {
    TrackDoc doc;
    make_doc(&doc, TrackKind::Kart, 300, 8);
    make_circle(&doc.ctrl, 8, 10);
    TrackShape s;
    CHECK(track_build(doc, &s));
    CHECK(s.corners.count == 1);
    CHECK(s.corners.count == 1 && s.corners[0].s_start == 0 && s.corners[0].s_end == s.length);
    CHECK(s.corners.count == 1 && s.corners[0].dir == 1);
    CHECK(count_issues(s, TrackIssueType::TightCorner) == 0);  // r ~48 m is fine for a kart
    CHECK(s.longest_straight == 0);
}

TEST(track_stroke_straight_triangle) {
    // A stroke made of three perfectly straight sides still becomes a loop (its long sides are split).
    Array<Vec2> stroke;
    const Vec2 corners[4] = {Vec2(0, 0), Vec2(400, 0), Vec2(200, 300), Vec2(0, 0)};
    for (u32 c = 0; c < 3; c++)
        for (u32 i = 0; i < 20; i++) stroke.push(lerp(corners[c], corners[c + 1], (f32)i / 20.0f));
    Array<Vec2> ctrl;
    CHECK(track_from_stroke(stroke.data, stroke.count, TrackKind::Circuit, &ctrl));
    CHECK(ctrl.count >= 4);
    TrackDoc doc;
    doc.ctrl.copy_from(ctrl);
    TrackShape shape;
    CHECK(track_build(doc, &shape) && shape.valid);
}

TEST(track_smoothing_share_round_trip_10_30) {
    // 10 % and 30 % used to pick the smoothing pass count from the float's last bit, so a shared
    // track built differently for the receiver.
    const u32 pcts[3] = {10, 30, 55};
    for (u32 pct : pcts) {
        TrackDoc doc;
        doc.kind = TrackKind::Circuit;
        doc.length_m = 2500;
        doc.width_m = 12;
        doc.smoothing = (f32)pct * 0.01f;
        const Vec2 pts[7] = {Vec2(0, 0), Vec2(300, -40), Vec2(520, 120), Vec2(430, 380), Vec2(200, 300), Vec2(60, 420), Vec2(-120, 200)};
        for (const Vec2& p : pts) doc.ctrl.push(p);
        CHECK(track_normalize(&doc));
        StrBuf code, code2;
        track_to_share_code(doc, &code);
        TrackDoc back;
        CHECK(track_from_share_code(code.str(), &back));
        TrackShape a, b;
        CHECK(track_build(doc, &a) && track_build(back, &b));
        CHECK(a.pts.count == b.pts.count);
        f32 worst = 0;
        for (u32 i = 0; i < a.pts.count && i < b.pts.count; i++) worst = Max(worst, length(a.pts[i] - b.pts[i]));
        printf("smoothing %u%%: worst %.4f m\n", pct, worst);
        CHECK(worst < 0.5f);
        CHECK(fabsf(b.scale - 1.0f) < 1e-3f);
    }
}

TEST(track_far_points_and_scribbles_are_rejected) {
    TrackDoc doc;
    doc.kind = TrackKind::Circuit;
    doc.ctrl.push(Vec2(1e17f, 1e17f));
    doc.ctrl.push(Vec2(1e17f, 0));
    doc.ctrl.push(Vec2(0, 0));
    track_doc_sanitize(&doc);
    CHECK(doc.ctrl.count == 1);
    // A 400-point star crosses itself tens of thousands of times: capped quickly and not valid.
    TrackDoc star;
    star.kind = TrackKind::Circuit;
    star.length_m = 7000;
    star.width_m = 12;
    star.smoothing = 0;
    for (u32 i = 0; i < 400; i++) {
        f32 a = 6.2831853f * (f32)((i * 199) % 400) / 400.0f;
        star.ctrl.push(Vec2(1000 * cosf(a), 1000 * sinf(a)));
    }
    TrackShape sh;
    track_build(star, &sh);
    CHECK(!sh.valid);
    CHECK(sh.crossings.count <= TRACK_MAX_CROSSINGS);
}
