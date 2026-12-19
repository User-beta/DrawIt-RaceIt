// Ghost car: the car's pose recorded at 30 Hz (every 4th simulation tick) through a lap; the best
// valid lap is kept and played back interpolated (slerp for the rotation).
//
// Frame k of a ghost is the pose at lap time k * 4 ticks (k * 1000 / 30 ms after the lap started).
// Playback holds the last frame after it.
//
// Bytes (little endian, no file IO here):
//   "DRGH" | u16 version (2) | u32 track hash | u8 car class | u8 handling | u16 world version
//   | u32 lap ms | u8 frame rate (30) | u32 frame count | frames: 9 x f32 (pos xyz, rot xyzw, steer,
//   wheel spin) | u32 crc32 of all bytes before it.
// Version 1 (0.1.7 and older) had no handling and world version; it still reads, as world version 0.
// The track hash is crc32 of the track's share code text (ghost_track_hash), so a ghost only plays
// on exactly the track it was driven on.
//
// World version: the ghost is a recording of positions, so it is only right on the world it was
// driven on. Ghosts (and their best lap times) from before 0.1.3 were driven on flat maps, and 0.1.7
// rebuilt the crossings as bridges and tunnels; those would float or sink and their times do not
// compare. GHOST_WORLD_VERSION goes up whenever the worlds or the physics change like that, and
// ghost_matches() turns down every ghost of another world version (or handling).
#pragma once

#include "../../engine/base/array.h"
#include "../../engine/math/math.h"
#include "../track/track_doc.h"
#include "timing.h"

constexpr u32 GHOST_TICK_STEP = 4;   // record every 4th tick
constexpr u32 GHOST_HZ = TIMING_TICK_HZ / GHOST_TICK_STEP;
constexpr u16 GHOST_VERSION = 2;
// 1: real heights, banking, bridges and tunnels (0.1.8). 0 = unknown (version 1 files): never played.
constexpr u16 GHOST_WORLD_VERSION = 1;
constexpr u32 GHOST_MAX_FRAMES = GHOST_HZ * 60 * 60;  // one hour

struct GhostFrame {
    Vec3 pos;           // world, metres
    Quat rot;           // car body rotation
    f32 steer = 0;      // front wheel steer angle, radians
    f32 wheel_spin = 0; // wheel roll angle, radians (any range; played back along the shortest arc)
};

struct Ghost {
    u32 track_hash = 0;
    u8 car_class = 0;
    u8 handling = 0;    // Handling (car.h)
    u16 world_version = GHOST_WORLD_VERSION;
    u32 lap_ms = 0;     // 0 = empty
    Array<GhostFrame> frames;
};

void ghost_clear(Ghost* g);
void ghost_copy(const Ghost& src, Ghost* dst);

// Pose at lap time t (seconds since the lap started). False if the ghost has no frames.
bool ghost_sample(const Ghost& g, f32 lap_time_s, GhostFrame* out);

void ghost_write(const Ghost& g, Array<u8>* out);
// Rejects a wrong magic / version, a bad checksum, truncated data or more than GHOST_MAX_FRAMES.
bool ghost_read(const u8* data, usize n, Ghost* out);

// crc32 of the document's share code.
u32 ghost_track_hash(const TrackDoc& doc);

// True if the ghost has a lap and was driven on this track, car class and handling, in this world
// version (GHOST_WORLD_VERSION).
bool ghost_matches(const Ghost& g, u32 track_hash, u8 car_class, u8 handling);

// Records the running lap and keeps the best valid one. Call ghost_recorder_update every tick after
// lap_timer_update with the car's pose for that tick.
struct GhostRecorder {
    Ghost current;          // lap being recorded
    Ghost best;             // best valid lap so far (may be loaded from disk before the session)
    bool recording = false;
    u32 lap_start_tick = 0;
    bool best_changed = false;  // set by the update in which `best` was replaced
};

// The recorded ghosts get this track, class and handling and GHOST_WORLD_VERSION. Out laps
// (timer.out_lap) are not recorded.
void ghost_recorder_init(GhostRecorder* r, u32 track_hash, u8 car_class, u8 handling = 0);
// Drops the lap being recorded (the session's "New lap").
void ghost_recorder_drop(GhostRecorder* r);
void ghost_recorder_update(GhostRecorder* r, const LapTimer& timer, u32 tick, const GhostFrame& pose);
