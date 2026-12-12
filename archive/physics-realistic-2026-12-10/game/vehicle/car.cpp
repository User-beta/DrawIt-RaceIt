// Vehicle simulation. See car.h for the contract and docs/research/F1-25-DRIVING.md sections 3 and 4
// for where the model and its starting values come from.
//
// Per substep: suspension raycasts (loads) -> aero -> drivetrain torque -> per-wheel slips, wheel spin
// (implicit against the tyre) and diff -> slip limits (no-lock / ABS, traction help) -> tyre forces ->
// stability helpers -> integrate the body -> walls and body-ground contact.
#include "car.h"

namespace {

// ---------------------------------------------------------------------------------------------
// Constants

constexpr f32 GRAVITY = 9.81f;
constexpr f32 AIR_DENSITY = 1.225f;
constexpr f32 SLIP_V_MIN = 3.0f;       // m/s: slip denominators never go below this (no 0/0 at rest)
constexpr f32 RELAX_LENGTH = 0.4f;     // m: tyre relaxation length for the slip angle
constexpr f32 RELAX_V_MIN = 10.0f;     // m/s: slower than this the slip angle follows quickly (no wobble)
constexpr f32 MAX_SPEED = 160.0f;      // m/s: safety clamps against blow-ups
constexpr f32 MAX_SPIN = 40.0f;        // rad/s of the body
constexpr f32 MAX_WHEEL_SPIN = 700.0f; // rad/s
constexpr f32 RPM_PER_RADS = 60.0f / TAU;
constexpr f32 WALL_RESTITUTION = 0.25f;
constexpr f32 WALL_FRICTION = 0.35f;
constexpr f32 BODY_RESTITUTION = 0.1f;
constexpr f32 BODY_FRICTION = 0.6f;
constexpr f32 PLANK_FRICTION = 0.3f;   // floor drag x the bump-stop load while the plank touches
constexpr f32 PLANK_GRIP_LOSS = 0.9f;  // axle grip while the plank touches
constexpr f32 STEER_SLIP_TARGET = 1.25f;  // steering help aims the front tyres at this x the peak slip
constexpr u32 AUTO_SHIFT_COOLDOWN = 30;   // ticks between automatic shifts
constexpr u32 AUTO_REVERSE_TICKS = 30;    // ticks stopped with the brake held before reverse

// ---------------------------------------------------------------------------------------------
// Car classes (all values are our own starting values). Wheel positions, sizes and the body box
// match the car models in car_mesh.cpp (car_mesh_dims), so the wheels are drawn where they act.

constexpr f32 DEG = DEG_TO_RAD;

constexpr CarParams make_formula() {
    CarParams p = {};
    p.name = "Formula";
    p.mass = 810;  // 800 kg + 10 kg fuel
    p.inertia_pitch = 650;
    p.inertia_yaw = 500;
    p.inertia_roll = 150;
    p.cog_height = 0.30f;
    p.force_height = 0.08f;
    p.wheelbase = 3.6f;
    p.weight_front = 0.455f;
    p.track_front = 1.60f;
    p.track_rear = 1.60f;
    p.wheel_radius_front = p.wheel_radius_rear = 0.36f;
    p.wheel_width_front = 0.30f;
    p.wheel_width_rear = 0.40f;
    p.wheel_inertia_front = 1.0f;
    p.wheel_inertia_rear = 1.3f;
    p.body_length = 5.6f;
    p.body_width = 2.0f;
    p.body_height = 1.00f;
    p.body_floor = 0.03f;
    p.spring_front = 200000;
    p.spring_rear = 160000;
    p.damping_ratio = 0.5f;
    p.droop = 0.04f;
    p.bump_gap_front = 0.012f;
    p.bump_gap_rear = 0.020f;
    p.bump_rate = 1500000;
    p.plank_front = 0.025f;
    p.plank_rear = 0.060f;
    p.rolling_resistance = 0.015f;
    p.cla = 7.0f;  // medium trim
    p.cda = 1.30f;
    p.aero_balance_low = 0.44f;
    p.aero_balance_high = 0.41f;
    p.standard_downforce = 0.65f;
    const f32 rpm[6] = {4000, 6000, 8000, 9500, 10500, 12000};
    const f32 kw[6] = {200, 330, 480, 610, 680, 680};
    for (u32 i = 0; i < 6; i++) p.power_rpm[i] = rpm[i], p.power_kw[i] = kw[i];
    p.idle_rpm = 4000;
    p.launch_rpm = 7000;
    p.limiter_rpm = 12500;
    p.engine_inertia = 0.04f;
    p.engine_brake = 150;
    p.driveline_eff = 0.92f;
    p.gear_count = 8;
    const f32 gears[8] = {15.0f, 11.6f, 9.6f, 8.2f, 7.1f, 6.2f, 5.4f, 4.75f};
    for (u32 i = 0; i < 8; i++) p.gear_ratio[i] = gears[i];
    p.reverse_ratio = 15.0f;
    p.upshift_rpm = 11800;
    p.downshift_rpm = 11000;
    p.shift_ticks = 1;
    p.drive = Drive::Rear;
    p.front_torque = 0;
    p.diff_lock_power = 0.6f;
    p.diff_lock_coast = 0.4f;
    p.brake_force = 32000;
    p.brake_front = 0.57f;
    p.brake_ramp = 0.15f;
    p.handbrake_torque = 1500;
    p.max_lock = 20 * DEG;
    p.high_speed_lock = 4 * DEG;
    p.high_speed_kmh = 300;
    p.steer_rate = 3.0f;
    p.tyre_standard = {1.60f, 1.60f, 2000, 0, 1.60f, 7 * DEG, 0.12f, 1.9f, 0.95f, 1.06f};
    p.tyre_beta = {1.80f, 1.75f, 2000, 0.0000875f, 1.10f, 5 * DEG, 0.10f, 1.9f, 0.88f, 1.0f};
    p.loose_surface = 1.0f;
    p.top_speed_kmh = 330;
    return p;
}

constexpr CarParams make_kart() {
    CarParams p = {};
    p.name = "Kart";
    p.mass = 165;  // with driver
    p.inertia_pitch = 25;
    p.inertia_yaw = 30;
    p.inertia_roll = 12;
    p.cog_height = 0.25f;
    p.force_height = 0.06f;
    p.wheelbase = 1.05f;
    p.weight_front = 0.42f;
    p.track_front = 1.05f;
    p.track_rear = 1.20f;
    p.wheel_radius_front = 0.14f;
    p.wheel_radius_rear = 0.14f;
    p.wheel_width_front = 0.13f;
    p.wheel_width_rear = 0.19f;
    p.wheel_inertia_front = 0.05f;
    p.wheel_inertia_rear = 0.08f;
    p.body_length = 1.90f;
    p.body_width = 1.39f;
    p.body_height = 0.65f;
    p.body_floor = 0.03f;
    p.spring_front = 45000;
    p.spring_rear = 50000;
    p.damping_ratio = 0.4f;
    p.droop = 0.02f;
    p.bump_gap_front = p.bump_gap_rear = 0.015f;
    p.bump_rate = 400000;
    p.rolling_resistance = 0.02f;
    p.cla = 0;
    p.cda = 0.55f;
    p.aero_balance_low = p.aero_balance_high = 0.45f;
    p.standard_downforce = 1;
    const f32 rpm[6] = {3000, 6000, 9000, 11000, 13000, 14500};
    const f32 kw[6] = {4, 10, 17, 22, 24, 22};
    for (u32 i = 0; i < 6; i++) p.power_rpm[i] = rpm[i], p.power_kw[i] = kw[i];
    p.idle_rpm = 3000;
    p.launch_rpm = 6500;  // centrifugal clutch
    p.limiter_rpm = 14500;
    p.engine_inertia = 0.003f;
    p.engine_brake = 3;
    p.driveline_eff = 0.9f;
    p.gear_count = 1;
    p.gear_ratio[0] = 6.39f;  // about 118 km/h at the limiter
    p.reverse_ratio = 8.0f;   // real karts have none; ours can back away from a wall
    p.upshift_rpm = p.limiter_rpm;
    p.downshift_rpm = 0;
    p.shift_ticks = 0;
    p.drive = Drive::Rear;
    // A real kart has a solid rear axle and lifts the inside rear wheel through its steering geometry.
    // We do not model the lift, so a partly locked axle stands in for it (a solid one pushes wide).
    p.diff_lock_power = p.diff_lock_coast = 0.1f;
    p.brake_force = 2400;
    p.brake_front = 0.2f;
    p.brake_ramp = 0.1f;
    p.handbrake_torque = 150;
    p.max_lock = 25 * DEG;
    p.high_speed_lock = 8 * DEG;
    p.high_speed_kmh = 130;
    p.steer_rate = 4.0f;
    p.tyre_standard = {1.50f, 1.50f, 400, 0, 1.50f, 7 * DEG, 0.12f, 1.9f, 0.95f, 1.05f};
    p.tyre_beta = {1.45f, 1.40f, 400, 0.0003f, 1.0f, 6 * DEG, 0.11f, 1.9f, 0.88f, 1.0f};
    p.loose_surface = 1.0f;
    p.top_speed_kmh = 118;
    return p;
}

constexpr CarParams make_rally() {
    CarParams p = {};
    p.name = "Rally";
    p.mass = 1250;
    p.inertia_pitch = 1800;
    p.inertia_yaw = 2000;
    p.inertia_roll = 500;
    p.cog_height = 0.50f;
    p.force_height = 0.15f;
    p.wheelbase = 2.50f;
    p.weight_front = 0.58f;
    p.track_front = p.track_rear = 1.56f;
    p.wheel_radius_front = p.wheel_radius_rear = 0.32f;
    p.wheel_width_front = p.wheel_width_rear = 0.22f;
    p.wheel_inertia_front = p.wheel_inertia_rear = 1.2f;
    p.body_length = 4.1f;
    p.body_width = 1.85f;
    p.body_height = 1.49f;
    p.body_floor = 0.20f;
    p.spring_front = 38000;
    p.spring_rear = 34000;
    p.damping_ratio = 0.55f;
    p.droop = 0.10f;
    p.bump_gap_front = p.bump_gap_rear = 0.09f;
    p.bump_rate = 300000;
    p.rolling_resistance = 0.015f;
    p.cla = 0.3f;
    p.cda = 0.75f;
    p.aero_balance_low = p.aero_balance_high = 0.45f;
    p.standard_downforce = 1;
    const f32 rpm[6] = {1500, 3000, 4500, 5500, 6500, 7500};
    const f32 kw[6] = {40, 110, 175, 215, 220, 190};
    for (u32 i = 0; i < 6; i++) p.power_rpm[i] = rpm[i], p.power_kw[i] = kw[i];
    p.idle_rpm = 1000;
    p.launch_rpm = 4500;
    p.limiter_rpm = 7600;
    p.engine_inertia = 0.15f;
    p.engine_brake = 60;
    p.driveline_eff = 0.88f;
    p.gear_count = 6;
    const f32 gears[6] = {15.1f, 10.6f, 8.0f, 6.4f, 5.3f, 4.5f};
    for (u32 i = 0; i < 6; i++) p.gear_ratio[i] = gears[i];
    p.reverse_ratio = 14.0f;
    p.upshift_rpm = 7300;
    p.downshift_rpm = 6300;
    p.shift_ticks = 10;
    p.drive = Drive::All;
    p.front_torque = 0.45f;
    p.diff_lock_power = 0.5f;
    p.diff_lock_coast = 0.3f;
    p.brake_force = 14000;
    p.brake_front = 0.62f;
    p.brake_ramp = 0.12f;
    p.handbrake_torque = 2500;
    p.max_lock = 30 * DEG;
    p.high_speed_lock = 6 * DEG;
    p.high_speed_kmh = 200;
    p.steer_rate = 3.5f;
    p.tyre_standard = {1.20f, 1.20f, 3000, 0, 1.20f, 8 * DEG, 0.12f, 1.9f, 0.95f, 1.05f};
    p.tyre_beta = {1.15f, 1.10f, 3000, 0.00004f, 0.9f, 7 * DEG, 0.12f, 1.7f, 0.88f, 1.0f};
    p.loose_surface = 0.5f;  // gravel tyres
    p.top_speed_kmh = 195;
    return p;
}

constexpr CarParams PARAMS[(u32)CarClass::Count] = {make_formula(), make_kart(), make_rally()};

// ---------------------------------------------------------------------------------------------
// Derived values

// What differs between the two handling levels (same code path, docs research 3.10).
struct Tune {
    const TyreParams* tyre;
    f32 curve_s;             // S in sin(Q * atan(S * x)), so that the curve peaks at x = 1
    f32 cla;
    bool ride_height_map;    // ClA and balance depend on the floor height
    bool balance_shift;      // aero balance moves rearwards with speed
    bool plank_friction;
    f32 gravel_drag;         // multiplier on gravel rolling drag
    f32 countersteer;        // steering help countersteer gain
    // Stability: yaw-rate damping gain (1/s), body slip limit (rad) and its gain (1/s^2), moment cap
    // as a share of m * g * wheelbase. Zero gains = off.
    f32 yaw_gain, slip_limit, slip_gain, moment_cap;
};

Tune make_tune(const CarParams& p, Handling h, bool stability) {
    Tune t = {};
    bool beta = h == Handling::FormulaBeta;
    t.tyre = beta ? &p.tyre_beta : &p.tyre_standard;
    t.curve_s = tanf(PI / (2.0f * t.tyre->shape));
    t.cla = beta ? p.cla : p.cla * p.standard_downforce;
    t.ride_height_map = beta && p.plank_front > 0;
    t.balance_shift = beta;
    t.plank_friction = beta && p.plank_front > 0;
    t.gravel_drag = beta ? 1.0f : 0.5f;
    t.countersteer = beta ? 0.7f : 1.0f;
    if (!beta) {
        // Standard always keeps a milder built-in helper.
        if (stability) t.yaw_gain = 25, t.slip_limit = 8 * DEG, t.slip_gain = 100, t.moment_cap = 0.4f;
        else t.yaw_gain = 12, t.slip_limit = 15 * DEG, t.slip_gain = 50, t.moment_cap = 0.25f;
    } else if (stability) {
        t.yaw_gain = 15, t.slip_limit = 10 * DEG, t.slip_gain = 60, t.moment_cap = 0.25f;
    }
    return t;
}

// Fixed geometry of one class (cheap to rebuild every tick).
struct Geo {
    f32 a, b;              // CoG to front / rear axle
    Vec3 mount[4];         // body local
    f32 radius[4], rest_len[4], static_comp[4], spring[4], damper[4], bump_gap[4], inertia[4];
    f32 brake_full[4];     // N m at full pedal
    bool front[4], driven[4];
};

void make_geo(const CarParams& p, Geo* g) {
    g->a = p.wheelbase * (1.0f - p.weight_front);
    g->b = p.wheelbase * p.weight_front;
    for (u32 i = 0; i < 4; i++) {
        bool fr = i < 2;
        bool left = (i & 1) == 0;
        f32 share = fr ? p.weight_front : 1.0f - p.weight_front;
        f32 k = fr ? p.spring_front : p.spring_rear;
        f32 corner_mass = p.mass * share * 0.5f;
        f32 r = fr ? p.wheel_radius_front : p.wheel_radius_rear;
        f32 track = fr ? p.track_front : p.track_rear;
        g->front[i] = fr;
        g->driven[i] = p.drive == Drive::All || !fr;
        g->radius[i] = r;
        g->spring[i] = k;
        g->static_comp[i] = corner_mass * GRAVITY / k;
        g->rest_len[i] = g->static_comp[i] + p.droop;
        g->damper[i] = 2.0f * p.damping_ratio * sqrtf(k * corner_mass);
        g->bump_gap[i] = fr ? p.bump_gap_front : p.bump_gap_rear;
        g->inertia[i] = fr ? p.wheel_inertia_front : p.wheel_inertia_rear;
        g->brake_full[i] = p.brake_force * (fr ? p.brake_front : 1.0f - p.brake_front) * 0.5f * r;
        g->mount[i] = Vec3(left ? track * 0.5f : -track * 0.5f, r - p.cog_height + p.droop, fr ? g->a : -g->b);
    }
}

f32 finite_or(f32 x, f32 fallback) { return isfinite(x) ? x : fallback; }

Vec3 rotate_inv(Quat q, Vec3 v) { return quat_rotate(quat_conj(q), v); }

// World inverse inertia times v.
Vec3 inv_inertia(const CarParams& p, Quat q, Vec3 v) {
    Vec3 b = rotate_inv(q, v);
    b = Vec3(b.x / p.inertia_pitch, b.y / p.inertia_yaw, b.z / p.inertia_roll);
    return quat_rotate(q, b);
}

void apply_impulse(CarState* s, const CarParams& p, Vec3 j, Vec3 r) {
    s->vel += j / p.mass;
    s->ang_vel += inv_inertia(p, s->rot, cross(r, j));
}

// Effective mass denominator for an impulse along dir at offset r.
f32 impulse_denominator(const CarParams& p, Quat q, Vec3 r, Vec3 dir) {
    Vec3 rn = cross(r, dir);
    return 1.0f / p.mass + dot(dir, cross(inv_inertia(p, q, rn), r));
}

// Engine torque (N m at the crank) at full throttle.
f32 engine_torque(const CarParams& p, f32 rpm) {
    f32 kw;
    if (rpm <= p.power_rpm[0]) {
        kw = p.power_kw[0] * Max(rpm, 0.0f) / p.power_rpm[0];
    } else if (rpm >= p.power_rpm[5]) {
        kw = p.power_kw[5];
    } else {
        u32 i = 0;
        while (i < 4 && rpm > p.power_rpm[i + 1]) i++;
        f32 t = (rpm - p.power_rpm[i]) / (p.power_rpm[i + 1] - p.power_rpm[i]);
        kw = lerpf(p.power_kw[i], p.power_kw[i + 1], t);
    }
    f32 w = Max(rpm, 500.0f) / RPM_PER_RADS;
    f32 limiter = saturate((p.limiter_rpm - rpm) / 150.0f);
    return kw * 1000.0f / w * limiter;
}

f32 gear_ratio(const CarParams& p, i32 gear) {
    if (gear > 0) return p.gear_ratio[Min((u32)gear, p.gear_count) - 1];
    if (gear < 0) return -p.reverse_ratio;
    return 0;
}

// Spin rate the engine sees (wheel side), weighted by the torque split.
f32 driven_spin(const CarState& s, const CarParams& p) {
    f32 rear = (s.wheel[2].spin_rate + s.wheel[3].spin_rate) * 0.5f;
    if (p.drive == Drive::Rear) return rear;
    f32 front = (s.wheel[0].spin_rate + s.wheel[1].spin_rate) * 0.5f;
    return lerpf(rear, front, p.front_torque);
}

f32 driven_slip(const CarState& s, const CarParams& p) {
    f32 m = Max(fabsf(s.wheel[2].slip_ratio), fabsf(s.wheel[3].slip_ratio));
    if (p.drive == Drive::All) m = Max(m, Max(fabsf(s.wheel[0].slip_ratio), fabsf(s.wheel[1].slip_ratio)));
    return m;
}

// Normalised tyre curve: rises to 1 at x = 1, then falls gently to `slide`.
f32 tyre_curve(f32 x, f32 q, f32 sc, f32 slide) {
    if (x <= 1.0f) return sinf(q * atanf(sc * x));
    f32 t = saturate((x - 1.0f) * 0.5f);
    return 1.0f - (1.0f - slide) * t * t * (3.0f - 2.0f * t);
}

// Combined-slip tyre force (friction-circle method on normalised slips). fx along the wheel's forward
// direction, fy along its right; alpha positive = contact patch sliding right, so fy pushes left.
void tyre_force(const Tune& t, f32 mux, f32 muy, f32 fz, f32 kappa, f32 alpha, f32* fx, f32* fy) {
    const TyreParams& ty = *t.tyre;
    f32 kn = kappa / ty.slip_ratio_peak;
    f32 an = alpha / ty.slip_angle_peak;
    f32 rho = sqrtf(kn * kn + an * an);
    f32 g = rho < 1e-4f ? ty.shape * t.curve_s : tyre_curve(rho, ty.shape, t.curve_s, ty.slide) / rho;
    *fx = mux * fz * g * kn;
    *fy = -muy * fz * g * an;
}

// Floor height multiplier for ClA (beta): flat at normal heights, a little more close to the ground,
// then a stall when the floor nearly touches.
f32 ride_height_factor(f32 h) {
    if (h >= 0.015f) return 1.0f;
    if (h >= 0.008f) return lerpf(1.05f, 1.0f, (h - 0.008f) / 0.007f);
    if (h >= 0.004f) return 1.05f;
    return lerpf(0.8f, 1.05f, saturate(h / 0.004f));
}

// Small bumps on rough surfaces (kerb rumble, gravel), a fixed pattern in world space.
f32 surface_bump(Surface sf, Vec3 p) {
    f32 b = surface_info(sf).bumpiness;
    if (b <= 0) return 0;
    return b * 0.012f * sinf(p.x * 7.0f) * sinf(p.z * 7.0f);
}

bool sample_ground(const Ground& g, Vec3 p, GroundHit* out) {
    *out = GroundHit();
    if (!g.sample || !g.sample(g.user, p, out)) {
        *out = GroundHit();
        return false;
    }
    Vec3 n = normalize(out->normal);
    out->normal = length_sq(n) > 0.5f ? n : Vec3(0, 1, 0);
    if (!isfinite(out->height)) out->height = 0;
    if ((u32)out->surface >= (u32)Surface::Count) out->surface = Surface::Grass;
    return true;
}

// Steering model: angle = clamp(offset + steer * scale, -lock, lock).
struct SteerMap {
    f32 lock, scale, offset;
};

SteerMap steer_map(const CarState& s, const CarParams& p, const Tune& t, const Assists& a) {
    if (!a.steering_help) return {p.max_lock, p.max_lock, 0};
    Vec3 fwd = car_forward(s), right = car_right(s);
    f32 vx = dot(s.vel, fwd);
    f32 kmh = fabsf(vx) * 3.6f;
    f32 lock = lerpf(p.max_lock, p.high_speed_lock, saturate((kmh - 60.0f) / (p.high_speed_kmh - 60.0f)));
    f32 a_dist = p.wheelbase * (1.0f - p.weight_front);
    Vec3 v_front = s.vel + cross(s.ang_vel, fwd * a_dist);
    f32 theta = atan2f(dot(v_front, right), Max(vx, 1.0f));
    theta = Clamp(theta, -lock, lock);
    f32 w = vx > 0 ? smoothstep(4.0f, 15.0f, vx) : 0.0f;
    f32 target = t.tyre->slip_angle_peak * STEER_SLIP_TARGET;
    return {lock, lerpf(lock, target, w), w * t.countersteer * theta};
}

// Per-tick controls handed to the substeps.
struct Controls {
    f32 throttle;      // after the throttle map (and pedal swap in automatic reverse)
    f32 brake;         // ramped
    bool handbrake;
};

struct SubOut {
    f32 tc_removed;    // N m removed by traction help
    f32 drive_asked;   // N m asked of the driven wheels
};

// ---------------------------------------------------------------------------------------------
// Gearbox (once per tick)

void gearbox(CarState* s, const CarParams& p, const Assists& a, const CarInput& in, f32 vx, f32* thr, f32* brk) {
    s->shifted = false;
    if (s->shift_timer > 0) s->shift_timer--;
    if (s->shift_cooldown > 0) s->shift_cooldown--;
    i32 gear = Clamp(s->gear, -1, (i32)p.gear_count);
    auto set_gear = [&](i32 g) {
        if (g == gear) return;
        gear = g;
        s->shift_timer = p.shift_ticks;
        s->shifted = true;
    };
    bool stopped = fabsf(vx) < 1.0f;
    if (!a.auto_gears) {
        s->reverse_timer = 0;
        if (in.shift > 0 && gear < (i32)p.gear_count) set_gear(gear + 1);
        else if (in.shift < 0 && gear > -1 && (gear > 0 || stopped)) set_gear(gear - 1);
        s->gear = gear;
        return;
    }
    if (gear == 0) set_gear(1);
    if (gear > 0) {
        if (stopped && *brk > 0.5f && *thr < 0.1f) {
            if (++s->reverse_timer >= AUTO_REVERSE_TICKS) set_gear(-1), s->reverse_timer = 0;
        } else {
            s->reverse_timer = 0;
        }
    } else if (stopped && *thr > 0.5f && *brk < 0.1f) {
        if (++s->reverse_timer >= AUTO_REVERSE_TICKS) set_gear(1), s->reverse_timer = 0;
    } else {
        s->reverse_timer = 0;
    }
    if (gear > 0 && !s->shifted && s->shift_timer == 0 && s->shift_cooldown == 0 && driven_slip(*s, p) < 0.15f) {
        f32 wheel_rpm = driven_spin(*s, p) * gear_ratio(p, gear) * RPM_PER_RADS;
        if (gear < (i32)p.gear_count && wheel_rpm >= p.upshift_rpm) {
            set_gear(gear + 1);
        } else if (gear > 1 && wheel_rpm * gear_ratio(p, gear - 1) / gear_ratio(p, gear) <= p.downshift_rpm) {
            set_gear(gear - 1);
        }
        if (s->shifted) s->shift_cooldown = AUTO_SHIFT_COOLDOWN;
    }
    s->gear = gear;
    if (gear < 0) Swap(*thr, *brk);  // automatic reverse: the brake pedal drives backwards
}

// ---------------------------------------------------------------------------------------------
// Walls and body-ground contact

void body_circles(const CarState& s, const CarParams& p, Vec3 out[3]) {
    Vec3 fwd = car_forward(s);
    fwd.y = 0;
    fwd = normalize(fwd);
    if (length_sq(fwd) < 0.5f) fwd = Vec3(0, 0, 1);
    f32 r = p.body_width * 0.5f;
    f32 mid = p.wheelbase * (0.5f - p.weight_front);  // middle of the wheelbase relative to the CoG
    f32 reach = Max(p.body_length * 0.5f - r, 0.0f);
    for (u32 i = 0; i < 3; i++) out[i] = s.pos + fwd * (mid + reach * (f32)((i32)i - 1));
}

// Removes the velocity of point r (offset from the CoG) along n if it moves into the surface, with
// restitution e, plus Coulomb friction mu. Returns the normal speed removed.
f32 contact_impulse(CarState* s, const CarParams& p, Vec3 r, Vec3 n, f32 e, f32 mu) {
    Vec3 v = s->vel + cross(s->ang_vel, r);
    f32 vn = dot(v, n);
    if (vn >= 0) return 0;
    f32 jn = -(1.0f + e) * vn / impulse_denominator(p, s->rot, r, n);
    apply_impulse(s, p, n * jn, r);
    v = s->vel + cross(s->ang_vel, r);
    Vec3 vt = v - n * dot(v, n);
    f32 vt_len = length(vt);
    if (vt_len > 1e-4f) {
        Vec3 tdir = vt / vt_len;
        f32 jt = Min(mu * jn, vt_len / impulse_denominator(p, s->rot, r, tdir));
        apply_impulse(s, p, tdir * -jt, r);
    }
    return -vn;
}

void collide(CarState* s, const CarParams& p, const Geo& geo, const Ground& ground) {
    // Walls: circles at CoG height, so the push and impulses stay horizontal. Each substep moves at
    // most MAX_SPEED / 480 = 0.33 m, well under the smallest circle radius, so no tunnelling.
    if (ground.wall) {
        f32 radius = p.body_width * 0.5f;
        for (u32 c = 0; c < 3; c++) {
            Vec3 circles[3];
            body_circles(*s, p, circles);
            WallHit wh;
            if (!ground.wall(ground.user, circles[c], radius, &wh)) continue;
            Vec3 push(finite_or(wh.push.x, 0), 0, finite_or(wh.push.z, 0));
            Vec3 n(finite_or(wh.normal.x, 0), 0, finite_or(wh.normal.z, 0));
            n = normalize(n);
            if (length_sq(n) < 0.5f) n = normalize(push);
            if (length_sq(n) < 0.5f) continue;
            s->pos += push;
            s->wall_contact = true;
            Vec3 r = circles[c] + push - n * radius - s->pos;
            r.y = 0;
            f32 removed = contact_impulse(s, p, r, n, WALL_RESTITUTION, WALL_FRICTION);
            s->wall_impact = Max(s->wall_impact, removed);
        }
    }
    // Body box against the ground (rolled over, landed on the nose...). The bottom is kept above the
    // suspension's working range so normal driving never scrapes it. Skipped while all four wheels are
    // on the ground with travel left and the car is upright (8 ground samples saved per substep).
    bool needed = car_up(*s).y < 0.9f;
    for (u32 i = 0; i < 4; i++)
        needed = needed || !s->wheel[i].contact || s->wheel[i].compression >= geo.rest_len[i] * 0.95f;
    if (!needed) return;
    f32 z_mid = p.wheelbase * (0.5f - p.weight_front);
    f32 bottom = Max(p.body_floor, 0.6f * Min(p.wheel_radius_front, p.wheel_radius_rear)) - p.cog_height;
    f32 top = p.body_height - p.cog_height;
    f32 deepest = 0;
    Vec3 deepest_n(0, 1, 0);
    for (u32 i = 0; i < 8; i++) {
        Vec3 local((i & 1) ? p.body_width * 0.5f : -p.body_width * 0.5f, (i & 2) ? top : bottom,
                   z_mid + ((i & 4) ? p.body_length * 0.5f : -p.body_length * 0.5f));
        Vec3 r = quat_rotate(s->rot, local);
        Vec3 q = s->pos + r;
        GroundHit gh;
        sample_ground(ground, q, &gh);
        f32 depth = (gh.height - q.y) * gh.normal.y;
        if (depth <= 0) continue;
        if (depth > deepest) deepest = depth, deepest_n = gh.normal;
        contact_impulse(s, p, r, gh.normal, BODY_RESTITUTION, BODY_FRICTION);
    }
    if (deepest > 0) s->pos += deepest_n * Min(deepest, 0.2f);
}

// ---------------------------------------------------------------------------------------------
// One substep

void substep(CarState* s, const CarParams& p, const Tune& t, const Geo& geo, const Assists& a, const Controls& ctl,
             const Ground& ground, f32 h, SubOut* out) {
    const Vec3 fwd = car_forward(*s), up = car_up(*s), right = car_right(*s);
    const f32 m = p.mass;
    Vec3 force(0, -m * GRAVITY, 0);
    Vec3 torque(0, 0, 0);
    auto add_force = [&](Vec3 f, Vec3 at) {
        force += f;
        torque += cross(at - s->pos, f);
    };

    // 1. Suspension: one ray per wheel along the body's down axis.
    Vec3 contact[4], normal[4];
    f32 bump_force[4];
    for (u32 i = 0; i < 4; i++) {
        WheelState& w = s->wheel[i];
        Vec3 mount = s->pos + quat_rotate(s->rot, geo.mount[i]);
        GroundHit gh;
        sample_ground(ground, mount, &gh);
        gh.height += surface_bump(gh.surface, mount);
        f32 nup = dot(gh.normal, up);
        f32 comp = 0;
        if (nup > 0.2f) {
            f32 dist = (mount.y - gh.height) * gh.normal.y;  // mount height above the ground plane
            comp = geo.rest_len[i] - (dist - geo.radius[i]) / nup;
        }
        bool on = comp > 0;
        comp = Clamp(comp, 0.0f, geo.rest_len[i]);
        f32 fs = 0;
        bump_force[i] = 0;
        if (on) {
            Vec3 vm = s->vel + cross(s->ang_vel, mount - s->pos);
            f32 rate = -dot(vm, gh.normal) / nup;
            fs = geo.spring[i] * comp + geo.damper[i] * rate;
            f32 over = comp - (geo.static_comp[i] + geo.bump_gap[i]);
            if (over > 0) bump_force[i] = p.bump_rate * over, fs += bump_force[i];
            fs = Max(fs, 0.0f);
        }
        w.compression = comp;
        w.contact = on;
        w.load = on ? fs * nup : 0;
        w.surface = gh.surface;
        w.pos = mount - up * (geo.rest_len[i] - comp);
        normal[i] = on ? gh.normal : up;
        contact[i] = w.pos - normal[i] * geo.radius[i];
        if (on) add_force(up * fs, contact[i] + normal[i] * p.force_height);
    }

    // 2. Aero.
    f32 vf = Max(dot(s->vel, fwd), 0.0f);
    f32 balance = t.balance_shift ? lerpf(p.aero_balance_low, p.aero_balance_high, saturate(vf * 3.6f / 300.0f))
                                  : (p.aero_balance_low + p.aero_balance_high) * 0.5f;
    f32 cla = t.cla;
    s->plank_contact = false;
    f32 grip_front_plank = 1.0f;
    if (p.plank_front > 0) {
        f32 cf = (s->wheel[0].compression + s->wheel[1].compression) * 0.5f - geo.static_comp[0];
        f32 cr = (s->wheel[2].compression + s->wheel[3].compression) * 0.5f - geo.static_comp[2];
        f32 hf = p.plank_front - cf, hr = p.plank_rear - cr;
        s->plank_height = hf;
        if (t.ride_height_map) {
            cla *= ride_height_factor(hf);
            balance += 0.01f * ((hr - hf) - (p.plank_rear - p.plank_front)) / 0.010f;
            balance = Clamp(balance, 0.3f, 0.55f);
        }
        if (hf <= 0 && t.plank_friction && vf > 1.0f) {
            s->plank_contact = true;
            f32 n = bump_force[0] + bump_force[1];
            add_force(-fwd * (PLANK_FRICTION * n), s->pos - up * p.cog_height);
            grip_front_plank = PLANK_GRIP_LOSS;
        }
    }
    f32 df = 0.5f * AIR_DENSITY * cla * vf * vf;
    s->downforce = df;
    s->aero_balance = balance;
    if (df > 0) {
        add_force(-up * (df * balance), s->pos + fwd * geo.a);
        add_force(-up * (df * (1.0f - balance)), s->pos - fwd * geo.b);
    }
    f32 speed = length(s->vel);
    s->drag = 0.5f * AIR_DENSITY * p.cda * speed * speed;
    force -= s->vel * (0.5f * AIR_DENSITY * p.cda * speed);

    // 3. Drivetrain: engine torque at the wheels.
    f32 ratio = gear_ratio(p, s->gear);
    bool connected = ratio != 0 && s->shift_timer == 0 && !ctl.handbrake;
    f32 wheel_rpm = driven_spin(*s, p) * ratio * RPM_PER_RADS;
    f32 clutch_rpm = lerpf(p.idle_rpm, p.launch_rpm, ctl.throttle);
    f32 engine_rpm;
    f32 drive_total = 0;
    bool engaged = false;
    if (connected) {
        engine_rpm = Max(wheel_rpm, clutch_rpm);
        engaged = wheel_rpm >= clutch_rpm;
        f32 te = ctl.throttle * engine_torque(p, engine_rpm);
        if (engaged) te -= (1.0f - ctl.throttle) * p.engine_brake;
        drive_total = te * ratio * (te > 0 ? p.driveline_eff : 1.0f);
    } else {
        f32 free_rpm = lerpf(p.idle_rpm, p.limiter_rpm * 0.95f, ctl.throttle);
        engine_rpm = approach_exp(s->rpm, free_rpm, 8.0f, h);
    }
    s->rpm = Clamp(engine_rpm, 0.0f, p.limiter_rpm + 300.0f);
    u32 n_driven = p.drive == Drive::All ? 4 : 2;
    f32 drive[4] = {0, 0, 0, 0};
    for (u32 i = 0; i < 4; i++) {
        if (!geo.driven[i]) continue;
        f32 share = p.drive == Drive::All ? (geo.front[i] ? p.front_torque : 1.0f - p.front_torque) : 1.0f;
        drive[i] = drive_total * share * 0.5f;
    }
    f32 engine_inertia = engaged ? p.engine_inertia * ratio * ratio / (f32)n_driven : 0.0f;
    if (drive_total * ratio > 0) out->drive_asked += fabsf(drive_total);

    // 4. Tyres: slips, implicit wheel spin, diff, slip limits, forces.
    const TyreParams& ty = *t.tyre;
    f32 mux[4], muy[4], vxs[4], denom[4], inertia[4];
    Vec3 wfs[4], wrs[4];
    for (u32 i = 0; i < 4; i++) {
        WheelState& w = s->wheel[i];
        f32 d = w.steer_angle;
        Vec3 wf_body = fwd * cosf(d) + right * sinf(d);
        Vec3 n = normal[i];
        Vec3 wf = normalize(wf_body - n * dot(wf_body, n));
        if (length_sq(wf) < 0.5f) wf = fwd;
        Vec3 wr = cross(wf, n);
        Vec3 vp = s->vel + cross(s->ang_vel, contact[i] - s->pos);
        f32 vx = dot(vp, wf), vy = dot(vp, wr);
        f32 dn = Max(fabsf(vx), SLIP_V_MIN);
        f32 alpha = atanf(vy / dn);
        f32 relax = Min(1.0f, h * Max(length(vp), RELAX_V_MIN) / RELAX_LENGTH);
        w.slip_angle += (alpha - w.slip_angle) * relax;
        // Friction available.
        const SurfaceInfo& si = surface_info(w.surface);
        w.grip = 1.0f - (1.0f - si.grip) * p.loose_surface;
        f32 axle = geo.front[i] ? grip_front_plank : ty.rear_grip;
        f32 fz = w.load;
        f32 dl = ty.load_sens * (fz - ty.load_ref);
        mux[i] = Clamp(ty.mu_long - dl, ty.mu_min, ty.mu_long * 1.15f) * w.grip * axle;
        muy[i] = Clamp(ty.mu_lat - dl, ty.mu_min, ty.mu_lat * 1.15f) * w.grip * axle;
        wfs[i] = wf;
        wrs[i] = wr;
        vxs[i] = vx;
        denom[i] = dn;
        inertia[i] = geo.inertia[i] + (geo.driven[i] ? engine_inertia : 0.0f);

        // Wheel spin, implicit in the tyre's longitudinal stiffness.
        f32 r = geo.radius[i];
        f32 omega = w.spin_rate;
        f32 fx0 = 0, fy0 = 0, k = 0;
        if (fz > 0) {
            f32 kappa = (omega * r - vx) / dn;
            tyre_force(t, mux[i], muy[i], fz, kappa, w.slip_angle, &fx0, &fy0);
            f32 fx1, fy1;
            tyre_force(t, mux[i], muy[i], fz, kappa + 1e-3f, w.slip_angle, &fx1, &fy1);
            k = Max((fx1 - fx0) / 1e-3f, 0.0f) * r / dn;
        }
        bool hand = ctl.handbrake && !geo.front[i];
        f32 tb = ctl.brake * geo.brake_full[i] + (hand ? p.handbrake_torque : 0.0f);
        f32 net = drive[i] - fx0 * r;
        f32 dir = omega > 0 ? 1.0f : (omega < 0 ? -1.0f : sign_of(net));
        f32 inv = h / inertia[i];
        f32 omega1 = omega + inv * (net - tb * dir) / (1.0f + inv * r * k);
        if (omega != 0 ? omega1 * omega < 0 : fabsf(net) <= tb) omega1 = 0;  // the brake holds the wheel
        if (fz <= 0) omega1 *= 1.0f - 0.5f * h;  // bearing drag in the air
        w.spin_rate = Clamp(omega1, -MAX_WHEEL_SPIN, MAX_WHEEL_SPIN);
    }
    // Limited-slip / solid axle: pull the two wheels of a driven axle towards each other.
    auto couple = [&](u32 l, u32 r, f32 lock_torque) {
        WheelState& wl = s->wheel[l];
        WheelState& wr = s->wheel[r];
        f32 diff = wl.spin_rate - wr.spin_rate;
        f32 il = h / inertia[l], ir = h / inertia[r];
        f32 t_eq = diff / (il + ir);  // torque that would equalise them this step
        f32 tq = Clamp(t_eq, -lock_torque, lock_torque);
        wl.spin_rate -= tq * il;
        wr.spin_rate += tq * ir;
    };
    f32 lock = drive_total * ratio >= 0 ? p.diff_lock_power : p.diff_lock_coast;
    auto lock_torque = [&](f32 axle_torque) { return lock >= 1.0f ? 1e9f : lock * (fabsf(axle_torque) + 20.0f); };
    if (!(ctl.handbrake && p.drive == Drive::Rear && lock < 1.0f)) couple(2, 3, lock_torque(drive[2] + drive[3]));
    if (p.drive == Drive::All) {
        couple(0, 1, lock_torque(drive[0] + drive[1]));
        // Centre diff: a mild viscous link between the axles.
        f32 fwd_spin = (s->wheel[0].spin_rate + s->wheel[1].spin_rate) * 0.5f;
        f32 rear_spin = (s->wheel[2].spin_rate + s->wheel[3].spin_rate) * 0.5f;
        f32 diff = fwd_spin - rear_spin;
        f32 i_f = h / (inertia[0] + inertia[1]), i_r = h / (inertia[2] + inertia[3]);
        f32 tq = Clamp(diff / (i_f + i_r), -(0.3f * fabsf(drive_total) + 50.0f), 0.3f * fabsf(drive_total) + 50.0f);
        if (!ctl.handbrake) {
            s->wheel[0].spin_rate -= tq * i_f;
            s->wheel[1].spin_rate -= tq * i_f;
            s->wheel[2].spin_rate += tq * i_r;
            s->wheel[3].spin_rate += tq * i_r;
        }
    }

    for (u32 i = 0; i < 4; i++) {
        WheelState& w = s->wheel[i];
        f32 r = geo.radius[i];
        f32 vx = vxs[i], dn = denom[i];
        bool hand = ctl.handbrake && !geo.front[i];
        w.abs_active = false;
        if (w.load > 0) {
            // Brake slip limit: no lock-ups ever; with ABS the limit is the tyre's peak.
            if (!hand) {
                bool abs_on = a.abs && ctl.brake > 0.01f;
                f32 lim = abs_on ? ty.slip_ratio_peak : CAR_NO_LOCK_SLIP;
                if (vx > 0) {
                    f32 lo = (vx - lim * dn) / r;
                    if (w.spin_rate < lo) w.spin_rate = lo, w.abs_active = abs_on;
                } else if (vx < 0) {
                    f32 hi = (vx + lim * dn) / r;
                    if (w.spin_rate > hi) w.spin_rate = hi, w.abs_active = abs_on;
                }
            }
            // Traction help: cap driven-wheel slip in the drive direction.
            if (a.traction && geo.driven[i] && drive[i] * ratio > 0) {
                f32 lim = ty.slip_ratio_peak * 0.8f;
                if (ratio > 0) {
                    f32 hi = (vx + lim * dn) / r;
                    if (w.spin_rate > hi) out->tc_removed += (w.spin_rate - hi) * inertia[i] / h, w.spin_rate = hi;
                } else {
                    f32 lo = (vx - lim * dn) / r;
                    if (w.spin_rate < lo) out->tc_removed += (lo - w.spin_rate) * inertia[i] / h, w.spin_rate = lo;
                }
            }
        }
        w.slip_ratio = (w.spin_rate * r - vx) / dn;
        w.spin_angle = wrap_angle(w.spin_angle + w.spin_rate * h);
        w.fx = w.fy = 0;
        if (w.load <= 0) continue;
        f32 fx, fy;
        tyre_force(t, mux[i], muy[i], w.load, w.slip_ratio, w.slip_angle, &fx, &fy);
        w.fx = fx;
        w.fy = fy;
        // Rolling resistance and surface drag (never reverses the car).
        const SurfaceInfo& si = surface_info(w.surface);
        f32 sdrag = si.rolling_drag * (w.surface == Surface::Gravel ? t.gravel_drag : 1.0f) * p.loose_surface;
        f32 roll = (p.rolling_resistance + sdrag / GRAVITY) * w.load * Clamp(vx / 0.5f, -1.0f, 1.0f);
        add_force(wfs[i] * (fx - roll) + wrs[i] * fy, contact[i] + normal[i] * p.force_height);
    }

    // 5. Stability helpers: yaw moment (right positive) against over-rotation and big body slip.
    s->stability_moment = 0;
    f32 vx = dot(s->vel, fwd);
    if (t.yaw_gain > 0 && vx > 3.0f) {
        f32 r_now = -dot(s->ang_vel, up);
        f32 delta = s->wheel[0].steer_angle;
        f32 a_max = ty.mu_lat * (GRAVITY + df / m) * 1.15f;
        f32 r_max = a_max / vx;
        f32 r_target = Clamp(vx * tanf(delta) / p.wheelbase, -r_max, r_max);
        f32 err = r_now - r_target;
        f32 mr = 0;
        if (r_now * err > 0) mr -= t.yaw_gain * err * p.inertia_yaw;
        f32 beta = atan2f(dot(s->vel, right), vx);
        f32 excess = fabsf(beta) - t.slip_limit;
        if (excess > 0) mr += sign_of(beta) * excess * t.slip_gain * p.inertia_yaw;
        f32 cap = t.moment_cap * m * GRAVITY * p.wheelbase;
        mr = Clamp(mr, -cap, cap) * smoothstep(3.0f, 10.0f, vx);
        s->stability_moment = mr;
        torque -= up * mr;
    }

    // 6. Integrate (semi-implicit Euler).
    s->vel += force * (h / m);
    Vec3 wb = rotate_inv(s->rot, s->ang_vel);
    Vec3 tb = rotate_inv(s->rot, torque);
    wb.x += tb.x / p.inertia_pitch * h;
    wb.y += tb.y / p.inertia_yaw * h;
    wb.z += tb.z / p.inertia_roll * h;
    s->ang_vel = quat_rotate(s->rot, wb);
    f32 sp = length(s->vel);
    if (sp > MAX_SPEED) s->vel *= MAX_SPEED / sp;
    f32 sw = length(s->ang_vel);
    if (sw > MAX_SPIN) s->ang_vel *= MAX_SPIN / sw;
    s->pos += s->vel * h;
    Quat wq(s->ang_vel.x, s->ang_vel.y, s->ang_vel.z, 0);
    Quat dq = wq * s->rot;
    Quat q = s->rot;
    q.x += dq.x * 0.5f * h;
    q.y += dq.y * 0.5f * h;
    q.z += dq.z * 0.5f * h;
    q.w += dq.w * 0.5f * h;
    s->rot = quat_normalize(q);

    // 7. Walls and body-ground contact.
    collide(s, p, geo, ground);
}

}  // namespace
// ---------------------------------------------------------------------------------------------
// Public

const CarParams& car_params(CarClass c) {
    u32 i = (u32)c;
    if (i >= (u32)CarClass::Count) i = 0;
    return PARAMS[i];
}

Vec3 car_forward(const CarState& s) { return quat_rotate(s.rot, Vec3(0, 0, 1)); }
Vec3 car_right(const CarState& s) { return quat_rotate(s.rot, Vec3(-1, 0, 0)); }
Vec3 car_up(const CarState& s) { return quat_rotate(s.rot, Vec3(0, 1, 0)); }

f32 car_heading(const CarState& s) {
    Vec3 f = car_forward(s);
    return atan2f(f.x, f.z);
}

f32 car_body_slip(const CarState& s) {
    Vec3 f = car_forward(s), r = car_right(s);
    f32 vx = dot(s.vel, f), vy = dot(s.vel, r);
    if (vx * vx + vy * vy < 0.25f) return 0;
    return atan2f(vy, vx);
}

void car_body_circles(const CarState& s, CarClass c, Vec3 out[3]) { body_circles(s, car_params(c), out); }

void car_reset(CarState* s, CarClass c, Vec3 pos, f32 heading, const Ground& ground) {
    const CarParams& p = car_params(c);
    Geo geo;
    make_geo(p, &geo);
    *s = CarState();
    GroundHit gh;
    sample_ground(ground, Vec3(pos.x, pos.y, pos.z), &gh);
    s->pos = Vec3(finite_or(pos.x, 0), gh.height + p.cog_height, finite_or(pos.z, 0));
    s->rot = quat_axis_angle(Vec3(0, 1, 0), finite_or(heading, 0));
    Vec3 up = car_up(*s);
    for (u32 i = 0; i < 4; i++) {
        WheelState& w = s->wheel[i];
        w.compression = geo.static_comp[i];
        w.contact = true;
        w.load = geo.static_comp[i] * geo.spring[i];
        w.surface = gh.surface;
        w.grip = 1;
        w.pos = s->pos + quat_rotate(s->rot, geo.mount[i]) - up * (geo.rest_len[i] - geo.static_comp[i]);
    }
    s->gear = 1;
    s->rpm = p.idle_rpm;
    s->wheels_on_ground = 4;
}

void car_step(CarState* s, CarClass c, Handling h, const Assists& a, const CarInput& in, const Ground& ground) {
    const CarParams& p = car_params(c);
    Tune t = make_tune(p, h, a.stability);
    Geo geo;
    make_geo(p, &geo);
    Vec3 vel_before = s->vel;
    Vec3 fwd = car_forward(*s);
    f32 vx = dot(s->vel, fwd);

    // Inputs (anything non-finite counts as released).
    f32 steer = Clamp(finite_or(in.steer, 0), -1.0f, 1.0f);
    f32 thr = Clamp(finite_or(in.throttle, 0), 0.0f, 1.0f);
    f32 brk = Clamp(finite_or(in.brake, 0), 0.0f, 1.0f);
    gearbox(s, p, a, in, vx, &thr, &brk);
    f32 thr_shaped = thr < 0.3f ? thr * thr / 0.3f : thr;  // gentle at small pedal
    if (brk > s->brake_applied) s->brake_applied = move_toward(s->brake_applied, brk, CAR_DT / p.brake_ramp);
    else s->brake_applied = move_toward(s->brake_applied, brk, CAR_DT / 0.05f);

    // Steering.
    SteerMap sm = steer_map(*s, p, t, a);
    f32 target = Clamp(sm.offset + steer * sm.scale, -sm.lock, sm.lock);
    f32 delta = move_toward(s->wheel[0].steer_angle, target, p.steer_rate * CAR_DT);
    s->wheel[0].steer_angle = s->wheel[1].steer_angle = delta;
    s->wheel[2].steer_angle = s->wheel[3].steer_angle = 0;
    s->steer_applied = delta / p.max_lock;

    Controls ctl = {thr_shaped, s->brake_applied, in.handbrake};
    SubOut out = {0, 0};
    s->wall_contact = false;
    s->wall_impact = 0;
    const f32 sub_dt = CAR_DT / (f32)CAR_SUBSTEPS;
    for (u32 k = 0; k < CAR_SUBSTEPS; k++) substep(s, p, t, geo, a, ctl, ground, sub_dt, &out);

    // Outputs.
    s->tick++;
    fwd = car_forward(*s);
    Vec3 right = car_right(*s), up = car_up(*s);
    s->speed_kmh = dot(s->vel, fwd) * 3.6f;
    s->tc_cut = out.drive_asked > 0 ? saturate(out.tc_removed / out.drive_asked) : 0.0f;
    s->throttle_applied = thr_shaped * (1.0f - s->tc_cut);
    Vec3 acc = (s->vel - vel_before) / CAR_DT;
    s->g_long = dot(acc, fwd) / GRAVITY;
    s->g_lat = dot(acc, right) / GRAVITY;
    s->g_vert = (dot(acc, up) + GRAVITY * up.y) / GRAVITY;
    s->wheels_on_ground = 0;
    for (u32 i = 0; i < 4; i++) s->wheels_on_ground += s->wheel[i].contact ? 1 : 0;
}

namespace {

struct Hasher {
    u64 h = 0xcbf29ce484222325ull;
    void f(f32 v) {
        if (v == 0) v = 0;  // -0 and +0 hash the same
        h = hash_bytes(&v, sizeof(v), h);
    }
    void v3(Vec3 v) { f(v.x), f(v.y), f(v.z); }
    void u(u32 v) { h = hash_bytes(&v, sizeof(v), h); }
};

}  // namespace

u64 car_state_hash(const CarState& s) {
    Hasher hs;
    hs.v3(s.pos);
    hs.f(s.rot.x), hs.f(s.rot.y), hs.f(s.rot.z), hs.f(s.rot.w);
    hs.v3(s.vel);
    hs.v3(s.ang_vel);
    for (u32 i = 0; i < 4; i++) {
        const WheelState& w = s.wheel[i];
        hs.f(w.steer_angle), hs.f(w.spin_angle), hs.f(w.spin_rate), hs.f(w.compression), hs.f(w.slip_angle);
    }
    hs.u((u32)s.gear);
    hs.f(s.rpm), hs.f(s.brake_applied);
    hs.u(s.tick), hs.u(s.shift_timer), hs.u(s.shift_cooldown), hs.u(s.reverse_timer);
    return hs.h;
}

f32 car_steer_for_angle(const CarState& s, CarClass c, Handling h, const Assists& a, f32 angle) {
    const CarParams& p = car_params(c);
    Tune t = make_tune(p, h, a.stability);
    SteerMap sm = steer_map(s, p, t, a);
    if (fabsf(sm.scale) < 1e-6f) return 0;
    return Clamp((angle - sm.offset) / sm.scale, -1.0f, 1.0f);
}

f32 car_max_lateral_accel(CarClass c, Handling h, f32 speed) {
    const CarParams& p = car_params(c);
    Tune t = make_tune(p, h, false);
    const TyreParams& ty = *t.tyre;
    f32 df = 0.5f * AIR_DENSITY * t.cla * speed * speed;
    f32 load = p.mass * GRAVITY + df;
    f32 mu = Clamp(ty.mu_lat - ty.load_sens * (load * 0.25f - ty.load_ref), ty.mu_min, ty.mu_lat * 1.15f);
    return mu * load / p.mass * 0.85f;  // the front axle saturates first (stable understeer)
}

f32 car_max_brake_decel(CarClass c, Handling h, f32 speed) {
    const CarParams& p = car_params(c);
    Tune t = make_tune(p, h, false);
    const TyreParams& ty = *t.tyre;
    f32 df = 0.5f * AIR_DENSITY * t.cla * speed * speed;
    f32 load = p.mass * GRAVITY + df;
    f32 mu = Clamp(ty.mu_long - ty.load_sens * (load * 0.25f - ty.load_ref), ty.mu_min, ty.mu_long * 1.15f);
    f32 drag = 0.5f * AIR_DENSITY * p.cda * speed * speed;
    return (Min(p.brake_force, mu * load * 0.95f) + drag) / p.mass;
}

void car_telemetry_header(StrBuf* out) {
    out->append("tick,time,speed_kmh,rpm,gear,steer_in,throttle_in,brake_in,handbrake,steer_applied,"
                "throttle_applied,brake_applied,g_lat,g_long,g_vert,yaw_rate,body_slip_deg,tc_cut,"
                "stability_nm,downforce,drag,aero_balance,plank_mm,plank_contact,wall");
    const char* names[4] = {"fl", "fr", "rl", "rr"};
    for (u32 i = 0; i < 4; i++)
        out->appendf(",%s_slip_ratio,%s_slip_deg,%s_load,%s_fx,%s_fy,%s_spin,%s_comp_mm,%s_surface,%s_abs", names[i],
                     names[i], names[i], names[i], names[i], names[i], names[i], names[i], names[i]);
    out->append_char('\n');
}

void car_telemetry_row(const CarState& s, const CarInput& in, StrBuf* out) {
    f32 yaw_rate = -dot(s.ang_vel, car_up(s));  // right positive
    out->appendf("%u,%.4f,%.3f,%.0f,%d,%.3f,%.3f,%.3f,%d,%.4f,%.3f,%.3f,%.3f,%.3f,%.3f,%.4f,%.3f,%.3f,%.0f,%.0f,%.0f,"
                 "%.3f,%.1f,%d,%d",
                 s.tick, (f64)s.tick * (f64)CAR_DT, (f64)s.speed_kmh, (f64)s.rpm, s.gear, (f64)in.steer,
                 (f64)in.throttle, (f64)in.brake, in.handbrake ? 1 : 0, (f64)s.steer_applied,
                 (f64)s.throttle_applied, (f64)s.brake_applied, (f64)s.g_lat, (f64)s.g_long, (f64)s.g_vert,
                 (f64)yaw_rate, (f64)(car_body_slip(s) * RAD_TO_DEG), (f64)s.tc_cut, (f64)s.stability_moment,
                 (f64)s.downforce, (f64)s.drag, (f64)s.aero_balance, (f64)(s.plank_height * 1000.0f),
                 s.plank_contact ? 1 : 0, s.wall_contact ? 1 : 0);
    for (u32 i = 0; i < 4; i++) {
        const WheelState& w = s.wheel[i];
        out->appendf(",%.4f,%.3f,%.0f,%.0f,%.0f,%.2f,%.1f,%u,%d", (f64)w.slip_ratio,
                     (f64)(w.slip_angle * RAD_TO_DEG), (f64)w.load, (f64)w.fx, (f64)w.fy, (f64)w.spin_rate,
                     (f64)(w.compression * 1000.0f), (u32)w.surface, w.abs_active ? 1 : 0);
    }
    out->append_char('\n');
}
