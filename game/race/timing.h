// Lap and sector timing for one car, driven by the car's track position once per simulation tick.
//
// Loops: three sectors split at 1/3 and 2/3 of the lap. A lap counts when the car crosses the line
// (s = 0) forwards after passing both sector lines in order. Crossing a sector line or the start
// line backwards undoes the progress, so reversing over the line and driving over it again never
// counts a lap. Rally: one run from A (s = 0) to B (s = length), with the same three sectors; the
// clock stops at B.
//
// Starting: by default the timer waits for a flying start (the first forward crossing of the line,
// or of A on rally stages, starts lap 1). lap_timer_start() instead starts lap 1 at a given tick
// (standing start from the grid behind the line; crossing the line just after the start is not a
// lap).
//
// Out lap (loops only): lap_timer_start(..., out_lap = true) starts an untimed OUT LAP instead. It runs
// through the same sector lines as a lap (so reversing over the line never ends it early), but it is
// never counted, timed or recorded: when it reaches the line, lap 1 starts there (LAP_EVENT_STARTED,
// no LAP_EVENT_COMPLETED). lap_timer_new_lap() abandons whatever runs (lap or out lap) and makes the
// car's present spot, a short way before the line, part of an out lap, so its next forward crossing
// of the line starts a fresh timed lap; completed laps, best and last times are untouched.
//
// Times are integer milliseconds from ticks: ms(tick) = tick * 1000 / 120 (rounded down), and
// every interval is ms(end) - ms(begin), so sector times always add up exactly to the lap time.
//
// Track limits (kept simple): the car is "off" while |lateral| - car_half_width > road half width,
// i.e. even its nearest wheels are past the edge line. Going off never invalidates a lap (user,
// 2026-12-12); the physics slow the car to 60 km/h off the road instead. A lap only becomes invalid
// from a reset or a settings change; invalid laps still count, but never become the best lap.
//
// Live delta: while a lap runs, the time at every TIMING_DELTA_STEP_M metres is stored; once there
// is a best lap, delta_ms = current lap time - best lap time at the same distance (interpolated),
// negative = faster.
#pragma once

#include "../../engine/base/array.h"
#include "../track/track_world.h"

constexpr u32 TIMING_TICK_HZ = 120;
constexpr u32 TIMING_OFF_TICKS = 120;       // 1 s of all wheels off (counted only; laps stay valid)
constexpr f32 TIMING_DELTA_STEP_M = 10.0f;
constexpr f32 TIMING_MAX_STEP_M = 50.0f;    // larger jumps per tick (resets, teleports) cross nothing

inline u32 ticks_to_ms(u32 tick) { return (u32)((u64)tick * 1000u / TIMING_TICK_HZ); }

enum LapEvent : u8 {
    LAP_EVENT_STARTED = 1,      // a new lap (or the run) began this tick
    LAP_EVENT_SECTOR = 2,       // sector `event_sector` (0 or 1) was completed this tick
    LAP_EVENT_COMPLETED = 4,    // a lap was completed (sector 2 too); see last_ms / last_valid
    LAP_EVENT_FINISHED = 8,     // rally: the run reached B (COMPLETED is set as well)
    LAP_EVENT_INVALIDATED = 16, // the running lap just became invalid (track limits)
    LAP_EVENT_NEW_BEST = 32,    // the completed lap is the new best
};

enum class LapState : u8 { Waiting, Running, Finished };

struct LapTimer {
    // Setup (from the world).
    f32 length = 0;
    bool closed = true;
    f32 half_width = 6;
    f32 checkpoint[3] = {0, 0, 0};  // sector ends: length / 3, 2 * length / 3, length (the line)

    // State.
    LapState state = LapState::Waiting;
    bool out_lap = false;   // the running "lap" is the untimed out lap
    u8 next = 0;            // checkpoint the car must cross next (0..2)
    bool behind = false;    // reversed over the line while next == 0
    bool has_last_s = false;
    f32 last_s = 0;
    u32 lap_start_tick = 0;
    u32 sector_start_tick = 0;
    u32 sector1_end_tick = 0;
    u32 off_ticks = 0;      // length of the current excursion
    u32 marks_reached = 0;  // delta marks filled in this lap

    // Results (milliseconds; 0 = none yet).
    u32 laps = 0;           // completed laps
    u32 current_ms = 0;     // running lap time (rally: stops at B)
    bool lap_valid = true;  // running lap
    u32 sector_ms[3] = {0, 0, 0};        // running lap; 0 = sector not done yet
    u32 last_ms = 0;
    bool last_valid = false;
    u32 last_sector_ms[3] = {0, 0, 0};
    u32 best_ms = 0;        // best valid lap
    u32 best_sector_ms[3] = {0, 0, 0};   // best valid sector times (from valid laps)
    i32 delta_ms = 0;       // to the best lap at the same distance (valid when has_delta)
    bool has_delta = false;

    // Events of the last update (LapEvent bits) and the sector they refer to.
    u8 events = 0;
    u8 event_sector = 0;

    Array<u32> marks;       // running lap: ms since lap start at k * TIMING_DELTA_STEP_M
    Array<u32> best_marks;  // the best lap's marks (count + 1 entries, the last one at the line)
};

void lap_timer_init(LapTimer* t, const TrackWorld& w);
// Standing start: lap 1 (or the rally run) starts at this tick; with out_lap (loops only) an untimed
// out lap starts instead and lap 1 starts at the line.
void lap_timer_start(LapTimer* t, u32 tick, bool out_lap = false);
// "New lap": drops the running lap (or out lap) and continues as an out lap from lap distance s (a
// spot before the line). Loops only; does nothing on rally stages or after the finish.
void lap_timer_new_lap(LapTimer* t, u32 tick, f32 s);
// Once per simulation tick with the car's track position (track_locate). car_half_width is the
// distance from the car's centre to its outer wheel edge.
void lap_timer_update(LapTimer* t, u32 tick, const TrackPos& pos, f32 car_half_width = 0.9f);
