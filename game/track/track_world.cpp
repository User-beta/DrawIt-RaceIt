// Track world: layout of road, kerbs, run-off and barriers, ground queries and track-space queries.
// See track_world.h for the coordinate conventions and the layout rules.
#include "track_world.h"

#include "track_banking.h"
#include "track_structures.h"

#include <float.h>

namespace {

// ---------------------------------------------------------------------------------------------
// Tuning

constexpr f32 KERB_LEAD_M = 10.0f;        // kerbs start this far before a corner
constexpr f32 KERB_TRAIL_M = 10.0f;       // ... and end this far after it
constexpr f32 GRAVEL_GAP_M = 1.5f;        // grass strip between kerb and gravel
constexpr f32 GRAVEL_TRAIL_M = 40.0f;     // gravel goes on past the corner exit (cars run wide)
constexpr f32 FAST_TRAIL_M = 30.0f;
constexpr f32 MEDIUM_RADIUS_M = 140.0f;   // slow and medium corners are tighter than this, else fast
constexpr f32 RUNOFF_CIRCUIT = 12.0f;     // barrier distance beyond the road edge
constexpr f32 RUNOFF_CIRCUIT_GRAVEL = 14.0f;  // outside of slow / medium corners
constexpr f32 RUNOFF_CIRCUIT_FAST = 18.0f;    // outside of fast corners
constexpr f32 RUNOFF_KART = 4.0f;
constexpr f32 RUNOFF_RALLY = 5.0f;
constexpr f32 RUNOFF_RAMP = 0.4f;         // run-off changes by at most this much per metre along
constexpr f32 WALL_RAMP = 0.6f;           // barrier distance may shrink by at most this per metre
constexpr f32 WALL_GAP_M = 0.35f;         // barrier face stays this far inside the half-way line
constexpr f32 WALL_MIN_M = 1.6f;          // no barrier closer than this to the road edge
constexpr f32 LIMIT_EXTRA_M = 4.0f;       // the free space is measured up to the run-off plus this
constexpr f32 CROSS_LIFT_M = 0.004f;      // the later road at a crossing is drawn this much higher
constexpr f32 VGRID_CELL_M = 10.0f;
constexpr f32 WGRID_CELL_M = 8.0f;
constexpr i32 LOCATE_WINDOW = 16;         // segments searched either side of the hint
constexpr u32 FOLD_WINDOW = 8;           // points either side that shape the local radius
// Elevation
constexpr f32 SMOOTH_REAL_M = 14.0f;      // running-mean half window, twice (a vertical curve)
constexpr f32 SMOOTH_GEN_M = 70.0f;
constexpr f32 GRADE_REAL = 0.20f;         // gradient cap (the detail data stays below 18 %)
constexpr f32 GRADE_GEN = 0.12f;
constexpr f32 RAMP_GRADE = 0.065f;        // real circuits: crossing ramps add at most this gradient
constexpr f32 LEVEL_IGNORE_M = 2.5f;      // legs of a crossing this far apart in height ignore each other
constexpr f32 LAYER_STEP_M = 1.5f;        // a surface up to this far above p.y is "this" layer
constexpr f32 LAYER_SAME_M = 3.0f;  // surfaces closer than this in height are one layer
constexpr u32 MAX_HITS = 4;               // road legs considered per ground query
constexpr f32 BIG = 1e30f;

// ---------------------------------------------------------------------------------------------
// Grids

void grid_setup(TrackGrid* g, Vec2 mn, Vec2 mx, f32 cell) {
    g->origin = mn;
    g->cell = cell;
    g->w = Max(1, (i32)ceilf((mx.x - mn.x) / cell));
    g->h = Max(1, (i32)ceilf((mx.y - mn.y) / cell));
    g->start.clear();
    g->start.resize((u32)(g->w * g->h + 1));
    for (u32& v : g->start) v = 0;
    g->items.clear();
}

i32 grid_cx(const TrackGrid& g, f32 x) { return (i32)floorf((x - g.origin.x) / g.cell); }
i32 grid_cy(const TrackGrid& g, f32 y) { return (i32)floorf((y - g.origin.y) / g.cell); }

// Adds item ids to every cell overlapped by their boxes: two passes (count, then fill) so the
// items of a cell stay in id order.
struct GridBox {
    Vec2 lo, hi;
};
void grid_fill(TrackGrid* g, const GridBox* boxes, u32 n) {
    for (int pass = 0; pass < 2; pass++) {
        Array<u32> cursor;
        if (pass == 1) {
            // Prefix sums: start[c] = first item of cell c.
            u32 sum = 0;
            for (u32 c = 0; c < g->start.count; c++) {
                u32 k = g->start[c];
                g->start[c] = sum;
                sum += k;
            }
            g->items.resize(sum);
            cursor.copy_from(g->start);
        }
        for (u32 i = 0; i < n; i++) {
            i32 x0 = Clamp(grid_cx(*g, boxes[i].lo.x), 0, g->w - 1), x1 = Clamp(grid_cx(*g, boxes[i].hi.x), 0, g->w - 1);
            i32 y0 = Clamp(grid_cy(*g, boxes[i].lo.y), 0, g->h - 1), y1 = Clamp(grid_cy(*g, boxes[i].hi.y), 0, g->h - 1);
            for (i32 y = y0; y <= y1; y++)
                for (i32 x = x0; x <= x1; x++) {
                    u32 c = (u32)(y * g->w + x);
                    if (pass == 0) g->start[c]++;
                    else g->items[cursor[c]++] = i;
                }
        }
    }
}

// ---------------------------------------------------------------------------------------------
// Centre line helpers

inline Vec2 right_of(Vec2 d) { return Vec2(d.y, -d.x); }
inline f32 side_sign(int side) { return side ? 1.0f : -1.0f; }

f32 seg_len(const TrackWorld& w, u32 k) { return w.cum[k + 1] - w.cum[k]; }
u32 next_pt(const TrackWorld& w, u32 i) { return i + 1 < w.pts.count ? i + 1 : 0; }

// Point at offset e on one side of centre-line point i (track space).
Vec2 side_point(const TrackWorld& w, u32 i, int side, f32 e) {
    return w.pts[i] + right_of(w.dir[i]) * (side_sign(side) * e);
}

// Projection of q on segment k: parameter t (0..1) and squared distance.
void seg_project(const TrackWorld& w, u32 k, Vec2 q, f32* t, f32* d2) {
    Vec2 a = w.pts[k], b = w.pts[next_pt(w, k)];
    Vec2 ab = b - a;
    f32 l2 = dot(ab, ab);
    f32 tt = l2 > 1e-12f ? Clamp(dot(q - a, ab) / l2, 0.0f, 1.0f) : 0.0f;
    *t = tt;
    *d2 = length_sq(q - (a + ab * tt));
}

// Nearest centre-line vertex within max_dist, by rings of grid cells. Returns ~0u if none.
u32 nearest_vertex(const TrackWorld& w, Vec2 q, f32 max_dist, f32* out_d2) {
    const TrackGrid& g = w.vgrid;
    i32 cx = grid_cx(g, q.x), cy = grid_cy(g, q.y);
    f32 best = max_dist < 1e15f ? max_dist * max_dist : FLT_MAX;
    u32 best_i = ~0u;
    if (cx < 0 || cy < 0 || cx >= g.w || cy >= g.h) {
        // Outside the world (a lost car): check every vertex.
        for (u32 i = 0; i < w.pts.count; i++) {
            f32 d2 = length_sq(w.pts[i] - q);
            if (d2 < best) {
                best = d2;
                best_i = i;
            }
        }
        *out_d2 = best;
        return best_i;
    }
    i32 rmax = Max(Max(cx, g.w - 1 - cx), Max(cy, g.h - 1 - cy));
    for (i32 r = 0; r <= rmax + 1; r++) {
        for (i32 dy = -r; dy <= r; dy++) {
            i32 y = cy + dy;
            if (y < 0 || y >= g.h) continue;
            // Whole rows at the top and bottom of the ring, only the two end cells in between.
            bool full = dy == -r || dy == r;
            i32 step = full || r == 0 ? 1 : 2 * r;
            for (i32 dx = -r; dx <= r; dx += step) {
                i32 x = cx + dx;
                if (x < 0 || x >= g.w) continue;
                u32 c = (u32)(y * g.w + x);
                for (u32 k = g.start[c]; k < g.start[c + 1]; k++) {
                    u32 i = g.items[k];
                    f32 d2 = length_sq(w.pts[i] - q);
                    if (d2 < best || (d2 == best && i < best_i)) {
                        best = d2;
                        best_i = i;
                    }
                }
            }
        }
        f32 ring = (f32)r * g.cell;
        if (ring > max_dist) break;
        if (best_i != ~0u && best <= ring * ring) break;
    }
    *out_d2 = best;
    return best_i;
}

struct SegHit {
    u32 seg = ~0u;
    f32 t = 0;
    f32 d2 = BIG;
};

void consider_seg(const TrackWorld& w, u32 k, Vec2 q, SegHit* h) {
    f32 t, d2;
    seg_project(w, k, q, &t, &d2);
    if (d2 < h->d2) {
        h->seg = k;
        h->t = t;
        h->d2 = d2;
    }
}

// The segments around vertex v (v - 2 .. v + 1).
void refine_around(const TrackWorld& w, u32 v, Vec2 q, SegHit* h) {
    u32 segs = w.segment_count();
    u32 n = w.pts.count;
    for (i32 o = -2; o <= 1; o++) {
        i32 k = (i32)v + o;
        if (w.closed) k = (k + (i32)n) % (i32)n;
        else if (k < 0 || k >= (i32)segs) continue;
        consider_seg(w, (u32)k, q, h);
    }
}

// Nearest segment overall (or within max_dist).
SegHit nearest_segment(const TrackWorld& w, Vec2 q, f32 max_dist) {
    SegHit h;
    f32 d2;
    u32 v = nearest_vertex(w, q, max_dist, &d2);
    if (v != ~0u) refine_around(w, v, q, &h);
    return h;
}

// Signed lateral distance (+ right) of q from the hit point, with the interpolated point normal so
// it stays continuous across vertices.
f32 hit_lateral(const TrackWorld& w, const SegHit& h, Vec2 q) {
    u32 a = h.seg, b = next_pt(w, h.seg);
    Vec2 c = lerp(w.pts[a], w.pts[b], h.t);
    Vec2 r = right_of(normalize(lerp(w.dir[a], w.dir[b], h.t)));
    f32 d = sqrtf(h.d2);
    return dot(q - c, r) >= 0.0f ? d : -d;
}

f32 hit_lap_s(const TrackWorld& w, const SegHit& h) {
    f32 s = w.cum[h.seg] + h.t * seg_len(w, h.seg) - w.s0;
    if (w.closed) {
        if (s >= w.length) s -= w.length;
        if (s < 0.0f) s += w.length;
    }
    return s;
}

// ---------------------------------------------------------------------------------------------
// Layout

// Is lap distance s inside [a, b]? Loops wrap (corners near the line may have b > length).
bool in_span(const TrackWorld& w, f32 s, f32 a, f32 b) {
    if (!w.closed) return s >= a && s <= b;
    if (b - a >= w.length) return true;
    f32 d = fmodf(s - a, w.length);
    if (d < 0.0f) d += w.length;
    return d <= b - a;
}

// Distance from point i to the next one (for loops the last point connects to the first).
f32 step_to_next(const TrackWorld& w, u32 i) { return w.cum[i + 1] - w.cum[i]; }

// Cone filter along the line: max mode lifts values so they fall off by at most `slope` per metre
// from any peak; min mode lowers them so they rise by at most `slope` per metre from any dip.
void ramp_filter(const TrackWorld& w, Array<f32>* v, f32 slope, bool max_mode) {
    u32 n = v->count;
    if (n < 2) return;
    Array<f32>& a = *v;
    if (!w.closed) {
        for (u32 i = 1; i < n; i++) {
            f32 lim = max_mode ? a[i - 1] - slope * step_to_next(w, i - 1) : a[i - 1] + slope * step_to_next(w, i - 1);
            a[i] = max_mode ? Max(a[i], lim) : Min(a[i], lim);
        }
        for (u32 i = n - 1; i-- > 0;) {
            f32 lim = max_mode ? a[i + 1] - slope * step_to_next(w, i) : a[i + 1] + slope * step_to_next(w, i);
            a[i] = max_mode ? Max(a[i], lim) : Min(a[i], lim);
        }
        return;
    }
    // Loops: start at the extreme value (nothing changes it), then one pass each way around.
    u32 m = 0;
    for (u32 i = 1; i < n; i++)
        if (max_mode ? a[i] > a[m] : a[i] < a[m]) m = i;
    for (u32 k = 1; k < n; k++) {
        u32 i = (m + k) % n, p = (m + k - 1) % n;
        f32 lim = max_mode ? a[p] - slope * step_to_next(w, p) : a[p] + slope * step_to_next(w, p);
        a[i] = max_mode ? Max(a[i], lim) : Min(a[i], lim);
    }
    for (u32 k = 1; k < n; k++) {
        u32 i = (m + n - k) % n, p = (i + 1) % n;
        f32 lim = max_mode ? a[p] - slope * step_to_next(w, i) : a[p] + slope * step_to_next(w, i);
        a[i] = max_mode ? Max(a[i], lim) : Min(a[i], lim);
    }
}

f32 base_runoff(TrackKind kind) {
    switch (kind) {
        case TrackKind::Kart: return RUNOFF_KART;
        case TrackKind::Rally: return RUNOFF_RALLY;
        default: return RUNOFF_CIRCUIT;
    }
}

// Free space on both sides of every point: how far along the normal a point stays closer to this
// centre-line point than to any other centre-line vertex (the half-way line to another part of the
// road, or the radius on the inside of a corner). For a vertex q the ray p + u t is closer to q than
// to p once t > |q - p|^2 / (2 u.(q - p)).
void compute_limits(TrackWorld* w, f32 cap, Array<u32>* limit_by) {
    const TrackGrid& g = w->vgrid;
    limit_by[0].resize(w->pts.count);
    limit_by[1].resize(w->pts.count);
    f32 radius = 2.0f * cap;  // vertices farther than this cannot limit below cap
    u32 n = w->pts.count;
    for (u32 i = 0; i < w->pts.count; i++) {
        Vec2 p = w->pts[i];
        Vec2 r = right_of(w->dir[i]);
        f32 lim[2] = {cap, cap};
        f32 fold[2] = {cap, cap};
        u32 by[2] = {~0u, ~0u};
        u16 zi = w->level_zone[i];
        i32 x0 = Max(0, grid_cx(g, p.x - radius)), x1 = Min(g.w - 1, grid_cx(g, p.x + radius));
        i32 y0 = Max(0, grid_cy(g, p.y - radius)), y1 = Min(g.h - 1, grid_cy(g, p.y + radius));
        for (i32 y = y0; y <= y1; y++)
            for (i32 x = x0; x <= x1; x++) {
                u32 c = (u32)(y * g.w + x);
                for (u32 k = g.start[c]; k < g.start[c + 1]; k++) {
                    u32 j = g.items[k];
                    if (j == i) continue;
                    // The other road of a crossing passes over or under: it does not limit this one.
                    if (zi && w->level_zone[j] == zi && w->level_leg[j] != w->level_leg[i] &&
                        fabsf(w->height[j] - w->height[i]) > LEVEL_IGNORE_M)
                        continue;
                    Vec2 v = w->pts[j] - p;
                    f32 d2 = dot(v, v);
                    if (d2 > radius * radius) continue;
                    f32 kr = dot(v, r);
                    f32 t = kr > 1e-6f ? d2 / (2.0f * kr) : (kr < -1e-6f ? d2 / (-2.0f * kr) : BIG);
                    int sd = kr > 0.0f ? 1 : 0;
                    if (t < lim[sd]) by[sd] = j;
                    lim[sd] = Min(lim[sd], t);
                    // Nearby points of the same stretch give the fold limit (the local radius).
                    u32 gap = j > i ? j - i : i - j;
                    if (w->closed) gap = Min(gap, n - gap);
                    if (gap <= FOLD_WINDOW) fold[sd] = Min(fold[sd], t);
                }
            }
        for (int sd = 0; sd < 2; sd++) {
            w->side[sd][i].limit = lim[sd];
            w->side[sd][i].fold = fold[sd];
            limit_by[sd][i] = by[sd];
        }
    }
}

bool finite2(Vec2 p) { return isfinite(p.x) && isfinite(p.y); }

// ---------------------------------------------------------------------------------------------
// Elevation

// Distance along a loop (wraps) or an open line between internal distances a and b.
f32 along_dist(const TrackWorld& w, f32 a, f32 b) {
    f32 d = fabsf(a - b);
    if (w.closed) d = Min(d, w.length - d);
    return d;
}

// Height at internal distance x (cum units), linear between points.
f32 height_at_x(const TrackWorld& w, const Array<f32>& h, f32 x) {
    u32 n = w.pts.count;
    if (!n) return 0;
    if (w.closed) {
        x = fmodf(x, w.length);
        if (x < 0.0f) x += w.length;
    } else {
        if (x <= w.cum[0]) return h[0];
        if (x >= w.cum[n - 1]) return h[n - 1];
    }
    u32 segs = w.segment_count();
    u32 lo = 0, hi = segs - 1;
    while (lo < hi) {
        u32 mid = (lo + hi + 1) / 2;
        if (w.cum[mid] <= x) lo = mid;
        else hi = mid - 1;
    }
    f32 len = w.cum[lo + 1] - w.cum[lo];
    f32 t = len > 0.0f ? Clamp((x - w.cum[lo]) / len, 0.0f, 1.0f) : 0.0f;
    return lerpf(h[lo], h[next_pt(w, lo)], t);
}

// Running mean over +-half metres (points are evenly spaced), wrapping on loops.
void running_mean(const TrackWorld& w, Array<f32>* h, f32 half) {
    u32 n = h->count;
    if (n < 3) return;
    f32 step = w.cum[1] - w.cum[0];
    i32 k = (i32)(half / Max(step, 0.1f));
    if (k < 1) return;
    if (w.closed) k = Min(k, (i32)n / 2 - 1);
    if (k < 1) return;
    Array<f64> pre;
    pre.resize(n + 1);
    pre[0] = 0;
    for (u32 i = 0; i < n; i++) pre[i + 1] = pre[i] + (f64)(*h)[i];
    Array<f32> out;
    out.resize(n);
    for (i32 i = 0; i < (i32)n; i++) {
        f64 sum;
        i32 cnt;
        if (w.closed) {
            i32 a = i - k, b = i + k;  // inclusive, may wrap
            sum = 0;
            if (a < 0) {
                sum += pre[n] - pre[(u32)(a + (i32)n)];
                a = 0;
            }
            if (b >= (i32)n) {
                sum += pre[(u32)(b - (i32)n + 1)];
                b = (i32)n - 1;
            }
            sum += pre[(u32)b + 1] - pre[(u32)a];
            cnt = 2 * k + 1;
        } else {
            i32 a = Max(0, i - k), b = Min((i32)n - 1, i + k);
            sum = pre[(u32)b + 1] - pre[(u32)a];
            cnt = b - a + 1;
        }
        out[(u32)i] = (f32)(sum / (f64)cnt);
    }
    for (u32 i = 0; i < n; i++) (*h)[i] = out[i];
}

// No step between neighbours steeper than their limit (relaxation: both ends give way equally).
// seg_grade: per segment limit (null = grade everywhere).
void cap_grade(const TrackWorld& w, Array<f32>* hp, f32 grade, const Array<f32>* seg_grade = nullptr) {
    Array<f32>& h = *hp;
    u32 segs = w.segment_count();
    for (int pass = 0; pass < 400; pass++) {
        bool changed = false;
        for (u32 k = 0; k < segs; k++) {
            u32 j = next_pt(w, k);
            f32 lim = (seg_grade ? (*seg_grade)[k] : grade) * (w.cum[k + 1] - w.cum[k]);
            f32 d = h[j] - h[k];
            if (fabsf(d) <= lim + 1e-4f) continue;
            f32 c = (fabsf(d) - lim) * 0.5f * (d > 0.0f ? 1.0f : -1.0f);
            h[k] += c;
            h[j] -= c;
            changed = true;
        }
        if (!changed) break;
    }
}

// Adds amp around internal distance x: flat for +-plateau, then a cosine ramp of length ramp.
void add_bump(const TrackWorld& w, Array<f32>* h, f32 x, f32 amp, f32 plateau, f32 ramp) {
    for (u32 i = 0; i < w.pts.count; i++) {
        f32 d = along_dist(w, w.cum[i], x);
        if (d >= plateau + ramp) continue;
        f32 f = d <= plateau ? 1.0f : 0.5f + 0.5f * cosf(PI * (d - plateau) / ramp);
        (*h)[i] += amp * f;
    }
}

// Lap distance on the layout's line (detail file) for lap distance s of the built line.
f32 layout_s(const TrackWorld& w, const TrackLand& land, f32 s) {
    f32 L = land.layout_cum[land.layout_count];
    return w.length > 0.0f ? s / w.length * L : s;
}

bool in_detail_span(const CircuitDetail& d, f32 ls, f32 L, Str type) {
    u16 t = circuit_detail_find_type(d, type);
    if (!t) return false;
    for (const DetailSpan& sp : d.track_bridges) {
        if (sp.type != t) continue;
        for (int k = -1; k <= 1; k++) {
            f32 x = ls + (f32)k * L;
            if (x >= sp.s0 - 5.0f && x <= sp.s1 + 5.0f) return true;
        }
    }
    return false;
}

void compute_heights(TrackWorld* wp, const TrackDoc& doc, const TrackShape& shape, const TrackLand* land) {
    TrackWorld& w = *wp;
    u32 n = w.pts.count;
    w.height.resize(n);
    w.level_zone.resize(n);
    w.level_leg.resize(n);
    for (u32 i = 0; i < n; i++) {
        w.height[i] = 0.0f;
        w.level_zone[i] = 0;
        w.level_leg[i] = 0;
    }
    w.levels.clear();
    const CircuitDetail* d = land ? land->detail : nullptr;
    bool real = w.terrain.mode == TerrainMode::Real;
    bool from_file = real && d && land->layout_cum && land->layout_count >= 3 && d->track_h.count == land->layout_count;
    if (from_file) {
        // The detail file's heights at the matching distance along the layout's line.
        u32 m = land->layout_count;
        f32 L = land->layout_cum[m];
        for (u32 i = 0; i < n; i++) {
            f32 s = Clamp(w.cum[i] - w.s0, 0.0f, w.length);
            f32 ls = layout_s(w, *land, s);
            u32 lo = 0, hi = m - 1;
            while (lo < hi) {
                u32 mid = (lo + hi + 1) / 2;
                if (land->layout_cum[mid] <= ls) lo = mid;
                else hi = mid - 1;
            }
            f32 seg = land->layout_cum[lo + 1] - land->layout_cum[lo];
            f32 t = seg > 0.0f ? Clamp((ls - land->layout_cum[lo]) / seg, 0.0f, 1.0f) : 0.0f;
            w.height[i] = lerpf(d->track_h[lo], d->track_h[(lo + 1) % m], t);
            (void)L;
        }
        running_mean(w, &w.height, SMOOTH_REAL_M);
        running_mean(w, &w.height, SMOOTH_REAL_M);
    } else if (w.terrain.mode != TerrainMode::Flat) {
        // Follow the land, smoothed into long gentle grades.
        for (u32 i = 0; i < n; i++) w.height[i] = terrain_base_height(w.terrain, w.pts[i]);
        f32 half = real ? SMOOTH_REAL_M * 2.0f : SMOOTH_GEN_M;
        running_mean(w, &w.height, half);
        running_mean(w, &w.height, half);
    }
    f32 grade = real ? GRADE_REAL : GRADE_GEN;
    cap_grade(w, &w.height, grade);

    // Crossings: one road over the other (user rule, 2026-12-12: nothing crosses flat). The upper leg
    // rises and the lower one dips by half the missing clearance each, with cosine ramps long enough
    // that the whole ramp zone stays within its gradient limit (drawn and generated tracks:
    // TRACK_RAMP_GRADE; real circuits keep their own grades plus RAMP_GRADE).
    u32 sn = shape.pts.count;
    u32 nseg = shape.closed ? sn : sn - 1;
    f32 plateau = w.half_width + 14.0f;
    f32 zone_grade = real ? grade + RAMP_GRADE : TRACK_RAMP_GRADE;
    // A bump of amplitude a over a cosine ramp of length r is at most a * pi / (2 r) steep; the ramps
    // use 60 % of the zone's limit, the rest is left for the land's own slope.
    f32 ramp_per_m = PI * 0.5f / (0.6f * Min(zone_grade, 0.12f));
    f32 max_ramp = Max(30.0f, (TRACK_BRIDGE_CLEARANCE * 0.5f + 0.5f) * ramp_per_m);
    for (u32 ci = 0; ci < shape.crossings.count; ci++) {
        const Crossing& c = shape.crossings[ci];
        if (c.seg_a >= nseg || c.seg_b >= nseg) continue;
        f32 sa = shape.cum[c.seg_a] + c.t_a * (shape.cum[c.seg_a + 1] - shape.cum[c.seg_a]);
        f32 sb = shape.cum[c.seg_b] + c.t_b * (shape.cum[c.seg_b + 1] - shape.cum[c.seg_b]);
        if (sb < sa) Swap(sa, sb);
        bool a_over = false;
        if (from_file) {
            f32 L = land->layout_cum[land->layout_count];
            f32 la = layout_s(w, *land, sa), lb = layout_s(w, *land, sb);
            a_over = (in_detail_span(*d, la, L, "bridge") && !in_detail_span(*d, lb, L, "bridge")) ||
                     (in_detail_span(*d, lb, L, "tunnel") && !in_detail_span(*d, la, L, "tunnel"));
        }
        // The editor's choice (TrackDoc::crossings): bridge or tunnel, and which leg goes over.
        TrackCrossStyle style = TrackCrossStyle::Bridge;
        i32 e = track_cross_find(doc, shape, ci);
        if (e >= 0) {
            const TrackCrossChoice& ch = doc.crossings[(u32)e];
            if (ch.over) a_over = ch.over == 1;
            if (ch.tunnel) style = TrackCrossStyle::Tunnel;
        }
        TrackLevelCrossing& lc = w.levels.push();
        lc.pos = c.pos;
        lc.s_over = a_over ? sa : sb;
        lc.s_under = a_over ? sb : sa;
        lc.reach = plateau + max_ramp;
        lc.style = style;
    }
    // Ramp zones first: their segments get the stricter limit.
    for (u32 k = 0; k < w.levels.count; k++) {
        const TrackLevelCrossing& lc = w.levels[k];
        for (u32 i = 0; i < n; i++) {
            f32 x = w.cum[i];
            if (along_dist(w, x, lc.s_over + w.s0) < lc.reach) {
                w.level_zone[i] = (u16)(k + 1);
                w.level_leg[i] = 1;
            } else if (along_dist(w, x, lc.s_under + w.s0) < lc.reach) {
                w.level_zone[i] = (u16)(k + 1);
                w.level_leg[i] = 2;
            }
        }
    }
    Array<f32> seg_grade;
    if (w.levels.count) {
        u32 segs = w.segment_count();
        seg_grade.resize(segs);
        for (u32 k = 0; k < segs; k++) {
            bool zone = w.level_zone[k] || w.level_zone[next_pt(w, k)];
            seg_grade[k] = zone ? zone_grade : grade;
        }
        if (!real) cap_grade(w, &w.height, grade, &seg_grade);
    }
    for (int round = 0; round < 12; round++) {
        bool changed = false;
        for (TrackLevelCrossing& lc : w.levels) {
            f32 xo = lc.s_over + w.s0, xu = lc.s_under + w.s0;
            f32 gap = height_at_x(w, w.height, xo) - height_at_x(w, w.height, xu);
            f32 need = TRACK_BRIDGE_CLEARANCE + 0.05f - gap;
            if (need <= 0.0f) continue;
            f32 amp = need * 0.5f + (round >= 4 ? 0.25f : 0.0f);
            f32 ramp = Min(max_ramp, Max(30.0f, amp * ramp_per_m));
            add_bump(w, &w.height, xo, amp, plateau, ramp);
            add_bump(w, &w.height, xu, -amp, plateau, ramp);
            changed = true;
        }
        if (!changed) break;
        cap_grade(w, &w.height, grade, &seg_grade);
    }
    for (u32 k = 0; k < w.levels.count; k++) {
        TrackLevelCrossing& lc = w.levels[k];
        lc.h_over = height_at_x(w, w.height, lc.s_over + w.s0);
        lc.h_under = height_at_x(w, w.height, lc.s_under + w.s0);
    }
    (void)doc;
}


// ---------------------------------------------------------------------------------------------
// Bridges and tunnels of the track itself (track_world.h)

constexpr f32 SPAN_MARGIN_M = 1.5f;       // decks / tunnels reach this far past the other leg's corridor
constexpr f32 TUNNEL_OUTER_EXTRA = 6.0f;  // a tunnel's run-off strip goes on this far behind its wall, so the
                                          // land's slope (4 m carve samples) stays outside the tunnel
constexpr f32 VALLEY_DROP_M = 4.5f;       // real bridges reach on while the land is this far below the road
constexpr f32 VALLEY_MAX_M = 160.0f;      // ... for at most this far each way
constexpr f32 OWN_BRIDGE_MAX_M = 400.0f;  // longer bridge spans of a detail file are not bridges

f32 point_seg_dist2(Vec2 p, Vec2 a, Vec2 b) {
    Vec2 ab = b - a;
    f32 l2 = length_sq(ab);
    f32 t = l2 > 1e-12f ? saturate(dot(p - a, ab) / l2) : 0.0f;
    return length_sq(p - (a + ab * t));
}

f32 seg_seg_dist(Vec2 a0, Vec2 a1, Vec2 b0, Vec2 b1) {
    Vec2 r = a1 - a0, q = b1 - b0;
    f32 den = r.x * q.y - r.y * q.x;
    if (fabsf(den) > 1e-9f) {
        Vec2 d = b0 - a0;
        f32 t = (d.x * q.y - d.y * q.x) / den, u = (d.x * r.y - d.y * r.x) / den;
        if (t >= 0.0f && t <= 1.0f && u >= 0.0f && u <= 1.0f) return 0.0f;
    }
    f32 m = Min(Min(point_seg_dist2(a0, b0, b1), point_seg_dist2(a1, b0, b1)), Min(point_seg_dist2(b0, a0, a1), point_seg_dist2(b1, a0, a1)));
    return sqrtf(m);
}

// Point i + off, wrapping on loops; false past the ends of an open line.
bool offset_pt(const TrackWorld& w, u32 i, i32 off, u32* out) {
    i64 n = (i64)w.pts.count, j = (i64)i + off;
    if (w.closed) j = ((j % n) + n) % n;
    else if (j < 0 || j >= n) return false;
    *out = (u32)j;
    return true;
}

f32 deck_half(const TrackWorld& w) { return w.half_width + TRACK_KERB_W + TRACK_DECK_RAIL + TRACK_WALL_T + 0.5f; }
f32 tunnel_half(const TrackWorld& w) { return w.half_width + TRACK_KERB_W + TRACK_TUNNEL_SIDE + TRACK_WALL_T; }

// The points of a crossing's deck (bridge: on the upper leg) or tunnel (on the lower leg): those whose
// deck / tunnel cross-section comes within SPAN_MARGIN_M of the other leg's corridor (its widest wanted
// run-off and barrier), and everything between them.
void crossing_span(TrackWorld* wp, u32 k, const Array<f32>* runoff) {
    TrackWorld& w = *wp;
    const TrackLevelCrossing& lc = w.levels[k];
    bool bridge = lc.style == TrackCrossStyle::Bridge;
    u8 leg = bridge ? 1 : 2, other_leg = bridge ? 2 : 1;
    f32 half = bridge ? deck_half(w) : tunnel_half(w) + 0.4f;
    u16 zone = (u16)(k + 1);
    Array<u32> other;
    for (u32 j = 0; j < w.pts.count; j++)
        if (w.level_zone[j] == zone && w.level_leg[j] == other_leg) other.push(j);
    f32 xc = (bridge ? lc.s_over : lc.s_under) + w.s0;
    u32 c = ~0u;
    f32 best = BIG;
    for (u32 i = 0; i < w.pts.count; i++) {
        if (w.level_zone[i] != zone || w.level_leg[i] != leg) continue;
        f32 d = along_dist(w, w.cum[i], xc);
        if (d < best) {
            best = d;
            c = i;
        }
    }
    if (c == ~0u || !other.count) return;
    auto in_span = [&](u32 i) {
        Vec2 nrm = right_of(w.dir[i]) * half;
        Vec2 a = w.pts[i] - nrm, b = w.pts[i] + nrm;
        for (u32 j : other) {
            u32 j2 = next_pt(w, j);
            if (w.level_zone[j2] != zone || w.level_leg[j2] != other_leg) j2 = j;
            f32 keep = w.half_width + Max(runoff[0][j], runoff[1][j]) + TRACK_WALL_T + 0.5f + SPAN_MARGIN_M;
            if (seg_seg_dist(a, b, w.pts[j], w.pts[j2]) < keep) return true;
        }
        return false;
    };
    i32 lo = 0, hi = 0;
    for (int dir = -1; dir <= 1; dir += 2)
        for (i32 off = 1;; off++) {
            u32 i;
            if (!offset_pt(w, c, off * dir, &i) || w.level_zone[i] != zone || w.level_leg[i] != leg) break;
            if (in_span(i)) {
                if (dir < 0) lo = -off;
                else hi = off;
            }
        }
    TrackSpan sp;
    sp.part = bridge ? TrackPart::Deck : TrackPart::Tunnel;
    sp.level = zone;
    u32 first;
    offset_pt(w, c, lo, &first);
    sp.first = first;
    sp.count = (u32)(hi - lo + 1);
    sp.floor = lc.h_under - 0.15f;
    for (u32 m = 0; m < sp.count; m++) {
        u32 i;
        if (offset_pt(w, sp.first, (i32)m, &i)) w.part[i] = (u8)sp.part;
    }
    w.spans.push(sp);
}

// Marks the points between internal distances x0 and x1 (x1 >= x0; on loops it may pass the lap end).
void mark_range(const TrackWorld& w, Array<u8>* mark, f32 x0, f32 x1, TrackPart part) {
    for (u32 i = 0; i < w.pts.count; i++) {
        f32 x = w.cum[i];
        bool in = x >= x0 && x <= x1;
        if (w.closed && !in) in = (x + w.length >= x0 && x + w.length <= x1) || (x - w.length >= x0 && x - w.length <= x1);
        if (in) (*mark)[i] = (u8)part;
    }
}

// The circuit's own bridges (the detail file's bridge spans, the decks over open underpasses in
// extra_decks, both reaching on over valleys) and tunnels (TrackLand::tunnels), where the points are not
// part of a crossing's span already.
void own_spans(TrackWorld* wp, const TrackLand* land, const Array<Vec2>& extra_decks) {
    TrackWorld& w = *wp;
    u32 n = w.pts.count;
    Array<u8> mark;
    mark.resize(n);
    for (u32 i = 0; i < n; i++) mark[i] = 0;
    bool any = false;
    f32 L = land && land->layout_cum && land->layout_count >= 3 ? land->layout_cum[land->layout_count] : 0.0f;
    auto to_x = [&](f32 ls) { return (L > 0.0f ? ls / L * w.length : ls) + w.s0; };
    if (land && land->detail && L > 0.0f) {
        u16 t = circuit_detail_find_type(*land->detail, Str("bridge"));
        for (const DetailSpan& sp : land->detail->track_bridges) {
            if (!t || sp.type != t || sp.s1 - sp.s0 > OWN_BRIDGE_MAX_M || sp.s1 <= sp.s0) continue;
            mark_range(w, &mark, to_x(sp.s0), to_x(sp.s1), TrackPart::Deck);
            any = true;
        }
    }
    for (Vec2 r : extra_decks) {
        mark_range(w, &mark, r.x, r.y, TrackPart::Deck);
        any = true;
    }
    if (any) {
        // Valley bridges: a deck reaches on while the land stays well below the road.
        Array<u8> grown;
        grown.copy_from(mark);
        for (u32 i = 0; i < n; i++) {
            if (mark[i] != (u8)TrackPart::Deck) continue;
            for (int dir = -1; dir <= 1; dir += 2) {
                u32 nb;
                if (!offset_pt(w, i, dir, &nb) || mark[nb] == (u8)TrackPart::Deck) continue;  // inside the run
                for (i32 off = 1;; off++) {
                    u32 j;
                    if (!offset_pt(w, i, off * dir, &j) || along_dist(w, w.cum[i], w.cum[j]) > VALLEY_MAX_M) break;
                    if (terrain_base_height(w.terrain, w.pts[j]) > w.height[j] - VALLEY_DROP_M) break;
                    grown[j] = (u8)TrackPart::Deck;
                }
            }
        }
        mark = static_cast<Array<u8>&&>(grown);
    }
    if (land && L > 0.0f)
        for (u32 k = 0; k < land->tunnel_count; k++) {
            Vec2 r = land->tunnels[k];
            if (r.y > r.x) mark_range(w, &mark, to_x(r.x), to_x(r.y), TrackPart::Tunnel);
        }
    // Runs of equal marks on points still on the ground become spans.
    for (u32 i = 0; i < n; i++)
        if (w.part[i] != (u8)TrackPart::Ground) mark[i] = 0;
    u32 start = 0;
    if (w.closed) {
        while (start < n && mark[start]) start++;
        if (start == n) return;
    }
    for (u32 m = 0; m < n;) {
        u32 i = (start + m) % n;
        if (!mark[i]) {
            m++;
            continue;
        }
        TrackSpan sp;
        sp.part = (TrackPart)mark[i];
        sp.own = 1;
        sp.first = i;
        while (m < n && mark[(start + m) % n] == (u8)sp.part) {
            w.part[(start + m) % n] = (u8)sp.part;
            sp.count++;
            m++;
        }
        if (!w.closed && sp.count < 2) continue;
        w.spans.push(sp);
    }
}

void find_spans(TrackWorld* wp, const Array<f32>* runoff, const TrackLand* land, const Array<Vec2>& extra_decks) {
    TrackWorld& w = *wp;
    w.part.resize(w.pts.count);
    for (u8& p : w.part) p = (u8)TrackPart::Ground;
    w.spans.clear();
    for (u32 k = 0; k < w.levels.count; k++) crossing_span(&w, k, runoff);
    own_spans(&w, land, extra_decks);
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// Build

bool track_world_build(const TrackDoc& doc, const TrackShape& shape, TrackWorld* out, const TrackLand* land) {
    TrackWorld& w = *out;
    w.pts.clear();
    w.cum.clear();
    w.dir.clear();
    w.lift.clear();
    w.side[0].clear();
    w.side[1].clear();
    w.walls.clear();
    w.structures.clear();
    w.struct_pts.clear();
    w.height.clear();
    w.bank.clear();
    w.level_zone.clear();
    w.level_leg.clear();
    w.levels.clear();
    w.part.clear();
    w.spans.clear();
    w.length = 0;

    u32 sn = shape.pts.count;
    if (!shape.valid || sn < 3 || shape.length <= 0.0f || shape.closed != track_closed(doc)) return false;
    for (Vec2 p : shape.pts)
        if (!finite2(p)) return false;

    w.kind = doc.kind;
    w.closed = shape.closed;
    w.length = shape.length;
    w.width = doc.width_m;
    w.half_width = doc.width_m * 0.5f;
    f32 hw = w.half_width;

    // 1. Centre line (rally: straight extensions behind A and past B, at the shape's spacing).
    if (w.closed) {
        w.pts.copy_from(shape.pts);
        w.cum.copy_from(shape.cum);
        w.s0 = 0;
        w.first = 0;
    } else {
        Vec2 da = normalize(shape.pts[1] - shape.pts[0]);
        Vec2 db = normalize(shape.pts[sn - 1] - shape.pts[sn - 2]);
        u32 nb = (u32)ceilf(TRACK_RALLY_BACK / TRACK_SPACING_M);
        u32 nf = (u32)ceilf(TRACK_RALLY_RUNOUT / TRACK_SPACING_M);
        f32 back = (f32)nb * TRACK_SPACING_M;
        for (u32 k = nb; k > 0; k--) {
            w.pts.push(shape.pts[0] - da * ((f32)k * TRACK_SPACING_M));
            w.cum.push(back - (f32)k * TRACK_SPACING_M);
        }
        for (u32 i = 0; i < sn; i++) {
            w.pts.push(shape.pts[i]);
            w.cum.push(back + shape.cum[i]);
        }
        f32 end = back + shape.cum[sn - 1];
        for (u32 k = 1; k <= nf; k++) {
            w.pts.push(shape.pts[sn - 1] + db * ((f32)k * TRACK_SPACING_M));
            w.cum.push(end + (f32)k * TRACK_SPACING_M);
        }
        w.s0 = back;
        w.first = nb;
    }
    u32 n = w.pts.count;

    // 2. Directions: central differences (one-sided at open ends).
    w.dir.resize(n);
    for (u32 i = 0; i < n; i++) {
        Vec2 a, b;
        if (w.closed) {
            a = w.pts[(i + n - 1) % n];
            b = w.pts[(i + 1) % n];
        } else {
            a = w.pts[i > 0 ? i - 1 : 0];
            b = w.pts[i + 1 < n ? i + 1 : n - 1];
        }
        Vec2 d = normalize(b - a);
        w.dir[i] = length_sq(d) > 0.5f ? d : Vec2(1, 0);
    }

    // 2b. Land and heights (terrain.h): real circuits from their detail file, drawn tracks on
    // generated hills or flat; crossings become bridges.
    {
        Vec2 bmin = w.pts[0], bmax = w.pts[0];
        for (Vec2 p : w.pts) {
            bmin = Vec2(Min(bmin.x, p.x), Min(bmin.y, p.y));
            bmax = Vec2(Max(bmax.x, p.x), Max(bmax.y, p.y));
        }
        TerrainMode mode = land && land->detail ? TerrainMode::Real
                           : doc.terrain == (u8)TerrainStyle::Flat ? TerrainMode::Flat
                                                                    : TerrainMode::Hills;
        terrain_setup_base(&w.terrain, mode, doc.seed, bmin, bmax, land);
        compute_heights(&w, doc, shape, land);
        track_bank_build(&w, doc, shape);
    }

    // 3. Wanted run-off, kerbs and gravel from the corner list.
    w.side[0].resize(n);
    w.side[1].resize(n);
    Array<f32> runoff[2];
    Array<u8> kerb[2], gravel[2];
    for (int sd = 0; sd < 2; sd++) {
        runoff[sd].resize(n);
        kerb[sd].resize(n);
        gravel[sd].resize(n);
        for (u32 i = 0; i < n; i++) {
            runoff[sd][i] = base_runoff(w.kind);
            kerb[sd][i] = 0;
            gravel[sd][i] = 0;
        }
    }
    f32 max_runoff = base_runoff(w.kind);
    bool kerbs = w.kind != TrackKind::Rally;
    for (const Corner& c : shape.corners) {
        int outside = c.dir > 0 ? 1 : 0;  // a left turn has its outside on the right
        bool slow_or_medium = c.min_radius < MEDIUM_RADIUS_M;
        for (u32 i = 0; i < n; i++) {
            f32 s = w.cum[i] - w.s0;
            if (!w.closed && (s < 0.0f || s > w.length)) continue;  // no kerbs on the rally extensions
            if (kerbs && in_span(w, s, c.s_start - KERB_LEAD_M, c.s_end + KERB_TRAIL_M)) {
                kerb[0][i] = 1;
                kerb[1][i] = 1;
            }
            if (w.kind != TrackKind::Circuit) continue;
            if (slow_or_medium) {
                if (in_span(w, s, c.s_start, c.s_end + GRAVEL_TRAIL_M)) {
                    gravel[outside][i] = 1;
                    runoff[outside][i] = Max(runoff[outside][i], RUNOFF_CIRCUIT_GRAVEL);
                }
            } else if (in_span(w, s, c.s_start, c.s_end + FAST_TRAIL_M)) {
                runoff[outside][i] = Max(runoff[outside][i], RUNOFF_CIRCUIT_FAST);
            }
        }
        if (w.kind == TrackKind::Circuit)
            max_runoff = Max(max_runoff, slow_or_medium ? RUNOFF_CIRCUIT_GRAVEL : RUNOFF_CIRCUIT_FAST);
    }
    for (int sd = 0; sd < 2; sd++) ramp_filter(w, &runoff[sd], RUNOFF_RAMP, true);

    // 3b. Bridges and tunnels of the track itself: crossings' decks and tunnels, a real circuit's own.
    Array<Vec2> extra_decks;
    find_spans(&w, runoff, land, extra_decks);

    // 4. Vertex grid and free space.
    f32 cap = hw + max_runoff + LIMIT_EXTRA_M;
    w.min = w.max = w.pts[0];
    for (Vec2 p : w.pts) {
        w.min = Vec2(Min(w.min.x, p.x), Min(w.min.y, p.y));
        w.max = Vec2(Max(w.max.x, p.x), Max(w.max.y, p.y));
    }
    w.min = w.min - Vec2(cap + 4.0f, cap + 4.0f);
    w.max = w.max + Vec2(cap + 4.0f, cap + 4.0f);
    {
        grid_setup(&w.vgrid, w.min, w.max, VGRID_CELL_M);
        Array<GridBox> boxes;
        boxes.resize(n);
        for (u32 i = 0; i < n; i++) boxes[i] = {w.pts[i], w.pts[i]};
        grid_fill(&w.vgrid, boxes.data, n);
    }
    Array<u32> limit_by[2];
    compute_limits(&w, cap, limit_by);

    // Steps 5 to 9 run again on real circuits when the structures found in 9 put the track on more
    // bridges (it crosses over roads and railways that are not in tunnels): their decks narrow the layout.
    for (int pass = 0;; pass++) {
    w.walls.clear();
    // 5. Barriers: wanted distance, cut back to the half-way line, dropped where too close; on bridge
    // decks and in tunnels close to the road (the deck's railing, the tunnel's wall).
    // Points without a barrier do not limit their neighbours (BIG) and stay without one.
    Array<f32> wall[2];
    for (int sd = 0; sd < 2; sd++) {
        wall[sd].resize(n);
        Array<u8> valid;
        valid.resize(n);
        for (u32 i = 0; i < n; i++) {
            f32 want = Min(hw + runoff[sd][i], w.side[sd][i].limit - WALL_GAP_M);
            if (w.part[i] == (u8)TrackPart::Deck) want = Min(want, hw + TRACK_KERB_W + TRACK_DECK_RAIL);
            else if (w.part[i] == (u8)TrackPart::Tunnel) want = Min(want, hw + TRACK_KERB_W + TRACK_TUNNEL_SIDE);
            valid[i] = want >= hw + WALL_MIN_M ? 1 : 0;
            wall[sd][i] = valid[i] ? want : BIG;
        }
        ramp_filter(w, &wall[sd], WALL_RAMP, false);
        for (u32 i = 0; i < n; i++)
            if (!valid[i]) wall[sd][i] = BIG;
    }

    // 6. Per-side layout.
    w.gravel_from = hw + TRACK_KERB_W + GRAVEL_GAP_M;
    w.reach = 0;
    for (int sd = 0; sd < 2; sd++)
        for (u32 i = 0; i < n; i++) {
            TrackSide& t = w.side[sd][i];
            t.runoff = hw + runoff[sd][i];
            t.wall = wall[sd][i] < BIG ? wall[sd][i] : 0.0f;
            f32 behind = w.part[i] == (u8)TrackPart::Tunnel ? TUNNEL_OUTER_EXTRA : 0.5f;
            f32 outer = Min(t.limit - 0.05f, t.wall > 0.0f ? t.wall + TRACK_WALL_T + behind : t.runoff);
            t.outer = Max(outer, hw);
            t.kerb = kerb[sd][i] && t.limit >= hw + TRACK_KERB_W + 0.1f ? 1 : 0;
            t.gravel = gravel[sd][i] && t.outer >= w.gravel_from + 1.0f ? 1 : 0;
            t.line = w.kind != TrackKind::Rally && t.limit >= hw + 0.05f ? 1 : 0;
            w.reach = Max(w.reach, Max(t.outer, t.wall > 0.0f ? t.wall + TRACK_WALL_T : 0.0f));
        }

    // 6b. Run-off edge heights: the height of the road's (banked) kerb edge, or half-way to the other
    // road's where two strips meet (hairpins on a slope), smoothed along the line so the strip edge has no
    // steps.
    f32 kerb_edge = hw + TRACK_KERB_W;
    for (int sd = 0; sd < 2; sd++) {
        Array<f32> dh;
        dh.resize(n);
        for (u32 i = 0; i < n; i++) {
            const TrackSide& t = w.side[sd][i];
            u32 j = limit_by[sd][i];
            f32 own = track_bank_rise(w, i, sd, kerb_edge);
            dh[i] = own;
            if (j < n && t.outer >= t.limit - 0.3f) {
                // The other road's kerb edge on the side facing this point.
                int sj = dot(w.pts[i] - w.pts[j], right_of(w.dir[j])) >= 0.0f ? 1 : 0;
                f32 other = w.height[j] + track_bank_rise(w, j, sj, kerb_edge);
                dh[i] = own + (other - (w.height[i] + own)) * 0.5f;
            }
        }
        running_mean(w, &dh, 6.0f);
        for (u32 i = 0; i < n; i++) w.side[sd][i].edge_h = w.height[i] + dh[i];
    }

    // 7. Barrier segments (track face a-b, back face a2-b2).
    for (int sd = 0; sd < 2; sd++) {
        u32 segs = w.segment_count();
        for (u32 k = 0; k < segs; k++) {
            u32 i = k, j = next_pt(w, k);
            f32 wa = w.side[sd][i].wall, wb = w.side[sd][j].wall;
            if (wa <= 0.0f || wb <= 0.0f) continue;
            // Caps where a barrier run starts or ends.
            bool has_prev = w.closed || i > 0;
            bool has_next = w.closed || j + 1 < n;
            u32 pi = i > 0 ? i - 1 : n - 1;
            TrackWallSeg s;
            s.cap_a = has_prev && w.side[sd][pi].wall > 0.0f ? 0 : 1;
            s.cap_b = has_next && w.side[sd][next_pt(w, j)].wall > 0.0f ? 0 : 1;
            s.a = side_point(w, i, sd, wa);
            s.b = side_point(w, j, sd, wb);
            s.a2 = side_point(w, i, sd, wa + TRACK_WALL_T);
            s.b2 = side_point(w, j, sd, wb + TRACK_WALL_T);
            s.ya = track_side_height(w, i, sd, wa);
            s.yb = track_side_height(w, j, sd, wb);
            w.walls.push(s);
        }
    }
    if (!w.closed) {
        // End barriers across the road behind A and past B.
        for (int end = 0; end < 2; end++) {
            u32 i = end ? n - 1 : 0;
            Vec2 back = w.dir[i] * (end ? 1.0f : -1.0f);
            f32 el = w.side[0][i].wall > 0.0f ? w.side[0][i].wall : w.side[0][i].runoff;
            f32 er = w.side[1][i].wall > 0.0f ? w.side[1][i].wall : w.side[1][i].runoff;
            TrackWallSeg s;
            s.a = side_point(w, i, 0, el + TRACK_WALL_T);
            s.b = side_point(w, i, 1, er + TRACK_WALL_T);
            s.a2 = s.a + back * TRACK_WALL_T;
            s.b2 = s.b + back * TRACK_WALL_T;
            s.cap_a = s.cap_b = 1;
            s.ya = s.yb = w.height[i];
            w.walls.push(s);
        }
    }
    {
        grid_setup(&w.wgrid, w.min, w.max, WGRID_CELL_M);
        Array<GridBox> boxes;
        boxes.resize(w.walls.count);
        for (u32 k = 0; k < w.walls.count; k++) {
            const TrackWallSeg& s = w.walls[k];
            boxes[k] = {Vec2(Min(s.a.x, s.b.x), Min(s.a.y, s.b.y)), Vec2(Max(s.a.x, s.b.x), Max(s.a.y, s.b.y))};
        }
        grid_fill(&w.wgrid, boxes.data, w.walls.count);
    }

    // 8. Crossings: the road with the larger distance is drawn on top (a few millimetres up).
    w.lift.resize(n);
    for (u32 i = 0; i < n; i++) w.lift[i] = 0.0f;
    for (const Crossing& c : shape.crossings) {
        u32 nb = shape.closed ? sn : sn - 1;
        if (c.seg_b >= nb) continue;
        f32 sb = shape.cum[c.seg_b] + c.t_b * (shape.cum[c.seg_b + 1] - shape.cum[c.seg_b]);
        f32 inner = w.width + 6.0f, outer = inner + 8.0f;
        for (u32 i = 0; i < n; i++) {
            f32 d = fabsf(w.cum[i] - w.s0 - sb);
            if (w.closed) d = Min(d, w.length - d);
            if (d < outer) w.lift[i] = Max(w.lift[i], CROSS_LIFT_M * saturate((outer - d) / (outer - inner)));
        }
    }

    for (const TrackWallSeg& s : w.walls)
        if (!finite2(s.a) || !finite2(s.b) || !finite2(s.a2) || !finite2(s.b2)) return false;
    for (f32 h : w.height)
        if (!isfinite(h)) return false;

    // 9. The terrain's carve around the road and its land use; then the overpasses and underpasses of
    // the real roads, paths, railways and pit lanes that cross the circuit (they cut their trenches).
    terrain_build_track(&w, land, pass == 0);
    track_structures_build(&w, land);
    if (pass == 0 && land) {
        // Decks over the roads and railways the circuit crosses (open underpasses), as long as the road is
        // deep: the circuit crosses them on a bridge with the land falling away under it.
        track_structures_open_decks(w, &extra_decks);
        if (extra_decks.count) {
            find_spans(&w, runoff, land, extra_decks);
            continue;
        }
    }
    break;
    }
    return true;
}

f32 track_side_height(const TrackWorld& w, u32 i, int side, f32 d) {
    f32 h = w.height[i];
    const TrackSide& t = w.side[side ? 1 : 0][i];
    f32 a = w.half_width + TRACK_KERB_W;
    if (d <= a) return h + track_bank_rise(w, i, side, d);
    if (t.outer <= a + 0.05f) return t.edge_h;
    return lerpf(h + track_bank_rise(w, i, side, a), t.edge_h, saturate((d - a) / (t.outer - a)));
}

f32 track_bank_at(const TrackWorld& w, f32 s) {
    if (w.bank.count != w.pts.count || !w.pts.count) return 0.0f;
    return height_at_x(w, w.bank, s + w.s0);
}

f32 track_height_at(const TrackWorld& w, f32 s) {
    if (!w.pts.count) return 0.0f;
    return height_at_x(w, w.height, s + w.s0);
}

// ---------------------------------------------------------------------------------------------
// Ground queries

namespace {

f32 kerb_height(f32 e) {
    if (e <= 0.0f) return 0.0f;
    if (e < TRACK_KERB_RAMP) return TRACK_KERB_H * (e / TRACK_KERB_RAMP);
    return TRACK_KERB_H;
}

bool ground_sample_cb(void* user, Vec3 p, GroundHit* out) {
    return track_world_sample(*(const TrackWorld*)user, p, out);
}
bool ground_wall_cb(void* user, Vec3 p, f32 radius, WallHit* out) {
    return track_world_wall(*(const TrackWorld*)user, p, radius, out);
}

}  // namespace

namespace {

// Nearest segment of every leg of road within max_d of q (legs: runs of segments more than a few
// points apart, e.g. both roads at a crossing or both sides of a hairpin). Sorted by nothing; ties
// keep the lower segment index, so the result is deterministic.
u32 gather_hits(const TrackWorld& w, Vec2 q, f32 max_d, SegHit* hits) {
    const TrackGrid& g = w.vgrid;
    u32 count = 0;
    u32 n = w.pts.count;
    u32 segs = w.segment_count();
    f32 reach = max_d + TRACK_SPACING_M * 2.0f;
    i32 x0 = Max(0, grid_cx(g, q.x - reach)), x1 = Min(g.w - 1, grid_cx(g, q.x + reach));
    i32 y0 = Max(0, grid_cy(g, q.y - reach)), y1 = Min(g.h - 1, grid_cy(g, q.y + reach));
    for (i32 y = y0; y <= y1; y++)
        for (i32 x = x0; x <= x1; x++) {
            u32 c = (u32)(y * g.w + x);
            for (u32 it = g.start[c]; it < g.start[c + 1]; it++) {
                u32 v = g.items[it];
                if (length_sq(w.pts[v] - q) > reach * reach) continue;
                for (int o = -1; o <= 0; o++) {
                    i32 k = (i32)v + o;
                    if (w.closed) k = (k + (i32)n) % (i32)n;
                    else if (k < 0 || k >= (i32)segs) continue;
                    f32 t, d2;
                    seg_project(w, (u32)k, q, &t, &d2);
                    if (d2 > max_d * max_d) continue;
                    // Same leg as a hit we have?
                    u32 slot = count;
                    for (u32 h = 0; h < count; h++) {
                        u32 gap = hits[h].seg > (u32)k ? hits[h].seg - (u32)k : (u32)k - hits[h].seg;
                        if (w.closed) gap = Min(gap, n - gap);
                        if (gap <= 12) {
                            slot = h;
                            break;
                        }
                    }
                    if (slot == count) {
                        if (count < MAX_HITS) {
                            hits[count++] = SegHit{(u32)k, t, d2};
                        } else {
                            u32 worst = 0;
                            for (u32 h = 1; h < count; h++)
                                if (hits[h].d2 > hits[worst].d2) worst = h;
                            if (d2 < hits[worst].d2) hits[worst] = SegHit{(u32)k, t, d2};
                        }
                    } else if (d2 < hits[slot].d2 || (d2 == hits[slot].d2 && (u32)k < hits[slot].seg)) {
                        hits[slot] = SegHit{(u32)k, t, d2};
                    }
                }
            }
        }
    return count;
}

// The road's ground (road, kerb, run-off) of one leg at q. False when q is behind its run-off.
bool road_ground(const TrackWorld& w, const SegHit& h, Vec2 q, GroundHit* out) {
    *out = GroundHit();
    f32 d = sqrtf(h.d2);
    u32 a = h.seg, b = next_pt(w, h.seg);
    f32 len = Max(seg_len(w, a), 1e-4f);
    f32 hc = lerpf(w.height[a], w.height[b], h.t);
    f32 slope = (w.height[b] - w.height[a]) / len;
    Vec3 fwd = track_dir_to_world((w.pts[b] - w.pts[a]) / len);
    Vec3 up(0, 1, 0);
    f32 lat = hit_lateral(w, h, q);
    int sd = lat >= 0.0f ? 1 : 0;
    // The banked road plane: height lat * tan(bank) above the centre line (right positive), the plane
    // running on under the kerbs; its normal leans towards the low side.
    f32 ka = w.half_width + TRACK_KERB_W;
    f32 latc = Clamp(lat, -ka, ka);
    f32 bta = w.bank.count ? tanf(w.bank[a]) : 0.0f, btb = w.bank.count ? tanf(w.bank[b]) : 0.0f;
    f32 btn = lerpf(bta, btb, h.t);
    Vec3 rgt = track_dir_to_world(right_of((w.pts[b] - w.pts[a]) / len));
    f32 along = slope + latc * (btb - bta) / len;  // the twist adds to the grade off the centre line
    Vec3 plane_n = normalize(up - fwd * along - rgt * btn);
    out->height = hc + latc * btn;
    out->normal = plane_n;
    if (d <= w.half_width) {
        out->surface = w.kind == TrackKind::Rally ? Surface::Dirt : Surface::Asphalt;
        return true;
    }
    const TrackSide& ta = w.side[sd][a];
    const TrackSide& tb = w.side[sd][b];
    const TrackSide& tside = h.t < 0.5f ? ta : tb;
    f32 outer = lerpf(ta.outer, tb.outer, h.t);
    f32 e = d - w.half_width;
    if (d > outer + 0.5f) return false;
    Vec2 c = lerp(w.pts[a], w.pts[b], h.t);
    Vec3 away = track_dir_to_world(normalize(q - c));
    out->surface = Surface::Grass;
    if (tside.kerb && e <= TRACK_KERB_W) {
        out->surface = Surface::Kerb;
        out->height = hc + latc * btn + kerb_height(e);
        if (e < TRACK_KERB_RAMP) {
            // The ramp rises away from the road (on the banked plane).
            f32 ks = TRACK_KERB_H / TRACK_KERB_RAMP;
            out->normal = normalize(up - fwd * along - rgt * btn - away * ks);
        }
        return true;
    }
    f32 dd = Min(d, outer);
    f32 ha = track_side_height(w, a, sd, dd), hb = track_side_height(w, b, sd, dd);
    out->height = lerpf(ha, hb, h.t);
    if (d > ka && outer > ka + 0.05f && d < outer) {
        f32 kerb_edge_h = hc + (sd ? ka : -ka) * btn;
        f32 cross_slope = (lerpf(ta.edge_h, tb.edge_h, h.t) - kerb_edge_h) / (outer - ka);
        out->normal = normalize(up - fwd * slope - away * cross_slope);
    }
    if (tside.gravel && d >= w.gravel_from) out->surface = Surface::Gravel;
    return true;
}

}  // namespace

bool track_world_sample(const TrackWorld& w, Vec3 p, GroundHit* out) {
    *out = GroundHit();
    out->surface = Surface::Grass;
    if (!w.pts.count) return false;
    Vec2 q = world_to_track(p);
    SegHit hits[MAX_HITS];
    u32 nh = gather_hits(w, q, w.reach + 1.0f, hits);
    // The road surfaces here; pick the layer: the highest at most LAYER_STEP_M above p.y. Within that
    // layer (surfaces less than LAYER_SAME_M apart: run-offs of two legs side by side) the nearest
    // leg's ground wins, so a road is never covered by its neighbour's run-off.
    GroundHit gs[MAX_HITS];
    f32 ds[MAX_HITS];
    u32 ng = 0;
    for (u32 k = 0; k < nh; k++) {
        if (!road_ground(w, hits[k], q, &gs[ng])) continue;
        ds[ng++] = hits[k].d2;
    }
    i32 top = -1, low = -1;
    for (u32 k = 0; k < ng; k++) {
        if (low < 0 || gs[k].height < gs[low].height) low = (i32)k;
        if (gs[k].height <= p.y + LAYER_STEP_M && (top < 0 || gs[k].height > gs[top].height)) top = (i32)k;
    }
    if (top >= 0) {
        i32 pick = top;
        for (u32 k = 0; k < ng; k++)
            if (gs[k].height > gs[top].height - LAYER_SAME_M && gs[k].height <= p.y + LAYER_STEP_M && ds[k] < ds[pick])
                pick = (i32)k;
        *out = gs[pick];
        return true;
    }
    bool have_any = low >= 0;
    // The land around the track.
    f32 th = terrain_height(w.terrain, q);
    if (have_any && th > p.y + LAYER_STEP_M) {
        // Below every surface here (under a bridge deck, outside the road below): the lowest one.
        *out = gs[low];
        return true;
    }
    out->height = th;
    out->normal = terrain_normal(w.terrain, q, 1.0f);
    out->surface = Surface::Grass;
    return true;
}

bool track_world_wall(const TrackWorld& w, Vec3 p, f32 radius, WallHit* out) {
    *out = WallHit();
    if (!w.walls.count || !(radius > 0.0f)) return false;
    const TrackGrid& g = w.wgrid;
    Vec2 q = world_to_track(p);
    i32 x0 = Max(0, grid_cx(g, q.x - radius)), x1 = Min(g.w - 1, grid_cx(g, q.x + radius));
    i32 y0 = Max(0, grid_cy(g, q.y - radius)), y1 = Min(g.h - 1, grid_cy(g, q.y + radius));
    f32 best = 0.0f;
    Vec2 best_n;
    for (i32 y = y0; y <= y1; y++)
        for (i32 x = x0; x <= x1; x++) {
            u32 c = (u32)(y * g.w + x);
            for (u32 k = g.start[c]; k < g.start[c + 1]; k++) {
                const TrackWallSeg& s = w.walls[g.items[k]];
                Vec2 ab = s.b - s.a;
                f32 l2 = dot(ab, ab);
                f32 t = l2 > 1e-12f ? Clamp(dot(q - s.a, ab) / l2, 0.0f, 1.0f) : 0.0f;
                // Only barriers of this layer: their foot near p.y (the other road at a crossing is
                // TRACK_BRIDGE_CLEARANCE away).
                f32 foot = lerpf(s.ya, s.yb, t);
                if (p.y < foot - LAYER_STEP_M - 1.0f || p.y > foot + TRACK_WALL_H + LAYER_STEP_M + 1.0f) continue;
                Vec2 v = q - (s.a + ab * t);
                f32 d2 = dot(v, v);
                if (d2 >= radius * radius) continue;
                f32 d = sqrtf(d2);
                f32 pen = radius - d;
                if (pen > best) {
                    best = pen;
                    if (d > 1e-5f) {
                        best_n = v / d;
                    } else {
                        // Centre exactly on the face: push away from the back face.
                        Vec2 back = lerp(s.a2, s.b2, t) - (s.a + ab * t);
                        best_n = normalize(-back);
                    }
                }
            }
        }
    if (best <= 0.0f) return false;
    out->normal = track_dir_to_world(best_n);
    out->push = out->normal * best;
    return true;
}

bool track_world_ceiling(const TrackWorld& w, Vec3 p, f32 beyond, f32* ceiling) {
    if (!w.spans.count || w.part.count != w.pts.count) return false;
    bool tunnels = false;
    for (const TrackSpan& sp : w.spans) tunnels = tunnels || sp.part == TrackPart::Tunnel;
    if (!tunnels) return false;
    Vec2 q = world_to_track(p);
    f32 half = w.half_width + TRACK_KERB_W + TRACK_TUNNEL_SIDE + TRACK_WALL_T + 0.5f;
    SegHit hits[MAX_HITS];
    u32 nh = gather_hits(w, q, half, hits);
    i32 reach = (i32)ceilf(Max(beyond, 0.0f) / TRACK_SPACING_M);
    bool found = false;
    f32 best = BIG;
    for (u32 k = 0; k < nh; k++) {
        u32 a = hits[k].seg, b = next_pt(w, a);
        bool in = track_in_tunnel(w, a) || track_in_tunnel(w, b);
        for (i32 off = 1; off <= reach && !in; off++) {
            u32 j;
            in = (offset_pt(w, a, -off, &j) && track_in_tunnel(w, j)) || (offset_pt(w, b, off, &j) && track_in_tunnel(w, j));
        }
        if (!in) continue;
        f32 hc = lerpf(w.height[a], w.height[b], hits[k].t);
        f32 top = hc + TRACK_TUNNEL_HEADROOM;
        if (p.y < hc - 1.5f || p.y > top + 1.5f) continue;
        best = Min(best, top);
        found = true;
    }
    if (found) *ceiling = best;
    return found;
}

Ground track_world_ground(TrackWorld* world) {
    Ground g;
    g.user = world;
    g.sample = ground_sample_cb;
    g.wall = ground_wall_cb;
    return g;
}

// ---------------------------------------------------------------------------------------------
// Track space

TrackPos track_locate(const TrackWorld& w, Vec3 p, u32 hint_index) {
    TrackPos r;
    u32 segs = w.segment_count();
    if (!segs) return r;
    Vec2 q = world_to_track(p);
    SegHit h;
    bool need_global = true;
    if (hint_index < segs) {
        i32 at_edge = 0;
        for (i32 o = -LOCATE_WINDOW; o <= LOCATE_WINDOW; o++) {
            i32 k = (i32)hint_index + o;
            if (w.closed) k = (k + 2 * (i32)segs) % (i32)segs;
            else if (k < 0 || k >= (i32)segs) continue;
            u32 before = h.seg;
            consider_seg(w, (u32)k, q, &h);
            if (h.seg != before) at_edge = (o == -LOCATE_WINDOW || o == LOCATE_WINDOW) ? 1 : 0;
        }
        // An open line's ends are real ends, not the window's.
        if (!w.closed && (h.seg == 0 || h.seg == segs - 1)) at_edge = 0;
        need_global = at_edge || h.d2 > square(w.reach + 30.0f);
    }
    if (need_global) {
        f32 d2;
        u32 v = nearest_vertex(w, q, BIG, &d2);
        if (v != ~0u) {
            SegHit g;
            refine_around(w, v, q, &g);
            // Keep the hinted result when it is just as close (crossings).
            if (g.d2 < h.d2) h = g;
        }
    }
    if (h.seg == ~0u) return r;
    r.s = hit_lap_s(w, h);
    r.lateral = hit_lateral(w, h, q);
    r.index = h.seg;
    r.on_road = fabsf(r.lateral) <= w.half_width;
    return r;
}

void track_frame(const TrackWorld& w, f32 s, Vec3* pos, Vec3* forward, Vec3* right) {
    Vec2 p(0, 0), d(1, 0);
    u32 n = w.pts.count;
    if (n >= 2 && isfinite(s)) {
        f32 x;
        if (w.closed) {
            s = fmodf(s, w.length);
            if (s < 0.0f) s += w.length;
            x = s + w.s0;
        } else {
            x = s + w.s0;
        }
        f32 last = w.cum[w.closed ? n : n - 1];
        if (!w.closed && x <= 0.0f) {
            d = w.dir[0];
            p = w.pts[0] + d * x;
        } else if (!w.closed && x >= last) {
            d = w.dir[n - 1];
            p = w.pts[n - 1] + d * (x - last);
        } else {
            u32 segs = w.segment_count();
            u32 lo = 0, hi = segs - 1;
            while (lo < hi) {
                u32 mid = (lo + hi + 1) / 2;
                if (w.cum[mid] <= x) lo = mid;
                else hi = mid - 1;
            }
            u32 b = next_pt(w, lo);
            f32 len = seg_len(w, lo);
            f32 t = len > 0.0f ? Clamp((x - w.cum[lo]) / len, 0.0f, 1.0f) : 0.0f;
            p = lerp(w.pts[lo], w.pts[b], t);
            d = normalize(lerp(w.dir[lo], w.dir[b], t));
            if (length_sq(d) < 0.5f) d = w.dir[lo];
        }
    }
    if (pos) {
        *pos = track_to_world(p);
        if (n >= 2 && isfinite(s)) pos->y = track_height_at(w, w.closed ? fmodf(fmodf(s, w.length) + w.length, w.length) : s);
    }
    if (forward) *forward = track_dir_to_world(d);
    if (right) *right = track_dir_to_world(right_of(d));
}

void track_grid_slot(const TrackWorld& w, u32 slot, Vec3* pos, f32* heading) {
    f32 s, lateral;
    if (w.kind == TrackKind::Rally) {
        s = -(4.0f + 12.0f * (f32)slot);
        lateral = 0.0f;
    } else {
        s = -(6.0f + 8.0f * (f32)slot);
        lateral = (slot % 2 == 0 ? -1.0f : 1.0f) * Min(w.half_width * 0.45f, 3.0f);
    }
    Vec3 p, f, r;
    track_frame(w, s, &p, &f, &r);
    if (pos) *pos = p + r * lateral;
    if (heading) *heading = atan2f(f.x, f.z);
}

f32 track_tv_spacing(const TrackWorld& w) { return Clamp(w.length / 14.0f, 120.0f, 220.0f); }

void track_tv_spots(const TrackWorld& w, Array<TrackTvSpot>* out) {
    out->clear();
    f32 from = w.closed ? 0.0f : -20.0f;
    f32 to = w.closed ? w.length : w.length + 40.0f;
    f32 spacing = track_tv_spacing(w);
    i32 k = 0;
    for (f32 sd = from + 40.0f; sd < to - (w.closed ? 60.0f : 0.0f); sd += spacing, k++) {
        Vec3 p, fwd, right;
        track_frame(w, sd, &p, &fwd, &right);
        f32 side = (k & 1) ? 1.0f : -1.0f;
        f32 off = w.half_width + 9.0f;
        TrackPos tp = track_locate(w, p, TRACK_NO_HINT);
        const Array<TrackSide>& sides = w.side[side > 0 ? 1 : 0];
        if (tp.index < sides.count) {
            const TrackSide& ts = sides[tp.index];
            if (ts.wall > 0) off = ts.wall + 2.5f;
            off = Min(off, Max(ts.limit * 0.85f, w.half_width + 3.0f));
        }
        TrackTvSpot c;
        c.pos = p + right * (side * off) + Vec3(0, 4.5f, 0) + fwd * 10.0f;
        c.s = sd + 10.0f;
        c.side = side;
        GroundHit gh;
        if (track_world_sample(w, c.pos, &gh) && gh.height + 3.0f > c.pos.y) c.pos.y = gh.height + 3.0f;
        // In a tunnel: on the run-off by the wall, under the ceiling.
        if (tp.index < w.part.count && (track_in_tunnel(w, tp.index) || track_in_tunnel(w, next_pt(w, tp.index)))) {
            f32 wall = tp.index < sides.count && sides[tp.index].wall > 0.0f ? sides[tp.index].wall : w.half_width + TRACK_KERB_W;
            Vec3 q, f2, r2;
            track_frame(w, sd + 10.0f, &q, &f2, &r2);
            c.pos = q + r2 * (side * (wall - 0.6f)) + Vec3(0, TRACK_TUNNEL_HEADROOM - 1.0f, 0);
        }
        out->push(c);
    }
}
