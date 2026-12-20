// Drive screen: one car on the track from the editor (or a circuit), driven with the keyboard or a
// pad. The simulation is game/race/drive_session (fixed 120 Hz ticks, the same code the headless
// --drive-test runs); this screen turns devices into per-tick CarInput, draws the interpolated state
// in 3D with chase / cockpit / TV cameras (free orbit while paused), the HUD, the pause menu, the
// best-lap ghost and the engine sound. Loops begin with an untimed out lap; the pause menu's "New
// lap" (pad: X) puts the car, rolling, a short way before the line for a fresh timed lap.
#include <stdio.h>
#include <stdlib.h>

#include "../../engine/base/log.h"
#include "../../engine/gfx/render3d.h"
#include "../../engine/input/input.h"
#include "../../engine/perf.h"
#include "../../engine/platform.h"
#include "../drive_test.h"
#include "../engine_sound.h"
#include "../game.h"
#include "../race/drive_session.h"
#include "../settings.h"
#include "../track/track_mesh.h"
#include "../track/scenery_view.h"
#include "../track/terrain_view.h"
#include "../track_library.h"
#include "../vehicle/autopilot.h"
#include "../vehicle/car_mesh.h"

namespace {

using ui::pt;

constexpr f32 TICK_S = 1.0f / (f32)TIMING_TICK_HZ;
constexpr f32 TRACK_CHUNK_M = 200.0f;  // the track mesh is culled in cells of this size (view and shadows)
constexpr u32 MAX_TICKS_PER_FRAME = 12;  // below ~10 fps the game slows down instead of spiralling
const ui::Id PAUSE_MODAL = 0x64726976655f7061ull;

enum CamMode : i32 { CAM_CHASE = 0, CAM_COCKPIT = 1, CAM_TV = 2, CAM_COUNT = 3 };
const char* const CAM_NAMES[CAM_COUNT] = {"Chase", "Cockpit", "TV"};

// HUD colours: the HUD sits on the 3D view, so it does not follow the interface theme.
constexpr Color HUD_BG = rgba8(12, 14, 20, 178);
constexpr Color HUD_BG_SOFT = rgba8(12, 14, 20, 120);
constexpr Color HUD_INK = rgba8(246, 247, 250);
constexpr Color HUD_DIM = rgba8(168, 175, 190);
constexpr Color HUD_GOOD = rgba8(70, 214, 120);
constexpr Color HUD_BAD = rgba8(240, 82, 72);
constexpr Color HUD_WARN = rgba8(246, 196, 60);
constexpr Color HUD_ACCENT = rgba8(255, 122, 48);
constexpr Color HUD_GHOST = rgba8(140, 200, 255);

const u32 PAINT[3] = {0xFF1E50C8u, 0xFFF07814u, 0xFF28A05Au};  // RGBA8, byte 0 = red
constexpr u32 GHOST_TINT = 0x6EFFD49Au;                             // light blue, see-through

struct TvCam {
    Vec3 pos;
};

// Cameras, built the way docs/research/APEXDRAWN-DRIVING-MODEL.md 12 describes ApexDrawn's (our
// code). Chase: the camera's position follows a point CHASE_BACK behind (x 1 + 0.075 min(v / 98, 1))
// and CHASE_UP above the car with the blend 1 - exp(-(6.5 + 0.05 v) dt) per drawn frame (the height
// at 0.8 x that), and it looks rigidly at a point 9 m ahead and 1.5 m up. The lag puts it farther
// back at speed and the car a little to the outside in turns. The class's back / up multipliers are
// in StandardParams (car.h). Cockpit = their bonnet / seat view, rigid on the car. Both use the
// vertical FOV 64 + 21 min(v / 98, 1)^0.78 degrees, eased at 4 / s. Shake only from wall hits:
// min(0.9, v / 26) above 1.5 m/s, fading as exp(-4 t). (Their closer chase view, 6.4 m / 2.6 m, has
// no camera slot of ours yet.)
constexpr f32 CHASE_BACK = 9.2f, CHASE_UP = 3.5f;  // m
constexpr f32 CHASE_AHEAD = 9.0f, CHASE_LOOK_UP = 1.5f;
constexpr f32 CHASE_STRETCH = 0.075f;              // farther at CAM_FOV_SPEED and above
constexpr f32 CHASE_RATE = 6.5f, CHASE_RATE_V = 0.05f, CHASE_HEIGHT_SHARE = 0.8f;
constexpr f32 CHASE_MIN_HEIGHT = 1.2f;             // m above the ground under the camera
constexpr f32 CHASE_CEILING_GAP = 0.7f;            // m under a tunnel's ceiling
constexpr f32 TUNNEL_AMBIENT = 0.5f;               // ambient light inside a tunnel (share of outside)
constexpr f32 TUNNEL_ADAPT = 3.0f;                 // 1/s: how fast the light changes at a portal
constexpr f32 CAM_FOV = 64.0f, CAM_FOV_GAIN = 21.0f, CAM_FOV_EXP = 0.78f, CAM_FOV_RATE = 4.0f;  // degrees
constexpr f32 CAM_FOV_SPEED = 98.0f;               // m/s
constexpr f32 SHAKE_FROM = 1.5f, SHAKE_SPEED = 26.0f, SHAKE_MAX = 0.9f, SHAKE_DECAY = 4.0f;
// Cockpit / nose eye in model space (origin on the ground below the middle of the wheelbase).
const Vec3 EYE[3] = {Vec3(0.0f, 1.12f, -0.12f), Vec3(0.0f, 1.00f, -0.30f), Vec3(0.0f, 1.22f, 0.30f)};
// Cockpit view tilted down a little (radians), so the nose shows at the bottom.
const f32 EYE_PITCH[3] = {0.03f, 0.13f, 0.03f};

// The pose the renderer draws: the car between two ticks.
struct Pose {
    Vec3 pos;
    Quat rot;
    Vec3 wheel_pos[4];
    f32 steer[4];
    f32 spin[4];
    Vec3 vel;
};

struct Drive {
    DriveTrack track;       // fixed address: the Ground points into its world
    DriveSession s;
    bool active = false;
    bool demo = false;      // --autopilot: the autopilot drives (render tests)
    Autopilot ap;

    // Meshes
    bool meshes_dirty = true;
    render3d::Mesh track_mesh;
    render3d::Mesh body[3], wheel[3];
    bool car_meshes = false;
    Scenery scenery;        // buildings, stands, ways, trees (the view points into it)
    f32 env_time = 0;       // seconds, for moving water

    // Time and input
    f32 acc = 0;
    bool paused = false;
    f32 steer = 0, throttle = 0, brake = 0;  // keyboard after per-tick shaping
    i8 pending_shift = 0;
    bool pad_x_held = false;  // X chose "New lap": no handbrake until it is let go

    // Camera
    i32 cam = CAM_CHASE;
    bool cam_ready = false;
    Vec3 chase_pos;           // the chase camera's lagged position
    f32 fov = CAM_FOV;        // degrees, vertical
    f32 shake = 0;
    Array<TvCam> tv;
    i32 tv_index = -1;
    f32 orbit_yaw = 0, orbit_pitch = 0.35f, orbit_dist = 9.0f;
    bool orbit_ready = false;

    // Messages
    StrBuf message;
    Color message_color = HUD_INK;
    f32 message_until = 0;
    f32 go_until = 0;

    // Command-line overrides (render tests)
    i32 arg_camera = -1;
    i32 arg_handling = -1;
    f32 arg_render_scale = 0;  // --render-scale: a fixed 3D resolution scale (tests)
    f32 arg_start_s = -1;      // --start-s: the car starts at this lap distance (render tests of a spot)
    // --view level:<k> | struct:<k> | s:<metres>: a fixed camera looking at a crossing of the track with
    // itself, a structure (track_structures.h) or a point of the lap, from --view-yaw / --view-pitch
    // (degrees) and --view-dist (metres); render-test screenshots of the maps. --view xy:<x>,<y> looks at
    // a point of the map (track space, metres; yaw 0 = north). The camera never goes under the ground.
    i32 view_kind = 0;  // 0 none, 1 level crossing, 2 structure, 3 lap distance, 4 map point
    f32 tunnel_light = 1;  // ambient light factor, 1 outside, TUNNEL_AMBIENT deep in a tunnel
    f32 view_value = 0, view_yaw = 30, view_pitch = 25, view_dist = 60;
    Vec2 view_xy;
};

Drive g;

// ---------------------------------------------------------------------------------------------
// Session

Handling current_handling() { return settings().handling == 1 ? Handling::FormulaBeta : Handling::Standard; }

Assists current_assists() {
    const Settings& st = settings();
    Assists a;
    a.auto_gears = st.assist_auto_gears;
    a.abs = st.assist_abs;
    a.traction = st.assist_traction;
    a.stability = st.assist_stability;
    a.steering_help = st.assist_steering;
    return a;
}

Handling session_handling() {
    Handling h = current_handling();
    if (g.arg_handling >= 0) h = g.arg_handling == 1 ? Handling::FormulaBeta : Handling::Standard;
    return h;
}

// One file per track and handling (Formula handling ghosts never replace Standard ones).
StrBuf ghost_path(u32 hash, Handling h) {
    return str_format("%s/ghosts/%08x%s.ghost", StrBuf(plat::user_data_dir()).c_str(), hash, h == Handling::FormulaBeta ? "-beta" : "");
}

// Loads the saved best ghost for the handling the next session uses. Ghosts of another world version
// (older ones were driven on flat maps, or before the bridges) are left out (drive_ghost_usable), and
// so is their lap time; the next best lap replaces the file.
void load_ghost(Handling h) {
    ghost_clear(&g.s.ghost.best);
    Array<u8> bytes;
    if (!plat::file_read(ghost_path(g.track.hash, h).str(), &bytes)) return;
    Ghost gh;
    if (!ghost_read(bytes.data, bytes.count, &gh)) {
        LOG_WARN("Ghost file for track %08x could not be read", g.track.hash);
        return;
    }
    if (!drive_ghost_usable(g.track, h, gh)) {
        LOG_INFO("Ghost for track %08x left out (world version %u, now %u)", g.track.hash, (u32)gh.world_version,
                 (u32)GHOST_WORLD_VERSION);
        return;
    }
    ghost_copy(gh, &g.s.ghost.best);
}

constexpr u32 MAX_GHOST_FILES = 60;  // every Quick race track leaves one; the oldest go first

void prune_ghosts(const StrBuf& dir) {
    Array<StrBuf> names;
    if (!plat::dir_list(dir.str(), &names)) return;
    struct Entry {
        StrBuf path;
        i64 mtime;
    };
    Array<Entry> files;
    for (const StrBuf& n : names) {
        if (!str_ends_with(n.str(), ".ghost")) continue;
        Entry& e = files.push();
        e.path = str_format("%s/%s", dir.c_str(), n.c_str());
        e.mtime = plat::file_mtime(e.path.str());
    }
    while (files.count > MAX_GHOST_FILES) {
        u32 oldest = 0;
        for (u32 i = 1; i < files.count; i++)
            if (files[i].mtime < files[oldest].mtime) oldest = i;
        plat::file_delete(files[oldest].path.str());
        files[oldest] = static_cast<Entry&&>(files[files.count - 1]);
        files.count--;
    }
}

void save_ghost() {
    if (g.demo || plat::is_headless() || g.s.ghost.best.lap_ms == 0) return;
    StrBuf dir = str_format("%s/ghosts", StrBuf(plat::user_data_dir()).c_str());
    plat::dir_create_all(dir.str());
    Array<u8> bytes;
    ghost_write(g.s.ghost.best, &bytes);
    if (!plat::file_write_atomic(ghost_path(g.track.hash, g.s.handling).str(), bytes.data, bytes.count)) LOG_WARN("Could not save the ghost");
    else LOG_INFO("Drive: ghost saved (%u ms)", g.s.ghost.best.lap_ms);
    prune_ghosts(dir);
}

void build_tv_cameras() {
    g.tv.clear();
    // The spots are shared with the scenery, which keeps their view of the road free of trees.
    Array<TrackTvSpot> spots;
    track_tv_spots(g.track.world, &spots);
    for (const TrackTvSpot& sp : spots) {
        TvCam c;
        c.pos = sp.pos;
        g.tv.push(c);
    }
    g.tv_index = -1;
}

void reset_controls() {
    g.acc = 0;
    g.steer = g.throttle = g.brake = 0;
    g.pending_shift = 0;
    g.cam_ready = false;
    g.message.clear();
    g.message_until = 0;
    g.go_until = 0;
}

void start_session() {
    drive_session_start(&g.s, &g.track, session_handling(), current_assists(), 0);
    if (g.arg_start_s >= 0.0f) {
        // Render tests: put the car on the centre line at that lap distance, facing along the road.
        const TrackWorld& w = g.track.world;
        Vec3 p, fwd, right;
        track_frame(w, g.arg_start_s, &p, &fwd, &right);
        car_reset(&g.s.state, g.s.car, p + Vec3(0, 0.3f, 0), atan2f(fwd.x, fwd.z), g.track.ground);
        g.s.prev = g.s.state;
        g.s.pos = track_locate(w, g.s.state.pos, TRACK_NO_HINT);
    }
    reset_controls();
    if (g.demo) drive_autopilot_setup(&g.ap, g.s);
}

void close_pause() {
    if (ui::modal_is_open(PAUSE_MODAL)) ui::close_modal();
    g.paused = false;
}

void leave(bool home) {
    LOG_INFO("Drive: leaving to %s", home ? "home" : "the previous screen");
    close_pause();
    engine_sound_stop();
    settings_save();
    if (home) go_home();
    else go_back();
}

// ---------------------------------------------------------------------------------------------
// Input: devices -> one CarInput per tick. The keyboard shaping runs per tick with fixed rates, so
// it is deterministic and the same at every frame rate.

struct DeviceInput {
    i32 key_steer = 0;   // -1 left, +1 right
    bool key_throttle = false, key_brake = false, handbrake = false;
    f32 pad_steer = 0, pad_throttle = 0, pad_brake = 0;
};

bool key_any(input::Key a, input::Key b) { return input::key_down(a) || input::key_down(b); }

DeviceInput read_devices() {
    using input::Key;
    DeviceInput d;
    bool left = key_any(Key::Left, Key::A), right = key_any(Key::Right, Key::D);
    d.key_steer = (right ? 1 : 0) - (left ? 1 : 0);
    d.key_throttle = key_any(Key::Up, Key::W);
    d.key_brake = key_any(Key::Down, Key::S);
    d.handbrake = input::key_down(Key::Space);
    input::GamepadState pad = input::gamepad_any();
    if (pad.connected) {
        d.pad_steer = car_pad_steer(pad.lx, g.s.handling);
        d.pad_throttle = pad.rt;
        d.pad_brake = pad.lt;
        if (!(pad.buttons & input::GP_X)) g.pad_x_held = false;
        if ((pad.buttons & input::GP_X) && !g.pad_x_held) d.handbrake = true;
    }
    return d;
}

CarInput tick_input(const DeviceInput& d) {
    // Keyboard shaping per handling (car_keyboard_steer / car_keyboard_pedal in car.h). Standard: none,
    // the car smooths its steering itself.
    Handling h = g.s.handling;
    g.steer = car_keyboard_steer(g.steer, (f32)d.key_steer, h);
    g.throttle = car_keyboard_pedal(g.throttle, d.key_throttle, h);
    g.brake = car_keyboard_pedal(g.brake, d.key_brake, h);
    CarInput in;
    in.steer = Clamp(g.steer + d.pad_steer, -1.0f, 1.0f);
    in.throttle = Max(g.throttle, d.pad_throttle);
    in.brake = Max(g.brake, d.pad_brake);
    in.handbrake = d.handbrake;
    in.shift = g.pending_shift;
    g.pending_shift = 0;
    return in;
}

void show_message(Str text, Color c, f32 seconds) {
    g.message.set(text);
    g.message_color = c;
    g.message_until = ui::time() + seconds;
}

void format_time(char* buf, usize n, u32 ms) {
    u32 m = ms / 60000, s = (ms / 1000) % 60, f = ms % 1000;
    if (m) snprintf(buf, n, "%u:%02u.%03u", m, s, f);
    else snprintf(buf, n, "%u.%03u", s, f);
}

void handle_events() {
    u8 e = g.s.events;
    char buf[64], t[32];
    if (e & LAP_EVENT_FINISHED) {
        format_time(t, sizeof(t), g.s.timer.last_ms);
        snprintf(buf, sizeof(buf), "Stage complete  %s", t);
        show_message(buf, g.s.timer.last_valid ? HUD_GOOD : HUD_WARN, 6.0f);
    } else if (e & LAP_EVENT_COMPLETED) {
        format_time(t, sizeof(t), g.s.timer.last_ms);
        if (e & LAP_EVENT_NEW_BEST) snprintf(buf, sizeof(buf), "Best lap  %s", t);
        else snprintf(buf, sizeof(buf), "Lap %u  %s%s", g.s.timer.laps, t, g.s.timer.last_valid ? "" : "  (invalid)");
        show_message(buf, (e & LAP_EVENT_NEW_BEST) ? HUD_GOOD : g.s.timer.last_valid ? HUD_INK : HUD_WARN, 3.5f);
    }
    if (e & (LAP_EVENT_COMPLETED | LAP_EVENT_FINISHED))
        LOG_INFO("Drive: lap %u %u.%03u %s%s", g.s.timer.laps, g.s.timer.last_ms / 1000, g.s.timer.last_ms % 1000,
                 g.s.timer.last_valid ? "valid" : "invalid", (e & LAP_EVENT_NEW_BEST) ? " best" : "");
    if (g.s.ghost.best_changed) save_ghost();
}

void simulate(const DeviceInput& d) {
    g.acc += Min(ui::dt(), 0.25f);
    u32 n = 0;
    while (g.acc >= TICK_S && n < MAX_TICKS_PER_FRAME) {
        CarInput in;
        if (g.demo) {
            if (g.s.phase == DrivePhase::Running) in = autopilot_drive(&g.ap, g.s.state);
            else in.throttle = drive_session_launch_throttle(g.s);
        } else {
            in = tick_input(d);
        }
        bool was_countdown = g.s.phase == DrivePhase::Countdown;
        drive_session_step(&g.s, in);
        if (g.s.state.wall_impact > SHAKE_FROM) g.shake = Max(g.shake, Min(SHAKE_MAX, g.s.state.wall_impact / SHAKE_SPEED));
        if (was_countdown && g.s.phase != DrivePhase::Countdown) g.go_until = ui::time() + 1.0f;
        handle_events();
        g.acc -= TICK_S;
        n++;
    }
    if (n == MAX_TICKS_PER_FRAME) g.acc = Min(g.acc, TICK_S);
}

// ---------------------------------------------------------------------------------------------
// Drawing the 3D view

f32 lerp_angle(f32 a, f32 b, f32 t) { return a + wrap_angle(b - a) * t; }

Pose interpolate(f32 alpha) {
    const CarState& a = g.s.prev;
    const CarState& b = g.s.state;
    Pose p;
    p.pos = lerp(a.pos, b.pos, alpha);
    p.rot = quat_nlerp(a.rot, b.rot, alpha);
    p.vel = lerp(a.vel, b.vel, alpha);
    for (int i = 0; i < 4; i++) {
        p.wheel_pos[i] = lerp(a.wheel[i].pos, b.wheel[i].pos, alpha);
        p.steer[i] = lerpf(a.wheel[i].steer_angle, b.wheel[i].steer_angle, alpha);
        p.spin[i] = lerp_angle(a.wheel[i].spin_angle, b.wheel[i].spin_angle, alpha);
    }
    return p;
}

// Model matrix of the body mesh for a centre-of-mass pose (the mesh origin is on the ground below the
// middle of the wheelbase; the CoG is cog_height above the ground and not at the wheelbase middle).
Mat4 body_matrix(CarClass c, Vec3 pos, Quat rot) {
    const CarParams& p = car_params(c);
    Vec3 offset(0.0f, -p.cog_height, p.wheelbase * (0.5f - p.weight_front));
    return mat4_translate(pos) * mat4_from_quat(rot) * mat4_translate(offset);
}

void ensure_meshes() {
    if (!g.car_meshes) {
        for (int c = 0; c < 3; c++) {
            MeshData body, wheel;
            car_mesh_build(c, PAINT[c], &body, &wheel);
            g.body[c] = render3d::mesh_create(body);
            g.wheel[c] = render3d::mesh_create(wheel);
        }
        g.car_meshes = true;
    }
    if (g.meshes_dirty) {
        if (render3d::valid(g.track_mesh)) render3d::mesh_destroy(g.track_mesh);
        // The scenery is placed on a worker thread while the track and terrain meshes are built here
        // (they only read the track world).
        f64 t0 = plat::now_seconds();
        plat::Job job;
        plat::job_start(&job, [](void*) {
            f64 ts = plat::now_seconds();
            scenery_build(g.track.world, g.track.detail.valid ? &g.track.detail : nullptr, &g.scenery);
            LOG_INFO("Scenery placed in %.0f ms (%u buildings dropped at the corridor)", (plat::now_seconds() - ts) * 1000.0,
                     g.scenery.dropped_buildings);
        }, nullptr);
        MeshData md;
        track_mesh_build(g.track.world, &md);
        g.track_mesh = render3d::mesh_create(md, TRACK_CHUNK_M);
        LOG_INFO("Load: track mesh built in %.0f ms", (plat::now_seconds() - t0) * 1000.0);
        // The terrain, built around the start grid first.
        Vec3 start;
        f32 heading = 0;
        track_grid_slot(g.track.world, 0, &start, &heading);
        terrain_view_set(&g.track.world, start + Vec3(0, 4, 0), render3d::quality());
        plat::job_wait(&job);
        scenery_view_set(&g.scenery, start + Vec3(0, 4, 0), (SceneryDensity)Clamp(settings().scenery, 0, 2));
        g.meshes_dirty = false;
    }
}

void draw_car(const Pose& p, CarClass c) {
    int ci = (int)c;
    render3d::draw_mesh(g.body[ci], body_matrix(c, p.pos, p.rot));
    const CarMeshDims& dm = car_mesh_dims(ci);
    Mat4 r = mat4_from_quat(p.rot);
    for (int w = 0; w < 4; w++) {
        bool front = w < 2;
        f32 rad = front ? dm.wheel_radius_front : dm.wheel_radius_rear;
        f32 wid = front ? dm.wheel_width_front : dm.wheel_width_rear;
        Mat4 m = mat4_translate(p.wheel_pos[w]) * r * mat4_rotate_y(-p.steer[w]) * mat4_rotate_x(p.spin[w]) *
                 mat4_scale(Vec3(wid, rad, rad));
        render3d::draw_mesh(g.wheel[ci], m);
    }
}

void draw_ghost(f32 alpha) {
    const Ghost& gh = g.s.ghost.best;
    if (gh.lap_ms == 0 || g.s.timer.state != LapState::Running || g.s.timer.out_lap) return;
    f32 lap_t = ((f32)(g.s.tick - g.s.timer.lap_start_tick) + alpha) * TICK_S;
    GhostFrame f;
    if (!ghost_sample(gh, lap_t, &f)) return;
    // Fade it out when it is right on top of the car (it would only flicker through the body).
    f32 d = distance(f.pos, g.s.state.pos);
    if (d < 1.5f) return;
    int ci = (int)g.s.car;
    Mat4 model = body_matrix(g.s.car, f.pos, f.rot);
    render3d::draw_mesh(g.body[ci], model, GHOST_TINT, false);
    const CarMeshDims& dm = car_mesh_dims(ci);
    const CarParams& cp = car_params(g.s.car);
    Mat4 ground = mat4_translate(f.pos) * mat4_from_quat(f.rot) *
                  mat4_translate(Vec3(0.0f, -cp.cog_height, cp.wheelbase * (0.5f - cp.weight_front)));
    for (int w = 0; w < 4; w++) {
        bool front = w < 2;
        f32 rad = front ? dm.wheel_radius_front : dm.wheel_radius_rear;
        f32 wid = front ? dm.wheel_width_front : dm.wheel_width_rear;
        Mat4 m = ground * mat4_translate(car_mesh_wheel_pos(ci, w)) * mat4_rotate_y(front ? -f.steer : 0.0f) *
                 mat4_rotate_x(f.wheel_spin) * mat4_scale(Vec3(wid, rad, rad));
        render3d::draw_mesh(g.wheel[ci], m, GHOST_TINT, false);
    }
}

Vec3 flat_dir(Vec3 v, Vec3 fallback) {
    Vec3 f(v.x, 0, v.z);
    f32 l = length(f);
    return l > 1e-4f ? f / l : fallback;
}

// The fixed --view camera (render tests).
void view_camera(render3d::Camera* cam) {
    const TrackWorld& w = g.track.world;
    Vec3 target, fwd, right;
    track_frame(w, 0.0f, &target, &fwd, &right);
    u32 k = (u32)Max(0.0f, g.view_value);
    if (g.view_kind == 1 && k < w.levels.count) {
        const TrackLevelCrossing& lc = w.levels[k];
        target = track_to_world(lc.pos);
        target.y = (lc.h_over + lc.h_under) * 0.5f;
        track_frame(w, lc.s_under, nullptr, &fwd, &right);
    } else if (g.view_kind == 2 && k < w.structures.count) {
        static bool listed = false;  // render tests: the list of structures, to pick one by index
        for (u32 i = 0; i < w.structures.count && !listed; i++)
            LOG_INFO("Structure %u: s %.0f m, %s %s, at %.0f, %.0f", i, w.structures[i].s,
                     w.structures[i].kind == TrackStructKind::Overpass ? "overpass" : "underpass",
                     w.structures[i].what == TrackStructWhat::Road ? "road" : w.structures[i].what == TrackStructWhat::Path ? "path" : w.structures[i].what == TrackStructWhat::Railway ? "railway" : "pit lane",
                     w.structures[i].pos.x, w.structures[i].pos.y);
        listed = true;
        // Yaw 0 looks along the structure's own line.
        const TrackStructure& st = w.structures[k];
        target = track_to_world(st.pos);
        target.y = st.track_h + 2.0f;
        u32 best = 0;
        for (u32 i = 1; i < st.count; i++)
            if (distance(w.struct_pts[st.first + i].p, st.pos) < distance(w.struct_pts[st.first + best].p, st.pos)) best = i;
        u32 a = best > 0 ? best - 1 : best, b = best + 1 < st.count ? best + 1 : best;
        fwd = normalize(track_dir_to_world(w.struct_pts[st.first + b].p - w.struct_pts[st.first + a].p));
        right = cross(fwd, Vec3(0, 1, 0));
    } else if (g.view_kind == 3) {
        track_frame(w, g.view_value, &target, &fwd, &right);
    } else if (g.view_kind == 4) {
        target = track_to_world(g.view_xy);
        target.y = terrain_height(w.terrain, g.view_xy) + 2.0f;
        fwd = normalize(track_dir_to_world(Vec2(0, 1)));
        right = cross(fwd, Vec3(0, 1, 0));
    }
    // Yaw 0 looks along the track's direction there (structures: along their line); positive turns the
    // camera to the right of it.
    f32 yaw = g.view_yaw * DEG_TO_RAD, pitch = g.view_pitch * DEG_TO_RAD;
    Vec3 look = (fwd * cosf(yaw) + right * sinf(yaw)) * cosf(pitch) - Vec3(0, sinf(pitch), 0);
    cam->position = target - look * g.view_dist;
    Vec2 cq = world_to_track(cam->position);
    cam->position.y = Max(cam->position.y, terrain_height(w.terrain, cq) + 1.5f);
    cam->forward = look;
    cam->fov_y = 55.0f * DEG_TO_RAD;
}

render3d::Camera make_camera(const Pose& p, f32 dt) {
    render3d::Camera cam;
    CarClass c = g.s.car;
    int ci = (int)c;
    const CarParams& cp = car_params(c);
    const StandardParams& look = cp.standard;  // camera multipliers (every handling)
    dt = Clamp(dt, 0.0f, 0.1f);
    Vec3 fwd = quat_rotate(p.rot, Vec3(0, 0, 1));
    Vec3 fwd_h = flat_dir(fwd, Vec3(0, 0, 1));
    f32 speed = length(p.vel);
    f32 sv = saturate(speed / CAM_FOV_SPEED);
    f32 fov_want = CAM_FOV + CAM_FOV_GAIN * powf(sv, CAM_FOV_EXP);
    Vec3 ground_pt = p.pos - Vec3(0, cp.cog_height, 0);
    Vec3 chase_want = ground_pt - fwd_h * (CHASE_BACK * look.cam_back * (1.0f + CHASE_STRETCH * sv)) +
                      Vec3(0, CHASE_UP * look.cam_up, 0);
    if (!g.cam_ready) {
        g.chase_pos = chase_want;
        g.fov = fov_want;
        g.shake = 0;
        g.tv_index = -1;
        g.cam_ready = true;
    }
    // The chase position follows in every mode, so switching back is smooth.
    f32 blend = 1.0f - expf(-(CHASE_RATE + CHASE_RATE_V * speed) * dt);
    g.chase_pos.x += (chase_want.x - g.chase_pos.x) * blend;
    g.chase_pos.z += (chase_want.z - g.chase_pos.z) * blend;
    g.chase_pos.y += (chase_want.y - g.chase_pos.y) * blend * CHASE_HEIGHT_SHARE;
    g.fov = approach_exp(g.fov, fov_want, CAM_FOV_RATE, dt);
    g.shake *= expf(-SHAKE_DECAY * dt);

    if (g.paused) {
        // Free orbit around the car: drag to turn, wheel to zoom; turns slowly by itself.
        if (!g.orbit_ready) {
            g.orbit_yaw = atan2f(-fwd_h.x, -fwd_h.z);
            g.orbit_pitch = 0.32f;
            g.orbit_dist = CHASE_BACK * look.cam_back * 1.2f;
            g.orbit_ready = true;
        }
        Vec2 md = input::mouse_delta();
        bool drag = input::mouse_down(input::MouseButton::Right) || input::mouse_down(input::MouseButton::Middle);
        if (drag) {
            g.orbit_yaw -= md.x * 0.006f;
            g.orbit_pitch = Clamp(g.orbit_pitch + md.y * 0.005f, 0.05f, 1.35f);
        } else {
            g.orbit_yaw += dt * 0.18f;
        }
        input::GamepadState pad = input::gamepad_any();
        g.orbit_yaw += pad.rx * dt * 1.8f;
        g.orbit_pitch = Clamp(g.orbit_pitch - pad.ry * dt * 1.2f, 0.05f, 1.35f);
        if (input::wheel() != 0) g.orbit_dist = Clamp(g.orbit_dist * powf(0.88f, input::wheel()), 3.0f, 40.0f);
        Vec3 target = p.pos + Vec3(0, 0.4f, 0);
        Vec3 off(sinf(g.orbit_yaw) * cosf(g.orbit_pitch), sinf(g.orbit_pitch), cosf(g.orbit_yaw) * cosf(g.orbit_pitch));
        cam.position = target + off * g.orbit_dist;
        cam.position.y = Max(cam.position.y, 0.4f);
        cam.forward = target - cam.position;
        cam.fov_y = 50.0f * DEG_TO_RAD;
        return cam;
    }
    g.orbit_ready = false;

    if (g.cam == CAM_COCKPIT) {
        Mat4 model = body_matrix(c, p.pos, p.rot);
        cam.position = transform_point(model, EYE[ci]);
        Vec3 up = quat_rotate(p.rot, Vec3(0, 1, 0));
        cam.forward = fwd * cosf(EYE_PITCH[ci]) - up * sinf(EYE_PITCH[ci]);
        cam.up = up;
        cam.fov_y = g.fov * DEG_TO_RAD;
        cam.near_z = 0.05f;
        return cam;
    }
    if (g.cam == CAM_TV && g.tv.count) {
        // Nearest trackside camera, switching only when another is clearly closer.
        i32 best = -1;
        f32 best_d = 1e30f;
        for (u32 i = 0; i < g.tv.count; i++) {
            f32 d = length_sq(g.tv[i].pos - p.pos);
            if (d < best_d) {
                best_d = d;
                best = (i32)i;
            }
        }
        if (g.tv_index < 0 || g.tv_index >= (i32)g.tv.count) g.tv_index = best;
        else if (best != g.tv_index && sqrtf(best_d) < distance(g.tv[(u32)g.tv_index].pos, p.pos) * 0.8f) g.tv_index = best;
        Vec3 eye = g.tv[(u32)g.tv_index].pos;
        Vec3 target = p.pos + Vec3(0, 0.5f, 0);
        f32 d = Max(distance(eye, target), 1.0f);
        cam.position = eye;
        cam.forward = target - eye;
        cam.fov_y = Clamp(2.0f * atanf(7.0f / d), 6.0f * DEG_TO_RAD, 55.0f * DEG_TO_RAD);
        return cam;
    }
    // Chase: the lagged position, looking at a point rigidly ahead of the car.
    Vec3 pos = g.chase_pos;
    if (g.shake > 1e-3f) {
        f32 tt = (f32)ui::time();
        pos += Vec3(sinf(tt * 31.7f) * 0.7f, sinf(tt * 43.1f + 1.3f) * 0.5f, sinf(tt * 37.9f + 2.1f) * 0.7f) * g.shake;
    }
    GroundHit gh;
    f32 floor_y = ground_pt.y;
    if (g.track.ground.sample && g.track.ground.sample(g.track.ground.user, pos, &gh) && isfinite(gh.height)) floor_y = gh.height;
    pos.y = Max(pos.y, floor_y + CHASE_MIN_HEIGHT);
    // In a tunnel (and just outside its portals) the camera stays under the ceiling.
    f32 ceil_y;
    if (track_world_ceiling(g.track.world, pos, 10.0f, &ceil_y) || track_world_ceiling(g.track.world, ground_pt + Vec3(0, 1, 0), 0.0f, &ceil_y))
        pos.y = Min(pos.y, Max(ceil_y - CHASE_CEILING_GAP, floor_y + 0.6f));
    Vec3 target = ground_pt + fwd_h * CHASE_AHEAD + Vec3(0, CHASE_LOOK_UP * look.cam_up, 0);
    cam.position = pos;
    cam.forward = target - pos;
    cam.fov_y = g.fov * DEG_TO_RAD;
    return cam;
}

// ---------------------------------------------------------------------------------------------
// Engine sound

void update_sound() {
    if (plat::is_headless()) return;
    engine_sound_start();
    const CarState& st = g.s.state;
    const CarParams& cp = car_params(g.s.car);
    const TyreParams& tp = g.s.handling == Handling::FormulaBeta ? cp.tyre_beta : cp.tyre_standard;
    EngineSoundInput in;
    in.rpm = st.rpm;
    in.idle_rpm = cp.idle_rpm;
    in.limiter_rpm = cp.limiter_rpm;
    in.cylinders = g.s.car == CarClass::Kart ? 1.0f : g.s.car == CarClass::Rally ? 4.0f : 6.0f;
    in.throttle = st.throttle_applied;
    f32 slip = 0, rumble = 0;
    i32 contacts = 0;
    bool paved = false;
    for (const WheelState& w : st.wheel) {
        if (!w.contact) continue;
        contacts++;
        rumble += surface_info(w.surface).bumpiness;
        if (w.surface == Surface::Asphalt || w.surface == Surface::Kerb) {
            paved = true;
            f32 sa = fabsf(w.slip_angle) / Max(tp.slip_angle_peak * 1.6f, 1e-3f);
            f32 sr = fabsf(w.slip_ratio) / Max(tp.slip_ratio_peak * 1.8f, 1e-3f);
            slip = Max(slip, Max(sa, sr));
        }
    }
    if (g.s.handling == Handling::Standard && paved) slip = Max(slip, st.slip);  // sideways speed and drift
    in.slip = saturate(slip);
    in.rumble = contacts ? saturate(rumble / (f32)contacts) : 0.0f;
    in.speed = length(st.vel);
    in.volume = g.paused ? 0.0f : 1.0f;
    engine_sound_update(in);
}

// ---------------------------------------------------------------------------------------------
// HUD

void hud_box(Rect r) { ui::canvas()->round_rect(r, pt(10), HUD_BG); }

void hud_text(Rect r, Str s, font::FontId f, f32 size, Color c, ui::Align a = ui::Align::Left) { ui::text(r, s, f, size, c, a); }

void draw_minimap(Rect r, const Pose& p) {
    const TrackShape& sh = g.track.shape;
    if (sh.pts.count < 2) return;
    draw2d::Canvas* cv = ui::canvas();
    hud_box(r);
    Rect in = rect_inset(r, pt(12));
    Vec2 mn = sh.min, mx = sh.max;
    f32 bw = Max(mx.x - mn.x, 1.0f), bh = Max(mx.y - mn.y, 1.0f);
    f32 sc = Min(in.w / bw, in.h / bh);
    Vec2 mid = (mn + mx) * 0.5f;
    Vec2 c(in.x + in.w * 0.5f, in.y + in.h * 0.5f);
    auto to_screen = [&](Vec2 q) { return Vec2(c.x + (q.x - mid.x) * sc, c.y - (q.y - mid.y) * sc); };
    Array<Vec2> line;
    u32 step = Max(1u, sh.pts.count / 500u);
    for (u32 i = 0; i < sh.pts.count; i += step) line.push(to_screen(sh.pts[i]));
    bool closed = g.track.world.closed;
    if (!closed) line.push(to_screen(sh.pts[sh.pts.count - 1]));
    f32 w = Max(pt(3), g.track.world.width * sc);
    cv->polyline(line.data, line.count, w + pt(3), rgba8(0, 0, 0, 120), closed);
    cv->polyline(line.data, line.count, w, rgba8(225, 228, 236, 235), closed);
    // Start line (A) and, on stages, the finish (B).
    Vec2 a = to_screen(sh.pts[0]);
    cv->circle(a, pt(4), HUD_INK);
    cv->circle(a, pt(2.5f), rgba8(20, 20, 20));
    if (!closed) cv->circle(to_screen(sh.pts[sh.pts.count - 1]), pt(4), HUD_GOOD);
    // Ghost and car.
    const Ghost& gh = g.s.ghost.best;
    GhostFrame f;
    if (gh.lap_ms && g.s.timer.state == LapState::Running && !g.s.timer.out_lap &&
        ghost_sample(gh, (f32)(g.s.tick - g.s.timer.lap_start_tick) * TICK_S, &f)) {
        cv->circle(to_screen(world_to_track(f.pos)), pt(4.5f), HUD_GHOST);
    }
    Vec2 cp = to_screen(world_to_track(p.pos));
    cv->circle(cp, pt(6.5f), rgba8(0, 0, 0, 160));
    cv->circle(cp, pt(5), HUD_ACCENT);
}

void draw_start_lights(Rect area) {
    u32 red = 0;
    bool green = false;
    drive_session_lights(g.s, &red, &green);
    bool show_green = green && ui::time() < g.go_until;
    if (g.s.phase != DrivePhase::Countdown && !show_green) return;
    f32 rr = pt(17);
    f32 gap = pt(14);
    f32 w = rr * 2 * 3 + gap * 4;
    Rect box(area.x + (area.w - w) * 0.5f, area.y + pt(70), w, rr * 2 + gap * 2);
    ui::canvas()->round_rect(box, pt(14), rgba8(8, 9, 12, 220));
    for (u32 i = 0; i < 3; i++) {
        Vec2 c(box.x + gap + rr + (f32)i * (rr * 2 + gap), box.y + box.h * 0.5f);
        Color col = show_green ? HUD_GOOD : (i < red ? HUD_BAD : rgba8(48, 50, 56));
        ui::canvas()->circle(c, rr, col);
    }
    if (show_green) {
        Rect t(box.x, box.bottom() + pt(8), box.w, pt(40));
        hud_text(t, "GO", font::DISPLAY_BOLD, 34, HUD_GOOD, ui::Align::Center);
    }
}

void draw_hud(Rect area, const Pose& p) {
    const LapTimer& tm = g.s.timer;
    const CarState& st = g.s.state;
    char buf[96], t1[32];
    f32 m = pt(18);
    bool rally = !g.track.world.closed;
    // Loops: the countdown and the first lap are the untimed out lap.
    bool out_lap = !rally && (tm.out_lap || tm.state == LapState::Waiting);

    // ---- Top left: lap / stage, times, delta, sectors
    Rect tl(area.x + m, area.y + m, pt(290), pt(rally ? 150 : 172));
    hud_box(tl);
    Rect in = rect_inset(tl, pt(14), pt(10));
    Rect row = cut_top(&in, pt(24));
    if (rally) {
        f32 left = Max(0.0f, g.track.world.length - g.s.pos.s);
        if (tm.state == LapState::Finished) snprintf(buf, sizeof(buf), "STAGE  finished");
        else snprintf(buf, sizeof(buf), "STAGE  %.2f km to finish", left / 1000.0f);
    } else if (out_lap) {
        snprintf(buf, sizeof(buf), "OUT LAP");
    } else {
        snprintf(buf, sizeof(buf), "LAP  %u", tm.laps + 1);
    }
    hud_text(row, buf, font::UI_BOLD, ui::SIZE_SMALL, HUD_DIM);
    Rect big = cut_top(&in, pt(44));
    if (out_lap) {
        hud_text(big, "Out lap", font::DISPLAY_BOLD, 36, HUD_DIM);
    } else {
        format_time(t1, sizeof(t1), tm.current_ms);
        hud_text(big, t1, font::DISPLAY_BOLD, 36, tm.lap_valid ? HUD_INK : HUD_WARN);
    }
    if (tm.has_delta && tm.state == LapState::Running && !out_lap) {
        i32 dms = tm.delta_ms;
        snprintf(buf, sizeof(buf), "%c%d.%03d", dms <= 0 ? '-' : '+', abs(dms) / 1000, abs(dms) % 1000);
        f32 w = ui::text_width(font::DISPLAY_BOLD, 20, buf) + pt(18);
        Rect dr(big.right() - w, big.y + pt(8), w, pt(28));
        ui::canvas()->round_rect(dr, pt(6), dms <= 0 ? HUD_GOOD : HUD_BAD);
        hud_text(dr, buf, font::DISPLAY_BOLD, 20, rgba8(255, 255, 255), ui::Align::Center);
    }
    // Sectors
    Rect sec = cut_top(&in, pt(26));
    f32 sw = (sec.w - pt(12)) / 3.0f;
    for (int i = 0; i < 3; i++) {
        Rect b(sec.x + (f32)i * (sw + pt(6)), sec.y + pt(2), sw, sec.h - pt(4));
        u32 v = tm.sector_ms[i];
        Color fill = rgba8(255, 255, 255, 28);
        if (v) {
            if (tm.best_sector_ms[i] == 0) fill = rgba8(255, 255, 255, 60);
            else fill = v <= tm.best_sector_ms[i] ? color_alpha(HUD_GOOD, 0.85f) : color_alpha(HUD_WARN, 0.85f);
            format_time(t1, sizeof(t1), v);
            snprintf(buf, sizeof(buf), "%s", t1);
        } else {
            snprintf(buf, sizeof(buf), "S%d", i + 1);
        }
        ui::canvas()->round_rect(b, pt(5), fill);
        hud_text(b, buf, font::UI_BOLD, ui::SIZE_SMALL, v ? rgba8(16, 18, 22) : HUD_DIM, ui::Align::Center);
    }
    cut_top(&in, pt(6));
    if (!rally) {
        Rect lr = cut_top(&in, pt(22));
        if (tm.last_ms) format_time(t1, sizeof(t1), tm.last_ms);
        else snprintf(t1, sizeof(t1), "--");
        snprintf(buf, sizeof(buf), "Last  %s", t1);
        hud_text(lr, buf, font::UI, ui::SIZE_SMALL, tm.last_ms && !tm.last_valid ? HUD_WARN : HUD_DIM);
        Rect br = cut_top(&in, pt(22));
        if (tm.best_ms) format_time(t1, sizeof(t1), tm.best_ms);
        else snprintf(t1, sizeof(t1), "--");
        const Ghost& gh = g.s.ghost.best;
        if (gh.lap_ms && (tm.best_ms == 0 || gh.lap_ms < tm.best_ms)) {
            char gt[32];
            format_time(gt, sizeof(gt), gh.lap_ms);
            snprintf(buf, sizeof(buf), "Best  %s    Ghost  %s", t1, gt);
        } else {
            snprintf(buf, sizeof(buf), "Best  %s", t1);
        }
        hud_text(br, buf, font::UI, ui::SIZE_SMALL, HUD_DIM);
    }
    if (tm.state == LapState::Running && !tm.lap_valid && !out_lap) {
        Rect inv(tl.x, tl.bottom() + pt(8), pt(130), pt(30));
        ui::canvas()->round_rect(inv, pt(8), color_alpha(HUD_BAD, 0.92f));
        hud_text(inv, "Lap invalid", font::UI_BOLD, ui::SIZE_BODY, rgba8(255, 255, 255), ui::Align::Center);
    }

    // ---- Top right: minimap
    f32 ms = Clamp(Min(area.w, area.h) * 0.30f, pt(140), pt(230));
    Rect map_r(area.right() - m - ms, area.y + m, ms, ms);
    draw_minimap(map_r, p);

    // ---- Bottom right: speed, gear, rpm
    Rect br(area.right() - m - pt(250), area.bottom() - m - pt(128), pt(250), pt(128));
    hud_box(br);
    Rect bin = rect_inset(br, pt(14), pt(10));
    Rect rpm_r = cut_top(&bin, pt(12));
    const CarParams& cp = car_params(g.s.car);
    f32 rt = saturate((st.rpm - cp.idle_rpm * 0.8f) / Max(cp.limiter_rpm - cp.idle_rpm * 0.8f, 1.0f));
    ui::canvas()->round_rect(rpm_r, pt(4), rgba8(255, 255, 255, 36));
    Color rc = rt > 0.93f ? HUD_BAD : rt > 0.8f ? HUD_WARN : HUD_GOOD;
    if (rt > 0.01f) ui::canvas()->round_rect(Rect(rpm_r.x, rpm_r.y, Max(rpm_r.w * rt, pt(8)), rpm_r.h), pt(4), rc);
    cut_top(&bin, pt(6));
    Rect gear_r = cut_right(&bin, pt(70));
    ui::canvas()->round_rect(rect_inset(gear_r, 0, pt(4)), pt(10), rgba8(255, 255, 255, 30));
    if (st.gear < 0) snprintf(buf, sizeof(buf), "R");
    else if (st.gear == 0) snprintf(buf, sizeof(buf), "N");
    else snprintf(buf, sizeof(buf), "%d", st.gear);
    hud_text(rect_inset(gear_r, 0, pt(4)), buf, font::DISPLAY_BOLD, 46, HUD_INK, ui::Align::Center);
    bool mph = settings().units == 1;
    f32 v = fabsf(st.speed_kmh) * (mph ? 0.621371f : 1.0f);
    snprintf(buf, sizeof(buf), "%d", (int)(v + 0.5f));
    Rect sp = cut_top(&bin, pt(62));
    hud_text(sp, buf, font::DISPLAY_BOLD, 60, HUD_INK);
    Rect un = cut_top(&bin, pt(18));
    snprintf(buf, sizeof(buf), "%s%s", mph ? "mph" : "km/h", g.s.assists.auto_gears ? "" : "   manual");
    hud_text(un, buf, font::UI_BOLD, ui::SIZE_SMALL, HUD_DIM);

    // ---- Bottom left: small key help
    Rect help(area.x + m, area.bottom() - m - pt(30), pt(rally ? 430 : 490), pt(30));
    ui::canvas()->round_rect(help, pt(8), HUD_BG_SOFT);
    snprintf(buf, sizeof(buf), "%s camera  \xC2\xB7  C change  \xC2\xB7  R reset  \xC2\xB7  Esc pause%s", CAM_NAMES[g.cam],
             rally ? "" : ", new lap");
    hud_text(help, buf, font::UI, ui::SIZE_SMALL, HUD_DIM, ui::Align::Center);

    // ---- Centre: start lights and messages
    draw_start_lights(area);
    if (g.message.len() && ui::time() < g.message_until) {
        f32 w = ui::text_width(font::DISPLAY_BOLD, 28, g.message.str()) + pt(40);
        Rect mr(area.x + (area.w - w) * 0.5f, area.y + pt(150), w, pt(50));
        // In a narrow window it would cover the lap box or the map: put it below them.
        if (mr.x < tl.right() + pt(8) || mr.right() > map_r.x - pt(8))
            mr.y = Max(tl.bottom() + pt(46), map_r.bottom() + pt(8));
        hud_box(mr);
        hud_text(mr, g.message.str(), font::DISPLAY_BOLD, 28, g.message_color, ui::Align::Center);
    }
}

// ---------------------------------------------------------------------------------------------
// Pause menu and the end of a stage

void apply_driving_settings() {
    Handling before = g.s.handling;
    g.s.handling = current_handling();
    g.s.assists = current_assists();
    // A lap driven partly with other handling or assists is not a fair best (nor a fair ghost).
    if (g.s.timer.state == LapState::Running && g.s.timer.lap_valid && !g.s.timer.out_lap) {
        g.s.timer.lap_valid = false;
        show_message("Settings changed: lap invalid", HUD_WARN, 3.0f);
    }
    // Ghosts are kept per handling: the other handling's best ghost takes over.
    if (g.s.handling != before) {
        load_ghost(g.s.handling);
        g.s.ghost.best.handling = (u8)g.s.handling;
        g.s.ghost.best.track_hash = g.track.hash;
        g.s.ghost.best.car_class = (u8)g.s.car;
        g.s.ghost.best.world_version = GHOST_WORLD_VERSION;
        ghost_recorder_drop(&g.s.ghost);
    }
    if (g.demo) drive_autopilot_setup(&g.ap, g.s);
}

// The pause menu's "New lap": the car rolls towards the line from a short way before it.
void new_lap() {
    if (!drive_session_new_lap(&g.s)) return;
    LOG_INFO("Drive: new lap from s=%.1f at %.0f km/h", (f64)g.s.pos.s, (f64)g.s.state.speed_kmh);
    g.acc = 0;
    g.pending_shift = 0;
    g.cam_ready = false;
    g.go_until = 0;
    show_message("New lap: timing starts at the line", HUD_INK, 2.5f);
    if (g.demo) drive_autopilot_setup(&g.ap, g.s);
}

void pause_menu(Rect area, ScreenId from) {
    const ui::Theme& t = ui::theme();
    // Loops: Resume | New lap | Restart. Pad: X (or the N key) is New lap, B resumes.
    bool loop = g.track.world.closed && g.s.phase != DrivePhase::Finished;
    // The panel fits what it shows: the New lap hint (loops) and the Handling row (once revealed).
    f32 panel_h = 464.0f + (loop ? 22.0f : 0.0f) + (settings().handling_unlocked ? 84.0f : 0.0f);
    Rect r = rect_centered(area, Min(area.w - pt(24), pt(600)), Min(area.h - pt(24), pt(panel_h)));
    if (!ui::modal_begin(PAUSE_MODAL, r)) return;
    Rect in = rect_inset(r, pt(24), pt(16));
    Rect head = cut_top(&in, pt(46));
    ui::text(head, "Paused", font::DISPLAY_BOLD, 28, t.ink);
    cut_top(&in, pt(6));
    if (ui::back_pressed()) {
        close_pause();
        ui::modal_end();
        return;
    }
    settings_unlock_check();
    Rect row = cut_top(&in, pt(48));
    u32 cols = loop ? 3 : 2;
    f32 bw = (row.w - pt(12) * (f32)(cols - 1)) / (f32)cols;
    auto col = [&](u32 i) { return Rect(row.x + (f32)i * (bw + pt(12)), row.y, bw, row.h); };
    if (ui::button(ui::make_id("resume"), col(0), "Resume", ui::ButtonKind::Primary, true, ui::Icon::Play))
        close_pause();
    if (loop) {
        bool pad_new = input::gamepad_any_pressed(input::GP_X) || input::key_pressed(input::Key::N);
        if (ui::button(ui::make_id("newlap"), col(1), "New lap", ui::ButtonKind::Secondary, true, ui::Icon::Flag) || pad_new) {
            close_pause();
            new_lap();
            g.pad_x_held = true;
            ui::modal_end();
            return;
        }
    }
    if (ui::button(ui::make_id("restart"), col(cols - 1), "Restart", ui::ButtonKind::Secondary, true, ui::Icon::Refresh)) {
        close_pause();
        start_session();
    }
    if (loop) {
        Rect hint = cut_top(&in, pt(22));
        ui::text(hint, "New lap: a fresh timed lap from just before the line (pad X, key N).", font::UI, ui::SIZE_SMALL, t.dim);
    }
    cut_top(&in, pt(14));

    auto label_row = [&](const char* label) {
        Rect rr = cut_top(&in, pt(46));
        Rect lab = cut_left(&rr, pt(100));
        ui::text(lab, label, font::UI, ui::SIZE_BODY, t.ink);
        cut_top(&in, pt(8));
        return rect_inset(rr, 0, pt(3));
    };
    const Str cams[CAM_COUNT] = {CAM_NAMES[0], CAM_NAMES[1], CAM_NAMES[2]};
    ui::chips(ui::make_id("p_camera"), label_row("Camera"), cams, CAM_COUNT, &g.cam);
    // Hidden until the code is typed (settings_unlock_check); a hidden Formula setting still applies.
    if (settings().handling_unlocked) {
        const Str hand[2] = {"Standard", "Formula handling (beta)"};
        i32 h = settings().handling;
        if (ui::chips(ui::make_id("p_handling"), label_row("Handling"), hand, 2, &h) || h != settings().handling) {
            settings().handling = h;
            apply_driving_settings();
        }
        Rect note = cut_top(&in, pt(20));
        ui::text(Rect(note.x + pt(100), note.y, note.w - pt(100), note.h),
                 h == 1 ? "Experimental: the detailed formula-car model." : "Simple and forgiving.", font::UI, ui::SIZE_SMALL, t.dim);
        cut_top(&in, pt(10));
    }
    ui::text(cut_top(&in, pt(26)), "Assists", font::DISPLAY, 18, t.soft);
    Settings& s = settings();
    struct Toggle {
        const char* id;
        const char* label;
        bool* v;
    };
    Toggle toggles[5] = {{"p_gears", "Automatic gears", &s.assist_auto_gears},
                         {"p_abs", "Anti-lock brakes", &s.assist_abs},
                         {"p_tc", "Traction help", &s.assist_traction},
                         {"p_stab", "Stability help", &s.assist_stability},
                         {"p_steer", "Steering help", &s.assist_steering}};
    bool changed = false;
    for (int i = 0; i < 5; i += 2) {
        Rect tr = cut_top(&in, pt(44));
        cut_top(&in, pt(4));
        f32 hw = (tr.w - pt(12)) * 0.5f;
        changed |= ui::toggle(ui::make_id(toggles[i].id), Rect(tr.x, tr.y, hw, tr.h), toggles[i].label, toggles[i].v);
        if (i + 1 < 5)
            changed |= ui::toggle(ui::make_id(toggles[i + 1].id), Rect(tr.x + hw + pt(12), tr.y, hw, tr.h), toggles[i + 1].label,
                                  toggles[i + 1].v);
    }
    if (changed) apply_driving_settings();

    Rect foot = cut_bottom(&in, pt(48));
    f32 fw = (foot.w - pt(12)) * 0.5f;
    const char* back = from == ScreenId::Tracks ? "Back to circuits" : from == ScreenId::Editor ? "Back to editor" : "Back";
    bool go_back_now = ui::button(ui::make_id("p_back"), Rect(foot.x, foot.y, fw, foot.h), back, ui::ButtonKind::Secondary, true,
                                  ui::Icon::Back);
    bool go_home_now = ui::button(ui::make_id("p_home"), Rect(foot.x + fw + pt(12), foot.y, fw, foot.h), "Home",
                                  ui::ButtonKind::Ghost, true, ui::Icon::Flag);
    ui::modal_end();
    if (go_back_now) leave(false);
    else if (go_home_now) leave(true);
}

void open_pause() {
    if (g.paused) return;
    LOG_INFO("Drive: paused at tick %u", g.s.tick);
    g.paused = true;
    g.orbit_ready = false;
    ui::open_modal(PAUSE_MODAL);
}

void stage_end_panel(Rect area) {
    if (g.s.phase != DrivePhase::Finished || g.paused) return;
    const ui::Theme& t = ui::theme();
    Rect r = rect_centered(area, Min(area.w - pt(24), pt(440)), pt(200));
    r.y = area.y + area.h * 0.52f;
    ui::panel(r);
    Rect in = rect_inset(r, pt(22), pt(16));
    char buf[64], tt[32];
    format_time(tt, sizeof(tt), g.s.timer.last_ms);
    snprintf(buf, sizeof(buf), "Stage time  %s", tt);
    ui::text(cut_top(&in, pt(40)), buf, font::DISPLAY_BOLD, 28, t.ink);
    const char* sub = !g.s.timer.last_valid ? "Too long off the road: the time does not count as a best."
                      : (g.s.events & LAP_EVENT_NEW_BEST) || g.s.timer.best_ms == g.s.timer.last_ms ? "Your best on this stage."
                                                                                                    : "";
    ui::text(cut_top(&in, pt(26)), sub, font::UI, ui::SIZE_SMALL, t.soft);
    Rect foot = cut_bottom(&in, pt(48));
    f32 fw = (foot.w - pt(12)) * 0.5f;
    if (ui::button(ui::make_id("stage_again"), Rect(foot.x, foot.y, fw, foot.h), "Drive again", ui::ButtonKind::Primary, true,
                   ui::Icon::Refresh))
        start_session();
    if (ui::button(ui::make_id("stage_back"), Rect(foot.x + fw + pt(12), foot.y, fw, foot.h), "Back", ui::ButtonKind::Secondary, true,
                   ui::Icon::Back))
        leave(false);
}

ScreenId g_from = ScreenId::Home;

}  // namespace

// ---------------------------------------------------------------------------------------------

namespace {

bool open_track(const TrackDoc& doc, u32 hash);

}  // namespace

bool drive_open(const TrackDoc& doc, u32 hash) {
    // A drawn or generated track: generated land (no detail file).
    g.track.detail = CircuitDetail();
    g.track.layout_cum.clear();
    g.track.tunnels.clear();
    return open_track(doc, hash);
}

namespace {

bool open_track(const TrackDoc& doc, u32 hash) {
    engine_sound_stop();
    terrain_view_clear();  // it points into the world that is rebuilt now
    scenery_view_clear();
    f64 t_build = plat::now_seconds();
    bool built = drive_track_build(doc, &g.track);
    LOG_INFO("Load: track world built in %.0f ms", (plat::now_seconds() - t_build) * 1000.0);
    if (!built) {
        ui::toast("This track cannot be driven yet: it needs a valid shape.");
        g.active = false;
        return false;
    }
    if (hash) g.track.hash = hash;
    g.meshes_dirty = true;
    build_tv_cameras();
    load_ghost(session_handling());
    if (g.arg_camera >= 0) g.cam = g.arg_camera;
    else g.cam = Clamp(settings().camera, 0, CAM_COUNT - 1);
    start_session();
    g.paused = false;
    g.active = true;
    g_from = current_screen();
    go_to(ScreenId::Drive);
    return true;
}

}  // namespace

bool drive_circuit_doc(const TrackInfo& t, TrackDoc* out, u32* hash) {
    // A real circuit becomes a document: its centre line, thinned to the control-point limit, with
    // no smoothing, at its measured length.
    TrackDoc& doc = *out;
    doc = TrackDoc();
    doc.name.set(t.name.str());
    doc.kind = TrackKind::Circuit;
    doc.length_m = t.length_m;
    doc.width_m = Clamp(t.width_m, 8.0f, 20.0f);
    doc.smoothing = 0.0f;
    u32 n = t.points.count;
    if (n < 3) return false;
    f32 spacing = Max(t.length_m / (f32)(TRACK_MAX_CTRL - 20), 10.0f);
    f32 next = 0;
    for (u32 i = 0; i < n; i++) {
        f32 at = i < t.cum.count ? t.cum[i] : 0.0f;
        if (i == 0 || at >= next) {
            doc.ctrl.push(t.points[i]);
            next = at + spacing;
        }
        if (doc.ctrl.count >= TRACK_MAX_CTRL) break;
    }
    // Drop a last point that nearly repeats the first (closed loops store no repeated point).
    while (doc.ctrl.count > 3 && distance(doc.ctrl[doc.ctrl.count - 1], doc.ctrl[0]) < spacing * 0.5f) doc.ctrl.count--;
    track_banking_apply(t, &doc);  // its banked corners (data/tracks/world/banking.json)
    StrBuf code = str_format("circuit:%s", StrBuf(t.id.str()).c_str());
    u32 h = 2166136261u;  // FNV-1a of the circuit id: its ghost survives layout data updates
    for (usize i = 0; i < code.len(); i++) h = (h ^ (u8)code.c_str()[i]) * 16777619u;
    *hash = h ? h : 1;
    return true;
}

bool drive_open_circuit(const TrackInfo& t) {
    TrackDoc doc;
    u32 hash = 0;
    if (!drive_circuit_doc(t, &doc, &hash)) return false;
    // Real elevation and land use from the circuit's detail file (generated land if it is missing).
    f64 t0 = plat::now_seconds();
    track_detail_load(t, &g.track.detail);
    LOG_INFO("Load: detail file read in %.0f ms", (plat::now_seconds() - t0) * 1000.0);
    g.track.layout_cum.copy_from(t.cum);
    track_tunnels_apply(t, &g.track.tunnels);
    return open_track(doc, hash);
}

void drive_apply_args(const AppArgs& args) {
    if (args.has("--camera")) {
        Str c = args.value("--camera");
        g.arg_camera = str_eq_nocase(c, "cockpit") ? CAM_COCKPIT : str_eq_nocase(c, "tv") ? CAM_TV : CAM_CHASE;
    }
    if (args.has("--handling")) g.arg_handling = str_eq_nocase(args.value("--handling"), "beta") ? 1 : 0;
    if (args.has("--autopilot")) g.demo = true;
    if (args.has("--start-s")) g.arg_start_s = (f32)atof(StrBuf(args.value("--start-s")).c_str());
    if (args.has("--render-scale")) g.arg_render_scale = (f32)atof(StrBuf(args.value("--render-scale")).c_str());
    if (args.has("--view")) {
        Str v = args.value("--view");
        StrBuf num;
        if (str_starts_with(v, "level:")) g.view_kind = 1, num = str_copy(Str(v.ptr + 6, v.len - 6));
        else if (str_starts_with(v, "struct:")) g.view_kind = 2, num = str_copy(Str(v.ptr + 7, v.len - 7));
        else if (str_starts_with(v, "s:")) g.view_kind = 3, num = str_copy(Str(v.ptr + 2, v.len - 2));
        else if (str_starts_with(v, "xy:")) {
            g.view_kind = 4;
            StrBuf xy = str_copy(Str(v.ptr + 3, v.len - 3));
            f32 x = 0, y = 0;
            sscanf(xy.c_str(), "%f,%f", &x, &y);
            g.view_xy = Vec2(x, y);
        }
        g.view_value = (f32)atof(num.c_str());
        if (args.has("--view-yaw")) g.view_yaw = (f32)atof(StrBuf(args.value("--view-yaw")).c_str());
        if (args.has("--view-pitch")) g.view_pitch = (f32)atof(StrBuf(args.value("--view-pitch")).c_str());
        if (args.has("--view-dist")) g.view_dist = (f32)atof(StrBuf(args.value("--view-dist")).c_str());
    }
}

void drive_shutdown() {
    engine_sound_stop();
    terrain_view_clear();
    scenery_view_clear();
    if (render3d::valid(g.track_mesh)) render3d::mesh_destroy(g.track_mesh);
    g.track_mesh = render3d::Mesh();
    if (g.car_meshes) {
        for (int c = 0; c < 3; c++) {
            render3d::mesh_destroy(g.body[c]);
            render3d::mesh_destroy(g.wheel[c]);
        }
        g.car_meshes = false;
    }
}

void screen_drive(Rect area) {
    if (!g.active) {
        go_back();
        return;
    }
    render3d::Quality q = (render3d::Quality)Clamp(settings().graphics, 0, 2);
    render3d::init(q);
    render3d::set_quality(q);
    {
        // Dynamic resolution: the GPU gets ~80 % of a frame at the frame rate aimed for (60 fps, or 30).
        f32 fps = settings().frame_mode == 1 ? 30.0f : 60.0f;
        f32 min_scale = q == render3d::Quality::Full ? 0.6f : q == render3d::Quality::Low ? 0.55f : 0.5f;
        f32 target = settings().dynamic_res ? 800.0f / fps : 0.0f;
        // --render-scale: a tiny target with that scale as the minimum, so the scale goes straight to it.
        if (g.arg_render_scale > 0.0f) target = 0.001f, min_scale = g.arg_render_scale;
        render3d::set_dynamic_resolution(target, min_scale);
    }
    ensure_meshes();
    f32 dt = ui::dt();

    // ---- Controls (not while a text field or another modal has the keyboard)
    bool pause_open = ui::modal_is_open(PAUSE_MODAL);
    if (!pause_open) g.paused = false;
    if (!g.paused) {
        using input::Key;
        // Switching to another window pauses (the car would otherwise drive on without its driver).
        bool lost = input::focus_lost() && !g.demo && g.s.phase != DrivePhase::Finished;
        if (lost || input::key_pressed(Key::Escape) || input::key_pressed(Key::P) || input::gamepad_any_pressed(input::GP_START)) {
            input::consume_key(Key::Escape);
            open_pause();
        } else {
            if (input::key_pressed(Key::C) || input::gamepad_any_pressed(input::GP_Y)) {
                g.cam = (g.cam + 1) % CAM_COUNT;
                g.tv_index = -1;
            }
            if (input::key_pressed(Key::R) || input::gamepad_any_pressed(input::GP_BACK)) {
                if (g.s.phase == DrivePhase::Running) {
                    drive_session_reset_car(&g.s);
                    LOG_INFO("Drive: car reset at s=%.1f", (f64)g.s.pos.s);
                }
            }
            if (input::key_pressed(Key::LShift) || input::key_pressed(Key::RShift) || input::key_pressed(Key::E) ||
                input::gamepad_any_pressed(input::GP_A))
                g.pending_shift = 1;
            if (input::key_pressed(Key::LCtrl) || input::key_pressed(Key::RCtrl) || input::key_pressed(Key::Q) ||
                input::gamepad_any_pressed(input::GP_B))
                g.pending_shift = -1;
            input::consume_gamepad_button(input::GP_B);
        }
    }
    if (!g.paused) {
        perf::Scope ps(perf::Sim);
        simulate(read_devices());
    }
    f32 alpha = g.paused ? 1.0f : Clamp(g.acc / TICK_S, 0.0f, 1.0f);
    Pose pose = interpolate(alpha);

    // ---- 3D
    render3d::Camera cam = make_camera(pose, dt);
    if (g.view_kind) view_camera(&cam);
    render3d::Environment env;
    env.ground_plane = false;           // the terrain and its far ring reach the horizon
    env.fog_density = 0.00018f;         // haze: far hills and mountains fade into the sky ...
    // The wooded uplands (Eifel, Ardennes) on a clear summer day: the dark ridges stay in sight for
    // longer before the haze takes them.
    if (g.track.world.terrain.mode == TerrainMode::Real && g.track.world.terrain.landscape == TerrainLandscape::ForestHills)
        env.fog_density = 0.00011f;
    env.fog_height_falloff = 1.0f / 450.0f;  // ... thicker in the valleys, thinner up high
    // The circuit's landscape file: haze, sky, far woods and water.
    if (g.track.world.terrain.mode == TerrainMode::Real && g.track.detail.landscape.valid) {
        const Landscape& l = g.track.detail.landscape;
        if (l.haze_density > 0.0f) env.fog_density = l.haze_density;
        if (l.has_haze_color) env.sky_horizon = landscape_to_linear(l.haze_color);
        if (l.has_sky_tint) {
            Vec3 k = landscape_to_linear(l.sky_tint);
            env.sky_zenith = Vec3(env.sky_zenith.x * k.x, env.sky_zenith.y * k.y, env.sky_zenith.z * k.z);
            env.sky_horizon = Vec3(env.sky_horizon.x * k.x, env.sky_horizon.y * k.y, env.sky_horizon.z * k.z);
        }
        if (l.has_canopy_far) env.canopy_color = landscape_to_linear(l.canopy_far);
        if (l.has_water) env.water_color = landscape_to_linear(l.water);
    }
    // Far woods: the terrain's canopy takes over where the instanced trees end.
    scenery_view_canopy((SceneryDensity)Clamp(settings().scenery, 0, 2), &env.canopy_near, &env.canopy_far);
    env.canopy_height = 19.0f;
    // Inside a tunnel: little ambient light (the tunnel's lamps and walls are lit by their own colours).
    {
        f32 c;
        f32 want = track_world_ceiling(g.track.world, cam.position, 0.0f, &c) ? TUNNEL_AMBIENT : 1.0f;
        g.tunnel_light = approach_exp(g.tunnel_light, want, TUNNEL_ADAPT, dt);
        env.ambient_intensity *= g.tunnel_light;
        // ... and no sun through the roof: shadows are full (the usual soft shadows let 15 % of the sun
        // through, which lit the tunnel walls facing the sun).
        f32 deep = saturate((1.0f - g.tunnel_light) / (1.0f - TUNNEL_AMBIENT));
        env.shadow_strength = lerpf(env.shadow_strength, 1.0f, deep);
    }
    g.env_time += dt;
    env.time = fmodf(g.env_time, 3600.0f);
    {
        perf::Scope ps(perf::SceneBuild);
        render3d::begin_frame(cam, env, area);
        if (!perf::skip('t')) render3d::draw_mesh(g.track_mesh, Mat4::identity());
        if (!perf::skip('c')) {
            draw_car(pose, g.s.car);
            draw_ghost(alpha);
        }
    }
    if (!perf::skip('r')) {
        perf::Scope ps(perf::Terrain);
        terrain_view_draw(cam.position, q);
    }
    if (!perf::skip('s') || !perf::skip('w')) {
        perf::Scope ps(perf::Scenery);
        // Lower graphics settings: the detailed trees end sooner.
        f32 near_scale = q == render3d::Quality::Full ? 1.0f : q == render3d::Quality::Low ? 0.6f : 0.4f;
        scenery_view_draw(cam.position, (SceneryDensity)Clamp(settings().scenery, 0, 2), near_scale);
    }
    render3d::end_frame();
    if (perf::enabled()) {
        u32 drawn = 0, built = 0;
        terrain_view_stats(&drawn, &built, nullptr);
        perf::count(perf::TerrainPatches, drawn);
        perf::count(perf::TerrainBuilt, built);
        SceneryViewStats ss = scenery_view_stats();
        perf::count(perf::SceneryChunks, ss.chunks_drawn);
        perf::count(perf::Trees, ss.trees_drawn);
        perf::count(perf::ResPercent, (u32)(render3d::resolution_scale() * 100.0f + 0.5f));
    }

    update_sound();

    // ---- 2D
    draw_hud(area, pose);
    stage_end_panel(area);
    pause_menu(area, g_from);
}
