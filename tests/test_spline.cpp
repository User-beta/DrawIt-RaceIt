// Tests for the polyline and spline tools in engine/math/spline.h.
#include "../engine/math/spline.h"
#include "test.h"

#include <time.h>

namespace {

// Circle of n points, anticlockwise unless cw is set.
void make_circle(Array<Vec2>* out, u32 n, f32 radius, bool cw) {
    out->clear();
    for (u32 i = 0; i < n; i++) {
        f32 a = TAU * (f32)i / (f32)n;
        out->push(Vec2(radius * cosf(a), (cw ? -1.0f : 1.0f) * radius * sinf(a)));
    }
}

// Figure-8 (lemniscate of Gerono). The phase keeps the crossing off the sample points.
void make_figure8(Array<Vec2>* out, u32 n, f32 size) {
    out->clear();
    for (u32 i = 0; i < n; i++) {
        f32 a = TAU * ((f32)i + 0.37f) / (f32)n;
        out->push(Vec2(size * cosf(a), size * 0.5f * sinf(2.0f * a)));
    }
}

bool all_finite(const Array<Vec2>& pts) {
    for (u32 i = 0; i < pts.count; i++) {
        if (!isfinite(pts[i].x) || !isfinite(pts[i].y)) return false;
    }
    return true;
}

// Largest relative deviation of the gaps between neighbours from their mean.
f32 spacing_error(const Array<Vec2>& pts, bool closed) {
    u32 m = closed ? pts.count : pts.count - 1;
    f32 sum = 0.0f;
    for (u32 i = 0; i < m; i++) sum += distance(pts[i], pts[(i + 1) % pts.count]);
    f32 mean = sum / (f32)m;
    f32 worst = 0.0f;
    for (u32 i = 0; i < m; i++) worst = Max(worst, fabsf(distance(pts[i], pts[(i + 1) % pts.count]) - mean) / mean);
    return worst;
}

const Vec2 SQUARE_CCW[4] = {{0, 0}, {10, 0}, {10, 10}, {0, 10}};
const Vec2 SQUARE_CW[4] = {{0, 0}, {0, 10}, {10, 10}, {10, 0}};

}  // namespace

TEST(spline_length_area_centroid) {
    CHECK_NEAR(polyline_length(SQUARE_CCW, 4, true), 40.0f, 1e-4f);
    CHECK_NEAR(polyline_length(SQUARE_CCW, 4, false), 30.0f, 1e-4f);
    CHECK_NEAR(polygon_area(SQUARE_CCW, 4), 100.0f, 1e-3f);
    CHECK_NEAR(polygon_area(SQUARE_CW, 4), -100.0f, 1e-3f);
    Vec2 c = polygon_centroid(SQUARE_CW, 4);
    CHECK_NEAR(c.x, 5.0f, 1e-4f);
    CHECK_NEAR(c.y, 5.0f, 1e-4f);
    // An L-shaped polygon: the area centroid differs from the point average.
    const Vec2 l_shape[6] = {{0, 0}, {20, 0}, {20, 10}, {10, 10}, {10, 20}, {0, 20}};
    c = polygon_centroid(l_shape, 6);
    CHECK_NEAR(c.x, 25.0f / 3.0f, 1e-3f);
    CHECK_NEAR(c.y, 25.0f / 3.0f, 1e-3f);
    // Degenerate input falls back to the point average without NaN.
    const Vec2 line[3] = {{0, 0}, {1, 1}, {2, 2}};
    c = polygon_centroid(line, 3);
    CHECK_NEAR(c.x, 1.0f, 1e-5f);
    CHECK_NEAR(c.y, 1.0f, 1e-5f);
}

TEST(spline_rdp_open_and_closed) {
    // Noisy straight line: only the two ends survive.
    Array<Vec2> line;
    for (u32 i = 0; i <= 50; i++) line.push(Vec2((f32)i, (i % 2 ? 0.05f : -0.05f)));
    Array<Vec2> out;
    rdp_simplify(line.data, line.count, 0.2f, false, &out);
    CHECK(out.count == 2);
    CHECK(out[0] == line[0] && out[1] == line.last());

    // A sharp corner is kept.
    line.clear();
    for (u32 i = 0; i <= 10; i++) line.push(Vec2((f32)i, 0));
    for (u32 i = 1; i <= 10; i++) line.push(Vec2(10, (f32)i));
    rdp_simplify(line.data, line.count, 0.1f, false, &out);
    CHECK(out.count == 3);
    CHECK(out[1] == Vec2(10, 0));

    // Closed: a densely sampled square comes back as its 4 corners and keeps point 0.
    Array<Vec2> sq;
    sq.push(Vec2(3, 0));  // start mid-edge on purpose
    for (u32 i = 4; i <= 10; i++) sq.push(Vec2((f32)i, 0));
    for (u32 i = 1; i <= 10; i++) sq.push(Vec2(10, (f32)i));
    for (u32 i = 9; i < 10; i--) sq.push(Vec2((f32)i, 10));
    for (u32 i = 9; i >= 1; i--) sq.push(Vec2(0, (f32)i));
    for (u32 i = 0; i <= 2; i++) sq.push(Vec2((f32)i, 0));
    rdp_simplify(sq.data, sq.count, 0.1f, true, &out);
    CHECK(out.count == 5);  // point 0 plus the 4 corners
    CHECK(out[0] == Vec2(3, 0));
    CHECK(!(out.last() == out[0]));
}

TEST(spline_catmull_rom_counts_and_control_points) {
    Array<Vec2> out;
    catmull_rom(SQUARE_CCW, 4, true, 8, &out);
    CHECK(out.count == 32);
    for (u32 i = 0; i < 4; i++) CHECK(out[i * 8] == SQUARE_CCW[i]);
    CHECK(all_finite(out));

    const Vec2 ctrl[5] = {{0, 0}, {10, 3}, {20, -2}, {35, 5}, {40, 0}};
    catmull_rom(ctrl, 5, false, 8, &out);
    CHECK(out.count == 4 * 8 + 1);
    for (u32 i = 0; i < 5; i++) CHECK(out[i * 8] == ctrl[i]);
    CHECK(all_finite(out));

    // Collinear evenly spaced points give a straight curve with even samples.
    const Vec2 straight[4] = {{0, 0}, {1, 0}, {2, 0}, {3, 0}};
    catmull_rom(straight, 4, false, 4, &out);
    for (u32 i = 0; i < out.count; i++) {
        CHECK_NEAR(out[i].y, 0.0f, 1e-6f);
        CHECK_NEAR(out[i].x, 0.25f * (f32)i, 1e-5f);
    }

    // Edge cases: one control point, zero samples per span.
    catmull_rom(ctrl, 1, false, 8, &out);
    CHECK(out.count == 1 && out[0] == ctrl[0]);
    catmull_rom(ctrl, 2, false, 0, &out);
    CHECK(out.count == 2 && out[1] == ctrl[1]);
}

TEST(spline_catmull_rom_duplicate_points) {
    const Vec2 dup[7] = {{0, 0}, {0, 0}, {5, 5}, {10, 0}, {10, 0}, {10, 0}, {0, 0}};
    Array<Vec2> out;
    catmull_rom(dup, 7, true, 6, &out);
    CHECK(out.count == 42);
    CHECK(all_finite(out));
    catmull_rom(dup, 7, false, 6, &out);
    CHECK(out.count == 37);
    CHECK(all_finite(out));
    // A span between two equal points stays on that point.
    for (u32 k = 0; k <= 6; k++) {
        CHECK_NEAR(out[6 * 3 + k].x, 10.0f, 1e-3f);
        CHECK_NEAR(out[6 * 3 + k].y, 0.0f, 1e-3f);
    }
    // All points identical, far from the origin.
    Vec2 same[4] = {{5000, -3000}, {5000, -3000}, {5000, -3000}, {5000, -3000}};
    catmull_rom(same, 4, true, 5, &out);
    CHECK(all_finite(out));
    for (u32 i = 0; i < out.count; i++) CHECK(out[i] == same[0]);
}

TEST(spline_resample_closed_circle) {
    Array<Vec2> circle;
    make_circle(&circle, 64, 50.0f, false);  // coarse: a curvy polygon
    f32 len = polyline_length(circle.data, circle.count, true);
    Array<Vec2> out;
    resample_even(circle.data, circle.count, true, 2.0f, &out);
    CHECK(out.count == (u32)floorf(len / 2.0f + 0.5f));
    CHECK(out[0] == circle[0]);
    CHECK(spacing_error(out, true) < 0.01f);
    CHECK_NEAR(polyline_length(out.data, out.count, true), len, len * 0.01f);

    // Very short loops still give 3 points.
    resample_even(circle.data, circle.count, true, 1000.0f, &out);
    CHECK(out.count == 3);
}

TEST(spline_resample_open_arc) {
    Array<Vec2> arc;
    for (u32 i = 0; i <= 40; i++) {
        f32 a = PI * (f32)i / 40.0f;
        arc.push(Vec2(30.0f * cosf(a), 30.0f * sinf(a)));
    }
    f32 len = polyline_length(arc.data, arc.count, false);
    Array<Vec2> out;
    resample_even(arc.data, arc.count, false, 1.5f, &out);
    CHECK(out.count == (u32)floorf(len / 1.5f + 0.5f) + 1);
    CHECK(out[0] == arc[0]);
    CHECK(out.last() == arc.last());
    CHECK(spacing_error(out, false) < 0.01f);

    // Degenerate: coincident points and a bad spacing give the minimum count, no NaN.
    const Vec2 dots[3] = {{1, 1}, {1, 1}, {1, 1}};
    resample_even(dots, 3, false, 2.0f, &out);
    CHECK(out.count == 2 && all_finite(out));
    resample_even(arc.data, arc.count, false, 0.0f, &out);
    CHECK(out.count == 2 && out.last() == arc.last());
}

TEST(spline_smoothing) {
    // Open L shape: the corner gets rounded, the ends stay put.
    Array<Vec2> pts;
    for (u32 i = 0; i <= 20; i++) pts.push(Vec2((f32)i, 0));
    for (u32 i = 1; i <= 20; i++) pts.push(Vec2(20, (f32)i));
    Array<f32> k_before, k_after;
    polyline_curvature(pts.data, pts.count, false, &k_before);
    Vec2 first = pts[0], last = pts.last();
    smooth_polyline(&pts, false, 0.5f, 10);
    polyline_curvature(pts.data, pts.count, false, &k_after);
    f32 max_before = 0.0f, max_after = 0.0f;
    for (u32 i = 0; i < pts.count; i++) {
        max_before = Max(max_before, fabsf(k_before[i]));
        max_after = Max(max_after, fabsf(k_after[i]));
    }
    CHECK(max_after < max_before * 0.75f);  // Taubin is gentle: about 1.41 -> 0.9 here
    CHECK(pts[0] == first && pts.last() == last);
    CHECK(distance(pts[20], Vec2(20, 0)) > 0.2f);
    CHECK(all_finite(pts));

    // Closed circle: Taubin smoothing barely shrinks it.
    make_circle(&pts, 100, 50.0f, false);
    f32 area = polygon_area(pts.data, pts.count);
    smooth_polyline(&pts, true, 0.5f, 20);
    CHECK_NEAR(polygon_area(pts.data, pts.count), area, area * 0.02f);
}

TEST(spline_curvature_circle) {
    Array<Vec2> circle;
    Array<f32> k;
    make_circle(&circle, 200, 50.0f, false);
    polyline_curvature(circle.data, circle.count, true, &k);
    CHECK(k.count == 200);
    for (u32 i = 0; i < k.count; i++) CHECK_NEAR(k[i], 0.02f, 1e-4f);
    make_circle(&circle, 200, 50.0f, true);
    polyline_curvature(circle.data, circle.count, true, &k);
    for (u32 i = 0; i < k.count; i++) CHECK_NEAR(k[i], -0.02f, 1e-4f);
    // Open line: ends copy their neighbour; duplicates give 0, not NaN.
    polyline_curvature(circle.data, 10, false, &k);
    CHECK(k[0] == k[1] && k[9] == k[8]);
    const Vec2 dup[4] = {{0, 0}, {0, 0}, {1, 0}, {1, 1}};
    polyline_curvature(dup, 4, false, &k);
    for (u32 i = 0; i < 4; i++) CHECK(isfinite(k[i]));
}

TEST(spline_segments_intersect) {
    f32 ta = -1, tb = -1;
    CHECK(segments_intersect(Vec2(0, 0), Vec2(10, 10), Vec2(0, 10), Vec2(10, 0), &ta, &tb));
    CHECK_NEAR(ta, 0.5f, 1e-6f);
    CHECK_NEAR(tb, 0.5f, 1e-6f);
    CHECK(segments_intersect(Vec2(0, 0), Vec2(4, 0), Vec2(1, -1), Vec2(1, 3), &ta, &tb));
    CHECK_NEAR(ta, 0.25f, 1e-6f);
    CHECK_NEAR(tb, 0.25f, 1e-6f);
    // Misses, parallel overlap and a zero-length segment.
    CHECK(!segments_intersect(Vec2(0, 0), Vec2(1, 0), Vec2(2, -1), Vec2(2, 1), &ta, &tb));
    CHECK(!segments_intersect(Vec2(0, 0), Vec2(4, 0), Vec2(1, 0), Vec2(3, 0), &ta, &tb));
    CHECK(!segments_intersect(Vec2(0, 0), Vec2(4, 0), Vec2(0, 1), Vec2(4, 1), &ta, &tb));
    CHECK(!segments_intersect(Vec2(0, 0), Vec2(4, 0), Vec2(2, 0), Vec2(2, 0), &ta, &tb));
    // Touching at an end point counts.
    CHECK(segments_intersect(Vec2(0, 0), Vec2(4, 0), Vec2(4, 0), Vec2(4, 5), &ta, &tb));
    CHECK_NEAR(ta, 1.0f, 1e-6f);
    CHECK_NEAR(tb, 0.0f, 1e-6f);
    CHECK(segments_intersect(Vec2(0, 0), Vec2(4, 0), Vec2(2, 0), Vec2(2, 5), &ta, &tb));
}

TEST(spline_self_intersections) {
    Array<Vec2> pts;
    Array<Crossing> out;
    make_circle(&pts, 300, 50.0f, false);
    self_intersections(pts.data, pts.count, true, &out);
    CHECK(out.count == 0);

    make_figure8(&pts, 200, 50.0f);
    self_intersections(pts.data, pts.count, true, &out);
    CHECK(out.count == 1);
    if (out.count == 1) {
        CHECK(out[0].seg_a < out[0].seg_b);
        CHECK_NEAR(out[0].pos.x, 0.0f, 0.05f);
        CHECK_NEAR(out[0].pos.y, 0.0f, 0.05f);
    }

    // Pentagram: 5 crossings, sorted by (seg_a, seg_b).
    Array<Vec2> star;
    for (u32 i = 0; i < 5; i++) {
        f32 a = TAU * (f32)((i * 2) % 5) / 5.0f;
        star.push(Vec2(20.0f * cosf(a), 20.0f * sinf(a)));
    }
    self_intersections(star.data, star.count, true, &out);
    CHECK(out.count == 5);
    for (u32 i = 1; i < out.count; i++) {
        bool ordered = out[i - 1].seg_a < out[i].seg_a ||
                       (out[i - 1].seg_a == out[i].seg_a && out[i - 1].seg_b < out[i].seg_b);
        CHECK(ordered);
    }
    // Open: the last and first segments are not neighbours, so the closing crossing is not there.
    self_intersections(star.data, star.count, false, &out);
    CHECK(out.count == 3);
}

TEST(spline_self_intersections_big_figure8) {
    Array<Vec2> pts;
    make_figure8(&pts, 5000, 400.0f);
    Array<Crossing> out;
    clock_t start = clock();
    for (int rep = 0; rep < 10; rep++) self_intersections(pts.data, pts.count, true, &out);
    f64 seconds = (f64)(clock() - start) / CLOCKS_PER_SEC;
    CHECK(out.count == 1);
    CHECK(seconds < 0.5);  // 10 runs; the grid takes a few ms each
}

TEST(spline_polyline_nearest) {
    f32 t = -1, d = -1;
    u32 seg = polyline_nearest(SQUARE_CCW, 4, true, Vec2(-3, 4), &t, &d);
    CHECK(seg == 3);  // edge from (0, 10) back to (0, 0)
    CHECK_NEAR(t, 0.6f, 1e-5f);
    CHECK_NEAR(d, 9.0f, 1e-4f);
    seg = polyline_nearest(SQUARE_CCW, 4, false, Vec2(-3, 4), &t, &d);
    CHECK(seg == 0);  // open: no closing edge, nearest is the corner (0, 0)
    CHECK_NEAR(t, 0.0f, 1e-6f);
    CHECK_NEAR(d, 25.0f, 1e-4f);
    seg = polyline_nearest(SQUARE_CCW, 4, true, Vec2(7, 12), &t, &d);
    CHECK(seg == 2);
    CHECK_NEAR(t, 0.3f, 1e-5f);
    CHECK_NEAR(d, 4.0f, 1e-4f);
}
