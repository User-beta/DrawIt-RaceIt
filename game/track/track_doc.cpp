// Track documents: the build pipeline (control points -> even centre line with corners and warnings),
// freehand strokes, JSON files, share codes and undo history. See track_doc.h for the contract.
#include "track_doc.h"

#include "../../engine/io/json.h"
#include "../../engine/io/sharecode.h"

#include <float.h>

namespace {

// ---------------------------------------------------------------------------------------------
// Tuning

constexpr f32 CORNER_CURV = 1.0f / 250.0f;    // |curvature| above this is part of a corner
constexpr f32 STRAIGHT_CURV = 1.0f / 400.0f;  // |curvature| below this counts as straight
constexpr f32 CORNER_MERGE_GAP_M = 20.0f;     // same-direction corners closer than this become one
constexpr f32 CORNER_MIN_SPAN_M = 8.0f;       // shorter bends are just noise
constexpr f32 SAMPLE_STEP_M = 0.5f;           // spline sample spacing (in final metres) before resampling
constexpr u32 MAX_SPLINE_SAMPLES = 100000;    // upper bound for one Catmull-Rom pass

constexpr u8 SHARE_VERSION = 1;
const char* const SHARE_PREFIX = "DRT1";
constexpr i32 SHARE_COORD_MAX_Q = 1000000;    // |coordinate| <= 100 km, in 0.1 m steps

bool finite2(Vec2 p) { return isfinite(p.x) && isfinite(p.y); }

// p' = pivot + (p - pivot) * scale for every point.
void scale_about(Array<Vec2>* pts, Vec2 pivot, f32 scale) {
    for (u32 i = 0; i < pts->count; i++) (*pts)[i] = pivot + ((*pts)[i] - pivot) * scale;
}

// Control points without non-finite values or consecutive repeats; loops also lose a last point that
// equals the first.
void clean_ctrl(const TrackDoc& doc, Array<Vec2>* out) {
    out->clear();
    for (u32 i = 0; i < doc.ctrl.count; i++) {
        Vec2 p = doc.ctrl[i];
        if (!finite2(p)) continue;
        if (out->count && out->last() == p) continue;
        out->push(p);
    }
    if (track_closed(doc)) {
        while (out->count > 1 && out->last() == (*out)[0]) out->pop();
    }
}

Vec2 point_average(const Vec2* p, u32 n) {
    f64 x = 0.0, y = 0.0;
    for (u32 i = 0; i < n; i++) {
        x += p[i].x;
        y += p[i].y;
    }
    return n ? Vec2((f32)(x / n), (f32)(y / n)) : Vec2(0, 0);
}

// Area centroid of a loop. When the loop's lobes nearly cancel (a figure 8) the area centroid can
// land far away, so anything outside the points' bounding box falls back to the point average.
Vec2 loop_pivot(const Vec2* p, u32 n) {
    Vec2 c = polygon_centroid(p, n);
    Vec2 lo = p[0], hi = p[0];
    for (u32 i = 1; i < n; i++) {
        lo = Vec2(Min(lo.x, p[i].x), Min(lo.y, p[i].y));
        hi = Vec2(Max(hi.x, p[i].x), Max(hi.y, p[i].y));
    }
    bool inside = finite2(c) && c.x >= lo.x && c.x <= hi.x && c.y >= lo.y && c.y <= hi.y;
    return inside ? c : point_average(p, n);
}

// Samples per Catmull-Rom span so that, once the line is scaled to target_len metres, even the
// longest span is sampled about every SAMPLE_STEP_M.
u32 samples_per_span(const Vec2* p, u32 n, bool closed, f32 target_len, u32 min_samples) {
    u32 spans = closed ? n : n - 1;
    f32 total = polyline_length(p, n, closed);
    f32 longest = 0.0f;
    for (u32 i = 0; i < spans; i++) longest = Max(longest, distance(p[i], p[(i + 1) % n]));
    f32 longest_m = total > 0.0f ? longest * (target_len / total) : 0.0f;
    f32 want = Min(ceilf(longest_m / SAMPLE_STEP_M), 1e6f);
    u32 cap = Max(min_samples, MAX_SPLINE_SAMPLES / Max(spans, 1u));
    return Clamp((u32)want, min_samples, cap);
}

// Plain Laplacian smoothing: every point moves halfway to the middle of its neighbours (open lines
// keep their ends). Unlike Taubin smoothing (smooth_polyline) it really rounds corners; the shrinking
// it causes does not matter because the line is scaled to its target length afterwards.
void laplacian_smooth(Array<Vec2>* pts, bool closed, u32 iterations) {
    u32 n = pts->count;
    if (n < 3) return;
    Array<Vec2> prev;
    for (u32 it = 0; it < iterations; it++) {
        prev.copy_from(*pts);
        u32 first = closed ? 0 : 1;
        u32 end = closed ? n : n - 1;
        for (u32 i = first; i < end; i++) {
            Vec2 a = prev[i == 0 ? n - 1 : i - 1];
            Vec2 b = prev[i + 1 < n ? i + 1 : 0];
            (*pts)[i] = prev[i] * 0.5f + (a + b) * 0.25f;
        }
    }
}

constexpr f32 SMOOTH_POINTS = 200.0f;      // the line is resampled to this many points to smooth it
constexpr f32 SMOOTH_MAX_PASSES = 150.0f;  // passes at smoothing = 1

// Rounds the line. It is first resampled to a fixed number of points, so the result depends on the
// shape and not on how many control points made it (or on the target length); the smoothed points
// are then joined by a spline again so the curve stays smooth between them.
void smooth_line(Array<Vec2>* line, bool closed, f32 smoothing, f32 target_len) {
    if (smoothing <= 0.0f || line->count < 3) return;
    f32 len = polyline_length(line->data, line->count, closed);
    if (!(len > 0.0f)) return;
    // Quadratic, so the low end of the slider makes fine adjustments.
    // From the whole percent, so 0.1f and 0.1 (slider vs share code) give the same count.
    u32 pct = (u32)roundf(Clamp(smoothing, 0.0f, 1.0f) * 100.0f);
    u32 passes = Max(1u, (pct * pct * (u32)SMOOTH_MAX_PASSES + 5000u) / 10000u);

    Array<Vec2> coarse;
    resample_even(line->data, line->count, closed, len / (closed ? SMOOTH_POINTS : SMOOTH_POINTS - 1.0f), &coarse);
    laplacian_smooth(&coarse, closed, passes);
    u32 per_span = samples_per_span(coarse.data, coarse.count, closed, target_len, 4);
    catmull_rom(coarse.data, coarse.count, closed, per_span, line);
}

// Moving average over 5 points (wrapping for loops, shorter window at open ends).
void box_filter5(const Array<f32>& in, bool closed, Array<f32>* out) {
    u32 n = in.count;
    out->resize(n);
    for (u32 i = 0; i < n; i++) {
        f32 sum = 0.0f;
        u32 used = 0;
        for (i32 d = -2; d <= 2; d++) {
            i64 j = (i64)i + d;
            if (closed) {
                j = ((j % (i64)n) + (i64)n) % (i64)n;
            } else if (j < 0 || j >= (i64)n) {
                continue;
            }
            sum += in[(u32)j];
            used++;
        }
        (*out)[i] = sum / (f32)used;
    }
}

// A run of equal non-zero labels: points first .. first + count - 1 (wrapping for loops).
struct IndexRun {
    u32 first, count;
    i8 label;
};

// Finds the runs of equal non-zero labels in line order. For loops the scan starts at a label
// change, so a run that crosses the start of the line is not cut in two.
void label_runs(const Array<i8>& label, bool closed, Array<IndexRun>* out) {
    out->clear();
    u32 n = label.count;
    if (n == 0) return;
    u32 start = 0;
    if (closed) {
        while (start < n && label[start] == label[(start + n - 1) % n]) start++;
        if (start == n) {  // one label everywhere
            if (label[0]) out->push({0, n, label[0]});
            return;
        }
    }
    u32 step = 0;
    while (step < n) {
        u32 i = (start + step) % n;
        u32 len = 1;
        while (step + len < n && label[(start + step + len) % n] == label[i]) len++;
        if (label[i]) out->push({i, len, label[i]});
        step += len;
    }
}

// Distance along the line of point `idx` counted from point `first` of a run that may wrap.
f32 unwrapped_s(const TrackShape& sh, u32 first, u32 idx) {
    return sh.cum[idx] + (idx < first ? sh.length : 0.0f);
}

// Distance from the start to the end of a run (a whole loop counts as the full length).
f32 run_end_s(const TrackShape& sh, const IndexRun& r) {
    u32 n = sh.pts.count;
    if (r.count >= n && sh.closed) return sh.cum[r.first] + sh.length;
    return unwrapped_s(sh, r.first, (r.first + r.count - 1) % n);
}

// Shorter way along the line between two distances (around the loop for closed lines).
f32 along_distance(const TrackShape& sh, f32 a, f32 b) {
    f32 d = fabsf(a - b);
    return sh.closed ? Min(d, sh.length - d) : d;
}

f32 wrap_s(const TrackShape& sh, f32 s) {
    if (!sh.closed || sh.length <= 0.0f) return s;
    while (s >= sh.length) s -= sh.length;
    while (s < 0.0f) s += sh.length;
    return s;
}

f32 kind_min_radius(TrackKind kind, f32 width) {
    switch (kind) {
        case TrackKind::Kart: return Max(6.0f, 1.0f * width);
        case TrackKind::Rally: return Max(10.0f, 1.5f * width);
        default: return Max(15.0f, 1.5f * width);
    }
}

// ---------------------------------------------------------------------------------------------
// Build steps

void compute_measures(TrackShape* out) {
    const Array<Vec2>& p = out->pts;
    u32 n = p.count;
    out->cum.resize(out->closed ? n + 1 : n);
    f64 acc = 0.0;
    out->cum[0] = 0.0f;
    u32 segs = out->closed ? n : n - 1;
    for (u32 i = 0; i < segs; i++) {
        acc += distance(p[i], p[(i + 1) % n]);
        out->cum[i + 1] = (f32)acc;
    }
    out->length = (f32)acc;

    out->min = out->max = p[0];
    for (u32 i = 1; i < n; i++) {
        out->min = Vec2(Min(out->min.x, p[i].x), Min(out->min.y, p[i].y));
        out->max = Vec2(Max(out->max.x, p[i].x), Max(out->max.y, p[i].y));
    }

    Array<f32> raw;
    polyline_curvature(p.data, n, out->closed, &raw);
    box_filter5(raw, out->closed, &out->curv);

    f32 peak = 0.0f;
    for (u32 i = 0; i < n; i++) peak = Max(peak, fabsf(out->curv[i]));
    out->min_radius = 1.0f / Max(peak, 1e-6f);  // a perfectly straight line reports 1000 km

    Array<i8> straight;
    straight.resize(n);
    for (u32 i = 0; i < n; i++) straight[i] = fabsf(out->curv[i]) < STRAIGHT_CURV ? 1 : 0;
    Array<IndexRun> runs;
    label_runs(straight, out->closed, &runs);
    out->longest_straight = 0.0f;
    for (const IndexRun& r : runs) {
        out->longest_straight = Max(out->longest_straight, run_end_s(*out, r) - out->cum[r.first]);
    }
}

struct CornerRun {
    f32 s0, s1, s_apex, peak;
    u32 apex;
    i8 dir;
};

// Absorbs b (which follows a along the line; shift moves b's distances onto a's) into a.
void merge_corner(CornerRun* a, const CornerRun& b, f32 shift) {
    a->s1 = b.s1 + shift;
    if (b.peak > a->peak) {
        a->peak = b.peak;
        a->apex = b.apex;
        a->s_apex = b.s_apex + shift;
    }
}

// Corners: runs of strong curvature of one sign; close runs merge, short ones are dropped.
// apex_idx gets the point index of each corner's apex.
void find_corners(TrackShape* out, Array<u32>* apex_idx) {
    u32 n = out->pts.count;
    Array<i8> label;
    label.resize(n);
    for (u32 i = 0; i < n; i++) {
        f32 c = out->curv[i];
        label[i] = fabsf(c) > CORNER_CURV ? (c > 0.0f ? 1 : -1) : 0;
    }
    Array<IndexRun> runs;
    label_runs(label, out->closed, &runs);

    // Distances are counted from the first run so they keep growing in scan order around a loop.
    u32 ref = runs.count ? runs[0].first : 0;
    Array<CornerRun> list;
    for (const IndexRun& r : runs) {
        f32 s0 = unwrapped_s(*out, ref, r.first);
        f32 base = s0 - out->cum[r.first];  // adds to run-local distances
        CornerRun c = {s0, run_end_s(*out, r) + base, s0, 0.0f, r.first, r.label};
        for (u32 k = 0; k < r.count; k++) {
            u32 idx = (r.first + k) % n;
            f32 a = fabsf(out->curv[idx]);
            if (a > c.peak) {
                c.peak = a;
                c.apex = idx;
                c.s_apex = unwrapped_s(*out, r.first, idx) + base;
            }
        }
        if (list.count && list.last().dir == c.dir && c.s0 - list.last().s1 < CORNER_MERGE_GAP_M) {
            merge_corner(&list.last(), c, 0.0f);
        } else {
            list.push(c);
        }
    }
    // Loops: the last corner may continue into the first one across the start line.
    if (out->closed && list.count >= 2) {
        CornerRun& last = list.last();
        const CornerRun& first = list[0];
        if (first.dir == last.dir && first.s0 + out->length - last.s1 < CORNER_MERGE_GAP_M) {
            merge_corner(&last, first, out->length);
            list.remove_ordered(0);
        }
    }

    out->corners.clear();
    apex_idx->clear();
    for (const CornerRun& c : list) {
        if (c.s1 - c.s0 < CORNER_MIN_SPAN_M) continue;
        // Keep s_start inside the loop; s_apex and s_end may pass the length for a corner that
        // crosses the start line.
        f32 shift = (out->closed && c.s0 >= out->length) ? out->length : 0.0f;
        Corner k;
        k.s_start = c.s0 - shift;
        k.s_apex = c.s_apex - shift;
        k.s_end = c.s1 - shift;
        k.min_radius = 1.0f / c.peak;
        k.dir = c.dir;
        // Insert in order of s_start.
        u32 at = out->corners.count;
        while (at > 0 && out->corners[at - 1].s_start > k.s_start) at--;
        out->corners.insert(at, k);
        apex_idx->insert(at, c.apex);
    }
}

f32 crossing_s(const TrackShape& sh, u32 seg, f32 t) {
    return sh.cum[seg] + t * (sh.cum[seg + 1] - sh.cum[seg]);
}

// Self intersections; a crossing exactly on a point shows up for both segments meeting there, so
// near-identical results of neighbouring segments count once.
void find_crossings(TrackShape* out) {
    Array<Crossing> all;
    self_intersections(out->pts.data, out->pts.count, out->closed, &all);
    out->crossings.clear();
    out->too_many_crossings = false;
    for (const Crossing& c : all) {
        // The list is sorted by seg_a, so duplicates sit next to each other; the first two are also
        // checked, for a crossing exactly at the start point of a loop (last and first segment).
        bool dup = false;
        u32 kc = out->crossings.count;
        for (u32 j = kc > 8 ? kc - 8 : 0; j < kc && !dup; j++) dup = length_sq(c.pos - out->crossings[j].pos) < 1e-4f;
        for (u32 j = 0; j < Min(kc, 2u) && !dup; j++) dup = length_sq(c.pos - out->crossings[j].pos) < 1e-4f;
        if (dup) continue;
        if (out->crossings.count >= TRACK_MAX_CROSSINGS) {
            out->too_many_crossings = true;
            break;
        }
        out->crossings.push(c);
    }
}

// Parts of the road closer than about a road width that are far apart along the line and not
// simply the two roads meeting at a crossing. One issue per contiguous stretch.
void find_near_overlaps(TrackShape* out, f32 width) {
    const Array<Vec2>& p = out->pts;
    u32 n = p.count;
    if (n < 3) return;
    f32 radius = 1.1f * width;
    f32 min_gap = 6.0f * width;
    f32 crossing_zone = 3.0f * width;

    // Points close (along the line) to either road of a crossing are ignored.
    Array<f32> cross_s;
    for (const Crossing& c : out->crossings) {
        cross_s.push(crossing_s(*out, c.seg_a, c.t_a));
        cross_s.push(crossing_s(*out, c.seg_b, c.t_b));
    }
    Array<u8> skip;
    skip.resize(n);
    for (u32 i = 0; i < n; i++) {
        skip[i] = 0;
        for (f32 s : cross_s) {
            if (along_distance(*out, out->cum[i], s) <= crossing_zone) skip[i] = 1;
        }
    }

    // Uniform grid of point lists; cells at least `radius` wide, at most ~1M cells.
    f32 cell = radius;
    f32 ext_x = out->max.x - out->min.x, ext_y = out->max.y - out->min.y;
    while ((ext_x / cell + 1.0f) * (ext_y / cell + 1.0f) > (f32)(1u << 20)) cell *= 2.0f;
    u32 cells_x = (u32)(ext_x / cell) + 1, cells_y = (u32)(ext_y / cell) + 1;
    Array<u32> head, next;
    head.resize(cells_x * cells_y);
    next.resize(n);
    for (u32 c = 0; c < head.count; c++) head[c] = 0xFFFFFFFFu;
    auto cell_of = [&](Vec2 q, u32* cx, u32* cy) {
        *cx = Min((u32)((q.x - out->min.x) / cell), cells_x - 1);
        *cy = Min((u32)((q.y - out->min.y) / cell), cells_y - 1);
    };
    for (u32 i = n; i-- > 0;) {
        u32 cx, cy;
        cell_of(p[i], &cx, &cy);
        next[i] = head[cy * cells_x + cx];
        head[cy * cells_x + cx] = i;
    }

    // For each point, its closest qualifying partner further along the line.
    Array<f32> best_d2;
    Array<u32> partner;
    best_d2.resize(n);
    partner.resize(n);
    Array<i8> marked;
    marked.resize(n);
    f32 r2 = radius * radius;
    for (u32 i = 0; i < n; i++) {
        best_d2[i] = FLT_MAX;
        partner[i] = i;
        marked[i] = 0;
        if (skip[i]) continue;
        u32 cx, cy;
        cell_of(p[i], &cx, &cy);
        for (u32 y = (cy ? cy - 1 : 0); y <= Min(cy + 1, cells_y - 1); y++) {
            for (u32 x = (cx ? cx - 1 : 0); x <= Min(cx + 1, cells_x - 1); x++) {
                for (u32 j = head[y * cells_x + x]; j != 0xFFFFFFFFu; j = next[j]) {
                    if (j <= i || skip[j]) continue;
                    f32 d2 = length_sq(p[j] - p[i]);
                    if (d2 >= r2 || d2 >= best_d2[i]) continue;
                    if (along_distance(*out, out->cum[i], out->cum[j]) <= min_gap) continue;
                    best_d2[i] = d2;
                    partner[i] = j;
                    marked[i] = 1;
                }
            }
        }
    }

    Array<IndexRun> runs;
    label_runs(marked, out->closed, &runs);
    for (const IndexRun& r : runs) {
        u32 best = r.first;
        for (u32 k = 1; k < r.count; k++) {
            u32 idx = (r.first + k) % n;
            if (best_d2[idx] < best_d2[best]) best = idx;
        }
        TrackIssue is;
        is.type = TrackIssueType::NearOverlap;
        is.s = out->cum[best];
        is.pos = (p[best] + p[partner[best]]) * 0.5f;
        out->issues.push(is);
    }
}

void add_issue(TrackShape* out, TrackIssueType type, f32 s, Vec2 pos) {
    TrackIssue is;
    is.type = type;
    is.s = s;
    is.pos = pos;
    out->issues.push(is);
}

// Stable insertion sort of the issues by distance along the line.
void sort_issues(Array<TrackIssue>* issues) {
    for (u32 i = 1; i < issues->count; i++) {
        TrackIssue v = (*issues)[i];
        u32 j = i;
        while (j > 0 && (*issues)[j - 1].s > v.s) {
            (*issues)[j] = (*issues)[j - 1];
            j--;
        }
        (*issues)[j] = v;
    }
}

void reset_shape(TrackShape* out, bool closed) {
    out->closed = closed;
    out->valid = false;
    out->pts.clear();
    out->cum.clear();
    out->curv.clear();
    out->length = 0.0f;
    out->min = out->max = Vec2(0, 0);
    out->scale = 1.0f;
    out->pivot = Vec2(0, 0);
    out->corners.clear();
    out->crossings.clear();
    out->issues.clear();
    out->min_radius = 0.0f;
    out->longest_straight = 0.0f;
}

// ---------------------------------------------------------------------------------------------
// JSON helpers

const char* kind_name(TrackKind k) {
    switch (k) {
        case TrackKind::Kart: return "kart";
        case TrackKind::Rally: return "rally";
        default: return "circuit";
    }
}

bool kind_from_name(Str s, TrackKind* out) {
    if (str_eq(s, "circuit")) *out = TrackKind::Circuit;
    else if (str_eq(s, "kart")) *out = TrackKind::Kart;
    else if (str_eq(s, "rally")) *out = TrackKind::Rally;
    else return false;
    return true;
}

// A required number that fits a finite f32.
bool json_f32(const json::Value* obj, Str key, f32* out) {
    const json::Value* v = json::find(obj, key);
    if (!v || v->type != json::Type::Number) return false;
    f32 f = (f32)v->number;
    if (!isfinite(f)) return false;
    *out = f;
    return true;
}

// An optional whole number in 0..max (missing gives 0).
bool json_uint(const json::Value* obj, Str key, f64 max, u32* out) {
    const json::Value* v = json::find(obj, key);
    if (!v) {
        *out = 0;
        return true;
    }
    if (v->type != json::Type::Number) return false;
    f64 x = v->number;
    if (!(x >= 0.0 && x <= max) || x != floor(x)) return false;
    *out = (u32)x;
    return true;
}

// ---------------------------------------------------------------------------------------------
// Share code helpers (values are quantized the same way when writing and reading)

u32 quant_round(f64 v) { return (u32)floor(v + 0.5); }
i32 quant_signed(f64 v) { return (i32)floor(v + 0.5); }

// ---------------------------------------------------------------------------------------------
// Banked corners

}  // namespace

// See track_doc.h: finite, non-zero, in range, sorted by at (insertion sort: stable, few items).
void track_banks_sanitize(Array<TrackBank>* banks) {
    u32 kept = 0;
    for (u32 i = 0; i < banks->count && kept < TRACK_MAX_BANKS; i++) {
        TrackBank b = (*banks)[i];
        if (!isfinite(b.at) || !isfinite(b.deg) || !isfinite(b.half)) continue;
        b.at = b.at - floorf(b.at);
        if (!(b.at >= 0.0f && b.at < 1.0f)) b.at = 0.0f;
        b.deg = Clamp(b.deg, -TRACK_BANK_MAX_DEG, TRACK_BANK_MAX_DEG);
        b.half = Clamp(b.half, 0.0f, 2000.0f);
        if (b.deg == 0.0f) continue;
        (*banks)[kept++] = b;
    }
    banks->resize(kept);
    for (u32 i = 1; i < kept; i++)
        for (u32 j = i; j > 0 && (*banks)[j].at < (*banks)[j - 1].at; j--) Swap((*banks)[j], (*banks)[j - 1]);
}

// See track_doc.h: finite, wrapped, ordered, no defaults, sorted by at_a.
void track_crossings_sanitize(Array<TrackCrossChoice>* list) {
    u32 kept = 0;
    for (u32 i = 0; i < list->count && kept < TRACK_MAX_CROSSINGS; i++) {
        TrackCrossChoice c = (*list)[i];
        if (!isfinite(c.at_a) || !isfinite(c.at_b)) continue;
        c.at_a = c.at_a - floorf(c.at_a);
        c.at_b = c.at_b - floorf(c.at_b);
        if (!(c.at_a >= 0.0f && c.at_a < 1.0f)) c.at_a = 0.0f;
        if (!(c.at_b >= 0.0f && c.at_b < 1.0f)) c.at_b = 0.0f;
        c.tunnel = c.tunnel ? 1 : 0;
        if (c.over > 2) c.over = 0;
        if (c.at_b < c.at_a) {
            Swap(c.at_a, c.at_b);
            if (c.over) c.over = (u8)(3 - c.over);
        }
        if (!c.tunnel && !c.over) continue;
        (*list)[kept++] = c;
    }
    list->resize(kept);
    for (u32 i = 1; i < kept; i++)
        for (u32 j = i; j > 0 && (*list)[j].at_a < (*list)[j - 1].at_a; j--) Swap((*list)[j], (*list)[j - 1]);
}

namespace {

i32 quant_coord(f32 v) {
    f64 q = floor((f64)v * 10.0 + 0.5);
    return (i32)Clamp(q, (f64)-SHARE_COORD_MAX_Q, (f64)SHARE_COORD_MAX_Q);
}

// Cuts a closed stroke at the point of its last fifth (by length) nearest to its start, if that point
// is within max_dist of the start: drawing a loop usually runs a little past where it began.
void cut_overshoot(Array<Vec2>* line, f32 max_dist) {
    u32 n = line->count;
    if (n < 8) return;
    f32 total = polyline_length(line->data, n, false);
    f32 s = 0.0f;
    u32 best = n;
    f32 best_d = max_dist;
    for (u32 i = 1; i < n; i++) {
        s += distance((*line)[i - 1], (*line)[i]);
        if (s < 0.8f * total) continue;
        f32 d = distance((*line)[i], (*line)[0]);
        if (d < best_d) {
            best_d = d;
            best = i;
        }
    }
    if (best < n) line->resize(best + 1);
}

void free_docs(Array<TrackDoc*>* list) {
    for (TrackDoc* d : *list) mem_delete(d);
    list->clear();
}

TrackDoc* clone_doc(const TrackDoc& src) {
    TrackDoc* d = mem_new_zero<TrackDoc>();
    track_doc_copy(src, d);
    return d;
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// Document basics

TrackLimits track_limits(TrackKind kind) {
    switch (kind) {
        case TrackKind::Kart: return {300, 1500, 900, 6, 12, 8};
        case TrackKind::Rally: return {1000, 8000, 4000, 5, 10, 7};
        default: return {300, 7000, 3000, 8, 20, 12};
    }
}

void track_doc_copy(const TrackDoc& src, TrackDoc* dst) {
    if (&src == dst) return;
    dst->name.set(src.name.str());
    dst->kind = src.kind;
    dst->ctrl.copy_from(src.ctrl);
    dst->length_m = src.length_m;
    dst->width_m = src.width_m;
    dst->smoothing = src.smoothing;
    dst->generator = src.generator;
    dst->seed = src.seed;
    dst->terrain = src.terrain;
    dst->banks.copy_from(src.banks);
    dst->crossings.copy_from(src.crossings);
}

bool track_doc_equal(const TrackDoc& a, const TrackDoc& b) {
    if (!str_eq(a.name.str(), b.name.str()) || a.kind != b.kind) return false;
    if (a.length_m != b.length_m || a.width_m != b.width_m || a.smoothing != b.smoothing) return false;
    if (a.generator != b.generator || a.seed != b.seed || a.ctrl.count != b.ctrl.count) return false;
    if (a.terrain != b.terrain || a.banks.count != b.banks.count) return false;
    for (u32 i = 0; i < a.banks.count; i++) {
        const TrackBank &x = a.banks[i], &y = b.banks[i];
        if (x.at != y.at || x.deg != y.deg || x.half != y.half) return false;
    }
    if (a.crossings.count != b.crossings.count) return false;
    for (u32 i = 0; i < a.crossings.count; i++) {
        const TrackCrossChoice &x = a.crossings[i], &y = b.crossings[i];
        if (x.at_a != y.at_a || x.at_b != y.at_b || x.tunnel != y.tunnel || x.over != y.over) return false;
    }
    for (u32 i = 0; i < a.ctrl.count; i++) {
        if (!(a.ctrl[i] == b.ctrl[i])) return false;
    }
    return true;
}

void track_doc_sanitize(TrackDoc* doc) {
    if ((u8)doc->kind > (u8)TrackKind::Rally) doc->kind = TrackKind::Circuit;
    TrackLimits lim = track_limits(doc->kind);
    if (!isfinite(doc->length_m)) doc->length_m = lim.default_length;
    if (!isfinite(doc->width_m)) doc->width_m = lim.default_width;
    if (!isfinite(doc->smoothing)) doc->smoothing = 0.35f;
    doc->length_m = Clamp(doc->length_m, lim.min_length, lim.max_length);
    doc->width_m = Clamp(doc->width_m, lim.min_width, lim.max_width);
    doc->smoothing = Clamp(doc->smoothing, 0.0f, 1.0f);
    if (doc->terrain > 1) doc->terrain = 0;
    track_banks_sanitize(&doc->banks);
    track_crossings_sanitize(&doc->crossings);

    // Cut the name on a character boundary (never inside a multi-byte sequence).
    if (doc->name.len() > TRACK_NAME_MAX) {
        usize cut = TRACK_NAME_MAX;
        while (cut > 0 && ((u8)doc->name.c_str()[cut] & 0xC0) == 0x80) cut--;
        doc->name.truncate(cut);
    }

    // Non-finite points cannot be drawn or built; extra points beyond the limit are dropped.
    u32 kept = 0;
    for (u32 i = 0; i < doc->ctrl.count && kept < TRACK_MAX_CTRL; i++) {
        Vec2 q = doc->ctrl[i];
        // Same range as share codes (100 km); anything further out is a damaged or crafted file.
        if (finite2(q) && fabsf(q.x) <= TRACK_MAX_COORD && fabsf(q.y) <= TRACK_MAX_COORD) doc->ctrl[kept++] = q;
    }
    doc->ctrl.resize(kept);
}

// ---------------------------------------------------------------------------------------------
// Build

bool track_build(const TrackDoc& doc, TrackShape* out) {
    bool closed = track_closed(doc);
    reset_shape(out, closed);
    TrackLimits lim = track_limits(doc.kind);
    // Values outside sane bounds fall back to defaults (100 km caps the point count).
    f32 target = (isfinite(doc.length_m) && doc.length_m >= 1.0f) ? Min(doc.length_m, 100000.0f)
                                                                   : lim.default_length;
    f32 width = (isfinite(doc.width_m) && doc.width_m > 0.0f) ? doc.width_m : lim.default_width;
    f32 smoothing = isfinite(doc.smoothing) ? Clamp(doc.smoothing, 0.0f, 1.0f) : 0.0f;

    // 1. Clean control points.
    Array<Vec2> ctrl;
    clean_ctrl(doc, &ctrl);
    u32 need = closed ? 3 : 2;
    if (ctrl.count < need) {
        add_issue(out, TrackIssueType::TooFewPoints, 0.0f, ctrl.count ? ctrl[0] : Vec2(0, 0));
        return false;
    }

    // 2. Spline through the control points, then smoothing.
    Array<Vec2> line;
    catmull_rom(ctrl.data, ctrl.count, closed, samples_per_span(ctrl.data, ctrl.count, closed, target, 16),
                &line);
    smooth_line(&line, closed, smoothing, target);

    // 3. Scale about the control centroid to the target length, resample evenly, then correct the
    // small length change the resampling causes.
    Vec2 pivot = closed ? loop_pivot(ctrl.data, ctrl.count) : point_average(ctrl.data, ctrl.count);
    f32 len = polyline_length(line.data, line.count, closed);
    if (!(len > 1e-6f) || !isfinite(len)) {
        add_issue(out, TrackIssueType::TooFewPoints, 0.0f, ctrl[0]);
        return false;
    }
    f32 scale = target / len;
    scale_about(&line, pivot, scale);
    resample_even(line.data, line.count, closed, TRACK_SPACING_M, &out->pts);
    f32 measured = polyline_length(out->pts.data, out->pts.count, closed);
    f32 fix = measured > 0.0f ? target / measured : 1.0f;
    scale_about(&out->pts, pivot, fix);
    out->scale = scale * fix;
    out->pivot = pivot;
    out->valid = true;

    // 4. Distances, bounds, curvature, straights.
    compute_measures(out);

    // 5. Corners.
    Array<u32> apex_idx;
    find_corners(out, &apex_idx);

    // 6. Issues: tight corners, crossings, near overlaps.
    f32 min_r = kind_min_radius(doc.kind, width);
    for (u32 i = 0; i < out->corners.count; i++) {
        const Corner& c = out->corners[i];
        if (c.min_radius < min_r) {
            add_issue(out, TrackIssueType::TightCorner, wrap_s(*out, c.s_apex), out->pts[apex_idx[i]]);
        }
    }
    find_crossings(out);
    for (const Crossing& c : out->crossings) {
        add_issue(out, TrackIssueType::Crossing, crossing_s(*out, c.seg_a, c.t_a), c.pos);
    }
    if (out->too_many_crossings) {
        // A scribble that crosses itself everywhere cannot be built into bridges; it stays drawable.
        add_issue(out, TrackIssueType::TooManyCrossings, 0.0f, out->pts[0]);
        out->valid = false;
    }
    find_near_overlaps(out, width);
    sort_issues(&out->issues);
    return true;
}

bool track_normalize(TrackDoc* doc) {
    TrackShape shape;
    if (!track_build(*doc, &shape)) return false;
    for (u32 i = 0; i < doc->ctrl.count; i++) {
        doc->ctrl[i] = shape.pivot + (doc->ctrl[i] - shape.pivot) * shape.scale;
    }
    return true;
}

void track_shape_sample(const TrackShape& s, f32 dist, Vec2* pos, Vec2* dir) {
    u32 n = s.pts.count;
    if (n == 0) {
        *pos = Vec2(0, 0);
        *dir = Vec2(1, 0);
        return;
    }
    if (n == 1 || s.length <= 0.0f || !isfinite(dist)) {
        *pos = s.pts[0];
        *dir = Vec2(1, 0);
        return;
    }
    if (s.closed) {
        dist = fmodf(dist, s.length);
        if (dist < 0.0f) dist += s.length;
    } else {
        dist = Clamp(dist, 0.0f, s.length);
    }
    // Last segment start i with cum[i] <= dist.
    u32 segs = s.closed ? n : n - 1;
    u32 lo = 0, hi = segs - 1;
    while (lo < hi) {
        u32 mid = (lo + hi + 1) / 2;
        if (s.cum[mid] <= dist) lo = mid;
        else hi = mid - 1;
    }
    Vec2 a = s.pts[lo], b = s.pts[(lo + 1) % n];
    f32 seg = s.cum[lo + 1] - s.cum[lo];
    f32 t = seg > 0.0f ? Clamp((dist - s.cum[lo]) / seg, 0.0f, 1.0f) : 0.0f;
    *pos = lerp(a, b, t);
    Vec2 d = normalize(b - a);
    *dir = (d.x == 0.0f && d.y == 0.0f) ? Vec2(1, 0) : d;
}

// ---------------------------------------------------------------------------------------------
// Strokes and editing

bool track_from_stroke(const Vec2* pts, u32 n, TrackKind kind, Array<Vec2>* ctrl) {
    ctrl->clear();
    if (!pts || n < 8) return false;
    bool closed = kind != TrackKind::Rally;

    // Bounding box of the finite points.
    Vec2 lo(FLT_MAX, FLT_MAX), hi(-FLT_MAX, -FLT_MAX);
    u32 finite_count = 0;
    for (u32 i = 0; i < n; i++) {
        if (!finite2(pts[i])) continue;
        lo = Vec2(Min(lo.x, pts[i].x), Min(lo.y, pts[i].y));
        hi = Vec2(Max(hi.x, pts[i].x), Max(hi.y, pts[i].y));
        finite_count++;
    }
    if (finite_count < 8) return false;
    f32 size = Max(hi.x - lo.x, hi.y - lo.y);
    if (!(size >= 1.0f)) return false;
    f32 diag = length(hi - lo);
    f32 eps = 0.015f * diag;

    // Drop near-duplicate points (open strokes keep their exact end point).
    Array<Vec2> line;
    f32 min_step = 0.002f * diag;
    Vec2 last_finite;
    for (u32 i = 0; i < n; i++) {
        if (!finite2(pts[i])) continue;
        last_finite = pts[i];
        if (line.count == 0 || distance(pts[i], line.last()) > min_step) line.push(pts[i]);
    }
    if (!closed && !(line.last() == last_finite)) line.push(last_finite);

    // Loops: a stroke that runs on past its start is cut where its last fifth comes closest to the
    // start, and a tail that ends near the start is dropped; one that ends far away is simply closed.
    if (closed) {
        cut_overshoot(&line, 0.1f * diag);
        while (line.count > 4 && distance(line.last(), line[0]) < eps) line.pop();
    }

    u32 need = closed ? 4 : 2;
    Array<Vec2> out;
    rdp_simplify(line.data, line.count, eps, closed, &out);
    // Too many points: simplify harder.
    for (u32 tries = 0; out.count > TRACK_MAX_CTRL && tries < 60; tries++) {
        eps *= 1.5f;
        rdp_simplify(line.data, line.count, eps, closed, &out);
    }
    // Too few (a triangle, say): keep more detail.
    for (u32 tries = 0; out.count < need && out.count < line.count && tries < 4; tries++) {
        eps *= 0.5f;
        rdp_simplify(line.data, line.count, eps, closed, &out);
    }
    if (closed) {
        while (out.count > need && distance(out.last(), out[0]) < eps) out.pop();
    }
    // A stroke of perfectly straight sides (a drawn triangle) has too few corners for a loop: split
    // its longest sides until there are enough points.
    u32 min_kept = closed ? 3 : 2;
    while (out.count >= min_kept && out.count < need) {
        u32 segs = closed ? out.count : out.count - 1, best = 0;
        f32 best_len = -1;
        for (u32 i = 0; i < segs; i++) {
            f32 l = distance(out[i], out[(i + 1) % out.count]);
            if (l > best_len) { best_len = l; best = i; }
        }
        if (best_len < 1e-3f) break;
        Vec2 mid = (out[best] + out[(best + 1) % out.count]) * 0.5f;
        out.insert(best + 1, mid);
    }
    if (out.count < need || out.count > TRACK_MAX_CTRL) return false;
    ctrl->copy_from(out);
    return true;
}

void track_reverse(TrackDoc* doc) {
    u32 n = doc->ctrl.count;
    u32 from = track_closed(*doc) ? 1 : 0;
    if (n < from + 2) return;
    for (u32 i = from, j = n - 1; i < j; i++, j--) Swap(doc->ctrl[i], doc->ctrl[j]);
    // The same corners, now met at the other end of the lap.
    for (TrackBank& b : doc->banks) b.at = b.at > 0.0f ? 1.0f - b.at : 0.0f;
    track_banks_sanitize(&doc->banks);
    // The same crossings: each pass is met at the other end of the lap, so the order of the passes flips.
    for (TrackCrossChoice& c : doc->crossings) {
        f32 a = c.at_b > 0.0f ? 1.0f - c.at_b : 0.0f, b = c.at_a > 0.0f ? 1.0f - c.at_a : 0.0f;
        c.at_a = a;
        c.at_b = b;
        if (c.over) c.over = (u8)(3 - c.over);
    }
    track_crossings_sanitize(&doc->crossings);
}

// ---------------------------------------------------------------------------------------------
// Crossing choices

void track_crossing_fractions(const TrackShape& shape, const Crossing& c, f32* fa, f32* fb) {
    u32 nseg = shape.closed ? shape.pts.count : (shape.pts.count ? shape.pts.count - 1 : 0);
    *fa = *fb = 0.0f;
    if (c.seg_a >= nseg || c.seg_b >= nseg || shape.length <= 0.0f) return;
    *fa = Clamp(crossing_s(shape, c.seg_a, c.t_a) / shape.length, 0.0f, 1.0f);
    *fb = Clamp(crossing_s(shape, c.seg_b, c.t_b) / shape.length, 0.0f, 1.0f);
    if (*fb < *fa) Swap(*fa, *fb);
}

i32 track_cross_find(const TrackDoc& doc, const TrackShape& shape, u32 k) {
    if (k >= shape.crossings.count || !doc.crossings.count) return -1;
    f32 fa, fb;
    track_crossing_fractions(shape, shape.crossings[k], &fa, &fb);
    auto gap = [&](f32 x, f32 y) {
        f32 d = fabsf(x - y);
        return shape.closed ? Min(d, 1.0f - d) : d;
    };
    i32 best = -1;
    f32 best_d = TRACK_CROSS_MATCH;
    for (u32 i = 0; i < doc.crossings.count; i++) {
        f32 d = gap(fa, doc.crossings[i].at_a) + gap(fb, doc.crossings[i].at_b);
        if (d > best_d) continue;
        // Another crossing of the shape nearer to this entry owns it.
        bool other = false;
        for (u32 j = 0; j < shape.crossings.count && !other; j++) {
            if (j == k) continue;
            f32 ga, gb;
            track_crossing_fractions(shape, shape.crossings[j], &ga, &gb);
            f32 dj = gap(ga, doc.crossings[i].at_a) + gap(gb, doc.crossings[i].at_b);
            other = dj < d || (dj == d && j < k);
        }
        if (other) continue;
        best = (i32)i;
        best_d = d;
    }
    return best;
}

void track_cross_set(TrackDoc* doc, const TrackShape& shape, u32 k, u8 tunnel, u8 over) {
    if (k >= shape.crossings.count) return;
    // Choices that no crossing of the shape finds any more (the line was edited since) are dropped: left
    // in, they would change the share code and could later attach to another crossing.
    Array<u8> used;
    used.resize(doc->crossings.count);
    for (u8& u : used) u = 0;
    for (u32 j = 0; j < shape.crossings.count; j++) {
        i32 f = track_cross_find(*doc, shape, j);
        if (f >= 0) used[(u32)f] = 1;
    }
    u32 kept = 0;
    for (u32 i = 0; i < doc->crossings.count; i++)
        if (used[i]) doc->crossings[kept++] = doc->crossings[i];
    doc->crossings.resize(kept);
    i32 e = track_cross_find(*doc, shape, k);
    if (e >= 0) doc->crossings.remove_ordered((u32)e);
    TrackCrossChoice c;
    track_crossing_fractions(shape, shape.crossings[k], &c.at_a, &c.at_b);
    c.tunnel = tunnel ? 1 : 0;
    c.over = over <= 2 ? over : 0;
    if (c.tunnel || c.over) doc->crossings.push(c);
    track_crossings_sanitize(&doc->crossings);
}

// ---------------------------------------------------------------------------------------------
// JSON files

void track_to_json(const TrackDoc& doc, StrBuf* out) {
    out->clear();
    json::Writer w(out, true);
    w.begin_object();
    w.field("format", "drawit-track");
    w.field("version", (i32)1);
    w.field("name", doc.name.str());
    w.field("kind", kind_name(doc.kind));
    w.field("length", doc.length_m);
    w.field("width", doc.width_m);
    w.field("smoothing", doc.smoothing);
    w.field("generator", (i32)doc.generator);
    w.field("seed", (f64)doc.seed);
    w.field("terrain", doc.terrain == 1 ? "flat" : "hills");
    if (doc.banks.count) {
        // Banked corners (optional): [at, deg] or [at, deg, half], one per line.
        w.key("banks");
        w.begin_array();
        for (u32 i = 0; i < doc.banks.count; i++) {
            const TrackBank& b = doc.banks[i];
            out->append(i ? ",\n    [" : "\n    [");
            json::format_number((f64)b.at, out);
            out->append(", ");
            json::format_number((f64)b.deg, out);
            if (b.half > 0.0f) {
                out->append(", ");
                json::format_number((f64)b.half, out);
            }
            out->append_char(']');
        }
        w.first_in_scope[w.depth] = false;
        w.end_array();
    }
    if (doc.crossings.count) {
        // Bridge or tunnel per crossing (optional): [at_a, at_b, "bridge" | "tunnel", over], one per line.
        w.key("crossings");
        w.begin_array();
        for (u32 i = 0; i < doc.crossings.count; i++) {
            const TrackCrossChoice& c = doc.crossings[i];
            out->append(i ? ",\n    [" : "\n    [");
            json::format_number((f64)c.at_a, out);
            out->append(", ");
            json::format_number((f64)c.at_b, out);
            out->append(c.tunnel ? ", \"tunnel\", " : ", \"bridge\", ");
            json::format_number((f64)c.over, out);
            out->append_char(']');
        }
        w.first_in_scope[w.depth] = false;
        w.end_array();
    }
    // Points go one [x, y] pair per line instead of one number per line.
    w.key("points");
    w.begin_array();
    for (u32 i = 0; i < doc.ctrl.count; i++) {
        out->append(i ? ",\n    [" : "\n    [");
        json::format_number((f64)doc.ctrl[i].x, out);
        out->append(", ");
        json::format_number((f64)doc.ctrl[i].y, out);
        out->append_char(']');
    }
    if (doc.ctrl.count) w.first_in_scope[w.depth] = false;  // so end_array closes on a new line
    w.end_array();
    w.end_object();
    out->append_char('\n');
}

bool track_from_json(Str text, TrackDoc* doc) {
    json::Doc jd;
    if (!json::parse(&jd, text)) return false;
    const json::Value* root = jd.root;
    if (!root || !root->is_object()) return false;

    const json::Value* format = json::find(root, "format");
    if (!format || format->type != json::Type::String || !str_eq(format->string, "drawit-track")) return false;
    const json::Value* version = json::find(root, "version");
    if (!version || version->type != json::Type::Number || version->number != 1.0) return false;

    const json::Value* kind = json::find(root, "kind");
    if (!kind || kind->type != json::Type::String || !kind_from_name(kind->string, &doc->kind)) return false;

    const json::Value* name = json::find(root, "name");
    if (name && name->type != json::Type::String) return false;
    doc->name.set(name ? name->string : Str());

    u32 generator = 0, seed = 0;
    if (!json_f32(root, "length", &doc->length_m) || !json_f32(root, "width", &doc->width_m) ||
        !json_f32(root, "smoothing", &doc->smoothing) || !json_uint(root, "generator", 255.0, &generator) ||
        !json_uint(root, "seed", 4294967295.0, &seed)) {
        return false;
    }
    doc->generator = (u8)generator;
    doc->seed = seed;
    // Optional (older files have none): "hills" (default) or "flat".
    const json::Value* terrain = json::find(root, "terrain");
    if (terrain && terrain->type != json::Type::String) return false;
    doc->terrain = terrain && str_eq(terrain->string, "flat") ? 1 : 0;
    // Optional: banked corners.
    doc->banks.clear();
    const json::Value* banks = json::find(root, "banks");
    if (banks) {
        if (!banks->is_array() || banks->count > 10000) return false;
        for (const json::Value* b = banks->first; b; b = b->next) {
            if (!b->is_array() || b->count < 2 || b->count > 3) return false;
            TrackBank tb;
            f32* fields[3] = {&tb.at, &tb.deg, &tb.half};
            u32 k = 0;
            for (const json::Value* x = b->first; x; x = x->next, k++) {
                if (x->type != json::Type::Number) return false;
                *fields[k] = (f32)x->number;
            }
            doc->banks.push(tb);
        }
    }
    // Optional: bridge or tunnel per crossing.
    doc->crossings.clear();
    const json::Value* crossings = json::find(root, "crossings");
    if (crossings) {
        if (!crossings->is_array() || crossings->count > 10000) return false;
        for (const json::Value* c = crossings->first; c; c = c->next) {
            if (!c->is_array() || c->count != 4) return false;
            const json::Value* a = c->first;
            const json::Value* b = a->next;
            const json::Value* k = b->next;
            const json::Value* o = k->next;
            if (a->type != json::Type::Number || b->type != json::Type::Number || k->type != json::Type::String ||
                o->type != json::Type::Number)
                return false;
            if (!str_eq(k->string, "bridge") && !str_eq(k->string, "tunnel")) return false;
            if (!(o->number >= 0.0 && o->number <= 2.0)) return false;
            TrackCrossChoice tc;
            tc.at_a = (f32)a->number;
            tc.at_b = (f32)b->number;
            tc.tunnel = str_eq(k->string, "tunnel") ? 1 : 0;
            tc.over = (u8)o->number;
            doc->crossings.push(tc);
        }
    }

    const json::Value* points = json::find(root, "points");
    if (!points || !points->is_array() || points->count > 100000) return false;
    doc->ctrl.clear();
    doc->ctrl.reserve(points->count);
    for (const json::Value* p = points->first; p; p = p->next) {
        if (!p->is_array() || p->count != 2) return false;
        const json::Value* x = p->first;
        const json::Value* y = x->next;
        if (x->type != json::Type::Number || y->type != json::Type::Number) return false;
        Vec2 v((f32)x->number, (f32)y->number);
        if (!finite2(v)) return false;
        doc->ctrl.push(v);
    }
    track_doc_sanitize(doc);
    return true;
}

// ---------------------------------------------------------------------------------------------
// Share codes

void track_to_share_code(const TrackDoc& doc, StrBuf* out) {
    TrackDoc d;
    track_doc_copy(doc, &d);
    track_doc_sanitize(&d);

    Array<u8> raw;
    ByteWriter w(&raw);
    w.u8_(SHARE_VERSION);
    w.u8_((u8)d.kind);
    w.varint(quant_round(d.length_m));
    w.varint(quant_round((f64)d.width_m * 10.0));
    w.u8_((u8)quant_round((f64)d.smoothing * 100.0));
    w.u8_(d.generator);
    w.varint(d.seed);
    w.str(d.name.str());
    w.varint(d.ctrl.count);
    i32 px = 0, py = 0;
    for (u32 i = 0; i < d.ctrl.count; i++) {
        i32 qx = quant_coord(d.ctrl[i].x), qy = quant_coord(d.ctrl[i].y);
        w.svarint(qx - px);
        w.svarint(qy - py);
        px = qx;
        py = qy;
    }
    // Optional trailing byte (only when not the default), so codes of hilly tracks stay as before.
    // Banked corners follow it (then it is always written); a bank that rounds to 0 is left out.
    u32 nb = 0;
    for (const TrackBank& b : d.banks) nb += quant_signed((f64)b.deg * 2.0) != 0 ? 1 : 0;
    u32 nc = d.crossings.count;
    if (d.terrain != 0 || nb || nc) w.u8_(d.terrain);
    if (nb || nc) {
        w.varint(nb);
        for (const TrackBank& b : d.banks) {
            i32 deg2 = quant_signed((f64)b.deg * 2.0);
            if (!deg2) continue;
            w.varint(Min(quant_round((f64)b.at * 10000.0), 9999u));
            w.svarint(deg2);
            w.varint(quant_round((f64)b.half));
        }
    }
    if (nc) {
        // Crossing choices: after the banks (count 0 when there are none).
        w.varint(nc);
        for (const TrackCrossChoice& c : d.crossings) {
            w.varint(Min(quant_round((f64)c.at_a * 10000.0), 9999u));
            w.varint(Min(quant_round((f64)c.at_b * 10000.0), 9999u));
            w.u8_((u8)(c.tunnel | (c.over << 1)));
        }
    }
    share_encode(SHARE_PREFIX, raw.data, raw.count, out);
}

bool track_from_share_code(Str code, TrackDoc* doc) {
    Array<u8> raw;
    if (!share_decode(code, SHARE_PREFIX, &raw, 64 * 1024)) return false;
    ByteReader r(raw.data, raw.count);
    u8 version = r.u8_();
    u8 kind = r.u8_();
    u32 length = r.varint();
    u32 width10 = r.varint();
    u8 smooth100 = r.u8_();
    u8 generator = r.u8_();
    u32 seed = r.varint();
    StrBuf name;
    r.str(&name, TRACK_NAME_MAX);
    u32 count = r.varint();
    if (!r.ok || version != SHARE_VERSION || kind > (u8)TrackKind::Rally || count > TRACK_MAX_CTRL) return false;

    // Values outside the kind's limits never come from the encoder, so they mean a bad code.
    TrackLimits lim = track_limits((TrackKind)kind);
    if ((f32)length < lim.min_length || (f32)length > lim.max_length) return false;
    if ((f32)width10 < lim.min_width * 10.0f || (f32)width10 > lim.max_width * 10.0f) return false;
    if (smooth100 > 100) return false;

    Array<Vec2> pts;
    pts.reserve(count);
    i64 qx = 0, qy = 0;
    for (u32 i = 0; i < count; i++) {
        qx += r.svarint();
        qy += r.svarint();
        if (!r.ok || qx < -SHARE_COORD_MAX_Q || qx > SHARE_COORD_MAX_Q || qy < -SHARE_COORD_MAX_Q ||
            qy > SHARE_COORD_MAX_Q) {
            return false;
        }
        pts.push(Vec2((f32)((f64)qx / 10.0), (f32)((f64)qy / 10.0)));
    }
    u8 terrain = 0;
    Array<TrackBank> banks;
    Array<TrackCrossChoice> crossings;
    if (!r.at_end()) {
        terrain = r.u8_();
        if (!r.ok || terrain > 1) return false;
        if (r.at_end()) {
            if (terrain != 1) return false;  // a lone default byte never comes from the encoder
        } else {
            u32 nb = r.varint();
            if (!r.ok || nb > TRACK_MAX_BANKS) return false;
            for (u32 i = 0; i < nb; i++) {
                u32 at = r.varint();
                i32 deg2 = r.svarint();
                u32 half = r.varint();
                if (!r.ok || at > 9999 || deg2 == 0 || deg2 < -(i32)(TRACK_BANK_MAX_DEG * 2) ||
                    deg2 > (i32)(TRACK_BANK_MAX_DEG * 2) || half > 2000) {
                    return false;
                }
                TrackBank b;
                b.at = (f32)((f64)at / 10000.0);
                b.deg = (f32)deg2 * 0.5f;
                b.half = (f32)half;
                if (i && b.at < banks[i - 1].at) return false;  // the encoder writes them sorted
                banks.push(b);
            }
            if (!r.at_end()) {
                u32 nc = r.varint();
                if (!r.ok || nc == 0 || nc > TRACK_MAX_CROSSINGS) return false;
                for (u32 i = 0; i < nc; i++) {
                    u32 a = r.varint(), b = r.varint();
                    u8 f = r.u8_();
                    if (!r.ok || a > 9999 || b > 9999 || b < a || f > 5 || f == 0) return false;
                    TrackCrossChoice c;
                    c.at_a = (f32)((f64)a / 10000.0);
                    c.at_b = (f32)((f64)b / 10000.0);
                    c.tunnel = f & 1;
                    c.over = (u8)(f >> 1);
                    if (c.over > 2) return false;
                    if (i && c.at_a < crossings[i - 1].at_a) return false;  // the encoder writes them sorted
                    crossings.push(c);
                }
            } else if (nb == 0) {
                return false;  // a bank count of 0 only comes before crossing choices
            }
            if (!r.at_end()) return false;
        }
    }

    doc->name = static_cast<StrBuf&&>(name);
    doc->kind = (TrackKind)kind;
    doc->length_m = (f32)length;
    doc->width_m = (f32)((f64)width10 / 10.0);
    doc->smoothing = (f32)smooth100 * 0.01f;  // the same value the slider and generators store
    doc->generator = generator;
    doc->seed = seed;
    doc->terrain = terrain;
    doc->banks = static_cast<Array<TrackBank>&&>(banks);
    doc->crossings = static_cast<Array<TrackCrossChoice>&&>(crossings);
    doc->ctrl = static_cast<Array<Vec2>&&>(pts);
    return true;
}

// ---------------------------------------------------------------------------------------------
// Undo history

TrackHistory::~TrackHistory() { clear(); }

void TrackHistory::clear() {
    free_docs(&undo);
    free_docs(&redo);
}

void TrackHistory::push(const TrackDoc& before) {
    free_docs(&redo);
    undo.push(clone_doc(before));
    while (undo.count > limit) {
        mem_delete(undo[0]);
        undo.remove_ordered(0);
    }
}

bool TrackHistory::undo_step(TrackDoc* doc) {
    if (undo.count == 0) return false;
    redo.push(clone_doc(*doc));
    TrackDoc* prev = undo.last();
    undo.pop();
    track_doc_copy(*prev, doc);
    mem_delete(prev);
    return true;
}

bool TrackHistory::redo_step(TrackDoc* doc) {
    if (redo.count == 0) return false;
    undo.push(clone_doc(*doc));
    while (undo.count > limit) {
        mem_delete(undo[0]);
        undo.remove_ordered(0);
    }
    TrackDoc* next_doc = redo.last();
    redo.pop();
    track_doc_copy(*next_doc, doc);
    mem_delete(next_doc);
    return true;
}
