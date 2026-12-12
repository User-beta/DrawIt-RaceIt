// Track world: layout of road, kerbs, run-off and barriers, ground queries and track-space queries.
// See track_world.h for the coordinate conventions and the layout rules.
#include "track_world.h"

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
void compute_limits(TrackWorld* w, f32 cap) {
    const TrackGrid& g = w->vgrid;
    f32 radius = 2.0f * cap;  // vertices farther than this cannot limit below cap
    u32 n = w->pts.count;
    for (u32 i = 0; i < w->pts.count; i++) {
        Vec2 p = w->pts[i];
        Vec2 r = right_of(w->dir[i]);
        f32 lim[2] = {cap, cap};
        f32 fold[2] = {cap, cap};
        i32 x0 = Max(0, grid_cx(g, p.x - radius)), x1 = Min(g.w - 1, grid_cx(g, p.x + radius));
        i32 y0 = Max(0, grid_cy(g, p.y - radius)), y1 = Min(g.h - 1, grid_cy(g, p.y + radius));
        for (i32 y = y0; y <= y1; y++)
            for (i32 x = x0; x <= x1; x++) {
                u32 c = (u32)(y * g.w + x);
                for (u32 k = g.start[c]; k < g.start[c + 1]; k++) {
                    u32 j = g.items[k];
                    if (j == i) continue;
                    Vec2 v = w->pts[j] - p;
                    f32 d2 = dot(v, v);
                    if (d2 > radius * radius) continue;
                    f32 kr = dot(v, r);
                    f32 t = kr > 1e-6f ? d2 / (2.0f * kr) : (kr < -1e-6f ? d2 / (-2.0f * kr) : BIG);
                    int sd = kr > 0.0f ? 1 : 0;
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
        }
    }
}

bool finite2(Vec2 p) { return isfinite(p.x) && isfinite(p.y); }

}  // namespace

// ---------------------------------------------------------------------------------------------
// Build

bool track_world_build(const TrackDoc& doc, const TrackShape& shape, TrackWorld* out) {
    TrackWorld& w = *out;
    w.pts.clear();
    w.cum.clear();
    w.dir.clear();
    w.lift.clear();
    w.side[0].clear();
    w.side[1].clear();
    w.walls.clear();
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
    compute_limits(&w, cap);

    // 5. Barriers: wanted distance, cut back to the half-way line, dropped where too close.
    // Points without a barrier do not limit their neighbours (BIG) and stay without one.
    Array<f32> wall[2];
    for (int sd = 0; sd < 2; sd++) {
        wall[sd].resize(n);
        Array<u8> valid;
        valid.resize(n);
        for (u32 i = 0; i < n; i++) {
            f32 want = Min(hw + runoff[sd][i], w.side[sd][i].limit - WALL_GAP_M);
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
            f32 outer = Min(t.limit - 0.05f, t.wall > 0.0f ? t.wall + TRACK_WALL_T + 0.5f : t.runoff);
            t.outer = Max(outer, hw);
            t.kerb = kerb[sd][i] && t.limit >= hw + TRACK_KERB_W + 0.1f ? 1 : 0;
            t.gravel = gravel[sd][i] && t.outer >= w.gravel_from + 1.0f ? 1 : 0;
            t.line = w.kind != TrackKind::Rally && t.limit >= hw + 0.05f ? 1 : 0;
            w.reach = Max(w.reach, Max(t.outer, t.wall > 0.0f ? t.wall + TRACK_WALL_T : 0.0f));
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
    return true;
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

bool track_world_sample(const TrackWorld& w, Vec3 p, GroundHit* out) {
    *out = GroundHit();
    out->surface = Surface::Grass;
    if (!w.pts.count) return false;
    Vec2 q = world_to_track(p);
    SegHit h = nearest_segment(w, q, w.reach + 2.0f);
    if (h.seg == ~0u) return false;
    f32 d = sqrtf(h.d2);
    if (d <= w.half_width) {
        out->surface = w.kind == TrackKind::Rally ? Surface::Dirt : Surface::Asphalt;
        return true;
    }
    f32 lat = hit_lateral(w, h, q);
    int sd = lat >= 0.0f ? 1 : 0;
    u32 a = h.seg, b = next_pt(w, h.seg);
    const TrackSide& ta = w.side[sd][a];
    const TrackSide& tb = w.side[sd][b];
    const TrackSide& tn = h.t < 0.5f ? ta : tb;
    f32 outer = lerpf(ta.outer, tb.outer, h.t);
    f32 e = d - w.half_width;
    if (d > outer + 0.5f) return d <= w.reach + 2.0f;  // behind the barrier: grass
    if (tn.kerb && e <= TRACK_KERB_W) {
        out->surface = Surface::Kerb;
        out->height = kerb_height(e);
        if (e < TRACK_KERB_RAMP) {
            // The ramp rises away from the road.
            Vec2 c = lerp(w.pts[a], w.pts[b], h.t);
            Vec2 away = normalize(q - c);
            f32 slope = TRACK_KERB_H / TRACK_KERB_RAMP;
            out->normal = normalize(Vec3(0, 1, 0) - track_dir_to_world(away) * slope);
        }
        return true;
    }
    if (tn.gravel && d >= w.gravel_from) out->surface = Surface::Gravel;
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
    if (pos) *pos = track_to_world(p);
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
