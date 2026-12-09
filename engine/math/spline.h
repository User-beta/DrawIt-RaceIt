// Polyline and spline tools for the track pipeline: simplification, centripetal Catmull-Rom,
// even resampling, smoothing, curvature and self-intersections. Coordinates are metres; a
// "closed" line connects its last point back to the first (the first point is NOT repeated).
#pragma once

#include "../base/array.h"
#include "math.h"

f32 polyline_length(const Vec2* p, u32 n, bool closed);
// Signed area of a closed polygon: positive when the points run anticlockwise (x right, y up).
f32 polygon_area(const Vec2* p, u32 n);
Vec2 polygon_centroid(const Vec2* p, u32 n);  // area centroid; falls back to the point average

// Ramer-Douglas-Peucker. Keeps the points that are farther than epsilon from the simplified line.
// Open lines keep both ends. Closed lines keep point 0 and stay closed (out has no repeated point).
void rdp_simplify(const Vec2* p, u32 n, f32 epsilon, bool closed, Array<Vec2>* out);

// Centripetal Catmull-Rom (alpha = 0.5) through every control point, with per_segment samples per
// span. Closed: n * per_segment points, starting at ctrl[0]. Open: (n - 1) * per_segment + 1 points,
// from ctrl[0] to ctrl[n - 1] (end tangents from mirrored phantom points). Coincident control points
// must not produce NaN.
void catmull_rom(const Vec2* ctrl, u32 n, bool closed, u32 per_segment, Array<Vec2>* out);

// Points spaced evenly along the line. Closed: count = max(3, round(length / spacing)), so the loop
// divides exactly; out[0] = p[0]. Open: count = max(2, round(length / spacing) + 1), out[0] = p[0] and
// out[last] = p[n - 1].
void resample_even(const Vec2* p, u32 n, bool closed, f32 spacing, Array<Vec2>* out);

// Taubin smoothing (a shrink step with +strength and an inflate step with -(strength + 0.03)) repeated
// `iterations` times; strength 0..0.5. Open lines keep their two end points fixed.
void smooth_polyline(Array<Vec2>* pts, bool closed, f32 strength, u32 iterations);

// Signed curvature in 1/m (positive = turning left, x right / y up) at each point, from the circle
// through the neighbours. Open lines: the end points copy their neighbour's value.
void polyline_curvature(const Vec2* p, u32 n, bool closed, Array<f32>* out);

// Proper intersection of segments a0-a1 and b0-b1 (touching at end points counts; parallel overlap
// does not). On success ta / tb are the parameters along each segment.
bool segments_intersect(Vec2 a0, Vec2 a1, Vec2 b0, Vec2 b1, f32* ta, f32* tb);

struct Crossing {
    u32 seg_a = 0, seg_b = 0;   // seg_a < seg_b; segment i runs from p[i] to p[i + 1] (closed: wraps)
    f32 t_a = 0, t_b = 0;
    Vec2 pos;
};
// Every crossing between non-adjacent segments, sorted by (seg_a, seg_b). Uses a uniform grid, so it is
// fast for the ~2 m resampled tracks (up to ~5000 points).
void self_intersections(const Vec2* p, u32 n, bool closed, Array<Crossing>* out);

// Nearest point on the line to q: returns the segment index and sets *t (0..1 on that segment) and
// *dist_sq.
u32 polyline_nearest(const Vec2* p, u32 n, bool closed, Vec2 q, f32* t, f32* dist_sq);
