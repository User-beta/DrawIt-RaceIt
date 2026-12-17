// Autopilot: drives a car along a centre line. Used by the headless lap test and as the first AI.
//
// Plan: a speed profile from the line's curvature and the car class's grip (a backward pass for
// braking), then per tick pure-pursuit steering with a look-ahead that grows with speed, a throttle /
// brake controller on the planned speed, and gear changes (only needed without auto gears).
// Deterministic: no clock, no random, only the inputs below.
//
// The line is in world XZ: pass (world.x, world.z) of each point, i.e. track point (x, y) becomes
// (x, -y) (see track_to_world in game/track/track_world.h).
#pragma once

#include "car.h"

struct Autopilot {
    Array<Vec2> pts;          // centre line, world XZ (x, z)
    Array<f32> cum;           // distance at each point; closed lines also have cum[count] = length
    Array<f32> curv;          // |curvature| per point, 1/m, smoothed
    Array<f32> plan;          // planned speed per point, m/s
    Array<f32> bank_help;     // optional, per point: bank angle (rad) leaning into the turn (banked corners)
    f32 length = 0;
    f32 width = 0;
    bool closed = true;
    CarClass car = CarClass::Formula;
    // Set these and call autopilot_plan again if the car runs with other settings.
    Handling handling = Handling::Standard;
    Assists assists;
    f32 pace = 0.9f;          // share of the grip the plan uses (1 = on the limit)
    // Progress (updated by autopilot_drive).
    bool started = false;
    u32 nearest = 0;          // segment index nearest to the car
    f32 s = 0;                // distance along the line at the car
    f32 travelled = 0;        // unwrapped distance driven along the line (laps * length + s)
    f32 offset = 0;           // signed distance from the centre line, m, positive = right of travel
    f32 target_speed = 0;     // m/s, what the controller aims for now
};

// Copies the line (at least 2 points; repeated points are dropped) and plans speeds for the class
// with Standard handling.
void autopilot_init(Autopilot* ap, const Vec2* centerline, u32 count, bool closed, f32 width, CarClass c);
// Re-plans the speed profile for ap->car / handling / pace.
void autopilot_plan(Autopilot* ap);
// One tick of driving: call once per car_step with the state before the step.
CarInput autopilot_drive(Autopilot* ap, const CarState& s);
// Position and unit direction (world XZ) at distance d along the line (wraps when closed).
void autopilot_sample(const Autopilot& ap, f32 d, Vec2* pos, Vec2* dir);
