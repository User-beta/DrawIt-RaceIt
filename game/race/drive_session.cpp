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

}  // namespace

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
    Ghost keep;
    ghost_copy(s->ghost.best, &keep);
    ghost_recorder_init(&s->ghost, track->hash, (u8)s->car);
    if (keep.lap_ms > 0 && keep.track_hash == track->hash && keep.car_class == (u8)s->car) ghost_copy(keep, &s->ghost.best);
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
    if (s->timer.state == LapState::Running) s->timer.lap_valid = false;
}

void drive_session_step(DriveSession* s, const CarInput& input) {
    s->prev = s->state;
    s->events = 0;
    s->tick++;
    const bool standard = s->handling == Handling::Standard;
    if (s->phase == DrivePhase::Countdown) {
        if (standard) {
            // The throttle revs the engine against the launch gauge (heard and shown as rpm).
            s->launch_rev = car_launch_rev(s->launch_rev, input.throttle, &s->launch_cut);
            const CarParams& cp = car_params(s->car);
            s->state.rpm = lerpf(cp.idle_rpm, cp.limiter_rpm, s->launch_rev);
        }
        if (s->tick < DRIVE_GO_TICK) return;
        s->phase = DrivePhase::Running;
        lap_timer_start(&s->timer, s->tick);
        if (standard) car_launch(&s->state, car_launch_quality(s->launch_rev, s->assists.traction));
    }

    bool started_now = s->tick == DRIVE_GO_TICK;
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
