// One car driving one track: the track world, the car, the start countdown, lap timing and the
// best-lap ghost, advanced one fixed 120 Hz tick at a time.
//
// Laps (loops): the car starts from the grid behind the line with the start lights; the first lap
// is an untimed OUT LAP (timing.h), so the standing start never spoils a time. Timing starts when
// the out lap reaches the line. drive_session_new_lap ("New lap" in the pause menu) puts the car,
// rolling, a short way before the line at any time, so the next crossing starts a fresh timed lap.
// Rally stages start at A, timed, as before. The drive screen and the headless drive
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
// rest. A running lap becomes invalid (the out lap has nothing to invalidate).
void drive_session_reset_car(DriveSession* s);
// "New lap" (loops): drops the running lap or out lap and puts the car on the centre line
// drive_new_lap_distance() before the start line, facing along the track and rolling at
// drive_new_lap_speed(), with the timer on an out lap (the next crossing starts a timed lap). Skips
// the countdown if it still runs. Completed laps and the best stay; nothing is invalidated. False
// (nothing done) on rally stages and after the finish.
bool drive_session_new_lap(DriveSession* s);
// How far before the line "New lap" puts the car (metres): 8 % of the lap, 60..180 m.
f32 drive_new_lap_distance(const TrackWorld& w);
// A sensible speed (m/s) for a car at lap distance s_from that has to make the road up to s_to:
// the cornering speed of the tightest bend there, with room to brake for it, at most 80 % of the top
// speed and at least 8 m/s.
f32 drive_new_lap_speed(const TrackWorld& w, CarClass c, Handling h, f32 s_from, f32 s_to);
// The track position of the centre-line spot at lap distance s, located from s's own segment (so a spot
// at a crossing stays on its own road; a plain track_locate without a hint may pick the other one).
TrackPos drive_track_pos_at(const TrackWorld& w, f32 s);
// Is a ghost loaded from disk right for this session: the same track, class, handling and world
// version (ghost_matches), and its frames still sit on this world's ground (a sanity check against a
// world that changed without a version bump: at most a quarter of the sampled frames more than 1.5 m
// above or below the ground)?
bool drive_ghost_usable(const DriveTrack& track, Handling h, const Ghost& g);
// Number of red lights showing (0..3) and whether they are green, for the start lights.
void drive_session_lights(const DriveSession& s, u32* red, bool* green);
// Throttle for a driver that launches well (autopilot, demo): revs up into the launch window
// (Standard; 0 for FormulaBeta).
f32 drive_session_launch_throttle(const DriveSession& s);
// The ghost pose of the car's current state.
GhostFrame drive_session_pose(const CarState& state);
// Distance from the car's centre to its outer wheel edge (for track limits).
f32 drive_car_half_width(CarClass c);
