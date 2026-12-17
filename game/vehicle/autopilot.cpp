// Autopilot. See autopilot.h.
#include "autopilot.h"

#include "../../engine/math/spline.h"

namespace {

constexpr u32 SEARCH_WINDOW = 40;      // segments searched either side of the last nearest one
constexpr u32 CURV_SMOOTH = 4;         // curvature box filter half-width, points
constexpr f32 BRAKE_MARGIN = 0.75f;    // share of the car's braking the plan counts on
constexpr f32 LOOK_BASE = 4.0f;        // pure-pursuit look-ahead: base (m) + time (s) * speed
constexpr f32 LOOK_TIME = 0.30f;
constexpr f32 LOOK_MAX = 45.0f;
constexpr f32 YAW_FEEDBACK = 0.05f;    // extra road-wheel angle (rad) per rad/s of yaw-rate error

u32 segment_count(const Autopilot& ap) { return ap.closed ? ap.pts.count : ap.pts.count - 1; }
u32 next_point(const Autopilot& ap, u32 i) { return i + 1 < ap.pts.count ? i + 1 : (ap.closed ? 0 : i); }

f32 wrap_dist(const Autopilot& ap, f32 d) {
    if (!ap.closed || ap.length <= 0) return Clamp(d, 0.0f, ap.length);
    d = fmodf(d, ap.length);
    if (d < 0) d += ap.length;
    return d;
}

// Segment containing distance d (already wrapped / clamped).
u32 segment_at(const Autopilot& ap, f32 d) {
    u32 lo = 0, hi = segment_count(ap) - 1;
    while (lo < hi) {
        u32 mid = (lo + hi + 1) / 2;
        if (ap.cum[mid] <= d) lo = mid;
        else hi = mid - 1;
    }
    return lo;
}

f32 segment_t(const Autopilot& ap, u32 seg, f32 d) {
    f32 len = ap.cum[seg + 1] - ap.cum[seg];
    return len > 1e-6f ? saturate((d - ap.cum[seg]) / len) : 0.0f;
}

f32 plan_at(const Autopilot& ap, f32 d) {
    d = wrap_dist(ap, d);
    u32 seg = segment_at(ap, d);
    return lerpf(ap.plan[seg], ap.plan[next_point(ap, seg)], segment_t(ap, seg, d));
}

// Projection of q on segment seg: parameter t and squared distance.
void project(const Autopilot& ap, u32 seg, Vec2 q, f32* t, f32* dist_sq) {
    Vec2 a = ap.pts[seg], b = ap.pts[next_point(ap, seg)];
    Vec2 ab = b - a;
    f32 l2 = length_sq(ab);
    *t = l2 > 1e-12f ? saturate(dot(q - a, ab) / l2) : 0.0f;
    *dist_sq = length_sq(q - (a + ab * *t));
}

}  // namespace

void autopilot_sample(const Autopilot& ap, f32 d, Vec2* pos, Vec2* dir) {
    if (ap.pts.count < 2) {
        *pos = ap.pts.count ? ap.pts[0] : Vec2(0, 0);
        *dir = Vec2(0, 1);
        return;
    }
    d = wrap_dist(ap, d);
    u32 seg = segment_at(ap, d);
    Vec2 a = ap.pts[seg], b = ap.pts[next_point(ap, seg)];
    *pos = lerp(a, b, segment_t(ap, seg, d));
    Vec2 dd = normalize(b - a);
    *dir = length_sq(dd) > 0.5f ? dd : Vec2(0, 1);
}

void autopilot_init(Autopilot* ap, const Vec2* centerline, u32 count, bool closed, f32 width, CarClass c) {
    ap->pts.clear();
    for (u32 i = 0; i < count; i++) {
        Vec2 p = centerline[i];
        if (!isfinite(p.x) || !isfinite(p.y)) continue;
        if (ap->pts.count && distance(ap->pts.last(), p) < 1e-3f) continue;
        ap->pts.push(p);
    }
    if (closed && ap->pts.count > 1 && distance(ap->pts.last(), ap->pts[0]) < 1e-3f) ap->pts.pop();
    if (ap->pts.count < 2) {
        // Degenerate: a short line straight ahead so the rest of the code always has two points.
        Vec2 p = ap->pts.count ? ap->pts[0] : Vec2(0, 0);
        ap->pts.clear();
        ap->pts.push(p);
        ap->pts.push(p + Vec2(0, 10));
        closed = false;
    }
    if (closed && ap->pts.count < 3) closed = false;
    ap->closed = closed;
    ap->width = width;
    ap->car = c;
    u32 n = ap->pts.count;
    ap->cum.resize(closed ? n + 1 : n);
    ap->cum[0] = 0;
    for (u32 i = 1; i < ap->cum.count; i++) ap->cum[i] = ap->cum[i - 1] + distance(ap->pts[i - 1], ap->pts[i % n]);
    ap->length = ap->cum.last();

    Array<f32> raw;
    polyline_curvature(ap->pts.data, n, closed, &raw);
    ap->curv.resize(n);
    for (u32 i = 0; i < n; i++) {
        f32 sum = 0;
        u32 cnt = 0;
        for (i32 k = -(i32)CURV_SMOOTH; k <= (i32)CURV_SMOOTH; k++) {
            i32 j = (i32)i + k;
            if (closed) j = (j % (i32)n + (i32)n) % (i32)n;
            else if (j < 0 || j >= (i32)n) continue;
            sum += fabsf(raw[(u32)j]);
            cnt++;
        }
        ap->curv[i] = cnt ? sum / (f32)cnt : 0.0f;
    }
    ap->bank_help.clear();  // a new line: the caller sets it again (then re-plans)
    ap->started = false;
    ap->nearest = 0;
    ap->s = ap->travelled = ap->offset = ap->target_speed = 0;
    autopilot_plan(ap);
}

void autopilot_plan(Autopilot* ap) {
    u32 n = ap->pts.count;
    ap->plan.resize(n);
    f32 pace = Clamp(ap->pace, 0.1f, 1.0f);
    f32 vtop = car_top_speed(ap->car, ap->handling);
    for (u32 i = 0; i < n; i++) {
        f32 k = ap->curv[i];
        f32 v = vtop;
        if (k > 1e-6f) {
            // v = sqrt(a(v) / k) with a(v) growing with downforce: iterate down from the top speed. A
            // banked corner adds the handling's banking bonus.
            f32 bank = ap->bank_help.count == n ? car_bank_lateral_bonus(ap->handling, ap->bank_help[i]) : 0.0f;
            for (u32 it = 0; it < 12; it++)
                v = Min(vtop, sqrtf(Max(car_max_lateral_accel(ap->car, ap->handling, v) + bank, 1.0f) * pace / k));
        }
        ap->plan[i] = v;
    }
    if (!ap->closed) ap->plan[n - 1] = 0;  // stop at the end of a stage
    u32 passes = ap->closed ? 2 : 1;
    for (u32 pass = 0; pass < passes; pass++) {
        for (u32 k = segment_count(*ap); k-- > 0;) {
            u32 nx = next_point(*ap, k);
            f32 ds = ap->cum[k + 1] - ap->cum[k];
            f32 vn = ap->plan[nx];
            f32 dec = car_max_brake_decel(ap->car, ap->handling, vn) * BRAKE_MARGIN * pace;
            ap->plan[k] = Min(ap->plan[k], sqrtf(vn * vn + 2.0f * dec * ds));
        }
    }
}

CarInput autopilot_drive(Autopilot* ap, const CarState& s) {
    CarInput in;
    const CarParams& p = car_params(ap->car);
    Vec3 f3 = car_forward(s), r3 = car_right(s);
    Vec2 fwd = normalize(Vec2(f3.x, f3.z));
    Vec2 right = normalize(Vec2(r3.x, r3.z));
    if (length_sq(fwd) < 0.5f) fwd = Vec2(0, 1), right = Vec2(-1, 0);
    Vec2 pos(s.pos.x, s.pos.z);
    f32 v = dot(s.vel, f3);

    // 1. Progress along the line.
    u32 nseg = segment_count(*ap);
    u32 best = 0;
    f32 best_t = 0, best_d2 = 0;
    if (!ap->started) {
        best = polyline_nearest(ap->pts.data, ap->pts.count, ap->closed, pos, &best_t, &best_d2);
        if (best >= nseg) best = nseg - 1;
    } else {
        best_d2 = -1;
        for (i32 k = -(i32)SEARCH_WINDOW; k <= (i32)SEARCH_WINDOW; k++) {
            i32 j = (i32)ap->nearest + k;
            if (ap->closed) j = (j % (i32)nseg + (i32)nseg) % (i32)nseg;
            else if (j < 0 || j >= (i32)nseg) continue;
            f32 t, d2;
            project(*ap, (u32)j, pos, &t, &d2);
            if (best_d2 < 0 || d2 < best_d2) best = (u32)j, best_t = t, best_d2 = d2;
        }
    }
    f32 s_new = ap->cum[best] + best_t * (ap->cum[best + 1] - ap->cum[best]);
    if (ap->started) {
        f32 ds = s_new - ap->s;
        if (ap->closed) {
            if (ds > ap->length * 0.5f) ds -= ap->length;
            if (ds < -ap->length * 0.5f) ds += ap->length;
        }
        ap->travelled += ds;
    } else {
        ap->travelled = s_new;
        ap->started = true;
    }
    ap->nearest = best;
    ap->s = s_new;
    Vec2 a = ap->pts[best], b = ap->pts[next_point(*ap, best)];
    Vec2 dir = normalize(b - a);
    Vec2 proj = lerp(a, b, best_t);
    ap->offset = dot(pos - proj, perp(dir));  // perp(dir) is the right of travel in world XZ

    // 2. Steering: pure pursuit from the rear axle.
    f32 rear_dist = p.wheelbase * p.weight_front;
    Vec2 rear = pos - fwd * rear_dist;
    f32 look = Clamp(LOOK_BASE + LOOK_TIME * fabsf(v), Max(LOOK_BASE, 2.5f * p.wheelbase), LOOK_MAX);
    Vec2 target, tdir;
    autopilot_sample(*ap, ap->s + look, &target, &tdir);
    Vec2 d = target - rear;
    f32 x_r = dot(d, right);
    f32 l2 = Max(length_sq(d), 1.0f);
    f32 kappa = 2.0f * x_r / l2;  // right positive
    f32 delta = atanf(p.wheelbase * kappa);
    f32 r_now = -dot(s.ang_vel, car_up(s));
    delta += YAW_FEEDBACK * (v * kappa - r_now);
    in.steer = car_steer_for_angle(s, ap->car, ap->handling, ap->assists, delta);

    // 3. Speed: the lowest planned speed over the next half second.
    f32 vt = plan_at(*ap, ap->s);
    f32 span = Max(fabsf(v) * 0.5f, 2.0f);
    for (u32 k = 1; k <= 4; k++) vt = Min(vt, plan_at(*ap, ap->s + span * (f32)k * 0.25f));
    if (!ap->closed && ap->s >= ap->length - 1.0f) vt = 0;
    ap->target_speed = vt;
    f32 err = vt - v;
    in.throttle = saturate(0.5f + 0.5f * err);
    in.brake = err < -1.0f ? saturate(-(err + 1.0f) * 0.4f) : 0.0f;
    if (in.brake > 0) in.throttle = 0;
    if (vt <= 0.01f && fabsf(v) < 1.0f) in.throttle = 0, in.brake = 0;  // parked at the end: no reverse

    // 4. Gears (the car shifts itself with auto gears).
    if (!ap->assists.auto_gears) {
        if (s.gear < 1) {
            in.shift = 1;
        } else if (s.gear < (i32)p.gear_count && s.rpm >= p.upshift_rpm) {
            in.shift = 1;
        } else if (s.gear > 1 && s.rpm * p.gear_ratio[s.gear - 2] / p.gear_ratio[s.gear - 1] <= p.downshift_rpm) {
            in.shift = -1;
        }
    }
    return in;
}
