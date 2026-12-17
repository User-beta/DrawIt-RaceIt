// Vehicle simulation, two handling levels in one deterministic 120 Hz core (docs/PLAN.md "Formula
// handling (beta)"):
//
//  Standard     the arcade model, built the way docs/research/APEXDRAWN-DRIVING-MODEL.md describes
//               ApexDrawn's driving (all code is ours, written from that description): the car is one
//               point with a heading. Speed follows a drive law that settles exactly at the class's top
//               speed, plus coast, brake, reverse and handbrake terms (section 4). Steering is smoothed
//               at fixed rates and asks for a road-wheel angle whose lock shrinks with speed so that full
//               lock is exactly the grip budget (section 5); the budget grows at low speed and while a
//               steer is held. The velocity turns rigidly with the heading, so there is no slip unless a
//               looseness source (handbrake, brake lock without ABS, a class's drift tendency, wall hits)
//               injects sideways speed, which then decays. Gears are only speed bands for the HUD and the
//               sound (manual gears add a rev limiter). Ground following with air time and landings
//               (section 11), impulse walls (section 9) and the launch window (section 13).
//  FormulaBeta  the realistic model: one rigid body on four raycast spring/damper wheels, per-wheel tyre
//               forces from slip ratio and slip angle, aero, engine, gears, differential, brakes and the
//               on/off assists (the code archived in archive/physics-realistic-2026-12-10, unchanged).
//
// car_step = exactly one tick (Standard moves in CAR_SUBSTEPS parts for the wall checks; FormulaBeta
// splits it into CAR_SUBSTEPS internal steps). It is driven only by CarInput, so the same inputs from
// the same CarState give bit-identical results in the same build (ghosts, replays, LAN). Nothing here
// reads the clock, the OS or a random source, and every field of CarState is initialised.
//
// Coordinates: metres, right-handed, +Y up. A car's local frame has +Z forward, +Y up and +X to the
// driver's LEFT (so right = forward x up = local -X). Heading 0 faces world +Z; a positive heading
// turns the nose towards world +X (a positive rotation about +Y), so a right turn is a falling heading.
//
// Signs used in the state: steering, slip angles and lateral g are positive to the driver's right.
//
// Left out on purpose: tyre temperatures, energy deploy, graded assists and steering-filter
// settings. Standard leaves out ApexDrawn's weather, puddles, tyre wear, damage, slipstream / DRS,
// car-car contacts and rollovers (our game has no rain and one car so far).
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

// All simple on/off. FormulaBeta:
//  auto_gears    smooth automatic gearbox; with it, holding brake at a standstill selects reverse and
//                in reverse the throttle and brake pedals swap.
//  abs           brake slip held at the tyre's peak (off: slip may reach CAR_NO_LOCK_SLIP, which gives
//                less braking and steering, but the wheels never lock).
//  traction      driven-wheel slip capped near the peak by cutting torque smoothly.
//  stability     yaw-rate damping and a body slip limit.
//  steering_help speed-sensitive steering lock, steering aimed at the front tyres' peak slip angle,
//                and gentle countersteer.
// Standard (as ApexDrawn's assists, docs/research/APEXDRAWN-DRIVING-MODEL.md 6):
//  auto_gears    gear = the speed band, holding the brake below 0.6 m/s for 0.35 s drives backwards;
//                off: the player shifts, each gear has a rev limiter, low gears brake harder and pull
//                weakly below their band, reverse is a gear (shift down at a standstill).
//  abs           only stops the brake lock: without it, more than 55 % brake for 0.55 s above 6 m/s
//                locks the wheels (x 0.55 brake force, the rear goes loose as with the handbrake)
//                until the pedal comes up or the car stops (ours: reversing never locks).
//  traction      only at the start: a launch with too many revs keeps at least 0.92 quality (dry
//                tracks have no other use for it).
//  stability, steering_help  nothing (the speed-sensitive steering lock is always on).
struct Assists {
    bool auto_gears = true, abs = true, traction = true, stability = true, steering_help = true;
};

enum class CarClass : u8 { Formula, Kart, Rally, Count };
// Formula = our open-wheel single-seater; Kart for kart tracks; Rally = a light AWD hatch for stages.

constexpr f32 CAR_NO_LOCK_SLIP = 0.25f;  // brake slip ratio limit without ABS (lock-ups are left out)

enum class Drive : u8 { Rear, All };

// Standard handling of one class: the per-car multipliers of the written model
// (docs/research/APEXDRAWN-DRIVING-MODEL.md 14.1-14.2; the names are ours). Formula uses their formula
// row, Kart their kart row, Rally their rally2 row with its drift tendency (5.3). Camera multipliers
// (12): the formula car has none and uses the defaults.
//
//            power  top   grip  turn_in front  slow_lock loose drift  mass  gears  cam back / up
//  Formula   1.26   1.2   1.42  1.77    1.45   0.28      0     0      0.78  8      1 / 1
//  Kart      0.94   0.58  1.05  0.55    0.58   0.28      0     0      0.42  1      0.45 / 0.52
//  Rally     1.08   0.94  1.06  1.70    1.42   0.38      0     0.5    0.94  5      1 / 1
//
// What they give on dry asphalt (base values in car.cpp: top 64 m/s, standing push 14 m/s^2, brake
// 19 m/s^2, lateral budget 21.4 m/s^2, steering 7 / 26 per s):
//  Formula  top 276 km/h, 17.6 m/s^2 off the line, budget 30.4 m/s^2 (43 with a held steer), steering
//           12.4 / s to lock and 46 / s back
//  Kart     top 134 km/h, 13.2 m/s^2, budget 22.5 m/s^2, steering 3.9 / s and 14 / s
//  Rally    top 217 km/h, 15.1 m/s^2, budget 22.7 m/s^2 (dirt x 0.58), steering 11.9 / s and 44 / s
struct StandardParams {
    f32 power;        // x the standing push
    f32 top;          // x the top speed (and the gear bands)
    f32 grip;         // x the lateral budget and the slide decay
    f32 turn_in;      // x the steering rates
    f32 front;        // x the front share of the slide decay
    f32 slow_lock;    // steering lock left at walking pace (full lock above about 0.4 x top speed)
    f32 loose;        // lowers the over-demand slide threshold (0 = never from steering alone)
    f32 drift;        // drift tendency: big steering angles loosen the rear like a light handbrake
    f32 mass;         // relative (1 = ApexDrawn's GT); only for car-car contacts (none yet)
    u32 gears;        // speed bands for the HUD, the sound and manual gears
    f32 cam_back, cam_up;  // chase camera distance and height multipliers
};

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
    f32 top_speed_kmh;              // rough, for AI and the interface (FormulaBeta)
    StandardParams standard;        // Standard handling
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
    f32 steer_applied = 0;    // front road-wheel angle / max_lock, -1..1 (right positive; Standard: the
                              // shaped steering, its share of the speed-dependent lock)
    f32 throttle_applied = 0; // after the throttle map and traction help, 0..1
    f32 brake_applied = 0;    // pedal after the brake ramp, 0..1
    u32 tick = 0;
    // Internal state (part of the simulation; hashed).
    u32 shift_timer = 0;      // ticks of torque cut left
    u32 shift_cooldown = 0;   // auto gears: ticks before the next automatic shift
    u32 reverse_timer = 0;    // auto gears: ticks spent stopped with the brake held
    // Standard only (docs/research/APEXDRAWN-DRIVING-MODEL.md 3-5, 9, 11, 13):
    f32 steer_state = 0;      // smoothed steering, -1..1 right positive (before the shaping)
    f32 hold_time = 0;        // s the steering input has been held to one side (grip bonus)
    i32 hold_dir = 0;         // -1, 0, +1: that side
    f32 loose = 0;            // 0..1 rear-loose amount (handbrake, brake lock, drift tendency), filtered
    f32 drift = 0;            // 0..1 slide amount (raises the yaw cap, lowers the rear's recovery)
    f32 lock_time = 0;        // s the brake has been held hard without ABS (locks at 0.55 s)
    f32 slide = 0;            // s of post-impact looseness left (walls, landings), at most 1.7
    f32 spin = 0;             // rad/s heading rate from impacts (positive = nose to the left)
    f32 ground_vy = 0;        // m/s the ground's vertical speed under the car, filtered
    f32 kerb_lift = 0;        // m the kerbs under the wheels raise the body (last tick)
    f32 air_time = 0;         // s in the air
    f32 air_yaw = 0;          // rad/s steering rotation in the air (positive = left)
    f32 launch_q = 1;         // launch quality 0.4..1 (car_launch), the drive is scaled while launch_t < 2
    f32 launch_t = 2;         // s since the start
    // Body pitch (nose up positive) and roll (right side down positive) relative to the heading, for
    // looks: the smoothed ground and load-transfer part, plus spring-damped kicks from impacts.
    f32 pitch = 0, roll = 0;
    f32 kick_pitch = 0, kick_pitch_rate = 0, kick_roll = 0, kick_roll_rate = 0;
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
    bool airborne = false;    // Standard: the body is more than 7 cm above the ground (part of the state)
    f32 slip = 0;             // Standard: skid amount 0..2 (sideways speed and drift) for sound and marks
    f32 grip_cap = 0;         // Standard: lateral budget of the last tick, m/s^2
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

// Keyboard shaping, once per 120 Hz tick (the drive screen's input mapping; autopilot and pads skip
// it). Standard: none, the key is the target and car_step smooths the steering itself (7 / s towards a
// pushed key, 26 / s back to the centre, x the class's turn-in) and takes the pedals as they are.
// FormulaBeta: steering away from 0 at 5 / s and back at 10 / s.
f32 car_keyboard_steer(f32 current, f32 target, Handling h);
// Pedal (0..1) towards down ? 1 : 0. Standard: at once; FormulaBeta: on in 0.12 s, off in 0.06 s.
f32 car_keyboard_pedal(f32 current, bool down, Handling h);
// Gamepad stick (-1..1) to a steering input. Standard: dead zone 0.16, full at 0.92, curve ^1.25;
// FormulaBeta: ^1.5.
f32 car_pad_steer(f32 stick, Handling h);
// Steering input (-1..1) that asks the car for this front road-wheel angle (rad, right positive) in
// its present state, i.e. the inverse of the car's steering model (used by the autopilot / AI). For
// Standard the angle stands for the yaw rate v * tan(angle) / wheelbase it would give.
f32 car_steer_for_angle(const CarState& s, CarClass c, Handling h, const Assists& a, f32 angle);
// Rough limits on flat asphalt for AI speed plans (m/s^2): steady cornering and full braking at a
// forward speed (m/s), without driver margin (FormulaBeta: with downforce and load sensitivity).
f32 car_max_lateral_accel(CarClass c, Handling h, f32 speed);
f32 car_max_brake_decel(CarClass c, Handling h, f32 speed);
// Extra steady cornering (m/s^2) a bank gives: help = the bank angle (rad) leaning into the turn,
// negative when off-camber. Standard handling only (its banking bonus); 0 for the other models.
f32 car_bank_lateral_bonus(Handling h, f32 help);
// Top speed on flat asphalt, m/s (FormulaBeta: rough).
f32 car_top_speed(CarClass c, Handling h);

// Standard launch (docs/research/APEXDRAWN-DRIVING-MODEL.md 13). During the start countdown the rev
// gauge (0..1) follows the throttle once per tick: a full or released pedal (keyboard) moves it up at
// 0.32 / s and down at 0.27 / s, a part pedal is tracked at 0.9 / 0.75 per s; touching 0.97 cuts it
// for 0.06 s (cut = s left). At the green light car_launch_quality turns it into a quality: below 0.6
// bogged (0.4..0.85), 0.6-0.733 the window (0.88..1), above it wheelspin (0.86..0.5; traction help
// keeps at least 0.92), and car_launch scales the drive by q + (1 - q) (t / 2)^2 for the first 2 s.
f32 car_launch_rev(f32 rev, f32 throttle, f32* cut);
f32 car_launch_quality(f32 rev, bool traction);
void car_launch(CarState* s, f32 quality);

// Telemetry CSV (docs/research/F1-25-DRIVING.md 6.1, a subset). Each call appends one line with '\n'.
void car_telemetry_header(StrBuf* out);
void car_telemetry_row(const CarState& s, const CarInput& in, StrBuf* out);
