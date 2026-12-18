// One car driving one track: the track world, the car, the start countdown, lap timing and the
// best-lap ghost, advanced one fixed 120 Hz tick at a time. The drive screen and the headless drive
// test both run exactly this, so what the test proves (laps complete, the same hash every run) holds
// for the game.
//
// Deterministic: the session reads nothing but its CarInput per tick (no clock, no random), so the
// same track, settings and inputs always give bit-identical car states in the same build.
#pragma once

#include "../track/circuit_detail.h"
#include "../track/track_world.h"
#include "../vehicle/car.h"
#include "ghost.h"
#include "timing.h"

// A track ready to drive. Keep it at a fixed address while a session uses it (the Ground points into
// the world).
struct DriveTrack {
    TrackDoc doc;
    TrackShape shape;
    TrackWorld world;
    Ground ground;
    CarClass car = CarClass::Formula;
    u32 hash = 0;          // ghost / save key: ghost_track_hash(doc) unless the caller sets another
    bool built = false;
    // Real circuits: the detail file (terrain heights and land use; scenery) and the distances along the
    // circuit's layout line (layout point count + 1, the detail heights belong to those points). Fill
    // both before drive_track_build; leave detail.valid false for drawn tracks.
    CircuitDetail detail;
    Array<f32> layout_cum;
    Array<Vec2> tunnels;   // the circuit's own tunnels, metres along the layout line (track_tunnels_apply)
};

// Circuit -> Formula, Kart -> Kart, Rally -> Rally.
CarClass drive_car_for(TrackKind kind);
// Builds shape and world from the document (copied), with the land of out->detail when it is valid.
// False if the document cannot be built into a drivable track (too few points, too many crossings).
bool drive_track_build(const TrackDoc& doc, DriveTrack* out);

enum class DrivePhase : u8 { Countdown, Running, Finished };

// Start lights: three red lights come on DRIVE_LIGHT_TICKS apart, starting DRIVE_LIGHT_TICKS after
// the session starts; when the third has shown for as long, they go green and the car may go.
constexpr u32 DRIVE_LIGHT_TICKS = 60;                         // 0.5 s
constexpr u32 DRIVE_GO_TICK = DRIVE_LIGHT_TICKS * 4;          // 2.0 s
constexpr u32 DRIVE_UPSIDE_DOWN_TICKS = 240;                  // upside down this long: back on track

struct DriveSession {
    DriveTrack* track = nullptr;
    CarClass car = CarClass::Formula;
    Handling handling = Handling::Standard;
    Assists assists;
    u32 laps_target = 0;   // 0 = free practice (no end); rally stages always end at B

    DrivePhase phase = DrivePhase::Countdown;
    u32 tick = 0;          // ticks since the session started, countdown included
    CarState state;        // after the last tick
    CarState prev;         // before the last tick (for interpolated drawing)
    TrackPos pos;          // car's track position after the last tick
    LapTimer timer;
    GhostRecorder ghost;
    u32 upside_ticks = 0;
    u32 resets = 0;
    // Standard launch (car_launch_rev in car.h): the rev gauge during the countdown and its limiter cut.
    f32 launch_rev = 0;
    f32 launch_cut = 0;
    u8 events = 0;         // LapEvent bits of the last tick
};

// Puts the car on grid slot 0, sets up timing and the ghost recorder and starts the countdown.
void drive_session_start(DriveSession* s, DriveTrack* track, Handling h, const Assists& a, u32 laps_target);
// One 120 Hz tick. During the countdown the throttle only revs the engine (Standard: the launch rev
// gauge, judged at the green light); inputs are replaced by full braking after the finish. Standard
// cars more than 10 s in the air go back on the track.
void drive_session_step(DriveSession* s, const CarInput& in);
// Puts the car back on the road centre at its nearest track position, facing along the track, at
// rest. A running lap becomes invalid.
void drive_session_reset_car(DriveSession* s);
// Number of red lights showing (0..3) and whether they are green, for the start lights.
void drive_session_lights(const DriveSession& s, u32* red, bool* green);
// Throttle for a driver that launches well (autopilot, demo): revs up into the launch window
// (Standard; 0 for FormulaBeta).
f32 drive_session_launch_throttle(const DriveSession& s);
// The ghost pose of the car's current state.
GhostFrame drive_session_pose(const CarState& state);
// Distance from the car's centre to its outer wheel edge (for track limits).
f32 drive_car_half_width(CarClass c);
