// Tests for the vehicle simulation and the autopilot: performance targets on a flat plane, stability,
// robustness, walls and determinism (docs/research/F1-25-DRIVING.md section 6.2, PLAN.md phase 4).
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
        CHECK(t100 >= 2.0f && t100 <= 3.5f);
        CHECK(vmax >= 280 && vmax <= 350);
    }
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
    CHECK(kv >= 90 && kv <= 130);
    CHECK(kvb >= 90 && kvb <= 130);
    CHECK(r100 >= 3.5f && r100 <= 6.0f);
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
    // Coast from 150 km/h for 3 s on each surface: grass and gravel must cost clearly more.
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
        for (u32 t = 0; t < 360; t++) car_step(&s, CarClass::Formula, Handling::Standard, man, in, g);
        end[sf] = s.speed_kmh;
    }
    printf("    Coast 150 km/h for 3 s: asphalt %.0f, kerb %.0f, grass %.0f, gravel %.0f, dirt %.0f km/h\n",
           end[0], end[1], end[2], end[3], end[4]);
    CHECK(end[(u32)Surface::Grass] < end[(u32)Surface::Asphalt] - 10);
    CHECK(end[(u32)Surface::Gravel] < end[(u32)Surface::Grass] - 10);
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
