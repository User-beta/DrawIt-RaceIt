// Ghost recording, playback and bytes. See ghost.h for the format.
#include "ghost.h"

#include "../../engine/io/sharecode.h"

namespace {

const u8 MAGIC[4] = {'D', 'R', 'G', 'H'};
constexpr u32 FLOATS_PER_FRAME = 9;

void put_f32(ByteWriter* w, f32 v) {
    u32 bits;
    memcpy(&bits, &v, 4);
    w->u32_(bits);
}
f32 get_f32(ByteReader* r) {
    u32 bits = r->u32_();
    f32 v;
    memcpy(&v, &bits, 4);
    return v;
}

// a + (b - a) * t along the shortest way around the circle.
f32 lerp_angle(f32 a, f32 b, f32 t) { return a + wrap_angle(b - a) * t; }

}  // namespace

void ghost_clear(Ghost* g) {
    g->lap_ms = 0;
    g->frames.clear();
}

void ghost_copy(const Ghost& src, Ghost* dst) {
    dst->track_hash = src.track_hash;
    dst->car_class = src.car_class;
    dst->handling = src.handling;
    dst->world_version = src.world_version;
    dst->lap_ms = src.lap_ms;
    dst->frames.copy_from(src.frames);
}

bool ghost_sample(const Ghost& g, f32 lap_time_s, GhostFrame* out) {
    u32 n = g.frames.count;
    if (!n) return false;
    f32 x = isfinite(lap_time_s) ? lap_time_s * (f32)GHOST_HZ : 0.0f;
    if (x <= 0.0f) {
        *out = g.frames[0];
        return true;
    }
    if (x >= (f32)(n - 1)) {
        *out = g.frames[n - 1];
        return true;
    }
    u32 k = (u32)x;
    f32 t = x - (f32)k;
    const GhostFrame& a = g.frames[k];
    const GhostFrame& b = g.frames[k + 1];
    out->pos = lerp(a.pos, b.pos, t);
    out->rot = quat_slerp(a.rot, b.rot, t);
    out->steer = lerpf(a.steer, b.steer, t);
    out->wheel_spin = lerp_angle(a.wheel_spin, b.wheel_spin, t);
    return true;
}

void ghost_write(const Ghost& g, Array<u8>* out) {
    out->clear();
    ByteWriter w(out);
    w.bytes(MAGIC, 4);
    w.u16_(GHOST_VERSION);
    w.u32_(g.track_hash);
    w.u8_(g.car_class);
    w.u8_(g.handling);
    w.u16_(g.world_version);
    w.u32_(g.lap_ms);
    w.u8_((u8)GHOST_HZ);
    w.u32_(g.frames.count);
    for (const GhostFrame& f : g.frames) {
        put_f32(&w, f.pos.x);
        put_f32(&w, f.pos.y);
        put_f32(&w, f.pos.z);
        put_f32(&w, f.rot.x);
        put_f32(&w, f.rot.y);
        put_f32(&w, f.rot.z);
        put_f32(&w, f.rot.w);
        put_f32(&w, f.steer);
        put_f32(&w, f.wheel_spin);
    }
    w.u32_(crc32(out->data, out->count));
}

bool ghost_read(const u8* data, usize n, Ghost* out) {
    ghost_clear(out);
    if (!data || n < 24) return false;
    const u8* c = data + n - 4;
    u32 stored = (u32)c[0] | ((u32)c[1] << 8) | ((u32)c[2] << 16) | ((u32)c[3] << 24);
    if (crc32(data, n - 4) != stored) return false;
    ByteReader r(data, n - 4);
    u8 magic[4];
    if (!r.bytes(magic, 4) || memcmp(magic, MAGIC, 4) != 0) return false;
    u16 version = r.u16_();
    if (version != 1 && version != GHOST_VERSION) return false;
    Ghost g;
    g.track_hash = r.u32_();
    g.car_class = r.u8_();
    if (version >= 2) {
        g.handling = r.u8_();
        g.world_version = r.u16_();
    } else {
        g.world_version = 0;  // driven on a world of 0.1.7 or older (maybe a flat one)
    }
    g.lap_ms = r.u32_();
    u8 hz = r.u8_();
    u32 count = r.u32_();
    if (!r.ok || hz != GHOST_HZ || count > GHOST_MAX_FRAMES) return false;
    if ((usize)(r.end - r.p) != (usize)count * FLOATS_PER_FRAME * 4) return false;
    g.frames.resize(count);
    for (u32 i = 0; i < count; i++) {
        GhostFrame& f = g.frames[i];
        f.pos.x = get_f32(&r);
        f.pos.y = get_f32(&r);
        f.pos.z = get_f32(&r);
        f.rot.x = get_f32(&r);
        f.rot.y = get_f32(&r);
        f.rot.z = get_f32(&r);
        f.rot.w = get_f32(&r);
        f.steer = get_f32(&r);
        f.wheel_spin = get_f32(&r);
        bool finite = isfinite(f.pos.x) && isfinite(f.pos.y) && isfinite(f.pos.z) && isfinite(f.rot.x) &&
                      isfinite(f.rot.y) && isfinite(f.rot.z) && isfinite(f.rot.w) && isfinite(f.steer) &&
                      isfinite(f.wheel_spin);
        if (!finite) return false;
    }
    if (!r.ok || !r.at_end()) return false;
    ghost_copy(g, out);
    return true;
}

u32 ghost_track_hash(const TrackDoc& doc) {
    StrBuf code;
    track_to_share_code(doc, &code);
    return crc32(code.c_str(), code.len());
}

bool ghost_matches(const Ghost& g, u32 track_hash, u8 car_class, u8 handling) {
    return g.lap_ms > 0 && g.frames.count > 0 && g.track_hash == track_hash && g.car_class == car_class &&
           g.handling == handling && g.world_version == GHOST_WORLD_VERSION;
}

void ghost_recorder_init(GhostRecorder* r, u32 track_hash, u8 car_class, u8 handling) {
    ghost_clear(&r->current);
    ghost_clear(&r->best);
    r->current.track_hash = r->best.track_hash = track_hash;
    r->current.car_class = r->best.car_class = car_class;
    r->current.handling = r->best.handling = handling;
    r->current.world_version = r->best.world_version = GHOST_WORLD_VERSION;
    r->recording = false;
    r->lap_start_tick = 0;
    r->best_changed = false;
}

void ghost_recorder_drop(GhostRecorder* r) {
    r->recording = false;
    ghost_clear(&r->current);
}

void ghost_recorder_update(GhostRecorder* r, const LapTimer& timer, u32 tick, const GhostFrame& pose) {
    r->best_changed = false;
    if (timer.events & LAP_EVENT_COMPLETED) {
        if (r->recording) {
            // The pose of the finishing tick closes the lap when it falls on the 30 Hz grid.
            if ((tick - r->lap_start_tick) % GHOST_TICK_STEP == 0) r->current.frames.push(pose);
            r->current.lap_ms = timer.last_ms;
            bool better = r->best.lap_ms == 0 || timer.last_ms < r->best.lap_ms;
            if (timer.last_valid && better && r->current.frames.count) {
                r->current.track_hash = r->best.track_hash;
                r->current.car_class = r->best.car_class;
                r->current.handling = r->best.handling;
                r->current.world_version = r->best.world_version;
                ghost_copy(r->current, &r->best);
                r->best_changed = true;
            }
        }
        r->recording = false;
        ghost_clear(&r->current);
    }
    if (timer.events & LAP_EVENT_STARTED) {
        ghost_clear(&r->current);
        r->recording = !timer.out_lap;  // the out lap is never a ghost
        r->lap_start_tick = tick;
    }
    if (!r->recording) return;
    if ((tick - r->lap_start_tick) % GHOST_TICK_STEP != 0) return;
    if (r->current.frames.count >= GHOST_MAX_FRAMES) {
        r->recording = false;  // an endless lap: give up on it
        ghost_clear(&r->current);
        return;
    }
    r->current.frames.push(pose);
}
