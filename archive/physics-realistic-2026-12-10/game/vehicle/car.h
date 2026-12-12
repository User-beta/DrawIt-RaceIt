// Vehicle simulation: one rigid body on four raycast spring/damper wheels, per-wheel tyre forces from
// slip ratio and slip angle, aero, engine, gears, differential, brakes and the on/off assists.
//
// The model runs at a fixed 120 Hz tick (car_step = exactly one tick, split into CAR_SUBSTEPS internal
// steps). It is driven only by CarInput, so the same inputs from the same CarState give bit-identical
// results in the same build (ghosts, replays, LAN). Nothing here reads the clock, the OS or a random
// source, and every field of CarState is initialised.
//
// Coordinates: metres, right-handed, +Y up. A car's local frame has +Z forward, +Y up and +X to the
// driver's LEFT (so right = forward x up = local -X). Heading 0 faces world +Z; a positive heading
// turns the nose towards world +X (a positive rotation about +Y).
//
// Signs used in the state: steering, slip angles and lateral g are positive to the driver's right.
//
// Handling levels (docs/PLAN.md "Formula handling (beta)"): Standard and FormulaBeta run the same code
// with different parameter sets and helpers. Left out on purpose: tyre temperatures, brake lock-ups,
// energy deploy, graded assists and steering-filter settings.
#pragma once

#include "../../engine/base/str.h"
#include "ground.h"

constexpr f32 CAR_DT = 1.0f / 120.0f;  // one car_step
constexpr u32 CAR_SUBSTEPS = 4;        // internal steps per tick (stiff springs, tyres, wall checks)
constexpr u32 CAR_MAX_GEARS = 8;

// Per 120 Hz tick; this is all LAN sends. Device shaping (keyboard ramps, pad curves) happens before.
struct CarInput {
    f32 steer = 0;           // -1 left .. +1 right
    f32 throttle = 0;        // 0..1
    f32 brake = 0;           // 0..1
    bool handbrake = false;
    i8 shift = 0;            // +1 up, -1 down, 0 none (manual gears only)
};

enum class Handling : u8 { Standard, FormulaBeta };

// All simple on/off.
//  auto_gears    smooth automatic gearbox; with it, holding brake at a standstill selects reverse and
//                in reverse the throttle and brake pedals swap.
//  abs           brake slip held at the tyre's peak (off: slip may reach CAR_NO_LOCK_SLIP, which gives
//                less braking and steering, but the wheels never lock).
//  traction      driven-wheel slip capped near the peak by cutting torque smoothly.
//  stability     yaw-rate damping and a body slip limit (Standard also has a milder built-in version).
//  steering_help speed-sensitive steering lock, steering aimed at the front tyres' peak slip angle,
//                and gentle countersteer.
struct Assists {
    bool auto_gears = true, abs = true, traction = true, stability = true, steering_help = true;
};

enum class CarClass : u8 { Formula, Kart, Rally, Count };
// Formula = our open-wheel single-seater; Kart for kart tracks; Rally = a light AWD hatch for stages.

constexpr f32 CAR_NO_LOCK_SLIP = 0.25f;  // brake slip ratio limit without ABS (lock-ups are left out)

enum class Drive : u8 { Rear, All };

struct TyreParams {
    f32 mu_lat, mu_long;     // peak friction at load_ref
    f32 load_ref;            // N
    f32 load_sens;           // friction lost per N above load_ref (0 = no load sensitivity)
    f32 mu_min;              // load sensitivity never goes below this
    f32 slip_angle_peak;     // rad
    f32 slip_ratio_peak;
    f32 shape;               // curve shape Q in sin(Q * atan(S * x)), about 1.9
    f32 slide;               // share of the peak left when sliding far past it (0.85-0.95)
    f32 rear_grip;           // rear axle friction multiplier (> 1 = more stable)
};

// Everything that defines a car class. All lengths in metres, masses in kg, forces in N.
struct CarParams {
    const char* name;
    // Body. The CoG is CarState.pos; the axles are wheelbase * (1 - weight_front) ahead of it and
    // wheelbase * weight_front behind it.
    f32 mass;
    f32 inertia_pitch, inertia_yaw, inertia_roll;  // kg m^2 about local X, Y, Z through the CoG
    f32 cog_height;          // CoG above flat ground at rest
    f32 force_height;        // tyre forces act this far above the contact patch (roll-centre height)
    f32 wheelbase;
    f32 weight_front;        // static front weight share
    f32 track_front, track_rear;                // between wheel centres
    f32 wheel_radius_front, wheel_radius_rear;
    f32 wheel_width_front, wheel_width_rear;    // for rendering
    f32 wheel_inertia_front, wheel_inertia_rear;
    // Outer body box for rendering and walls: body_width x body_length, centred on the middle of the
    // wheelbase, from body_floor to body_height above flat ground at rest. Walls use 3 circles of radius
    // body_width / 2 along it (car_body_circles).
    f32 body_length, body_width, body_height, body_floor;
    // Suspension (wheel rates).
    f32 spring_front, spring_rear;  // N/m
    f32 damping_ratio;
    f32 droop;                      // extension available below the static position
    f32 bump_gap_front, bump_gap_rear;  // compression from static before the bump stop
    f32 bump_rate;                  // N/m of the bump stop
    f32 plank_front, plank_rear;    // static floor height at the axles (formula floor; 0 = none)
    f32 rolling_resistance;         // x load
    // Aero.
    f32 cla, cda;                   // m^2
    f32 aero_balance_low, aero_balance_high;  // front share of downforce at 0 and 300 km/h
    f32 standard_downforce;         // share of cla used by Standard handling
    // Engine and gearbox.
    f32 power_rpm[6], power_kw[6];  // power curve points (linear between them)
    f32 idle_rpm, launch_rpm, limiter_rpm;
    f32 engine_inertia;             // kg m^2 at the crank
    f32 engine_brake;               // N m at the crank off throttle
    f32 driveline_eff;
    u32 gear_count;
    f32 gear_ratio[CAR_MAX_GEARS];  // overall engine : wheel
    f32 reverse_ratio;
    f32 upshift_rpm;                // auto: shift up here
    f32 downshift_rpm;              // auto: shift down when the lower gear would be at or below this
    u32 shift_ticks;                // torque cut per shift
    Drive drive;
    f32 front_torque;               // AWD: front share of drive torque
    f32 diff_lock_power, diff_lock_coast;  // limited-slip lock 0 (open) .. 1 (solid axle)
    // Brakes.
    f32 brake_force;                // at the contact patches, all wheels, full pedal
    f32 brake_front;                // balance
    f32 brake_ramp;                 // s from 0 to full force at full pedal
    f32 handbrake_torque;           // N m per rear wheel
    // Steering (road-wheel angles, rad).
    f32 max_lock;                   // at low speed (and always without steering help)
    f32 high_speed_lock;            // with steering help, reached at high_speed_kmh
    f32 high_speed_kmh;
    f32 steer_rate;                 // rad/s the road wheels can turn
    // Tyres.
    TyreParams tyre_standard, tyre_beta;
    f32 loose_surface;              // 0..1 share of the off-asphalt grip loss this car suffers
    f32 top_speed_kmh;              // rough, for AI and the interface
};

const CarParams& car_params(CarClass c);

struct WheelState {
    Vec3 pos;                 // world, wheel centre
    f32 steer_angle = 0;      // road-wheel angle, rad, positive = turned right (render: rotate the wheel
                              // by -steer_angle about the car's up axis)
    f32 spin_angle = 0;       // rad, rotation about the car's local +X axis, grows when rolling forward
    f32 spin_rate = 0;        // rad/s, positive rolling forward
    f32 compression = 0;      // m of spring compression (static = weight on the spring / rate)
    f32 slip_ratio = 0;       // (wheel speed - ground speed) / ground speed
    f32 slip_angle = 0;       // rad, relaxed (filtered) value the tyre uses; positive = sliding right
    f32 load = 0;             // N, normal load
    Surface surface = Surface::Asphalt;
    bool contact = false;
    // Extra outputs for telemetry and sound.
    f32 fx = 0, fy = 0;       // tyre force along the wheel's forward / right direction, N
    f32 grip = 1;             // surface grip multiplier in use
    bool abs_active = false;  // brake slip limit was holding this wheel
};

struct CarState {
    Vec3 pos;                 // world, centre of mass
    Quat rot;                 // body -> world
    Vec3 vel;                 // world, m/s
    Vec3 ang_vel;             // world, rad/s
    WheelState wheel[4];      // FL, FR, RL, RR
    i32 gear = 1;             // -1 R, 0 N, 1..n
    f32 rpm = 0;
    f32 speed_kmh = 0;        // forward speed (negative when reversing)
    f32 steer_applied = 0;    // front road-wheel angle / max_lock, -1..1 (right positive)
    f32 throttle_applied = 0; // after the throttle map and traction help, 0..1
    f32 brake_applied = 0;    // pedal after the brake ramp, 0..1
    u32 tick = 0;
    // Internal state (part of the simulation; hashed).
    u32 shift_timer = 0;      // ticks of torque cut left
    u32 shift_cooldown = 0;   // auto gears: ticks before the next automatic shift
    u32 reverse_timer = 0;    // auto gears: ticks spent stopped with the brake held
    // Outputs for telemetry, HUD and sound (recomputed every tick).
    f32 g_lat = 0, g_long = 0, g_vert = 0;  // acceleration in g, lateral positive to the right
    f32 tc_cut = 0;           // share of drive torque removed by traction help
    f32 stability_moment = 0; // N m yaw moment added by the stability helpers (right positive)
    f32 downforce = 0, drag = 0;   // N
    f32 aero_balance = 0;     // front share of downforce
    f32 plank_height = 0;     // m, front floor height (formula)
    bool plank_contact = false;
    bool wall_contact = false;     // touched a wall this tick
    f32 wall_impact = 0;      // m/s of speed into the wall removed this tick (for sound / damage)
    bool shifted = false;     // a gear change started this tick
    i32 wheels_on_ground = 0;
};

// Places the car at rest at pos (XZ; Y is only a layer hint): wheels on the ground at their static
// compression, gear 1, everything else zero.
void car_reset(CarState* s, CarClass c, Vec3 pos, f32 heading, const Ground& ground);
// Exactly one 1/120 s tick.
void car_step(CarState* s, CarClass c, Handling h, const Assists& a, const CarInput& in, const Ground& ground);
// Hash of every simulated field (outputs excluded), for determinism checks and desync detection.
u64 car_state_hash(const CarState& s);

// Car axes in world space.
Vec3 car_forward(const CarState& s);
Vec3 car_right(const CarState& s);
Vec3 car_up(const CarState& s);
f32 car_heading(const CarState& s);   // radians, same convention as car_reset
// Body slip angle (rad): direction of travel relative to the nose, positive = moving to the right.
f32 car_body_slip(const CarState& s);
// World centres of the 3 wall circles (radius car_params(c).body_width / 2), rear to front.
void car_body_circles(const CarState& s, CarClass c, Vec3 out[3]);

// Steering input (-1..1) that asks the car for this front road-wheel angle (rad, right positive) in
// its present state, i.e. the inverse of the car's steering model (used by the autopilot / AI).
f32 car_steer_for_angle(const CarState& s, CarClass c, Handling h, const Assists& a, f32 angle);
// Rough limits on flat asphalt for AI speed plans (m/s^2): steady cornering and full braking at a
// forward speed (m/s), with downforce and load sensitivity, without driver margin.
f32 car_max_lateral_accel(CarClass c, Handling h, f32 speed);
f32 car_max_brake_decel(CarClass c, Handling h, f32 speed);

// Telemetry CSV (docs/research/F1-25-DRIVING.md 6.1, a subset). Each call appends one line with '\n'.
void car_telemetry_header(StrBuf* out);
void car_telemetry_row(const CarState& s, const CarInput& in, StrBuf* out);
