// See drive_session.h.
#include "drive_session.h"

CarClass drive_car_for(TrackKind kind) {
    switch (kind) {
        case TrackKind::Kart: return CarClass::Kart;
        case TrackKind::Rally: return CarClass::Rally;
        default: return CarClass::Formula;
    }
}

bool drive_track_build(const TrackDoc& doc, DriveTrack* out) {
    out->built = false;
    track_doc_copy(doc, &out->doc);
    if (!track_build(out->doc, &out->shape) || !out->shape.valid) return false;
    TrackLand land;
    const TrackLand* lp = nullptr;
    if (out->detail.valid && out->layout_cum.count >= 4) {
        land.detail = &out->detail;
        land.pivot = out->shape.pivot;
        land.scale = out->shape.scale;
        land.layout_cum = out->layout_cum.data;
        land.layout_count = out->layout_cum.count - 1;
        land.tunnels = out->tunnels.data;
        land.tunnel_count = out->tunnels.count;
        lp = &land;
    }
    if (!track_world_build(out->doc, out->shape, &out->world, lp)) return false;
    out->ground = track_world_ground(&out->world);
    out->car = drive_car_for(out->doc.kind);
    out->hash = ghost_track_hash(out->doc);
    out->built = true;
    return true;
}

f32 drive_car_half_width(CarClass c) {
    const CarParams& p = car_params(c);
    f32 track = Max(p.track_front, p.track_rear);
    f32 tyre = Max(p.wheel_width_front, p.wheel_width_rear);
    return track * 0.5f + tyre * 0.5f;
}

GhostFrame drive_session_pose(const CarState& state) {
    GhostFrame f;
    f.pos = state.pos;
    f.rot = state.rot;
    f.steer = (state.wheel[0].steer_angle + state.wheel[1].steer_angle) * 0.5f;
    f.wheel_spin = state.wheel[2].spin_angle;
    return f;
}

namespace {

void place_on_grid(DriveSession* s) {
    Vec3 pos;
    f32 heading = 0;
    track_grid_slot(s->track->world, 0, &pos, &heading);
    car_reset(&s->state, s->car, pos, heading, s->track->ground);
    s->prev = s->state;
    s->pos = track_locate(s->track->world, s->state.pos, TRACK_NO_HINT);
}

// Segment index of lap distance s on a loop (the track_locate hint for a spot placed by distance).
u32 loop_segment_at(const TrackWorld& w, f32 s) {
    u32 segs = w.segment_count();
    if (!segs || w.cum.count < segs + 1 || w.length <= 0.0f) return TRACK_NO_HINT;
    s = fmodf(s, w.length);
    if (s < 0.0f) s += w.length;
    f32 x = s + w.s0;
    if (x >= w.cum[segs]) x -= w.cum[segs];
    u32 lo = 0, hi = segs - 1;
    while (lo < hi) {
        u32 mid = (lo + hi + 1) / 2;
        if (w.cum[mid] <= x) lo = mid;
        else hi = mid - 1;
    }
    return lo;
}

}  // namespace

TrackPos drive_track_pos_at(const TrackWorld& w, f32 s) {
    Vec3 p;
    track_frame(w, s, &p, nullptr, nullptr);
    return track_locate(w, p, w.closed ? loop_segment_at(w, s) : TRACK_NO_HINT);
}

void drive_session_start(DriveSession* s, DriveTrack* track, Handling h, const Assists& a, u32 laps_target) {
    s->track = track;
    s->car = track->car;
    s->handling = h;
    s->assists = a;
    s->laps_target = laps_target;
    s->phase = DrivePhase::Countdown;
    s->tick = 0;
    s->upside_ticks = 0;
    s->resets = 0;
    s->events = 0;
    s->launch_rev = 0;
    s->launch_cut = 0;
    place_on_grid(s);
    s->timer = LapTimer();
    lap_timer_init(&s->timer, track->world);
    // Keep a best ghost loaded before the start (the caller may have put one in ghost.best).
    // Only a ghost of this track, class, handling and world version (drive_ghost_usable).
    Ghost keep;
    ghost_copy(s->ghost.best, &keep);
    ghost_recorder_init(&s->ghost, track->hash, (u8)s->car, (u8)h);
    if (drive_ghost_usable(*track, h, keep)) ghost_copy(keep, &s->ghost.best);
}

bool drive_ghost_usable(const DriveTrack& track, Handling h, const Ghost& g) {
    if (!ghost_matches(g, track.hash, (u8)track.car, (u8)h)) return false;
    if (!track.ground.sample) return true;
    const f32 cog = car_params(track.car).cog_height;
    u32 sampled = 0, off = 0;
    for (u32 i = 0; i < g.frames.count; i += 8) {
        const Vec3 p = g.frames[i].pos;
        GroundHit gh;
        if (!track.ground.sample(track.ground.user, p, &gh) || !isfinite(gh.height)) continue;
        sampled++;
        if (fabsf(p.y - cog - gh.height) > 1.5f) off++;
    }
    return off * 4 <= sampled;
}

f32 drive_new_lap_distance(const TrackWorld& w) { return Clamp(w.length * 0.08f, 60.0f, 180.0f); }

f32 drive_new_lap_speed(const TrackWorld& w, CarClass c, Handling h, f32 s_from, f32 s_to) {
    const f32 step = 5.0f, span = 10.0f;  // curvature from the heading change over 10 m
    f32 v = car_top_speed(c, h) * 0.8f;
    for (f32 sd = s_from; sd <= s_to; sd += step) {
        Vec3 f0, f1;
        track_frame(w, sd, nullptr, &f0, nullptr);
        track_frame(w, sd + span, nullptr, &f1, nullptr);
        f32 turn = fabsf(atan2f(f0.x * f1.z - f0.z * f1.x, f0.x * f1.x + f0.z * f1.z));
        f32 k = turn / span;
        if (k < 1e-4f) continue;
        // Cornering speed with a margin (two passes: the grip grows with downforce, i.e. with speed).
        f32 vc = 30.0f;
        for (int it = 0; it < 2; it++) vc = sqrtf(car_max_lateral_accel(c, h, vc) * 0.8f / k);
        f32 brake = car_max_brake_decel(c, h, vc) * 0.6f;
        v = Min(v, sqrtf(vc * vc + 2.0f * brake * (sd - s_from)));
    }
    return Max(v, 8.0f);
}

bool drive_session_new_lap(DriveSession* s) {
    const TrackWorld& w = s->track->world;
    if (!w.closed || w.length <= 0.0f || s->phase == DrivePhase::Finished) return false;
    if (s->phase == DrivePhase::Countdown) s->phase = DrivePhase::Running;  // no start lights now
    const f32 back = drive_new_lap_distance(w);
    const f32 sd = w.length - back;
    Vec3 p, fwd, right;
    track_frame(w, sd, &p, &fwd, &right);
    u32 tick = s->state.tick;
    car_reset(&s->state, s->car, p, atan2f(fwd.x, fwd.z), s->track->ground);
    s->state.tick = tick;
    // Rolling: the body and the wheels at the speed, in the lowest gear that is not near the shift.
    const CarParams& cp = car_params(s->car);
    f32 v = drive_new_lap_speed(w, s->car, s->handling, sd, w.length + 60.0f);
    s->state.vel = car_forward(s->state) * v;
    s->state.speed_kmh = v * 3.6f;
    for (u32 i = 0; i < 4; i++) s->state.wheel[i].spin_rate = v / (i < 2 ? cp.wheel_radius_front : cp.wheel_radius_rear);
    const f32 rpm_per_rads = 60.0f / TAU;
    i32 gear = (i32)cp.gear_count;
    for (u32 g = 1; g <= cp.gear_count; g++) {
        f32 rpm = v / cp.wheel_radius_rear * cp.gear_ratio[g - 1] * rpm_per_rads;
        if (rpm <= cp.upshift_rpm * 0.9f) {
            gear = (i32)g;
            break;
        }
    }
    s->state.gear = gear;
    s->state.rpm = Clamp(v / cp.wheel_radius_rear * cp.gear_ratio[gear - 1] * rpm_per_rads, cp.idle_rpm, cp.limiter_rpm);
    s->prev = s->state;
    // Located from the segment at sd: without a hint a spot at a crossing (figure-8, bridges) could be
    // put on the other road, with the wrong lap distance.
    s->pos = drive_track_pos_at(w, sd);
    s->upside_ticks = 0;
    s->launch_rev = 0;
    s->launch_cut = 0;
    lap_timer_new_lap(&s->timer, s->tick, s->pos.s);
    ghost_recorder_drop(&s->ghost);
    return true;
}

void drive_session_reset_car(DriveSession* s) {
    const TrackWorld& w = s->track->world;
    TrackPos tp = track_locate(w, s->state.pos, s->pos.index);
    // Rally: never behind the end barriers.
    f32 sd = tp.s;
    if (!w.closed) sd = Clamp(sd, -TRACK_RALLY_BACK + 6.0f, w.length + TRACK_RALLY_RUNOUT - 10.0f);
    Vec3 p, fwd, right;
    track_frame(w, sd, &p, &fwd, &right);
    f32 heading = atan2f(fwd.x, fwd.z);
    u32 tick = s->state.tick;
    car_reset(&s->state, s->car, p, heading, s->track->ground);
    s->state.tick = tick;
    s->prev = s->state;
    s->pos = track_locate(w, s->state.pos, tp.index);
    s->upside_ticks = 0;
    s->resets++;
    if (s->timer.state == LapState::Running && !s->timer.out_lap) s->timer.lap_valid = false;
}

void drive_session_step(DriveSession* s, const CarInput& input) {
    s->prev = s->state;
    s->events = 0;
    s->tick++;
    const bool standard = s->handling == Handling::Standard;
    bool started_now = false;
    if (s->phase == DrivePhase::Countdown) {
        if (standard) {
            // The throttle revs the engine against the launch gauge (heard and shown as rpm).
            s->launch_rev = car_launch_rev(s->launch_rev, input.throttle, &s->launch_cut);
            const CarParams& cp = car_params(s->car);
            s->state.rpm = lerpf(cp.idle_rpm, cp.limiter_rpm, s->launch_rev);
        }
        if (s->tick < DRIVE_GO_TICK) return;
        s->phase = DrivePhase::Running;
        lap_timer_start(&s->timer, s->tick, s->track->world.closed);  // loops: the out lap
        if (standard) car_launch(&s->state, car_launch_quality(s->launch_rev, s->assists.traction));
        started_now = true;  // (not when "New lap" ended the countdown early)
    }

    CarInput in = input;
    if (s->phase == DrivePhase::Finished) {
        // Brake to a stop and stay there. A full brake pedal on a stopped car would select reverse
        // (automatic gears) and drive backwards, so below walking pace it is held with the handbrake
        // and a pedal under the auto-reverse threshold.
        in = CarInput();
        f32 vx = dot(s->state.vel, car_forward(s->state));
        f32 hold = fabsf(vx) > 1.5f ? 1.0f : 0.4f;
        // In reverse (automatic gears) the pedals are swapped: the throttle pedal brakes.
        if (s->state.gear < 0 && s->assists.auto_gears) in.throttle = hold;
        else in.brake = hold;
        in.handbrake = true;
    }
    car_step(&s->state, s->car, s->handling, s->assists, in, s->track->ground);
    s->pos = track_locate(s->track->world, s->state.pos, s->pos.index);

    lap_timer_update(&s->timer, s->tick, s->pos, drive_car_half_width(s->car));
    // lap_timer_start's event is cleared by the update in the same tick; the ghost recorder needs it.
    if (started_now) s->timer.events |= LAP_EVENT_STARTED;
    s->events = s->timer.events;
    ghost_recorder_update(&s->ghost, s->timer, s->tick, drive_session_pose(s->state));

    if (s->phase == DrivePhase::Running) {
        bool done = (s->timer.events & LAP_EVENT_FINISHED) != 0 ||
                    (s->laps_target > 0 && s->timer.laps >= s->laps_target);
        if (done) s->phase = DrivePhase::Finished;
    }

    // A car on its roof (or on its side) for a while, or long in the air, goes back on the track.
    if (standard && s->state.air_time > 10.0f) {
        drive_session_reset_car(s);
    } else if (car_up(s->state).y < 0.25f) {
        if (++s->upside_ticks >= DRIVE_UPSIDE_DOWN_TICKS) drive_session_reset_car(s);
    } else {
        s->upside_ticks = 0;
    }
}

f32 drive_session_launch_throttle(const DriveSession& s) {
    // Holding a key from the first light reaches about 0.64 at the green, inside the 0.6-0.733 window.
    // FormulaBeta has no launch gauge (and its runs stay as they were).
    if (s.handling != Handling::Standard) return 0;
    return s.phase == DrivePhase::Countdown && s.launch_rev < 0.66f ? 1.0f : 0.0f;
}

void drive_session_lights(const DriveSession& s, u32* red, bool* green) {
    *green = false;
    *red = 0;
    if (s.phase != DrivePhase::Countdown) {
        *green = true;
        return;
    }
    *red = Min(s.tick / DRIVE_LIGHT_TICKS, 3u);
}
