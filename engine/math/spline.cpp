#include "spline.h"

#include <float.h>

namespace {

// Number of segments in a line of n points.
u32 segment_count(u32 n, bool closed) {
    if (n < 2) return 0;
    return closed ? n : n - 1;
}

// Index of the point after i, wrapping for closed lines.
u32 next_index(u32 i, u32 n) { return i + 1 < n ? i + 1 : 0; }

// Squared distance from q to the segment a-b (safe when a == b).
f32 point_segment_dist_sq(Vec2 q, Vec2 a, Vec2 b, f32* t_out) {
    Vec2 d = b - a;
    f32 len_sq = length_sq(d);
    f32 t = 0.0f;
    if (len_sq > 0.0f) t = Clamp(dot(q - a, d) / len_sq, 0.0f, 1.0f);
    if (t_out) *t_out = t;
    return length_sq(q - (a + d * t));
}

// ---------------------------------------------------------------------------------------------
// Ramer-Douglas-Peucker on the span [first, last]; index n means point 0 (closing span).

struct Span {
    u32 first, last;
};

void rdp_spans(const Vec2* p, u32 n, f32 eps_sq, Array<Span>* stack, Array<u8>* keep) {
    while (stack->count > 0) {
        Span s = stack->last();
        stack->pop();
        if (s.last <= s.first + 1) continue;
        Vec2 a = p[s.first];
        Vec2 b = p[s.last % n];
        f32 best = -1.0f;
        u32 best_i = s.first;
        for (u32 i = s.first + 1; i < s.last; i++) {
            f32 d = point_segment_dist_sq(p[i], a, b, nullptr);
            if (d > best) {
                best = d;
                best_i = i;
            }
        }
        if (best <= eps_sq) continue;
        (*keep)[best_i] = 1;
        stack->push({s.first, best_i});
        stack->push({best_i, s.last});
    }
}

// ---------------------------------------------------------------------------------------------
// Centripetal Catmull-Rom on one span P1 -> P2 (Barry-Goldman pyramid).

// Smallest knot step. Keeps the divisions finite when control points coincide; the lerp form below
// stays exact for equal points, so the tiny step does not blow up rounding errors.
constexpr f32 MIN_KNOT_STEP = 1e-4f;

f32 knot_step(Vec2 a, Vec2 b) { return Max(sqrtf(length(b - a)), MIN_KNOT_STEP); }

struct CrSpan {
    Vec2 p0, p1, p2, p3;
    f32 t0, t1, t2, t3;
};

CrSpan cr_span(Vec2 p0, Vec2 p1, Vec2 p2, Vec2 p3) {
    CrSpan s;
    s.p0 = p0;
    s.p1 = p1;
    s.p2 = p2;
    s.p3 = p3;
    s.t0 = 0.0f;
    s.t1 = s.t0 + knot_step(p0, p1);
    s.t2 = s.t1 + knot_step(p1, p2);
    s.t3 = s.t2 + knot_step(p2, p3);
    return s;
}

// Point on the span at u = 0..1 (u = 0 is P1, u = 1 is P2).
Vec2 cr_eval(const CrSpan& s, f32 u) {
    f32 t = s.t1 + (s.t2 - s.t1) * u;
    Vec2 a1 = lerp(s.p0, s.p1, (t - s.t0) / (s.t1 - s.t0));
    Vec2 a2 = lerp(s.p1, s.p2, (t - s.t1) / (s.t2 - s.t1));
    Vec2 a3 = lerp(s.p2, s.p3, (t - s.t2) / (s.t3 - s.t2));
    Vec2 b1 = lerp(a1, a2, (t - s.t0) / (s.t2 - s.t0));
    Vec2 b2 = lerp(a2, a3, (t - s.t1) / (s.t3 - s.t1));
    return lerp(b1, b2, (t - s.t1) / (s.t2 - s.t1));
}

// Control point i of an open line, with mirrored phantom points at i = -1 and i = n.
Vec2 open_ctrl(const Vec2* c, u32 n, i64 i) {
    if (i < 0) return c[0] * 2.0f - c[n > 1 ? 1 : 0];
    if (i >= (i64)n) return c[n - 1] * 2.0f - c[n > 1 ? n - 2 : 0];
    return c[i];
}

// ---------------------------------------------------------------------------------------------
// Taubin smoothing: one Laplacian pass with the given factor (Jacobi style, uses a copy).

void laplacian_pass(Array<Vec2>* pts, Array<Vec2>* tmp, bool closed, f32 factor) {
    u32 n = pts->count;
    tmp->copy_from(*pts);
    const Vec2* src = tmp->data;
    Vec2* dst = pts->data;
    u32 first = closed ? 0 : 1;
    u32 end = closed ? n : n - 1;
    for (u32 i = first; i < end; i++) {
        Vec2 prev = src[i == 0 ? n - 1 : i - 1];
        Vec2 next = src[next_index(i, n)];
        Vec2 mid = (prev + next) * 0.5f;
        dst[i] = src[i] + (mid - src[i]) * factor;
    }
}

// ---------------------------------------------------------------------------------------------
// Uniform grid of segment bounding boxes for self_intersections.

struct Box {
    f32 min_x, min_y, max_x, max_y;
};

Box segment_box(Vec2 a, Vec2 b) { return {Min(a.x, b.x), Min(a.y, b.y), Max(a.x, b.x), Max(a.y, b.y)}; }

bool boxes_overlap(const Box& a, const Box& b) {
    return a.min_x <= b.max_x && b.min_x <= a.max_x && a.min_y <= b.max_y && b.min_y <= a.max_y;
}

struct SegGrid {
    f32 origin_x = 0, origin_y = 0, inv_cell = 1;
    u32 cells_x = 1, cells_y = 1;
    Array<u32> cell_start;  // cells_x * cells_y + 1 offsets into items
    Array<u32> items;       // segment indices, grouped by cell

    u32 cell_x(f32 x) const {
        f32 c = floorf((x - origin_x) * inv_cell);
        return (u32)Clamp(c, 0.0f, (f32)(cells_x - 1));
    }
    u32 cell_y(f32 y) const {
        f32 c = floorf((y - origin_y) * inv_cell);
        return (u32)Clamp(c, 0.0f, (f32)(cells_y - 1));
    }
};

// Picks the cell size and grid dimensions; false if the bounds are not finite.
bool grid_setup(const Box* boxes, u32 m, f32 avg_len, SegGrid* g) {
    Box all = boxes[0];
    for (u32 i = 1; i < m; i++) {
        all.min_x = Min(all.min_x, boxes[i].min_x);
        all.min_y = Min(all.min_y, boxes[i].min_y);
        all.max_x = Max(all.max_x, boxes[i].max_x);
        all.max_y = Max(all.max_y, boxes[i].max_y);
    }
    f32 w = all.max_x - all.min_x;
    f32 h = all.max_y - all.min_y;
    if (!isfinite(w) || !isfinite(h)) return false;

    // A few average segment lengths per cell, but never more cells than ~4 per segment.
    f32 cell = Max(avg_len * 4.0f, Max(Max(w, h) * 1e-6f, 1e-6f));
    f64 max_cells = Max(1024.0, 4.0 * (f64)m);
    while (((f64)floorf(w / cell) + 1.0) * ((f64)floorf(h / cell) + 1.0) > max_cells) cell *= 2.0f;

    g->origin_x = all.min_x;
    g->origin_y = all.min_y;
    g->inv_cell = 1.0f / cell;
    g->cells_x = (u32)floorf(w / cell) + 1;
    g->cells_y = (u32)floorf(h / cell) + 1;
    return true;
}

// Fills the grid with every segment in every cell its box touches (counting sort, two passes).
void grid_fill(const Box* boxes, u32 m, SegGrid* g) {
    u32 cells = g->cells_x * g->cells_y;
    g->cell_start.clear();
    g->cell_start.resize(cells + 1);
    memset(g->cell_start.data, 0, sizeof(u32) * (usize)(cells + 1));
    for (int pass = 0; pass < 2; pass++) {
        for (u32 s = 0; s < m; s++) {
            u32 x0 = g->cell_x(boxes[s].min_x), x1 = g->cell_x(boxes[s].max_x);
            u32 y0 = g->cell_y(boxes[s].min_y), y1 = g->cell_y(boxes[s].max_y);
            for (u32 y = y0; y <= y1; y++) {
                for (u32 x = x0; x <= x1; x++) {
                    u32 c = y * g->cells_x + x;
                    if (pass == 0) {
                        g->cell_start[c + 1]++;
                    } else {
                        g->items[g->cell_start[c]++] = s;
                    }
                }
            }
        }
        if (pass == 0) {
            // Turn counts into start offsets, then size the item list.
            for (u32 c = 0; c < cells; c++) g->cell_start[c + 1] += g->cell_start[c];
            g->items.resize(g->cell_start[cells]);
        } else {
            // The fill advanced each start to the next cell's start; shift them back.
            for (u32 c = cells; c > 0; c--) g->cell_start[c] = g->cell_start[c - 1];
            g->cell_start[0] = 0;
        }
    }
}

bool segments_adjacent(u32 a, u32 b, u32 m, bool closed) {
    if (b == a + 1 || a == b + 1) return true;
    return closed && m > 2 && ((a == 0 && b == m - 1) || (b == 0 && a == m - 1));
}

void sort_u32(u32* v, u32 n) {
    // Insertion sort: the candidate lists are short.
    for (u32 i = 1; i < n; i++) {
        u32 x = v[i];
        u32 j = i;
        while (j > 0 && v[j - 1] > x) {
            v[j] = v[j - 1];
            j--;
        }
        v[j] = x;
    }
}

}  // namespace

// ---------------------------------------------------------------------------------------------

f32 polyline_length(const Vec2* p, u32 n, bool closed) {
    u32 m = segment_count(n, closed);
    f64 total = 0.0;
    for (u32 i = 0; i < m; i++) total += distance(p[i], p[next_index(i, n)]);
    return (f32)total;
}

f32 polygon_area(const Vec2* p, u32 n) {
    if (n < 3) return 0.0f;
    // Shoelace formula, relative to p[0] to keep precision far from the origin.
    f64 sum = 0.0;
    for (u32 i = 1; i + 1 < n; i++) sum += cross(p[i] - p[0], p[i + 1] - p[0]);
    return (f32)(sum * 0.5);
}

Vec2 polygon_centroid(const Vec2* p, u32 n) {
    if (n == 0) return Vec2(0, 0);
    f64 avg_x = 0.0, avg_y = 0.0;
    for (u32 i = 0; i < n; i++) {
        avg_x += p[i].x;
        avg_y += p[i].y;
    }
    Vec2 avg((f32)(avg_x / n), (f32)(avg_y / n));
    if (n < 3) return avg;

    // Sum of triangle (p0, pi, pi+1) centroids weighted by signed area.
    f64 area2 = 0.0, abs_area2 = 0.0, cx = 0.0, cy = 0.0;
    for (u32 i = 1; i + 1 < n; i++) {
        Vec2 a = p[i] - p[0], b = p[i + 1] - p[0];
        f64 w = cross(a, b);
        area2 += w;
        abs_area2 += fabs(w);
        cx += w * (a.x + b.x);
        cy += w * (a.y + b.y);
    }
    // Tiny area (a line or a single point): the area centroid is meaningless.
    f64 extent = 0.0;
    for (u32 i = 0; i < n; i++) extent = Max(extent, (f64)length_sq(p[i] - p[0]));
    if (fabs(area2) <= extent * 1e-9) return avg;
    // Self-crossing outlines (a figure 8): the lobes' signed areas cancel and the area centroid can
    // land far outside the shape, so use the point average there.
    if (fabs(area2) < 0.25 * abs_area2) return avg;
    Vec2 c(p[0].x + (f32)(cx / (3.0 * area2)), p[0].y + (f32)(cy / (3.0 * area2)));
    Vec2 lo = p[0], hi = p[0];
    for (u32 i = 1; i < n; i++) {
        lo = Vec2(Min(lo.x, p[i].x), Min(lo.y, p[i].y));
        hi = Vec2(Max(hi.x, p[i].x), Max(hi.y, p[i].y));
    }
    if (c.x < lo.x || c.y < lo.y || c.x > hi.x || c.y > hi.y) return avg;
    return c;
}

void rdp_simplify(const Vec2* p, u32 n, f32 epsilon, bool closed, Array<Vec2>* out) {
    out->clear();
    if (n <= 2 || (closed && n <= 3)) {
        out->push_many(p, n);
        return;
    }
    f32 eps = Max(epsilon, 0.0f);
    Array<u8> keep;
    keep.resize(n);
    memset(keep.data, 0, n);
    Array<Span> stack;
    keep[0] = 1;
    if (closed) {
        // Split the loop at the point farthest from p[0], then simplify both halves.
        u32 far_i = 0;
        f32 far_d = 0.0f;
        for (u32 i = 1; i < n; i++) {
            f32 d = length_sq(p[i] - p[0]);
            if (d > far_d) {
                far_d = d;
                far_i = i;
            }
        }
        if (far_i != 0) {
            keep[far_i] = 1;
            stack.push({0, far_i});
            stack.push({far_i, n});
        }
    } else {
        keep[n - 1] = 1;
        stack.push({0, n - 1});
    }
    rdp_spans(p, n, eps * eps, &stack, &keep);
    for (u32 i = 0; i < n; i++) {
        if (keep[i]) out->push(p[i]);
    }
}

void catmull_rom(const Vec2* ctrl, u32 n, bool closed, u32 per_segment, Array<Vec2>* out) {
    out->clear();
    if (n == 0) return;
    u32 steps = Max(per_segment, 1u);  // 0 samples per span would lose the control points
    u32 spans = closed ? n : n - 1;
    out->reserve(spans * steps + 1);
    for (u32 i = 0; i < spans; i++) {
        CrSpan s;
        if (closed) {
            s = cr_span(ctrl[(i + n - 1) % n], ctrl[i], ctrl[(i + 1) % n], ctrl[(i + 2) % n]);
        } else {
            s = cr_span(open_ctrl(ctrl, n, (i64)i - 1), ctrl[i], ctrl[i + 1], open_ctrl(ctrl, n, (i64)i + 2));
        }
        out->push(ctrl[i]);  // exact control point at the start of each span
        for (u32 k = 1; k < steps; k++) out->push(cr_eval(s, (f32)k / (f32)steps));
    }
    if (!closed) out->push(ctrl[n - 1]);
}

void resample_even(const Vec2* p, u32 n, bool closed, f32 spacing, Array<Vec2>* out) {
    out->clear();
    if (n == 0) return;
    u32 m = segment_count(n, closed);

    // Cumulative arc length at the start of every segment (doubles for long lines).
    Array<f64> cum;
    cum.resize(m + 1);
    cum[0] = 0.0;
    for (u32 i = 0; i < m; i++) cum[i + 1] = cum[i] + distance(p[i], p[next_index(i, n)]);
    f64 total = cum[m];

    // Point count from the contract; a bad spacing just gives the minimum count.
    f64 ratio = spacing > 0.0f ? total / spacing : 0.0;
    ratio = Min(ratio, 1e7);
    u32 rounded = (u32)floor(ratio + 0.5);
    u32 count = closed ? Max(3u, rounded) : Max(2u, rounded + 1);
    f64 step = closed ? total / count : total / (count - 1);

    out->reserve(count);
    u32 seg = 0;
    for (u32 k = 0; k < count; k++) {
        f64 s = step * k;
        while (seg + 1 < m && cum[seg + 1] <= s) seg++;
        if (m == 0) {
            out->push(p[0]);
            continue;
        }
        f64 seg_len = cum[seg + 1] - cum[seg];
        f32 t = seg_len > 0.0 ? (f32)Clamp((s - cum[seg]) / seg_len, 0.0, 1.0) : 0.0f;
        out->push(lerp(p[seg], p[next_index(seg, n)], t));
    }
    (*out)[0] = p[0];
    if (!closed) out->last() = p[n - 1];
}

void smooth_polyline(Array<Vec2>* pts, bool closed, f32 strength, u32 iterations) {
    if (pts->count < 3) return;
    f32 lambda = Clamp(strength, 0.0f, 0.5f);
    f32 mu = -(lambda + 0.03f);
    Array<Vec2> tmp;
    for (u32 it = 0; it < iterations; it++) {
        laplacian_pass(pts, &tmp, closed, lambda);  // shrink
        laplacian_pass(pts, &tmp, closed, mu);      // inflate back
    }
}

void polyline_curvature(const Vec2* p, u32 n, bool closed, Array<f32>* out) {
    out->clear();
    out->resize(n);
    for (u32 i = 0; i < n; i++) (*out)[i] = 0.0f;
    if (n < 3) return;
    u32 first = closed ? 0 : 1;
    u32 end = closed ? n : n - 1;
    for (u32 i = first; i < end; i++) {
        Vec2 a = p[i == 0 ? n - 1 : i - 1];
        Vec2 b = p[i];
        Vec2 c = p[next_index(i, n)];
        // Circle through a, b, c: k = 2 * cross(b - a, c - b) / (|ab| * |bc| * |ca|).
        f32 denom = distance(a, b) * distance(b, c) * distance(c, a);
        if (denom > 1e-12f) (*out)[i] = 2.0f * cross(b - a, c - b) / denom;
    }
    if (!closed) {
        (*out)[0] = (*out)[1];
        (*out)[n - 1] = (*out)[n - 2];
    }
}

bool segments_intersect(Vec2 a0, Vec2 a1, Vec2 b0, Vec2 b1, f32* ta, f32* tb) {
    Vec2 r = a1 - a0;
    Vec2 s = b1 - b0;
    f32 denom = cross(r, s);
    // Parallel (or a zero-length segment): overlap does not count as a crossing.
    if (fabsf(denom) <= 1e-7f * length(r) * length(s)) return false;
    Vec2 d = b0 - a0;
    f32 u = cross(d, s) / denom;
    f32 v = cross(d, r) / denom;
    // A little slack so touching end points survive rounding.
    const f32 slack = 1e-6f;
    if (u < -slack || u > 1.0f + slack || v < -slack || v > 1.0f + slack) return false;
    if (ta) *ta = saturate(u);
    if (tb) *tb = saturate(v);
    return true;
}

void self_intersections(const Vec2* p, u32 n, bool closed, Array<Crossing>* out) {
    out->clear();
    u32 m = segment_count(n, closed);
    if (m < 3) return;

    Array<Box> boxes;
    boxes.resize(m);
    f64 total_len = 0.0;
    for (u32 i = 0; i < m; i++) {
        Vec2 a = p[i], b = p[next_index(i, n)];
        boxes[i] = segment_box(a, b);
        total_len += distance(a, b);
    }
    SegGrid grid;
    if (!grid_setup(boxes.data, m, (f32)(total_len / m), &grid)) return;
    grid_fill(boxes.data, m, &grid);

    // For each segment, gather the later segments sharing a cell (stamp dedupes them), sort them
    // and test. Walking i in order keeps the output sorted by (seg_a, seg_b).
    Array<u32> stamp;
    stamp.resize(m);
    for (u32 i = 0; i < m; i++) stamp[i] = 0xFFFFFFFFu;
    Array<u32> cand;
    for (u32 i = 0; i < m; i++) {
        cand.clear();
        const Box& bi = boxes[i];
        u32 x0 = grid.cell_x(bi.min_x), x1 = grid.cell_x(bi.max_x);
        u32 y0 = grid.cell_y(bi.min_y), y1 = grid.cell_y(bi.max_y);
        for (u32 y = y0; y <= y1; y++) {
            for (u32 x = x0; x <= x1; x++) {
                u32 c = y * grid.cells_x + x;
                for (u32 k = grid.cell_start[c]; k < grid.cell_start[c + 1]; k++) {
                    u32 j = grid.items[k];
                    if (j <= i || stamp[j] == i) continue;
                    stamp[j] = i;
                    if (segments_adjacent(i, j, m, closed) || !boxes_overlap(bi, boxes[j])) continue;
                    cand.push(j);
                }
            }
        }
        sort_u32(cand.data, cand.count);
        Vec2 a0 = p[i], a1 = p[next_index(i, n)];
        for (u32 k = 0; k < cand.count; k++) {
            u32 j = cand[k];
            Crossing c;
            if (!segments_intersect(a0, a1, p[j], p[next_index(j, n)], &c.t_a, &c.t_b)) continue;
            c.seg_a = i;
            c.seg_b = j;
            c.pos = lerp(a0, a1, c.t_a);
            out->push(c);
        }
    }
}

u32 polyline_nearest(const Vec2* p, u32 n, bool closed, Vec2 q, f32* t, f32* dist_sq) {
    u32 best_seg = 0;
    f32 best_t = 0.0f;
    f32 best_d = n > 0 ? length_sq(q - p[0]) : FLT_MAX;
    u32 m = segment_count(n, closed);
    for (u32 i = 0; i < m; i++) {
        f32 seg_t;
        f32 d = point_segment_dist_sq(q, p[i], p[next_index(i, n)], &seg_t);
        if (i == 0 || d < best_d) {
            best_d = d;
            best_t = seg_t;
            best_seg = i;
        }
    }
    if (t) *t = best_t;
    if (dist_sq) *dist_sq = best_d;
    return best_seg;
}
