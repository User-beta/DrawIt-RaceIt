// Track generators. Every style draws a layout from a seeded Rng (grand prix circuits and rally stages
// in metres from straights and arcs, the other closed styles in arbitrary units); a shared loop builds
// it with track_build, keeps it only if it is clean, moves the start line onto a straight and writes it
// back in metres. Failed attempts retry with a derived seed; after MAX_ATTEMPTS a simple safe shape for
// the style is used instead.
#include "generators.h"

#include "../../engine/math/random.h"

namespace {

constexpr u32 MAX_ATTEMPTS = 40;

struct Style {
    const char* name;
    const char* description;
    TrackKind kind;
    f32 len_lo, len_hi;      // metres
    f32 width_lo, width_hi;  // metres
    f32 smooth_lo, smooth_hi;
    bool tight_ok;           // TightCorner allowed down to 0.8 x the kind's minimum radius
};

// Grand prix and rally stages are drawn from exact arcs, so they use no smoothing: it would round off
// their hairpins.
const Style STYLES[(u32)TrackGenerator::Count] = {
    {"Grand prix", "A long fast lap with one big straight, a hairpin and a mix of corners.",
     TrackKind::Circuit, 3600, 5400, 12, 14, 0.0f, 0.0f, false},
    {"Flowing", "Fast sweeping bends and few slow corners.",
     TrackKind::Circuit, 3000, 5000, 12, 14, 0.60f, 0.80f, false},
    {"Technical", "Many slow corners packed close together.",
     TrackKind::Circuit, 2400, 3600, 10, 12, 0.20f, 0.35f, false},
    {"Street", "City blocks: straights between right-angle corners.",
     TrackKind::Circuit, 2000, 3400, 10, 11, 0.10f, 0.20f, true},
    {"Oval", "Two straights joined by two long turns, sometimes with a dogleg.",
     TrackKind::Circuit, 1500, 2500, 14, 18, 0.30f, 0.50f, false},
    {"Kart", "A short kart circuit, tight and twisty.",
     TrackKind::Kart, 600, 1200, 8, 8, 0.15f, 0.30f, true},
    {"Rally stage", "A winding road from A to B with the odd hairpin.",
     TrackKind::Rally, 3000, 6000, 7, 7, 0.0f, 0.0f, false},
};

const Style& style_of(TrackGenerator g) {
    u32 i = (u32)g < (u32)TrackGenerator::Count ? (u32)g : 0;
    return STYLES[i];
}

f32 round_to(f32 v, f32 step) { return floorf(v / step + 0.5f) * step; }

// Same rule as the build pipeline uses for TightCorner.
f32 min_corner_radius(TrackKind kind, f32 width) {
    switch (kind) {
        case TrackKind::Kart: return Max(6.0f, 1.0f * width);
        case TrackKind::Rally: return Max(10.0f, 1.5f * width);
        default: return Max(15.0f, 1.5f * width);
    }
}

// Length, width and smoothing inside the style's ranges, rounded to tidy values.
void pick_scalars(const Style& st, Rng* rng, TrackDoc* doc) {
    doc->kind = st.kind;
    doc->length_m = round_to(rng->range(st.len_lo, st.len_hi), 10.0f);
    doc->width_m = round_to(rng->range(st.width_lo, st.width_hi), 0.5f);
    doc->smoothing = round_to(rng->range(st.smooth_lo, st.smooth_hi), 0.01f);
}

// ---------------------------------------------------------------------------------------------
// Star-shaped loops (angle, radius around the origin): the base of the free-form closed styles.

struct Polar {
    f32 a, r;
};

// n angles around the circle with some jitter (they stay in order, so the loop never crosses itself)
// and radii 1 + three low-frequency waves + per-point jitter.
void star_loop(Rng* rng, u32 n, f32 wave, f32 jitter, Array<Polar>* out) {
    f32 step = TAU / (f32)n;
    f32 phase = rng->range(0.0f, TAU);
    f32 amp[3], ph[3];
    for (u32 k = 0; k < 3; k++) {
        amp[k] = wave * rng->range(0.2f, 1.0f) / (f32)(k + 1);
        ph[k] = rng->range(0.0f, TAU);
    }
    out->clear();
    for (u32 i = 0; i < n; i++) {
        f32 a = phase + step * ((f32)i + rng->range(-0.3f, 0.3f));
        f32 r = 1.0f + jitter * rng->range(-1.0f, 1.0f);
        for (u32 k = 0; k < 3; k++) r += amp[k] * cosf((f32)(k + 1) * a + ph[k]);
        out->push({a, Max(r, 0.35f)});
    }
}

// Pulls point j towards the centre and its two neighbours towards j: a deep notch, which the spline
// turns into a hairpin.
void pinch(Array<Polar>* p, u32 j, f32 depth, f32 pull) {
    u32 n = p->count;
    (*p)[j].r *= depth;
    u32 nb[2] = {(j + n - 1) % n, (j + 1) % n};
    for (u32 k = 0; k < 2; k++) {
        Polar& q = (*p)[nb[k]];
        q.a += pull * wrap_angle((*p)[j].a - q.a);
    }
}

// Every other point in and out by about `amount`: a zig-zag of corners.
void zigzag(Rng* rng, Array<Polar>* p, f32 amount) {
    for (u32 i = 0; i < p->count; i++) {
        f32 side = (i & 1) ? 1.0f : -1.0f;
        (*p)[i].r *= 1.0f + side * amount * rng->range(0.5f, 1.0f);
    }
}

// Polar to x/y, stretched along x and rotated.
void polar_to_xy(const Array<Polar>& p, f32 stretch, f32 angle, Array<Vec2>* out) {
    out->clear();
    for (const Polar& q : p) {
        Vec2 v(q.r * cosf(q.a) * stretch, q.r * sinf(q.a));
        out->push(rotate(v, angle));
    }
}

// Indices i and j apart by at least `gap` steps around a loop of n.
bool far_apart(u32 i, u32 j, u32 n, u32 gap) {
    u32 d = i > j ? i - j : j - i;
    return Min(d, n - d) >= gap;
}

// ---------------------------------------------------------------------------------------------
// Pen: lays a road out in metres from straights and circular arcs, writing control points. Straights
// get a guard point near each end (so the spline stays straight between them) and one about every
// 200 m. With clear > 0 every new piece must keep that distance from the road drawn more than `skip`
// metres before it, or it is refused.

constexpr f32 POINT_M = 20.0f;  // spacing of the points on arcs and of the guard points on straights

f32 seg_seg_dist_sq(Vec2 a0, Vec2 a1, Vec2 b0, Vec2 b1) {
    f32 ta, tb;
    if (segments_intersect(a0, a1, b0, b1, &ta, &tb)) return 0.0f;
    auto pt_seg = [](Vec2 q, Vec2 a, Vec2 b) {
        Vec2 d = b - a;
        f32 l2 = length_sq(d);
        f32 t = l2 > 0.0f ? Clamp(dot(q - a, d) / l2, 0.0f, 1.0f) : 0.0f;
        return length_sq(q - (a + d * t));
    };
    f32 best = pt_seg(a0, b0, b1);
    best = Min(best, pt_seg(a1, b0, b1));
    best = Min(best, pt_seg(b0, a0, a1));
    best = Min(best, pt_seg(b1, a0, a1));
    return best;
}

f32 deg_range(Rng* rng, f32 lo, f32 hi) { return rng->range(lo, hi) * DEG_TO_RAD; }

struct Pen {
    Array<Vec2>* ctrl = nullptr;  // null: only follow position and heading
    Array<f32> cum;               // distance along the road at each control point
    Vec2 pos;
    f32 heading = 0.0f;           // radians
    f32 len = 0.0f;               // metres drawn
    f32 clear = 0.0f, skip = 0.0f;
};

// A saved pen state to go back to when a piece is refused.
struct PenMark {
    Vec2 pos;
    f32 heading, len;
    u32 count;
};

PenMark pen_mark(const Pen& p) { return {p.pos, p.heading, p.len, p.ctrl ? p.ctrl->count : 0}; }

void pen_restore(Pen* p, const PenMark& m) {
    p->pos = m.pos;
    p->heading = m.heading;
    p->len = m.len;
    if (p->ctrl) {
        p->ctrl->resize(m.count);
        p->cum.resize(m.count);
    }
}

void pen_start(Pen* p, Array<Vec2>* ctrl, Vec2 pos, f32 heading) {
    p->ctrl = ctrl;
    p->pos = pos;
    p->heading = heading;
    p->len = 0.0f;
    p->cum.clear();
    if (ctrl) {
        ctrl->clear();
        ctrl->push(pos);
        p->cum.push(0.0f);
    }
}

// Adds control point q, s metres along the road. False if it comes too close to earlier road.
bool pen_point(Pen* p, Vec2 q, f32 s) {
    if (!p->ctrl) return true;
    Array<Vec2>& c = *p->ctrl;
    if (p->clear > 0.0f) {
        Vec2 a = c.last();
        f32 before = p->cum.last() - p->skip;
        for (u32 i = 0; i + 1 < c.count && p->cum[i + 1] < before; i++) {
            if (seg_seg_dist_sq(c[i], c[i + 1], a, q) < p->clear * p->clear) return false;
        }
    }
    c.push(q);
    p->cum.push(s);
    return true;
}

bool pen_straight(Pen* p, f32 len) {
    Vec2 d(cosf(p->heading), sinf(p->heading));
    Vec2 a = p->pos;
    f32 s0 = p->len;
    if (len >= 40.0f) {
        f32 g = Min(POINT_M, len * 0.25f);
        u32 inner = (u32)((len - 2.0f * g) / 200.0f);
        if (!pen_point(p, a + d * g, s0 + g)) return false;
        for (u32 k = 1; k <= inner; k++) {
            f32 t = g + (len - 2.0f * g) * (f32)k / (f32)(inner + 1);
            if (!pen_point(p, a + d * t, s0 + t)) return false;
        }
        if (!pen_point(p, a + d * (len - g), s0 + len - g)) return false;
    }
    p->pos = a + d * len;
    p->len = s0 + len;
    return pen_point(p, p->pos, p->len);
}

// Turns by `angle` radians (+ is left) on a circle of `radius` metres, with evenly spaced points at
// most 30 degrees and about POINT_M apart.
bool pen_arc(Pen* p, f32 radius, f32 angle) {
    f32 side = angle >= 0.0f ? 1.0f : -1.0f;
    Vec2 centre = p->pos + perp(Vec2(cosf(p->heading), sinf(p->heading))) * (radius * side);
    f32 h0 = p->heading, s0 = p->len, arc_len = radius * fabsf(angle);
    u32 steps = Max(1u, (u32)ceilf(Max(arc_len / POINT_M, fabsf(angle) / (30.0f * DEG_TO_RAD))));
    for (u32 i = 1; i <= steps; i++) {
        f32 t = (f32)i / (f32)steps;
        f32 h = h0 + angle * t;
        Vec2 q = centre - perp(Vec2(cosf(h), sinf(h))) * (radius * side);
        if (!pen_point(p, q, s0 + arc_len * t)) return false;
        p->pos = q;
    }
    p->heading = h0 + angle;
    p->len = s0 + arc_len;
    return true;
}

// True if no two parts of a closed control polygon that are more than `skip` metres apart along it
// come within `clear` metres of each other.
bool loop_clear(const Array<Vec2>& p, f32 clear, f32 skip) {
    u32 n = p.count;
    Array<f32> cum;
    cum.resize(n + 1);
    cum[0] = 0.0f;
    for (u32 i = 0; i < n; i++) cum[i + 1] = cum[i] + distance(p[i], p[(i + 1) % n]);
    f32 total = cum[n];
    for (u32 i = 0; i < n; i++) {
        for (u32 j = i + 1; j < n; j++) {
            // Road between the two segments, either way round the loop.
            f32 ahead = cum[j] - cum[i + 1];
            f32 behind = total - cum[j + 1] + cum[i];
            if (Min(ahead, behind) < skip) continue;
            if (seg_seg_dist_sq(p[i], p[(i + 1) % n], p[j], p[(j + 1) % n]) < clear * clear) return false;
        }
    }
    return true;
}

// ---------------------------------------------------------------------------------------------
// Grand prix: a plan of straights and arcs in metres. A long main straight, turn 1 (often a
// hairpin), then a shuffled mix of a hairpin, a chicane, a slow complex, fast sweepers and medium
// corners joined by straights (one of them a back straight), and a last corner onto the main
// straight. Some corners are turned right and the rest scaled so the turns add up to one lap; then
// the straights are stretched or shortened so the loop closes exactly.

struct Seg {
    f32 length;            // straights: metres
    f32 radius;            // arcs: metres; 0 for a straight
    f32 angle;             // arcs: signed turn in radians, + is left
    f32 min_len, max_len;  // straights the closing step may change (min_len 0: keep as drawn)
    bool flex;             // arc whose angle may be scaled
    bool flip;             // arc that may be turned the other way
};

Seg straight_seg(f32 len, f32 lo, f32 hi) { return {len, 0.0f, 0.0f, lo, hi, false, false}; }
Seg arc_seg(f32 radius, f32 angle, bool flex, bool flip) {
    return {0.0f, radius, angle, 0.0f, 0.0f, flex, flip};
}

enum GpFeature : u8 { GP_HAIRPIN, GP_CHICANE, GP_COMPLEX, GP_SWEEPER, GP_MEDIUM };

void gp_feature(Rng* rng, u8 f, f32 hairpin_r, Array<Seg>* plan) {
    switch (f) {
        case GP_HAIRPIN: {
            f32 side = rng->chance(0.8f) ? 1.0f : -1.0f;
            plan->push(arc_seg(hairpin_r, side * deg_range(rng, 150.0f, 175.0f), false, false));
            break;
        }
        case GP_CHICANE: {
            // A quick left-right (or right-left) of equal angles.
            f32 side = rng->chance(0.5f) ? 1.0f : -1.0f;
            f32 r = rng->range(42.0f, 60.0f), a = deg_range(rng, 35.0f, 55.0f);
            plan->push(arc_seg(r, side * a, false, false));
            f32 gap = rng->range(0.0f, 25.0f);
            if (gap > 5.0f) plan->push(straight_seg(gap, 0.0f, 0.0f));
            plan->push(arc_seg(r * rng->range(0.9f, 1.1f), -side * a, false, false));
            break;
        }
        case GP_COMPLEX: {
            // Two or three slow corners close together.
            u32 k = (u32)rng->range_i(2, 3);
            for (u32 i = 0; i < k; i++) {
                if (i) plan->push(straight_seg(rng->range(35.0f, 80.0f), 0.0f, 0.0f));
                plan->push(arc_seg(rng->range(42.0f, 70.0f), deg_range(rng, 45.0f, 95.0f), false, true));
            }
            break;
        }
        case GP_SWEEPER:
            plan->push(arc_seg(rng->range(175.0f, 220.0f), deg_range(rng, 35.0f, 80.0f), true, true));
            break;
        default:
            plan->push(arc_seg(rng->range(45.0f, 140.0f), deg_range(rng, 40.0f, 110.0f), true, true));
            break;
    }
}

// Draws a plan whose turns add up to +360 degrees and whose length is near target. False if this
// draw does not work out (the caller draws again).
bool gp_plan(Rng* rng, f32 target, f32 width, Array<Seg>* plan) {
    plan->clear();
    f32 hairpin_r = rng->range(1.5f * width + 3.0f, 28.0f);
    u8 feats[16];
    u32 nf = 0;
    // Corners planned so far: turn 1 and the last corner, then each feature's.
    u32 corners = 2;
    bool hairpin_first = rng->chance(0.5f);
    if (!hairpin_first || rng->chance(0.3f)) {
        feats[nf++] = GP_HAIRPIN;
        corners++;
    }
    bool chicane = rng->chance(0.75f);
    if (chicane) {
        feats[nf++] = GP_CHICANE;
        corners += 2;
    }
    if (!chicane || rng->chance(0.6f)) {
        feats[nf++] = GP_COMPLEX;
        corners += 2;
    }
    u32 sweepers = rng->chance(0.5f) ? 2 : 1;
    for (u32 i = 0; i < sweepers; i++) feats[nf++] = GP_SWEEPER;
    corners += sweepers;
    // Medium corners fill up to 12-15 planned corners.
    u32 want = (u32)rng->range_i(12, 15);
    for (u32 i = 0; (i < 2 || corners < want) && nf < 16; i++) {
        feats[nf++] = GP_MEDIUM;
        corners++;
    }
    for (u32 i = nf; i > 1; i--) {
        u32 j = (u32)rng->range_i(0, (i32)i - 1);
        u8 t = feats[i - 1];
        feats[i - 1] = feats[j];
        feats[j] = t;
    }

    plan->push(straight_seg(rng->range(820.0f, 1100.0f), 780.0f, 1300.0f));  // main straight
    if (hairpin_first) {
        plan->push(arc_seg(hairpin_r, deg_range(rng, 150.0f, 175.0f), false, false));
    } else {
        plan->push(arc_seg(rng->range(40.0f, 70.0f), deg_range(rng, 70.0f, 115.0f), true, false));
    }
    u32 back = (u32)rng->range_i(0, (i32)nf - 1);
    for (u32 i = 0; i < nf; i++) {
        f32 len = i == back ? rng->range(350.0f, 650.0f) : rng->range(60.0f, 300.0f);
        plan->push(straight_seg(len, 40.0f, 900.0f));
        gp_feature(rng, feats[i], hairpin_r, plan);
    }
    plan->push(straight_seg(rng->range(60.0f, 300.0f), 40.0f, 900.0f));
    // Last corner, onto the main straight.
    plan->push(arc_seg(rng->range(60.0f, 150.0f), deg_range(rng, 60.0f, 120.0f), true, false));

    // Turn some corners right (in random order) while the left-handers still add up to about a lap,
    // then scale the flexible left-handers so the sum is exactly one lap.
    f32 sum = 0.0f;
    Array<u32> order;
    for (u32 i = 0; i < plan->count; i++) {
        const Seg& s = (*plan)[i];
        sum += s.angle;
        if (s.flip) order.push(i);
    }
    for (u32 i = order.count; i > 1; i--) {
        u32 j = (u32)rng->range_i(0, (i32)i - 1);
        u32 t = order[i - 1];
        order[i - 1] = order[j];
        order[j] = t;
    }
    for (u32 idx : order) {
        f32 a = (*plan)[idx].angle;
        if (sum - 2.0f * a >= 0.9f * TAU) {
            (*plan)[idx].angle = -a;
            sum -= 2.0f * a;
        }
    }
    f32 flex = 0.0f;
    for (const Seg& s : *plan) {
        if (s.flex && s.angle > 0.0f) flex += s.angle;
    }
    if (!(flex > 0.0f)) return false;
    f32 k = 1.0f + (TAU - sum) / flex;
    if (k < 0.6f || k > 1.6f) return false;
    for (Seg& s : *plan) {
        if (!(s.flex && s.angle > 0.0f)) continue;
        s.angle *= k;
        if (s.angle > 150.0f * DEG_TO_RAD) return false;
    }

    // Stretch the ordinary straights so the lap comes out near the target length.
    f32 fixed = 0.0f, free = 0.0f;
    for (u32 i = 0; i < plan->count; i++) {
        const Seg& s = (*plan)[i];
        if (s.radius > 0.0f) fixed += s.radius * fabsf(s.angle);
        else if (i == 0 || s.min_len == 0.0f) fixed += s.length;
        else free += s.length;
    }
    f32 f = (target - fixed) / free;
    if (!(f > 0.4f && f < 2.5f)) return false;
    for (u32 i = 1; i < plan->count; i++) {
        Seg& s = (*plan)[i];
        if (s.radius == 0.0f && s.min_len > 0.0f) s.length = Clamp(s.length * f, s.min_len, s.max_len);
    }
    return true;
}

// Drives the plan from the origin heading east.
void run_plan(const Array<Seg>& plan, Pen* p) {
    for (const Seg& s : plan) {
        if (s.radius > 0.0f) pen_arc(p, s.radius, s.angle);
        else pen_straight(p, s.length);
    }
}

// Closes the loop by changing the adjustable straights: spread over all of them (least squares,
// weighted by length) when that keeps every one in its range, else the two that close it with the
// smallest change.
bool close_plan(Array<Seg>* plan) {
    Pen p;
    pen_start(&p, nullptr, Vec2(0, 0), 0.0f);
    run_plan(*plan, &p);
    Vec2 need = -p.pos;  // what the straights must add up to

    // Direction of every adjustable straight.
    Array<u32> idx;
    Array<Vec2> dir;
    f32 heading = 0.0f;
    for (u32 i = 0; i < plan->count; i++) {
        const Seg& s = (*plan)[i];
        if (s.radius > 0.0f) {
            heading += s.angle;
        } else if (s.min_len > 0.0f) {
            idx.push(i);
            dir.push(Vec2(cosf(heading), sinf(heading)));
        }
    }

    f32 m00 = 0.0f, m01 = 0.0f, m11 = 0.0f;
    for (u32 k = 0; k < idx.count; k++) {
        f32 w = (*plan)[idx[k]].length;
        m00 += w * dir[k].x * dir[k].x;
        m01 += w * dir[k].x * dir[k].y;
        m11 += w * dir[k].y * dir[k].y;
    }
    f32 det = m00 * m11 - m01 * m01;
    if (det > 1e-3f * (m00 + m11) * (m00 + m11)) {
        Vec2 lam((m11 * need.x - m01 * need.y) / det, (m00 * need.y - m01 * need.x) / det);
        bool ok = true;
        for (u32 k = 0; k < idx.count; k++) {
            const Seg& s = (*plan)[idx[k]];
            f32 len = s.length + s.length * dot(dir[k], lam);
            if (len < s.min_len || len > s.max_len) ok = false;
        }
        if (ok) {
            for (u32 k = 0; k < idx.count; k++) {
                Seg& s = (*plan)[idx[k]];
                s.length += s.length * dot(dir[k], lam);
            }
            return true;
        }
    }

    f32 best = 1e30f, best_a = 0.0f, best_b = 0.0f;
    u32 bi = 0, bj = 0;
    for (u32 i = 0; i < idx.count; i++) {
        for (u32 j = i + 1; j < idx.count; j++) {
            f32 d = cross(dir[i], dir[j]);
            if (fabsf(d) < 0.25f) continue;
            f32 a = cross(need, dir[j]) / d, b = cross(dir[i], need) / d;
            const Seg& si = (*plan)[idx[i]];
            const Seg& sj = (*plan)[idx[j]];
            if (si.length + a < si.min_len || si.length + a > si.max_len) continue;
            if (sj.length + b < sj.min_len || sj.length + b > sj.max_len) continue;
            if (fabsf(a) + fabsf(b) < best) {
                best = fabsf(a) + fabsf(b);
                best_a = a;
                best_b = b;
                bi = idx[i];
                bj = idx[j];
            }
        }
    }
    if (best >= 1e30f) return false;
    (*plan)[bi].length += best_a;
    (*plan)[bj].length += best_b;
    return true;
}

// Writes doc's control points and length (inside the style's range). False if no draw worked.
bool layout_grand_prix(Rng* rng, const Style& st, TrackDoc* doc) {
    f32 target = Clamp(doc->length_m, st.len_lo + 200.0f, st.len_hi - 200.0f);
    Array<Seg> plan;
    for (u32 draw = 0; draw < 16; draw++) {
        if (!gp_plan(rng, target, doc->width_m, &plan) || !close_plan(&plan)) continue;
        Pen p;
        pen_start(&p, &doc->ctrl, Vec2(0, 0), 0.0f);
        run_plan(plan, &p);
        // The last point lands on the first.
        if (distance(doc->ctrl.last(), doc->ctrl[0]) > 0.5f) continue;
        doc->ctrl.pop();
        f32 len = round_to(p.len, 10.0f);
        if (len < st.len_lo || len > st.len_hi) continue;
        if (!loop_clear(doc->ctrl, 2.5f * doc->width_m, 160.0f)) continue;
        doc->length_m = len;
        f32 angle = rng->range(0.0f, TAU);
        for (Vec2& v : doc->ctrl) v = rotate(v, angle);
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------------------------
// Closed styles

void layout_flowing(Rng* rng, Array<Vec2>* ctrl) {
    u32 n = (u32)rng->range_i(6, 9);
    Array<Polar> p;
    star_loop(rng, n, 0.35f, 0.12f, &p);
    polar_to_xy(p, rng->range(1.0f, 1.6f), rng->range(0.0f, TAU), ctrl);
}

void layout_technical(Rng* rng, Array<Vec2>* ctrl) {
    u32 n = (u32)rng->range_i(14, 22);
    Array<Polar> p;
    star_loop(rng, n, 0.20f, 0.10f, &p);
    zigzag(rng, &p, rng->range(0.10f, 0.20f));
    u32 j = (u32)rng->range_i(0, (i32)n - 1);
    pinch(&p, j, rng->range(0.55f, 0.70f), 0.25f);
    u32 k = (j + n / 2) % n;
    if (rng->chance(0.5f)) pinch(&p, k, rng->range(0.60f, 0.75f), 0.20f);
    polar_to_xy(p, rng->range(1.0f, 1.5f), rng->range(0.0f, TAU), ctrl);
}

void layout_kart(Rng* rng, Array<Vec2>* ctrl) {
    u32 n = (u32)rng->range_i(12, 18);
    Array<Polar> p;
    star_loop(rng, n, 0.25f, 0.12f, &p);
    zigzag(rng, &p, rng->range(0.10f, 0.20f));
    u32 j = (u32)rng->range_i(0, (i32)n - 1);
    pinch(&p, j, rng->range(0.45f, 0.60f), 0.35f);
    u32 k = (j + (u32)rng->range_i((i32)n / 3, (i32)(2 * n) / 3)) % n;
    if (far_apart(j, k, n, 3)) pinch(&p, k, rng->range(0.50f, 0.65f), 0.30f);
    polar_to_xy(p, rng->range(1.2f, 1.8f), rng->range(0.0f, TAU), ctrl);
}

// Oval: circles of radius r1 at (-d, 0) and r2 at (+d, 0) joined by their outer tangents. A dogleg
// bends the top straight outwards at its middle (a tri-oval).
void oval_points(f32 r1, f32 r2, f32 d, f32 dogleg, Array<Vec2>* ctrl) {
    Vec2 c1(-d, 0.0f), c2(d, 0.0f);
    f32 nx = (r1 - r2) / (2.0f * d);  // unit normal of the tangents: n . (c2 - c1) = r1 - r2
    f32 ny = sqrtf(Max(1.0f - nx * nx, 0.0f));
    f32 beta = atan2f(ny, nx);
    Vec2 up(nx, ny), low(nx, -ny);
    const u32 arc_pts = 4;  // inside each turn

    ctrl->clear();
    // Bottom straight, left to right.
    Vec2 a = c1 + low * r1, b = c2 + low * r2;
    ctrl->push(a);
    ctrl->push(lerp(a, b, 1.0f / 3.0f));
    ctrl->push(lerp(a, b, 2.0f / 3.0f));
    ctrl->push(b);
    // Right turn from -beta to +beta.
    for (u32 i = 1; i <= arc_pts; i++) {
        f32 t = -beta + 2.0f * beta * (f32)i / (f32)(arc_pts + 1);
        ctrl->push(c2 + Vec2(cosf(t), sinf(t)) * r2);
    }
    // Top straight, right to left, maybe with a dogleg.
    a = c2 + up * r2;
    b = c1 + up * r1;
    ctrl->push(a);
    if (dogleg > 0.0f) {
        Vec2 mid = lerp(a, b, 0.5f) + up * dogleg;
        ctrl->push(lerp(a, mid, 0.5f));
        ctrl->push(mid);
        ctrl->push(lerp(mid, b, 0.5f));
    } else {
        ctrl->push(lerp(a, b, 1.0f / 3.0f));
        ctrl->push(lerp(a, b, 2.0f / 3.0f));
    }
    ctrl->push(b);
    // Left turn from beta to 2 pi - beta.
    for (u32 i = 1; i <= arc_pts; i++) {
        f32 t = beta + (TAU - 2.0f * beta) * (f32)i / (f32)(arc_pts + 1);
        ctrl->push(c1 + Vec2(cosf(t), sinf(t)) * r1);
    }
}

void layout_oval(Rng* rng, Array<Vec2>* ctrl) {
    f32 r2 = rng->range(0.75f, 1.0f);
    f32 d = rng->range(1.2f, 2.4f);
    f32 dogleg = rng->chance(0.5f) ? rng->range(0.10f, 0.25f) : 0.0f;
    oval_points(1.0f, r2, d, dogleg, ctrl);
    f32 angle = rng->range(0.0f, TAU);
    for (Vec2& v : *ctrl) v = rotate(v, angle);
}

// ---------------------------------------------------------------------------------------------
// Street: the outline of a random blob of city blocks.

constexpr u32 STREET_MAX = 8;  // grid cells per side

struct BlockGrid {
    u32 w = 0, h = 0;
    u8 cell[STREET_MAX][STREET_MAX] = {};
    bool at(i32 x, i32 y) const { return x >= 0 && y >= 0 && x < (i32)w && y < (i32)h && cell[y][x]; }
};

// Fills holes (empty cells the outside cannot reach) so the outline is one loop.
void fill_holes(BlockGrid* g) {
    u8 outside[STREET_MAX][STREET_MAX] = {};
    bool grew = true;
    // Seed from the border, then spread until nothing changes (the grid is tiny).
    while (grew) {
        grew = false;
        for (i32 y = 0; y < (i32)g->h; y++) {
            for (i32 x = 0; x < (i32)g->w; x++) {
                if (g->cell[y][x] || outside[y][x]) continue;
                bool edge = x == 0 || y == 0 || x == (i32)g->w - 1 || y == (i32)g->h - 1;
                bool touch = (x > 0 && outside[y][x - 1]) || (y > 0 && outside[y - 1][x]) ||
                             (x + 1 < (i32)g->w && outside[y][x + 1]) || (y + 1 < (i32)g->h && outside[y + 1][x]);
                if (edge || touch) {
                    outside[y][x] = 1;
                    grew = true;
                }
            }
        }
    }
    for (u32 y = 0; y < g->h; y++) {
        for (u32 x = 0; x < g->w; x++) {
            if (!outside[y][x]) g->cell[y][x] = 1;
        }
    }
}

// Two blocks touching only at a corner would make the outline touch itself: fill one of the gaps.
// Returns true if something changed.
bool fix_diagonals(BlockGrid* g) {
    bool changed = false;
    for (i32 y = 0; y + 1 < (i32)g->h; y++) {
        for (i32 x = 0; x + 1 < (i32)g->w; x++) {
            bool a = g->at(x, y), b = g->at(x + 1, y), c = g->at(x, y + 1), d = g->at(x + 1, y + 1);
            if (a && d && !b && !c) {
                g->cell[y][x + 1] = 1;
                changed = true;
            } else if (b && c && !a && !d) {
                g->cell[y][x] = 1;
                changed = true;
            }
        }
    }
    return changed;
}

// Random connected blob: start from one cell and keep adding neighbours of cells already taken.
void grow_blocks(Rng* rng, BlockGrid* g) {
    g->w = (u32)rng->range_i(4, 6);
    g->h = (u32)rng->range_i(3, 5);
    u32 total = g->w * g->h;
    u32 want = (u32)((f32)total * rng->range(0.45f, 0.70f));
    g->cell[rng->range_i(0, (i32)g->h - 1)][rng->range_i(0, (i32)g->w - 1)] = 1;
    u32 have = 1;
    const i32 dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
    for (u32 tries = 0; have < want && tries < 2000; tries++) {
        i32 x = rng->range_i(0, (i32)g->w - 1), y = rng->range_i(0, (i32)g->h - 1);
        if (!g->cell[y][x]) continue;
        i32 k = rng->range_i(0, 3);
        i32 nx = x + dx[k], ny = y + dy[k];
        if (nx < 0 || ny < 0 || nx >= (i32)g->w || ny >= (i32)g->h || g->cell[ny][nx]) continue;
        g->cell[ny][nx] = 1;
        have++;
    }
    for (u32 pass = 0; pass < 8; pass++) {
        fill_holes(g);
        if (!fix_diagonals(g)) break;
    }
}

// Walks the outline anticlockwise (blocks on the left) and keeps only the corners. Column widths and
// row heights vary so the blocks are not all the same size. Returns false if the walk fails.
bool block_outline(Rng* rng, const BlockGrid& g, Array<Vec2>* ctrl) {
    const u32 vw = g.w + 1, vh = g.h + 1;
    u32 next[(STREET_MAX + 1) * (STREET_MAX + 1)];
    for (u32 i = 0; i < vw * vh; i++) next[i] = 0xFFFFFFFFu;
    auto vid = [&](u32 x, u32 y) { return y * vw + x; };
    u32 start = 0xFFFFFFFFu, edges = 0;
    for (u32 y = 0; y < g.h; y++) {
        for (u32 x = 0; x < g.w; x++) {
            if (!g.cell[y][x]) continue;
            i32 ix = (i32)x, iy = (i32)y;
            // Each side facing an empty cell is an outline edge, directed with the block on its left.
            auto edge = [&](u32 from, u32 to) {
                next[from] = to;
                edges++;
                if (start == 0xFFFFFFFFu) start = from;
            };
            if (!g.at(ix, iy - 1)) edge(vid(x, y), vid(x + 1, y));              // bottom side, going east
            if (!g.at(ix + 1, iy)) edge(vid(x + 1, y), vid(x + 1, y + 1));      // right side, going north
            if (!g.at(ix, iy + 1)) edge(vid(x + 1, y + 1), vid(x, y + 1));      // top side, going west
            if (!g.at(ix - 1, iy)) edge(vid(x, y + 1), vid(x, y));              // left side, going south
        }
    }
    if (start == 0xFFFFFFFFu) return false;

    f32 col[STREET_MAX + 1], row[STREET_MAX + 1];
    col[0] = row[0] = 0.0f;
    for (u32 i = 0; i < g.w; i++) col[i + 1] = col[i] + rng->range(0.7f, 1.3f);
    for (u32 i = 0; i < g.h; i++) row[i + 1] = row[i] + rng->range(0.7f, 1.3f);

    Array<u32> loop;
    u32 v = start;
    do {
        loop.push(v);
        v = next[v];
    } while (v != 0xFFFFFFFFu && v != start && loop.count <= edges);
    if (v != start) return false;

    // Keep the vertices where the direction changes.
    ctrl->clear();
    u32 n = loop.count;
    for (u32 i = 0; i < n; i++) {
        u32 p = loop[(i + n - 1) % n], c = loop[i], q = loop[(i + 1) % n];
        i32 d1x = (i32)(c % vw) - (i32)(p % vw), d1y = (i32)(c / vw) - (i32)(p / vw);
        i32 d2x = (i32)(q % vw) - (i32)(c % vw), d2y = (i32)(q / vw) - (i32)(c / vw);
        if (d1x == d2x && d1y == d2y) continue;
        ctrl->push(Vec2(col[c % vw], row[c / vw]));
    }
    return ctrl->count >= 4;
}

bool layout_street(Rng* rng, Array<Vec2>* ctrl) {
    BlockGrid g;
    grow_blocks(rng, &g);
    if (!block_outline(rng, g, ctrl)) return false;
    f32 angle = rng->range(0.0f, TAU);
    for (Vec2& v : *ctrl) v = rotate(v, angle);
    return true;
}

// ---------------------------------------------------------------------------------------------
// Rally: straights and corners in metres, heading roughly from A to B (at most RALLY_MAX_DEV off the
// stage's direction, except just after a hairpin), every piece keeping clear of the road before it.

constexpr f32 RALLY_MAX_DEV = 110.0f * DEG_TO_RAD;

// One ordinary corner: slow, medium, fast or a gentle kink. Far off the stage's direction it
// usually turns back. *dir is the direction of the last corner and becomes this one's.
bool rally_corner(Rng* rng, Pen* p, f32 base, f32* dir) {
    f32 dev = p->heading - base;
    f32 side;
    if (fabsf(dev) > 70.0f * DEG_TO_RAD) side = rng->chance(0.85f) ? -sign_of(dev) : sign_of(dev);
    else side = rng->chance(0.65f) ? -*dir : *dir;
    f32 r, a;
    f32 kind = rng->next_f32();
    if (kind < 0.25f) {
        r = rng->range(16.0f, 30.0f);
        a = deg_range(rng, 60.0f, 110.0f);
    } else if (kind < 0.65f) {
        r = rng->range(30.0f, 80.0f);
        a = deg_range(rng, 30.0f, 90.0f);
    } else if (kind < 0.9f) {
        r = rng->range(80.0f, 200.0f);
        a = deg_range(rng, 15.0f, 45.0f);
    } else {
        r = rng->range(260.0f, 400.0f);  // too gentle to count as a corner
        a = deg_range(rng, 8.0f, 20.0f);
    }
    // Turning further off than RALLY_MAX_DEV: turn the other way instead.
    f32 nd = dev + side * a;
    if (fabsf(nd) > RALLY_MAX_DEV && fabsf(nd) > fabsf(dev)) side = -side;
    *dir = side;
    return pen_arc(p, r, side * a);
}

// A hairpin, back towards the stage's direction when off it. The legs open up a little (145-170
// degrees) so the road leaving it moves away from the road coming in.
bool rally_hairpin(Rng* rng, Pen* p, f32 base, f32* dir) {
    f32 dev = p->heading - base;
    f32 side = fabsf(dev) > 20.0f * DEG_TO_RAD ? -sign_of(dev) : (rng->chance(0.5f) ? 1.0f : -1.0f);
    *dir = side;
    return pen_arc(p, rng->range(14.0f, 20.0f), side * deg_range(rng, 145.0f, 170.0f));
}

bool layout_rally(Rng* rng, f32 target, Array<Vec2>* ctrl) {
    f32 base = rng->range(0.0f, TAU);
    Pen p;
    pen_start(&p, ctrl, Vec2(0, 0), base);
    p.clear = 30.0f;
    p.skip = 120.0f;
    u32 hairpins = rng->chance(0.45f) ? (rng->chance(0.3f) ? 2u : 1u) : 0u;
    f32 next_hairpin = target * rng->range(0.15f, 0.55f);
    f32 dir = rng->chance(0.5f) ? 1.0f : -1.0f;
    if (!pen_straight(&p, rng->range(60.0f, 200.0f))) return false;
    // Spline and smoothing change the length a little; the build scales to the exact target.
    while (target - p.len > 150.0f) {
        if (ctrl->count > TRACK_MAX_CTRL - 16) return false;
        bool placed = false;
        for (u32 tries = 0; tries < 8 && !placed; tries++) {
            PenMark m = pen_mark(p);
            f32 d = dir;
            bool hairpin = hairpins && p.len >= next_hairpin;
            bool ok = hairpin ? rally_hairpin(rng, &p, base, &d) : rally_corner(rng, &p, base, &d);
            // A straight after it; the last one runs to the finish.
            f32 rest = target - p.len;
            f32 run = rng->range(60.0f, 380.0f);
            if (rest - run < 150.0f) run = rest;
            if (ok && run >= 1.0f) ok = pen_straight(&p, run);
            if (ok) {
                placed = true;
                dir = d;
                if (hairpin) {
                    hairpins--;
                    next_hairpin = p.len + rng->range(600.0f, 1500.0f);
                }
            } else {
                pen_restore(&p, m);
            }
        }
        if (!placed) return false;
    }
    if (target - p.len >= 1.0f && !pen_straight(&p, target - p.len)) return false;
    return ctrl->count >= 4;
}

// ---------------------------------------------------------------------------------------------
// Fallback shapes, used when every attempt failed. They are simple enough to always be valid.

// Rounded rectangle, aspect 1.6, starting in the middle of the bottom side.
void rounded_rect(Array<Vec2>* ctrl) {
    const f32 a = 1.6f, b = 1.0f, c = 0.35f;
    const Vec2 pts[] = {{0, -b}, {a - c, -b}, {a, -b + c}, {a, 0},  {a, b - c},   {a - c, b},
                        {0, b},  {-a + c, b}, {-a, b - c}, {-a, 0}, {-a, -b + c}, {-a + c, -b}};
    ctrl->clear();
    ctrl->push_many(pts, ARRAY_COUNT(pts));
}

// Gentle S-bends from west to east.
void s_curve(Array<Vec2>* ctrl) {
    ctrl->clear();
    for (u32 i = 0; i <= 12; i++) {
        f32 x = (f32)i;
        ctrl->push(Vec2(x, 1.2f * sinf(x * PI * 0.25f)));
    }
}

void fallback_layout(TrackGenerator g, TrackDoc* doc) {
    const Style& st = style_of(g);
    doc->kind = st.kind;
    doc->length_m = round_to((st.len_lo + st.len_hi) * 0.5f, 10.0f);
    doc->width_m = round_to((st.width_lo + st.width_hi) * 0.5f, 0.5f);
    doc->smoothing = round_to((st.smooth_lo + st.smooth_hi) * 0.5f, 0.01f);
    if (g == TrackGenerator::Oval) {
        oval_points(1.0f, 1.0f, 1.5f, 0.0f, &doc->ctrl);
        // Start in the middle of the bottom straight (points 1 and 2 are its thirds).
        Vec2 mid = lerp(doc->ctrl[1], doc->ctrl[2], 0.5f);
        doc->ctrl.insert(2, mid);
        while (!(doc->ctrl[0] == mid)) {
            Vec2 first = doc->ctrl[0];
            doc->ctrl.remove_ordered(0);
            doc->ctrl.push(first);
        }
    } else if (st.kind == TrackKind::Rally) {
        s_curve(&doc->ctrl);
    } else {
        rounded_rect(&doc->ctrl);
    }
}

// ---------------------------------------------------------------------------------------------
// Validity loop

// Valid, at the target length, no crossings or near overlaps, corners only as tight as the style
// allows.
bool shape_ok(const TrackShape& sh, const TrackDoc& doc, const Style& st) {
    if (!sh.valid || doc.ctrl.count > TRACK_MAX_CTRL) return false;
    if (!(fabsf(sh.length - doc.length_m) < 0.01f * doc.length_m)) return false;
    for (const TrackIssue& is : sh.issues) {
        if (is.type == TrackIssueType::Crossing || is.type == TrackIssueType::NearOverlap) return false;
        if (is.type == TrackIssueType::TightCorner && !st.tight_ok) return false;
    }
    f32 floor_r = 0.8f * min_corner_radius(doc.kind, doc.width_m);
    for (const Corner& c : sh.corners) {
        if (c.min_radius < floor_r) return false;
    }
    return true;
}

// Index of the middle of the longest run of points with |curvature| below limit (wrapping round the
// loop). False if there is no such point.
bool straight_middle(const TrackShape& sh, f32 limit, u32* mid) {
    u32 n = sh.pts.count;
    u32 start = n;
    for (u32 i = 0; i < n && start == n; i++) {
        if (fabsf(sh.curv[i]) >= limit) start = i;
    }
    if (start == n) {
        *mid = 0;
        return n > 0;
    }
    // Scan from just after a curved point so a run across index 0 is seen whole.
    u32 best = 0, best_first = 0, run = 0, first = 0;
    for (u32 k = 1; k <= n; k++) {
        u32 i = (start + k) % n;
        if (fabsf(sh.curv[i]) < limit) {
            if (run == 0) first = i;
            run++;
            if (run > best) {
                best = run;
                best_first = first;
            }
        } else {
            run = 0;
        }
    }
    if (best == 0) return false;
    *mid = (best_first + best / 2) % n;
    return true;
}

// Makes the control point closest to the middle of the longest straight ctrl[0], inserting one on
// the spline there when no control point is close.
void place_start(const TrackShape& sh, TrackDoc* doc) {
    u32 mid = 0;
    f32 limit = 1.0f / 400.0f;
    for (u32 k = 0; k < 10 && !straight_middle(sh, limit, &mid); k++) limit *= 2.0f;
    if (!(sh.scale > 0.0f)) return;
    Vec2 target = sh.pivot + (sh.pts[mid] - sh.pivot) / sh.scale;

    // The spline through the control points alone; sample k lies in span k / PER.
    const u32 PER = 16;
    u32 n = doc->ctrl.count;
    Array<Vec2> raw;
    catmull_rom(doc->ctrl.data, n, true, PER, &raw);
    u32 best = 0;
    f32 best_d2 = length_sq(raw[0] - target);
    for (u32 k = 1; k < raw.count; k++) {
        f32 d2 = length_sq(raw[k] - target);
        if (d2 < best_d2) {
            best_d2 = d2;
            best = k;
        }
    }
    u32 span = best / PER, frac = best % PER;
    u32 first;
    if (frac <= 2) {
        first = span;
    } else if (frac >= PER - 2) {
        first = (span + 1) % n;
    } else {
        doc->ctrl.insert(span + 1, raw[best]);
        n++;
        first = span + 1;
    }
    // Rotate so `first` becomes index 0.
    Array<Vec2> rot;
    rot.reserve(n);
    for (u32 i = 0; i < n; i++) rot.push(doc->ctrl[(first + i) % n]);
    doc->ctrl.copy_from(rot);
}

// Checks a layout, puts the start on a straight and normalizes it to metres.
bool finish_layout(const Style& st, TrackDoc* doc) {
    TrackShape sh;
    if (!track_build(*doc, &sh) || !shape_ok(sh, *doc, st)) return false;
    if (track_closed(*doc)) place_start(sh, doc);
    if (!track_normalize(doc)) return false;
    return track_build(*doc, &sh) && shape_ok(sh, *doc, st);
}

// One attempt: a layout drawn from rng with the style's settings. False if the drawing failed.
bool make_layout(TrackGenerator g, Rng* rng, TrackDoc* doc) {
    const Style& st = style_of(g);
    pick_scalars(st, rng, doc);
    switch (g) {
        case TrackGenerator::GrandPrix:
            if (!layout_grand_prix(rng, st, doc)) return false;
            break;
        case TrackGenerator::Flowing: layout_flowing(rng, &doc->ctrl); break;
        case TrackGenerator::Technical: layout_technical(rng, &doc->ctrl); break;
        case TrackGenerator::Street:
            if (!layout_street(rng, &doc->ctrl)) return false;
            break;
        case TrackGenerator::Oval: layout_oval(rng, &doc->ctrl); break;
        case TrackGenerator::Kart: layout_kart(rng, &doc->ctrl); break;
        default:
            if (!layout_rally(rng, doc->length_m, &doc->ctrl)) return false;
            break;
    }
    // Loops run either way round.
    if (track_closed(*doc) && rng->chance(0.5f)) track_reverse(doc);
    return true;
}

// The generator proper. Returns the number of attempts used, or 0 when the fallback shape was used.
u32 generate(TrackGenerator g, u32 seed, TrackDoc* doc) {
    if ((u32)g >= (u32)TrackGenerator::Count) g = TrackGenerator::GrandPrix;
    const Style& st = style_of(g);
    u64 base = hash_combine(hash_combine(0x6472617769747261ull, (u64)g + 1), seed);
    u32 used = 0;
    for (u32 attempt = 0; attempt < MAX_ATTEMPTS && !used; attempt++) {
        Rng rng(hash_combine(base, attempt), (u64)g * 2 + 1);
        if (make_layout(g, &rng, doc) && finish_layout(st, doc)) used = attempt + 1;
    }
    if (!used) {
        fallback_layout(g, doc);
        finish_layout(st, doc);
    }
    doc->generator = (u8)((u32)g + 1);
    doc->seed = seed;
    return used;
}

}  // namespace

// Test hooks (not in the header).
// The fallback shape of a style, normalized like a generated one. Returns whether it passes the same
// checks as generated layouts.
bool track_generate_fallback(TrackGenerator g, u32 seed, TrackDoc* doc) {
    fallback_layout(g, doc);
    doc->generator = (u8)((u32)g + 1);
    doc->seed = seed;
    return finish_layout(style_of(g), doc);
}

// track_generate that also says how many attempts it needed (0 = fallback).
u32 track_generate_counted(TrackGenerator g, u32 seed, TrackDoc* doc) { return generate(g, seed, doc); }

const char* generator_name(TrackGenerator g) { return style_of(g).name; }

const char* generator_description(TrackGenerator g) { return style_of(g).description; }

void track_generate(TrackGenerator g, u32 seed, TrackDoc* doc) { generate(g, seed, doc); }
