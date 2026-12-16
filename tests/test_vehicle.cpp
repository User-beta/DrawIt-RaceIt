// Tests for the vehicle simulation and the autopilot: performance targets on a flat plane, stability,
// robustness, walls and determinism. Standard handling must reproduce the figures of
// docs/research/APEXDRAWN-DRIVING-MODEL.md section 19.2 (the written model against the video
// measurements of APEXDRAWN-HANDLING.md); FormulaBeta keeps its targets from
// docs/research/F1-25-DRIVING.md section 6.2 (PLAN.md phase 4).
#include "../game/vehicle/autopilot.h"
#include "../game/vehicle/car.h"
#include "../game/track/generators.h"
#include "test.h"

#include <stdio.h>

namespace {

const Assists ALL_ON;

// A flat plane of one surface (the stock plane is asphalt).
struct SurfaceGround {
    Surface surface;
};
bool surface_sample(void* user, Vec3, GroundHit* out) {
    out->height = 0;
    out->normal = Vec3(0, 1, 0);
    out->surface = ((SurfaceGround*)user)->surface;
    return true;
}
Ground surface_plane(SurfaceGround* sg) {
    Ground g = ground_flat_plane();
    g.user = sg;
    g.sample = surface_sample;
    return g;
}

// Straight wall along x = WALL_X, the track on the x < WALL_X side.
const f32 WALL_X = 20.0f;
bool wall_x(void*, Vec3 p, f32 r, WallHit* out) {
    f32 pen = p.x + r - WALL_X;
    if (pen <= 0) return false;
    out->push = Vec3(-pen, 0, 0);
    out->normal = Vec3(-1, 0, 0);
    return true;
}

bool state_finite(const CarState& s) {
    bool ok = isfinite(s.pos.x) && isfinite(s.pos.y) && isfinite(s.pos.z) && isfinite(s.vel.x) &&
              isfinite(s.vel.y) && isfinite(s.vel.z) && isfinite(s.ang_vel.x) && isfinite(s.ang_vel.y) &&
              isfinite(s.ang_vel.z) && isfinite(s.rot.x) && isfinite(s.rot.y) && isfinite(s.rot.z) &&
              isfinite(s.rot.w) && isfinite(s.rpm) && isfinite(s.speed_kmh) && isfinite(s.g_lat);
    for (u32 i = 0; i < 4; i++) {
        const WheelState& w = s.wheel[i];
        ok = ok && isfinite(w.spin_rate) && isfinite(w.slip_ratio) && isfinite(w.slip_angle) && isfinite(w.load) &&
             isfinite(w.pos.x) && isfinite(w.compression);
    }
    return ok;
}

// Seconds from rest to the given speed at full throttle (-1 if not reached in 30 s).
f32 time_to(CarClass c, Handling h, const Ground& g, f32 kmh) {
    CarState s;
    car_reset(&s, c, Vec3(0, 0, 0), 0, g);
    CarInput in;
    in.throttle = 1;
    for (u32 t = 0; t < 120 * 30; t++) {
        car_step(&s, c, h, ALL_ON, in, g);
        if (s.speed_kmh >= kmh) return (f32)s.tick * CAR_DT;
    }
    return -1;
}

f32 top_speed(CarClass c, Handling h) {
    Ground g = ground_flat_plane();
    CarState s;
    car_reset(&s, c, Vec3(0, 0, 0), 0, g);
    CarInput in;
    in.throttle = 1;
    f32 best = 0;
    for (u32 t = 0; t < 120 * 90; t++) {
        car_step(&s, c, h, ALL_ON, in, g);
        best = Max(best, s.speed_kmh);
    }
    return best;
}

// Accelerates to `kmh` then brakes fully; returns the distance to a stop.
f32 braking_distance(CarClass c, Handling h, f32 kmh, const Assists& a) {
    Ground g = ground_flat_plane();
    CarState s;
    car_reset(&s, c, Vec3(0, 0, 0), 0, g);
    CarInput in;
    in.throttle = 1;
    for (u32 t = 0; t < 120 * 30 && s.speed_kmh < kmh; t++) car_step(&s, c, h, a, in, g);
    in.throttle = 0;
    in.brake = 1;
    Vec3 start = s.pos;
    for (u32 t = 0; t < 120 * 20 && s.speed_kmh > 0.5f; t++) car_step(&s, c, h, a, in, g);
    return length(s.pos - start);
}

// Holds a speed with a throttle controller while the steering input ramps up slowly; returns the
// best lateral g held for half a second within 3 % of the speed.
f32 steady_lateral_g(CarClass c, Handling h, f32 kmh) {
    Ground g = ground_flat_plane();
    CarState s;
    car_reset(&s, c, Vec3(0, 0, 0), 0, g);
    CarInput in;
    in.throttle = 1;
    for (u32 t = 0; t < 120 * 30 && s.speed_kmh < kmh; t++) car_step(&s, c, h, ALL_ON, in, g);
    f32 best = 0;
    f32 window[60] = {};
    u32 wn = 0;
    for (u32 t = 0; t < 120 * 8; t++) {
        in.steer = Min(1.0f, (f32)t / (120.0f * 6.0f));
        f32 err = kmh - s.speed_kmh;
        in.throttle = saturate(0.5f + err * 0.2f);
        in.brake = err < -3 ? 0.3f : 0.0f;
        car_step(&s, c, h, ALL_ON, in, g);
        window[wn++ % 60] = fabsf(s.speed_kmh - kmh) < kmh * 0.03f ? fabsf(s.g_lat) : 0.0f;
        if (wn >= 60) {
            f32 avg = 0;
            for (u32 i = 0; i < 60; i++) avg += window[i];
            best = Max(best, avg / 60.0f);
        }
    }
    return best;
}

const char* handling_name(Handling h) { return h == Handling::Standard ? "Standard" : "Beta"; }

}  // namespace

TEST(vehicle_rest_is_stable) {
    Ground g = ground_flat_plane();
    for (u32 c = 0; c < (u32)CarClass::Count; c++) {
        CarState s;
        car_reset(&s, (CarClass)c, Vec3(5, 0, -3), 0.7f, g);
        Vec3 p0 = s.pos;
        CarInput in;
        for (u32 t = 0; t < 120 * 5; t++) car_step(&s, (CarClass)c, Handling::Standard, ALL_ON, in, g);
        CHECK(state_finite(s));
        CHECK(length(s.pos - p0) < 0.02f);
        CHECK(length(s.vel) < 0.01f);
        CHECK(s.wheels_on_ground == 4);
        CHECK_NEAR(car_heading(s), 0.7f, 1e-3f);
    }
}

TEST(vehicle_formula_acceleration_and_top_speed) {
    Ground g = ground_flat_plane();
    for (u32 hi = 0; hi < 2; hi++) {
        Handling h = (Handling)hi;
        f32 t100 = time_to(CarClass::Formula, h, g, 100);
        f32 t200 = time_to(CarClass::Formula, h, g, 200);
        f32 vmax = top_speed(CarClass::Formula, h);
        printf("    Formula %s: 0-100 %.2f s, 0-200 %.2f s, top %.1f km/h\n", handling_name(h), t100, t200, vmax);
        if (h == Handling::Standard) {
            // ApexDrawn: 0-100 km/h in 1.74 s, top speed 276 km/h.
            CHECK(t100 >= 1.6f && t100 <= 1.9f);
            CHECK(vmax >= 270 && vmax <= 282);
        } else {
            CHECK(t100 >= 2.0f && t100 <= 3.5f);
            CHECK(vmax >= 280 && vmax <= 350);
        }
    }
}

namespace {

// Standard Formula on the flat plane, accelerated at full throttle to `kmh`.
CarState formula_at(f32 kmh) {
    Ground g = ground_flat_plane();
    CarState s;
    car_reset(&s, CarClass::Formula, Vec3(0, 0, 0), 0, g);
    CarInput in;
    in.throttle = 1;
    for (u32 t = 0; t < 120 * 60 && s.speed_kmh < kmh; t++) car_step(&s, CarClass::Formula, Handling::Standard, ALL_ON, in, g);
    return s;
}

// One Standard Formula tick; returns the yaw rate (deg/s, right positive) from the heading change.
f32 formula_tick_yaw(CarState* s, const CarInput& in) {
    f32 h0 = car_heading(*s);
    car_step(s, CarClass::Formula, Handling::Standard, ALL_ON, in, ground_flat_plane());
    return -wrap_angle(car_heading(*s) - h0) / CAR_DT * RAD_TO_DEG;
}

}  // namespace

// Heading change (deg, right positive) from a full-lock tap of `ticks` at full throttle, until the
// car runs straight again.
static f32 formula_tap(const CarState& from, u32 ticks) {
    CarState s = from;
    f32 h0 = car_heading(s);
    CarInput in;
    in.throttle = 1;
    for (u32 t = 0; t < ticks + 120; t++) {
        in.steer = t < ticks ? 1.0f : 0.0f;
        car_step(&s, CarClass::Formula, Handling::Standard, ALL_ON, in, ground_flat_plane());
    }
    return -wrap_angle(car_heading(s) - h0) * RAD_TO_DEG;
}

TEST(vehicle_standard_matches_apexdrawn) {
    // docs/research/APEXDRAWN-DRIVING-MODEL.md 19.2 (model prediction / video measurement).
    Ground g = ground_flat_plane();
    // Lift-off and braking deceleration at 250 km/h (7.0-7.9 / about 7; 23.9 / about 25 m/s^2).
    CarState s = formula_at(250);
    f32 v0 = s.speed_kmh / 3.6f;
    CarInput coast;
    car_step(&s, CarClass::Formula, Handling::Standard, ALL_ON, coast, g);
    f32 lift = (v0 - s.speed_kmh / 3.6f) / CAR_DT;
    s = formula_at(250);
    v0 = s.speed_kmh / 3.6f;
    CarInput brake;
    brake.brake = 1;
    car_step(&s, CarClass::Formula, Handling::Standard, ALL_ON, brake, g);
    f32 brk = (v0 - s.speed_kmh / 3.6f) / CAR_DT;

    // Full-lock yaw on throttle at 276 km/h after 0.5 s (key-down 22.7 rising to 32.2 deg/s over 1.1 s;
    // measured 27.5, IQR 25-29), and when accelerating through 230 km/h after about 0.5 s (34-35).
    // Steering costs no speed.
    CarInput turn;
    turn.throttle = 1;
    turn.steer = 1;
    s = formula_at(276);
    const CarState at276 = s;
    CarState straight = s;
    CarInput full;
    full.throttle = 1;
    f32 yaw276 = 0, yaw276_first = 0, yaw276_held = 0;
    for (u32 t = 0; t < 120 * 5; t++) {
        f32 y = formula_tick_yaw(&s, turn);
        formula_tick_yaw(&straight, full);
        if (t == 12) yaw276_first = y;
        if (t == 60) yaw276 = y;
        if (t == 140) yaw276_held = y;
    }
    f32 speed_loss = straight.speed_kmh - s.speed_kmh;  // against the same 5 s driven straight
    s = formula_at(220);
    f32 yaw230 = 0;
    for (u32 t = 0; t < 120 * 5; t++) {
        f32 y = formula_tick_yaw(&s, turn);
        if (s.speed_kmh >= 230) {
            yaw230 = y;
            break;
        }
    }
    // Handbrake with steering at 250 km/h, both from a fresh press, after 0.3 s: about twice the yaw
    // rate (model x 2.1-2.2, measured 2.2), body slip about 4 degrees.
    s = formula_at(250);
    CarState s2 = s;
    f32 yaw_normal = 0, yaw_hb = 0, hb_slip = 0;
    CarInput hb = turn;
    hb.handbrake = true;
    for (u32 t = 0; t < 36; t++) {
        yaw_normal = formula_tick_yaw(&s, turn);
        yaw_hb = formula_tick_yaw(&s2, hb);
        hb_slip = Max(hb_slip, fabsf(car_body_slip(s2)));
    }
    f32 normal_slip = fabsf(car_body_slip(s));
    // Slowing with the handbrake at 250 km/h: with throttle and steering the throttle is cut (model
    // 10.2-11.1, measured 10-11 m/s^2 net); with the brake pedal the brake drops to x 0.55 (15.4).
    s = formula_at(250);
    v0 = s.speed_kmh / 3.6f;
    for (u32 t = 0; t < 36; t++) formula_tick_yaw(&s, hb);
    f32 hb_decel = (v0 - s.speed_kmh / 3.6f) / (36 * CAR_DT);
    s = formula_at(250);
    v0 = s.speed_kmh / 3.6f;
    CarInput hb_brake;
    hb_brake.brake = 1;
    hb_brake.handbrake = true;
    car_step(&s, CarClass::Formula, Handling::Standard, ALL_ON, hb_brake, g);
    f32 hb_brk = (v0 - s.speed_kmh / 3.6f) / CAR_DT;
    // Short taps at 276 km/h (model 1.47 and 3.87 deg; measured 1.3-2.2 and 3.4-4.1).
    f32 tap100 = formula_tap(at276, 12), tap200 = formula_tap(at276, 24);
    printf("    Formula Standard: lift-off %.2f, brake %.2f m/s^2; yaw at 276 km/h %.1f / %.1f / %.1f deg/s (0.1 / 0.5 / "
           "1.2 s), %.1f through 230 km/h; loss over 5 s at full lock %.2f km/h\n",
           lift, brk, yaw276_first, yaw276, yaw276_held, yaw230, speed_loss);
    printf("    Formula Standard at 250 km/h: yaw %.1f, with handbrake %.1f deg/s (x %.2f); slip %.2f / %.1f deg; "
           "taps at 276 km/h: 100 ms %.2f, 200 ms %.2f deg\n",
           yaw_normal, yaw_hb, yaw_hb / Max(yaw_normal, 1e-3f), normal_slip * RAD_TO_DEG, hb_slip * RAD_TO_DEG, tap100,
           tap200);
    printf("    Formula Standard at 250 km/h: handbrake + throttle + steering %.2f m/s^2, brake + handbrake %.2f m/s^2\n",
           hb_decel, hb_brk);
    CHECK(lift >= 6 && lift <= 8);
    CHECK(brk >= 22 && brk <= 26);
    CHECK(yaw276 >= 26 && yaw276 <= 31);
    CHECK(yaw276_first >= 21 && yaw276_first <= 25);
    CHECK(yaw276_held >= 30 && yaw276_held <= 34);
    CHECK(yaw230 >= 31 && yaw230 <= 37);
    CHECK(fabsf(speed_loss) < 1);
    CHECK(yaw_hb >= 1.8f * yaw_normal && yaw_hb <= 2.6f * yaw_normal);
    CHECK(normal_slip < 0.5f * DEG_TO_RAD);
    CHECK(hb_slip > 2.5f * DEG_TO_RAD && hb_slip < 8 * DEG_TO_RAD);
    CHECK(hb_decel >= 9.5f && hb_decel <= 11.5f);
    CHECK(hb_brk >= 14.5f && hb_brk <= 16.5f);
    CHECK(tap100 >= 1.2f && tap100 <= 2.3f);
    CHECK(tap200 >= 3.2f && tap200 <= 4.3f);
}

TEST(vehicle_standard_steering_rates) {
    // Standard keys go straight through (car.h); the car smooths the steering itself: Formula at speed
    // 7 x 1.77 = 12.4 / s towards a key (lock in 81 ms), 26 x 1.77 = 46 / s back (22 ms), a reversed key
    // crosses at the push rate. At a standstill x 0.62.
    CHECK(car_keyboard_steer(0.3f, 1, Handling::Standard) == 1.0f);
    CHECK(car_keyboard_steer(0.3f, 0, Handling::Standard) == 0.0f);
    CHECK(car_keyboard_pedal(0, true, Handling::Standard) == 1.0f);
    CarState s = formula_at(200);
    CarInput in;
    in.throttle = 1;
    in.steer = 1;
    u32 up = 0;
    while (s.steer_state < 1.0f && up < 120) formula_tick_yaw(&s, in), up++;
    in.steer = 0;
    u32 down = 0;
    while (s.steer_state > 0.0f && down < 120) formula_tick_yaw(&s, in), down++;
    in.steer = 1;
    for (u32 t = 0; t < 30; t++) formula_tick_yaw(&s, in);
    in.steer = -1;
    u32 across = 0;
    while (s.steer_state > -1.0f && across < 120) formula_tick_yaw(&s, in), across++;
    CarState rest;
    car_reset(&rest, CarClass::Formula, Vec3(0, 0, 0), 0, ground_flat_plane());
    in = CarInput();
    in.steer = 1;
    u32 up_rest = 0;
    while (rest.steer_state < 1.0f && up_rest < 120) formula_tick_yaw(&rest, in), up_rest++;
    f32 t_up = (f32)up * CAR_DT, t_down = (f32)down * CAR_DT, t_across = (f32)across * CAR_DT;
    printf("    Formula Standard steering: to lock %.3f s, back %.3f s, lock to lock %.3f s; at rest to lock %.3f s\n", t_up,
           t_down, t_across, (f32)up_rest * CAR_DT);
    CHECK(t_up >= 0.07f && t_up <= 0.095f);
    CHECK(t_down >= 0.015f && t_down <= 0.03f);
    CHECK(t_across >= 0.15f && t_across <= 0.18f);
    CHECK(up_rest > up * 3 / 2);
    // Pads: dead zone 0.16, full at 0.92.
    CHECK(car_pad_steer(0.15f, Handling::Standard) == 0.0f);
    CHECK(car_pad_steer(-0.95f, Handling::Standard) == -1.0f);
    f32 mid = car_pad_steer(0.54f, Handling::Standard);
    CHECK(mid > 0.35f && mid < 0.45f);
    // FormulaBeta keeps its slower keyboard ramp (full in 0.2 s).
    f32 b = 0;
    for (u32 t = 0; t < 12; t++) b = car_keyboard_steer(b, 1, Handling::FormulaBeta);
    CHECK(b > 0.45f && b < 0.55f);
}

TEST(vehicle_standard_launch) {
    // docs/research/APEXDRAWN-DRIVING-MODEL.md 13: a key held through our 2 s countdown ends in the
    // window; no throttle bogs down (q 0.4); too many revs spin (traction help keeps 0.92).
    f32 rev = 0, cut = 0;
    for (u32 t = 0; t < 240; t++) rev = car_launch_rev(rev, 1, &cut);
    f32 q_good = car_launch_quality(rev, false);
    CHECK(rev > 0.6f && rev < 0.733f);
    CHECK(q_good > 0.95f);
    CHECK_NEAR(car_launch_quality(0, false), 0.4f, 1e-5f);
    CHECK(car_launch_quality(0.9f, false) < 0.8f);
    CHECK(car_launch_quality(0.9f, true) >= 0.92f);
    for (u32 t = 0; t < 360; t++) rev = car_launch_rev(rev, 1, &cut);
    CHECK(rev < 0.97f);  // the limiter cut
    // A bogged start costs time to 100 km/h; a good one almost none (model 1.72 / 1.88 / 2.54 s).
    Ground g = ground_flat_plane();
    f32 t100[3];
    const f32 q[3] = {1.0f, 0.88f, 0.4f};
    for (u32 k = 0; k < 3; k++) {
        CarState s;
        car_reset(&s, CarClass::Formula, Vec3(0, 0, 0), 0, g);
        car_launch(&s, q[k]);
        CarInput in;
        in.throttle = 1;
        t100[k] = -1;
        for (u32 t = 0; t < 120 * 10 && t100[k] < 0; t++) {
            car_step(&s, CarClass::Formula, Handling::Standard, ALL_ON, in, g);
            if (s.speed_kmh >= 100) t100[k] = (f32)s.tick * CAR_DT;
        }
    }
    printf("    Formula Standard 0-100 by launch quality 1 / 0.88 / 0.4: %.2f / %.2f / %.2f s\n", t100[0], t100[1], t100[2]);
    CHECK(t100[0] >= 1.6f && t100[0] <= 1.85f);
    CHECK(t100[1] >= 1.75f && t100[1] <= 2.0f);
    CHECK(t100[2] >= 2.35f && t100[2] <= 2.75f);
}

TEST(vehicle_formula_braking) {
    for (u32 hi = 0; hi < 2; hi++) {
        Handling h = (Handling)hi;
        f32 d = braking_distance(CarClass::Formula, h, 200, ALL_ON);
        Assists no_abs;
        no_abs.abs = false;
        f32 d2 = braking_distance(CarClass::Formula, h, 200, no_abs);
        printf("    Formula %s: 200-0 %.1f m with ABS, %.1f m without\n", handling_name(h), d, d2);
        CHECK(d > 20 && d < 120);
        CHECK(d2 >= d * 0.98f);
    }
}

TEST(vehicle_standard_never_locks_or_spins) {
    // User decision (2026-12-12): in Standard the brakes never lock (ABS setting or not), so braking keeps
    // the steering, and nothing spins the car out: the handbrake only drifts, at most 30 deg sideways.
    Ground g = ground_flat_plane();
    Assists no_abs;
    no_abs.abs = false;
    const CarClass classes[3] = {CarClass::Formula, CarClass::Kart, CarClass::Rally};
    const char* names[3] = {"Formula", "Kart", "Rally"};
    for (u32 ci = 0; ci < 3; ci++) {
        const CarClass c = classes[ci];
        CarState s;
        car_reset(&s, c, Vec3(0, 0, 0), 0, g);
        s.vel = car_forward(s) * (150.0f / 3.6f);
        CarInput in;
        in.brake = 1;
        in.steer = 1;
        Vec3 f0 = car_forward(s);
        bool locked = false;
        for (u32 t = 0; t < 120; t++) {
            car_step(&s, c, Handling::Standard, no_abs, in, g);
            locked = locked || s.lock_time > 0;
        }
        f32 turned = acosf(Clamp(dot(f0, car_forward(s)), -1.0f, 1.0f)) / DEG_TO_RAD;
        printf("    %s braking + full steer, no ABS: turned %.1f deg in 1 s\n", names[ci], turned);
        CHECK(!locked);
        CHECK(turned > 20.0f);

        // Handbrake + full steer + throttle for 4 s from 150 km/h: a drift, never a spin.
        car_reset(&s, c, Vec3(0, 0, 0), 0, g);
        s.vel = car_forward(s) * (150.0f / 3.6f);
        CarInput hb;
        hb.handbrake = true;
        hb.throttle = 1;
        hb.steer = 1;
        f32 max_slip = 0;
        for (u32 t = 0; t < 120 * 4; t++) {
            car_step(&s, c, Handling::Standard, no_abs, hb, g);
            Vec3 v(s.vel.x, 0, s.vel.z);
            f32 vl = length(v);
            if (vl > 3.0f) {
                f32 cosang = Clamp(dot(v, car_forward(s)) / vl, -1.0f, 1.0f);
                max_slip = Max(max_slip, acosf(cosang) / DEG_TO_RAD);
            }
        }
        printf("    %s handbrake drift: biggest slide angle %.1f deg\n", names[ci], max_slip);
        CHECK(max_slip < 31.0f);
    }
}

TEST(vehicle_standard_offroad_speed_cap) {
    // Off the road (grass, gravel) Standard cars are held to 60 km/h (user, 2026-12-12), even on full throttle.
    const CarClass classes[3] = {CarClass::Formula, CarClass::Kart, CarClass::Rally};
    const Surface surfaces[2] = {Surface::Grass, Surface::Gravel};
    for (u32 si = 0; si < 2; si++) {
        SurfaceGround sg = {surfaces[si]};
        Ground g = surface_plane(&sg);
        for (u32 ci = 0; ci < 3; ci++) {
            CarState s;
            car_reset(&s, classes[ci], Vec3(0, 0, 0), 0, g);
            s.vel = car_forward(s) * (200.0f / 3.6f);
            CarInput in;
            in.throttle = 1;
            f32 at2 = 0;
            for (u32 t = 0; t < 120 * 6; t++) {
                car_step(&s, classes[ci], Handling::Standard, Assists(), in, g);
                if (t == 120 * 2) at2 = s.speed_kmh;
            }
            printf("    offroad %u class %u: %.0f km/h after 2 s, %.1f km/h after 6 s\n", si, ci, at2, s.speed_kmh);
            CHECK(s.speed_kmh <= 60.5f);
        }
    }
}

TEST(vehicle_formula_cornering) {
    f32 gs = steady_lateral_g(CarClass::Formula, Handling::Standard, 200);
    f32 gb = steady_lateral_g(CarClass::Formula, Handling::FormulaBeta, 200);
    printf("    Formula steady lateral at 200 km/h: Standard %.2f g, Beta %.2f g\n", gs, gb);
    CHECK(gs >= 2.5f);
    CHECK(gb >= 3.5f);
}

TEST(vehicle_kart_and_rally) {
    Ground g = ground_flat_plane();
    f32 kv = top_speed(CarClass::Kart, Handling::Standard);
    f32 kvb = top_speed(CarClass::Kart, Handling::FormulaBeta);
    SurfaceGround dirt = {Surface::Dirt};
    Ground gd = surface_plane(&dirt);
    f32 r100 = time_to(CarClass::Rally, Handling::Standard, gd, 100);
    f32 r100b = time_to(CarClass::Rally, Handling::FormulaBeta, gd, 100);
    f32 r100a = time_to(CarClass::Rally, Handling::Standard, g, 100);
    printf("    Kart top %.1f / %.1f km/h; Rally 0-100 on dirt %.2f / %.2f s (asphalt %.2f s)\n", kv, kvb, r100,
           r100b, r100a);
    // Standard: the model's kart (64 x 0.58 m/s = 134 km/h) and rally2 rows (dirt: power x 0.82).
    CHECK(kv >= 130 && kv <= 136);
    CHECK(kvb >= 90 && kvb <= 130);
    CHECK(r100 >= 2.5f && r100 <= 3.2f);
    CHECK(r100a >= 1.8f && r100a <= 2.4f);
    CHECK(r100b >= 3.5f && r100b <= 6.0f);
}

namespace {

// Small deterministic generator for test inputs (xorshift32).
struct TestRng {
    u32 x;
    u32 next() {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        return x;
    }
    f32 unit() { return (f32)(next() >> 8) / 16777216.0f; }
};

CarInput random_input(TestRng* r) {
    CarInput in;
    u32 k = r->next() % 4;
    in.steer = k == 0 ? -1.0f : (k == 1 ? 1.0f : r->unit() * 2.0f - 1.0f);
    in.throttle = (r->next() & 1) ? 1.0f : r->unit();
    in.brake = (r->next() % 3 == 0) ? 1.0f : 0.0f;
    in.handbrake = r->next() % 7 == 0;
    u32 sh = r->next() % 10;
    in.shift = sh == 0 ? 1 : (sh == 1 ? -1 : 0);
    return in;
}

// Runs `seconds` of random inputs (a new input every few ticks); returns the final hash.
u64 run_random(CarClass c, Handling h, const Assists& a, const Ground& g, u32 seed, f32 seconds, bool* finite) {
    CarState s;
    car_reset(&s, c, Vec3(0, 0, 0), 0.3f, g);
    TestRng r = {seed};
    CarInput in;
    *finite = true;
    u32 ticks = (u32)(seconds * 120.0f);
    for (u32 t = 0; t < ticks; t++) {
        if (t % 9 == 0) in = random_input(&r);
        car_step(&s, c, h, a, in, g);
        if (!state_finite(s)) {
            *finite = false;
            break;
        }
    }
    return car_state_hash(s);
}

}  // namespace

TEST(vehicle_random_inputs_stay_finite) {
    Ground g = ground_flat_plane();
    SurfaceGround grass = {Surface::Gravel};
    Ground gg = surface_plane(&grass);
    for (u32 c = 0; c < (u32)CarClass::Count; c++) {
        for (u32 hi = 0; hi < 2; hi++) {
            for (u32 ai = 0; ai < 2; ai++) {
                Assists a;
                if (ai) a.auto_gears = a.abs = a.traction = a.stability = a.steering_help = false;
                bool ok1, ok2;
                run_random((CarClass)c, (Handling)hi, a, g, 1234 + c * 7 + hi * 3 + ai, 60, &ok1);
                run_random((CarClass)c, (Handling)hi, a, gg, 99 + c, 20, &ok2);
                CHECK(ok1);
                CHECK(ok2);
            }
        }
    }
}

TEST(vehicle_determinism) {
    Ground g = ground_flat_plane();
    for (u32 c = 0; c < (u32)CarClass::Count; c++) {
        bool ok;
        u64 h1 = run_random((CarClass)c, Handling::FormulaBeta, ALL_ON, g, 777, 30, &ok);
        u64 h2 = run_random((CarClass)c, Handling::FormulaBeta, ALL_ON, g, 777, 30, &ok);
        u64 h3 = run_random((CarClass)c, Handling::FormulaBeta, ALL_ON, g, 778, 30, &ok);
        CHECK(h1 == h2);
        CHECK(h1 != h3);
        u64 s1 = run_random((CarClass)c, Handling::Standard, ALL_ON, g, 31, 30, &ok);
        u64 s2 = run_random((CarClass)c, Handling::Standard, ALL_ON, g, 31, 30, &ok);
        CHECK(s1 == s2);
    }
}

TEST(vehicle_standard_recovers_from_full_lock) {
    Ground g = ground_flat_plane();
    for (u32 c = 0; c < (u32)CarClass::Count; c++) {
        CarClass cc = (CarClass)c;
        f32 kmh = cc == CarClass::Kart ? 100.0f : 150.0f;
        for (f32 dir = -1; dir <= 1; dir += 2) {
            for (u32 hold_s = 1; hold_s <= 3; hold_s += 2) {
                CarState s;
                car_reset(&s, cc, Vec3(0, 0, 0), 0, g);
                CarInput in;
                in.throttle = 1;
                for (u32 t = 0; t < 120 * 30 && s.speed_kmh < kmh; t++) car_step(&s, cc, Handling::Standard, ALL_ON, in, g);
                f32 max_slip = 0;
                in.throttle = 0.6f;
                for (u32 t = 0; t < 120 * (hold_s + 4); t++) {
                    in.steer = t < 120 * hold_s ? dir : 0.0f;
                    car_step(&s, cc, Handling::Standard, ALL_ON, in, g);
                    max_slip = Max(max_slip, fabsf(car_body_slip(s)));
                }
                f32 yaw_rate = fabsf(dot(s.ang_vel, car_up(s)));
                if (dir > 0 && hold_s == 3)
                    printf("    %s Standard full lock %u s at %.0f km/h: max body slip %.1f deg, end yaw rate %.3f\n",
                           car_params(cc).name, hold_s, kmh, max_slip * RAD_TO_DEG, yaw_rate);
                CHECK(max_slip < 90 * DEG_TO_RAD);
                CHECK(max_slip < 25 * DEG_TO_RAD);  // in practice it never gets close
                CHECK(yaw_rate < 0.1f);
                CHECK(s.speed_kmh > 30);
            }
        }
    }
}

TEST(vehicle_walls_stop_the_car) {
    Ground g = ground_flat_plane();
    g.wall = wall_x;
    for (u32 c = 0; c < (u32)CarClass::Count; c++) {
        CarClass cc = (CarClass)c;
        f32 radius = car_params(cc).body_width * 0.5f;
        for (u32 k = 0; k < 3; k++) {
            f32 angle = k == 0 ? 0.0f : (k == 1 ? 30 * DEG_TO_RAD : 75 * DEG_TO_RAD);  // 0 = head on
            CarState s;
            car_reset(&s, cc, Vec3(WALL_X - 30.0f, 0, 0), PI * 0.5f - angle, g);
            f32 v = 350.0f / 3.6f;
            s.vel = car_forward(s) * v;
            for (u32 i = 0; i < 4; i++) s.wheel[i].spin_rate = v / car_params(cc).wheel_radius_front;
            CarInput in;
            in.throttle = 1;
            f32 max_x = -1e9f;
            f32 vx_after = 1e9f;  // velocity into the wall at the end of the first contact tick
            f32 speed_after = 0;
            Assists man;  // manual gears: holding the brake must not select reverse
            man.auto_gears = false;
            for (u32 t = 0; t < 120 * 3; t++) {
                car_step(&s, cc, Handling::Standard, man, in, g);
                Vec3 circ[3];
                car_body_circles(s, cc, circ);
                for (u32 i = 0; i < 3; i++) max_x = Max(max_x, circ[i].x + radius);
                if (s.wall_contact && vx_after > 1e8f) {
                    vx_after = s.vel.x;
                    speed_after = length(s.vel);
                    in.throttle = 0;  // let it settle
                    in.brake = 1;
                }
            }
            CHECK(vx_after < 1e8f);  // touched
            CHECK(state_finite(s));
            CHECK(max_x < WALL_X + 0.35f);  // at most one substep of travel into the wall
            CHECK(s.pos.x < WALL_X);
            if (k == 0) CHECK(vx_after <= 0.5f);  // head on: bounced back
            CHECK(speed_after < v);  // friction and restitution take energy
            CHECK(s.vel.x < 0.5f);  // not moving into the wall (a glancing hit keeps sliding along it)
        }
    }
}

TEST(vehicle_offtrack_slows_the_car) {
    // Coast from 150 km/h for 1.5 s on each surface: grass and gravel must cost clearly more.
    f32 end[(u32)Surface::Count];
    for (u32 sf = 0; sf < (u32)Surface::Count; sf++) {
        SurfaceGround sg = {(Surface)sf};
        Ground g = surface_plane(&sg);
        CarState s;
        car_reset(&s, CarClass::Formula, Vec3(0, 0, 0), 0, g);
        f32 v = 150.0f / 3.6f;
        s.vel = car_forward(s) * v;
        for (u32 i = 0; i < 4; i++) s.wheel[i].spin_rate = v / 0.36f;
        s.gear = 0;  // neutral, manual: no engine braking
        Assists man;
        man.auto_gears = false;
        CarInput in;
        for (u32 t = 0; t < 180; t++) car_step(&s, CarClass::Formula, Handling::Standard, man, in, g);
        end[sf] = s.speed_kmh;
    }
    printf("    Coast 150 km/h for 1.5 s: asphalt %.0f, kerb %.0f, grass %.0f, gravel %.0f, dirt %.0f km/h\n",
           end[0], end[1], end[2], end[3], end[4]);
    // Standard (the model's harsh grass and runoff): both cost far more than the road; kerbs a little.
    CHECK(end[(u32)Surface::Grass] < end[(u32)Surface::Asphalt] - 40);
    CHECK(end[(u32)Surface::Gravel] < end[(u32)Surface::Asphalt] - 40);
    CHECK(end[(u32)Surface::Kerb] < end[(u32)Surface::Asphalt]);
    CHECK(surface_info(Surface::Grass).grip < surface_info(Surface::Asphalt).grip);
    CHECK(surface_info(Surface::Gravel).grip < surface_info(Surface::Grass).grip);
}

TEST(vehicle_gears_reverse_and_handbrake) {
    Ground g = ground_flat_plane();
    // Auto: holding the brake at a standstill selects reverse and drives backwards.
    CarState s;
    car_reset(&s, CarClass::Rally, Vec3(0, 0, 0), 0, g);
    CarInput in;
    in.brake = 1;
    for (u32 t = 0; t < 240; t++) car_step(&s, CarClass::Rally, Handling::Standard, ALL_ON, in, g);
    CHECK(s.gear == -1);
    CHECK(s.speed_kmh < -3);
    in.brake = 0;
    in.throttle = 1;
    for (u32 t = 0; t < 360; t++) car_step(&s, CarClass::Rally, Handling::Standard, ALL_ON, in, g);
    CHECK(s.gear >= 1);
    CHECK(s.speed_kmh > 10);
    // Manual: shifts only when asked.
    Assists man;
    man.auto_gears = false;
    car_reset(&s, CarClass::Formula, Vec3(0, 0, 0), 0, g);
    in = CarInput();
    in.throttle = 1;
    for (u32 t = 0; t < 600; t++) car_step(&s, CarClass::Formula, Handling::Standard, man, in, g);
    CHECK(s.gear == 1);
    CHECK(s.rpm > 11500);
    in.shift = 1;
    car_step(&s, CarClass::Formula, Handling::Standard, man, in, g);
    CHECK(s.gear == 2);
    // Auto gears reach a high gear at speed.
    car_reset(&s, CarClass::Formula, Vec3(0, 0, 0), 0, g);
    in = CarInput();
    in.throttle = 1;
    for (u32 t = 0; t < 120 * 20; t++) car_step(&s, CarClass::Formula, Handling::Standard, ALL_ON, in, g);
    CHECK(s.gear == 8);
    // Handbrake at speed rotates the rally car.
    car_reset(&s, CarClass::Rally, Vec3(0, 0, 0), 0, g);
    in = CarInput();
    in.throttle = 1;
    for (u32 t = 0; t < 120 * 30 && s.speed_kmh < 80; t++) car_step(&s, CarClass::Rally, Handling::FormulaBeta, ALL_ON, in, g);
    Assists loose = ALL_ON;
    loose.stability = false;
    in.throttle = 0;
    in.steer = 0.6f;
    in.handbrake = true;
    f32 max_slip = 0;
    for (u32 t = 0; t < 90; t++) {
        car_step(&s, CarClass::Rally, Handling::FormulaBeta, loose, in, g);
        max_slip = Max(max_slip, fabsf(car_body_slip(s)));
    }
    printf("    Rally handbrake turn at 80 km/h: body slip %.1f deg\n", max_slip * RAD_TO_DEG);
    CHECK(max_slip > 10 * DEG_TO_RAD);
    CHECK(state_finite(s));
}

TEST(vehicle_telemetry_row) {
    Ground g = ground_flat_plane();
    CarState s;
    car_reset(&s, CarClass::Formula, Vec3(0, 0, 0), 0, g);
    CarInput in;
    in.throttle = 1;
    car_step(&s, CarClass::Formula, Handling::FormulaBeta, ALL_ON, in, g);
    StrBuf head, row;
    car_telemetry_header(&head);
    car_telemetry_row(s, in, &row);
    u32 ch = 0, cr = 0;
    for (usize i = 0; i < head.len(); i++) ch += head.c_str()[i] == ',';
    for (usize i = 0; i < row.len(); i++) cr += row.c_str()[i] == ',';
    CHECK(ch == cr);
    CHECK(ch > 40);
    CHECK(row.c_str()[row.len() - 1] == '\n');
}

namespace {

struct LapResult {
    bool finished;
    f32 time, max_offset, inside_share, length;
};

LapResult autopilot_lap(TrackGenerator gen, u32 seed, CarClass cc, Handling h) {
    TrackDoc doc;
    track_generate(gen, seed, &doc);
    TrackShape sh;
    track_build(doc, &sh);
    Ground g = ground_flat_plane();
    Autopilot ap;
    autopilot_init(&ap, sh.pts.data, sh.pts.count, sh.closed, doc.width_m, cc);
    ap.handling = h;
    autopilot_plan(&ap);
    Vec2 p0, d0;
    autopilot_sample(ap, 0, &p0, &d0);
    CarState s;
    car_reset(&s, cc, Vec3(p0.x, 0, p0.y), atan2f(d0.x, d0.y), g);
    LapResult r = {false, 0, 0, 0, ap.length};
    u32 inside = 0, ticks = 0;
    f32 limit = doc.width_m * 0.5f + 1.0f;
    for (u32 t = 0; t < 120 * 600; t++) {
        CarInput in = autopilot_drive(&ap, s);
        car_step(&s, cc, h, ap.assists, in, g);
        ticks++;
        f32 off = fabsf(ap.offset);
        r.max_offset = Max(r.max_offset, off);
        inside += off <= limit ? 1 : 0;
        if (ap.travelled >= ap.length) {
            r.finished = true;
            break;
        }
    }
    r.time = (f32)ticks * CAR_DT;
    r.inside_share = ticks ? (f32)inside / (f32)ticks : 0.0f;
    return r;
}

}  // namespace

TEST(vehicle_autopilot_laps) {
    struct Case {
        TrackGenerator gen;
        u32 seed;
        CarClass car;
        const char* name;
    } cases[] = {{TrackGenerator::GrandPrix, 3, CarClass::Formula, "GP seed 3, Formula"},
                 {TrackGenerator::Kart, 5, CarClass::Kart, "Kart seed 5, Kart"}};
    for (const Case& k : cases) {
        for (u32 hi = 0; hi < 2; hi++) {
            LapResult r = autopilot_lap(k.gen, k.seed, k.car, (Handling)hi);
            f32 avg_kmh = r.length / Max(r.time, 0.01f) * 3.6f;
            printf("    %s %s: %s in %.2f s (%.0f m, avg %.1f km/h), max offset %.2f m, inside %.1f %%\n", k.name,
                   handling_name((Handling)hi), r.finished ? "lap" : "NOT FINISHED", r.time, r.length, avg_kmh,
                   r.max_offset, r.inside_share * 100.0f);
            CHECK(r.finished);
            CHECK(r.inside_share >= 0.95f);
            if (k.car == CarClass::Formula) CHECK(avg_kmh > 120 && avg_kmh < 260);
            else CHECK(avg_kmh > 40 && avg_kmh < 100);
        }
    }
}
