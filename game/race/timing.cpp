// Lap and sector timing. See timing.h for the rules.
#include "timing.h"

namespace {

u32 mark_count(const LapTimer& t) { return Max(1u, (u32)ceilf(t.length / TIMING_DELTA_STEP_M)); }
f32 mark_pos(const LapTimer& t, u32 k) { return Min((f32)k * TIMING_DELTA_STEP_M, t.length); }

// Did the move a -> b (b unwrapped, may leave 0..length on loops) pass c forwards / backwards?
bool in_half_open(f32 lo, f32 hi, f32 c) { return c > lo && c <= hi; }
bool crossed_fwd(const LapTimer& t, f32 a, f32 b, f32 c) {
    if (in_half_open(a, b, c)) return true;
    return t.closed && (in_half_open(a, b, c + t.length) || in_half_open(a, b, c - t.length));
}
bool crossed_back(const LapTimer& t, f32 a, f32 b, f32 c) {
    if (in_half_open(b, a, c)) return true;
    return t.closed && (in_half_open(b, a, c + t.length) || in_half_open(b, a, c - t.length));
}

// The line that starts a lap: the start / finish line on loops, A on rally stages.
f32 start_line(const LapTimer& t) { return t.closed ? t.length : 0.0f; }

// Sector the distance s lies in (3 = none: before A or past B).
u32 sector_of(const LapTimer& t, f32 s) {
    if (!t.closed && (s < 0.0f || s > t.length)) return 3;
    if (s < t.checkpoint[0]) return 0;
    if (s < t.checkpoint[1]) return 1;
    return 2;
}

void begin_lap(LapTimer* t, u32 tick, bool out_lap = false) {
    t->state = LapState::Running;
    t->out_lap = out_lap && t->closed;
    t->lap_start_tick = tick;
    t->sector_start_tick = tick;
    t->next = 0;
    t->behind = false;
    t->lap_valid = true;  // a running excursion still invalidates it once it passes the limit
    t->current_ms = 0;
    for (u32& s : t->sector_ms) s = 0;
    t->marks.resize(mark_count(*t) + 1);
    for (u32& m : t->marks) m = 0;
    t->marks_reached = 0;
    t->has_delta = false;
    t->delta_ms = 0;
    t->events |= LAP_EVENT_STARTED;
}

void fill_marks(LapTimer* t, u32 upto, u32 ms) {
    while (t->marks_reached < upto && t->marks_reached < t->marks.count) t->marks[t->marks_reached++] = ms;
}

void complete_lap(LapTimer* t, u32 tick) {
    u32 lap_ms = ticks_to_ms(tick) - ticks_to_ms(t->lap_start_tick);
    u32 k = mark_count(*t);
    fill_marks(t, k, lap_ms);
    t->marks[k] = lap_ms;
    t->marks_reached = k + 1;
    t->laps++;
    t->last_ms = lap_ms;
    t->last_valid = t->lap_valid;
    for (int i = 0; i < 3; i++) t->last_sector_ms[i] = t->sector_ms[i];
    if (t->lap_valid) {
        if (t->best_ms == 0 || lap_ms < t->best_ms) {
            t->best_ms = lap_ms;
            t->best_marks.copy_from(t->marks);
            t->events |= LAP_EVENT_NEW_BEST;
        }
        for (int i = 0; i < 3; i++)
            if (t->best_sector_ms[i] == 0 || t->sector_ms[i] < t->best_sector_ms[i]) t->best_sector_ms[i] = t->sector_ms[i];
    }
    t->current_ms = lap_ms;
    t->events |= LAP_EVENT_COMPLETED;
    if (t->closed) {
        begin_lap(t, tick);
    } else {
        t->state = LapState::Finished;
        t->events |= LAP_EVENT_FINISHED;
    }
}

// The car crossed checkpoint t->next forwards.
void reach_checkpoint(LapTimer* t, u32 tick) {
    u32 k = t->next;
    if (t->out_lap) {
        // Untimed: only the progress counts; at the line the first timed lap starts.
        if (k < 2) {
            t->next = (u8)(k + 1);
            t->sector_start_tick = tick;
            if (k == 0) t->sector1_end_tick = tick;
        } else {
            begin_lap(t, tick);
        }
        return;
    }
    t->sector_ms[k] = ticks_to_ms(tick) - ticks_to_ms(t->sector_start_tick);
    if (k < 2) {
        if (k == 0) t->sector1_end_tick = tick;
        t->sector_start_tick = tick;
        t->next = (u8)(k + 1);
        t->events |= LAP_EVENT_SECTOR;
        t->event_sector = (u8)k;
    } else {
        complete_lap(t, tick);
    }
}

// The car went back over checkpoint t->next - 1: that sector is open again from its old start.
void undo_checkpoint(LapTimer* t) {
    u32 k = t->next - 1u;
    t->next = (u8)k;
    t->sector_ms[k] = 0;
    t->sector_start_tick = k == 1 ? t->sector1_end_tick : t->lap_start_tick;
}

}  // namespace

void lap_timer_init(LapTimer* t, const TrackWorld& w) {
    *t = LapTimer();
    t->length = w.length;
    t->closed = w.closed;
    t->half_width = w.half_width;
    t->checkpoint[0] = w.length / 3.0f;
    t->checkpoint[1] = w.length * 2.0f / 3.0f;
    t->checkpoint[2] = w.length;
}

void lap_timer_start(LapTimer* t, u32 tick, bool out_lap) {
    t->events = 0;
    begin_lap(t, tick, out_lap);
}

void lap_timer_new_lap(LapTimer* t, u32 tick, f32 s) {
    if (!t->closed || t->state == LapState::Finished || t->length <= 0.0f || !isfinite(s)) return;
    s = fmodf(s, t->length);
    if (s < 0.0f) s += t->length;
    u8 events = t->events;
    begin_lap(t, tick, true);
    t->events = events;  // nothing was completed or started yet
    t->next = (u8)Min(sector_of(*t, s), 2u);
    t->sector1_end_tick = tick;
    t->off_ticks = 0;
    t->last_s = s;
    t->has_last_s = true;
}

void lap_timer_update(LapTimer* t, u32 tick, const TrackPos& pos, f32 car_half_width) {
    t->events = 0;
    if (!isfinite(pos.s) || !isfinite(pos.lateral) || t->length <= 0.0f) return;

    bool off = !pos.on_road && fabsf(pos.lateral) - car_half_width > t->half_width;
    t->off_ticks = off ? t->off_ticks + 1 : 0;

    if (t->has_last_s && t->state != LapState::Finished) {
        f32 a = t->last_s;
        f32 delta = pos.s - a;
        if (t->closed) {
            if (delta > t->length * 0.5f) delta -= t->length;
            if (delta < -t->length * 0.5f) delta += t->length;
        }
        f32 b = a + delta;
        if (fabsf(delta) <= TIMING_MAX_STEP_M && delta != 0.0f) {
            f32 line = start_line(*t);
            if (t->state == LapState::Waiting) {
                if (delta > 0.0f && crossed_fwd(*t, a, b, line)) begin_lap(t, tick);
            } else if (delta > 0.0f) {
                if (t->behind) {
                    if (crossed_fwd(*t, a, b, line)) t->behind = false;
                } else if (crossed_fwd(*t, a, b, t->checkpoint[t->next])) {
                    reach_checkpoint(t, tick);
                }
            } else if (!t->behind) {
                if (t->next > 0 && crossed_back(*t, a, b, t->checkpoint[t->next - 1])) undo_checkpoint(t);
                else if (t->next == 0 && crossed_back(*t, a, b, line)) t->behind = true;
            }
        }
    }
    t->last_s = pos.s;
    t->has_last_s = true;

    if (t->state != LapState::Running) return;
    if (t->out_lap) {
        // No time, no delta on the out lap.
        t->current_ms = 0;
        return;
    }
    // Track limits never invalidate a lap (user, 2026-12-12): going off is punished by the car physics
    // instead (off the road the car is held to 60 km/h). off_ticks is still counted for the HUD and tests.
    t->current_ms = ticks_to_ms(tick) - ticks_to_ms(t->lap_start_tick);

    // Delta marks and the live delta (only while the car is where its lap progress says it is).
    if (t->behind || sector_of(*t, pos.s) != t->next) return;
    u32 k_max = mark_count(*t) - 1;
    u32 k = Min((u32)(Max(pos.s, 0.0f) / TIMING_DELTA_STEP_M), k_max);
    fill_marks(t, k + 1, t->current_ms);
    if (t->best_marks.count == k_max + 2) {
        f32 p0 = mark_pos(*t, k), p1 = mark_pos(*t, k + 1);
        f32 f = p1 > p0 ? saturate((pos.s - p0) / (p1 - p0)) : 0.0f;
        f32 best_at = (f32)t->best_marks[k] + ((f32)t->best_marks[k + 1] - (f32)t->best_marks[k]) * f;
        t->delta_ms = (i32)t->current_ms - (i32)floorf(best_at + 0.5f);
        t->has_delta = true;
    }
}
