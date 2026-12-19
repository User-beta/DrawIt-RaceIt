// Headless drive test: the autopilot drives a generated track through the same session code as the
// game (game/race/drive_session.*), without a window, and writes the lap times and the final car
// state hash to a report. tools/build.ps1 runs every case twice and compares the hashes, which
// proves the driving is deterministic.
//
//   DrawIt-RaceIt.exe --drive-test <report.txt> [--generator gp|flowing|technical|street|oval|kart|rally]
//       [--seed <n>] [--laps <n>] [--class formula|kart|rally] [--handling standard|beta]
//       [--telemetry <file.csv>] [--track-file <track.json>] [--script <inputs.txt>] [--poslog <file.csv>]
//       [--max-seconds <s>] [--ghost-out <file.ghost>] [--circuit <real circuit id>]
//
// --script replaces the autopilot with timed inputs, one per line ('#' comments; times in seconds after
// the green light; later lines win where they overlap):
//   <from> <to> <throttle> <brake> <steer> [handbrake]   e.g.  0 4 1 0 0   /   4 5 0 0 -1 1
//   reset <at>                                            the R key (back on the road)
//   auto <from> <to>                                      the autopilot drives
// --poslog writes the car's track position ten times a second (and at every lap event).
//
// Loops start with the untimed out lap (drive_session.h); --laps counts the timed laps after it.
//
// Exit code 0 when every lap (or the rally stage) was completed, 1 when not, 2 on bad arguments.
#include "drive_test.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "../engine/base/log.h"
#include "../engine/platform.h"
#include "race/drive_session.h"
#include "game.h"
#include "track/generators.h"
#include "track_library.h"
#include "vehicle/autopilot.h"

namespace {

bool parse_generator(Str style, TrackGenerator* out) {
    struct StyleId {
        const char* id;
        TrackGenerator gen;
    };
    const StyleId styles[] = {
        {"gp", TrackGenerator::GrandPrix}, {"flowing", TrackGenerator::Flowing}, {"technical", TrackGenerator::Technical},
        {"street", TrackGenerator::Street}, {"oval", TrackGenerator::Oval},     {"kart", TrackGenerator::Kart},
        {"rally", TrackGenerator::RallyStage},
    };
    for (const StyleId& s : styles)
        if (str_eq_nocase(style, s.id)) {
            *out = s.gen;
            return true;
        }
    return false;
}

const char* class_name(CarClass c) { return car_params(c).name; }

struct ScriptLine {
    u32 from, to;   // ticks after the green light, [from, to)
    CarInput in;
    bool reset;
    bool autopilot;
};

u32 seconds_to_ticks(f64 s) { return (u32)Max(0.0, s * (f64)TIMING_TICK_HZ + 0.5); }

bool load_script(Str path, Array<ScriptLine>* out) {
    StrBuf text;
    if (!plat::file_read_text(path, &text)) return false;
    const char* p = text.c_str();
    while (*p) {
        const char* e = p;
        while (*e && *e != '\n') e++;
        const char* h = p;
        while (h < e && *h != '#') h++;  // comment to the end of the line
        StrBuf line(Str(p, (usize)(h - p)));
        p = *e ? e + 1 : e;
        ScriptLine l = {};
        double a = 0, b = 0, thr = 0, brk = 0, st = 0;
        int hb = 0;
        if (sscanf(line.c_str(), " reset %lf", &a) == 1) {
            l.from = seconds_to_ticks(a);
            l.to = l.from + 1;
            l.reset = true;
            out->push(l);
            continue;
        }
        if (sscanf(line.c_str(), " auto %lf %lf", &a, &b) == 2) {
            l.from = seconds_to_ticks(a);
            l.to = seconds_to_ticks(b);
            l.autopilot = true;
            out->push(l);
            continue;
        }
        int n = sscanf(line.c_str(), " %lf %lf %lf %lf %lf %d", &a, &b, &thr, &brk, &st, &hb);
        if (n <= 0) continue;
        if (n < 5) return false;
        l.from = seconds_to_ticks(a);
        l.to = seconds_to_ticks(b);
        l.in.throttle = (f32)thr;
        l.in.brake = (f32)brk;
        l.in.steer = (f32)st;
        l.in.handbrake = n >= 6 && hb != 0;
        out->push(l);
    }
    return true;
}

bool state_finite(const CarState& s) {
    const f32 v[] = {s.pos.x, s.pos.y, s.pos.z, s.vel.x, s.vel.y, s.vel.z, s.ang_vel.x, s.ang_vel.y, s.ang_vel.z,
                     s.rot.x, s.rot.y, s.rot.z, s.rot.w, s.rpm, s.speed_kmh};
    for (f32 x : v)
        if (!isfinite(x)) return false;
    return true;
}

}  // namespace

bool drive_doc_generate(Str style, u32 seed, TrackDoc* doc) {
    TrackGenerator gen;
    if (!parse_generator(style, &gen)) return false;
    track_generate(gen, seed, doc);
    track_doc_sanitize(doc);
    TrackShape s;
    if (track_build(*doc, &s) && fabsf(s.scale - 1.0f) > 1e-4f) track_normalize(doc);
    return true;
}

void drive_autopilot_setup(Autopilot* ap, const DriveSession& s) {
    // The autopilot follows the world's centre line (rally: with the road behind A and past B).
    const TrackWorld& w = s.track->world;
    Array<Vec2> line;
    for (Vec2 p : w.pts) {
        Vec3 wp = track_to_world(p);
        line.push(Vec2(wp.x, wp.z));
    }
    autopilot_init(ap, line.data, line.count, w.closed, w.width, s.car);
    // Banked corners: the bank leaning into the turn at each point (+ bank = right side high, which
    // helps a left turn).
    if (ap->pts.count == w.pts.count && w.bank.count == w.pts.count) {
        u32 n = w.pts.count;
        ap->bank_help.resize(n);
        for (u32 i = 0; i < n; i++) {
            u32 a = i > 0 ? i - 1 : (w.closed ? n - 1 : 0), b = i + 1 < n ? i + 1 : (w.closed ? 0 : n - 1);
            f32 turn = w.dir[a].x * w.dir[b].y - w.dir[a].y * w.dir[b].x;  // > 0 turning left
            ap->bank_help[i] = turn > 0.0f ? w.bank[i] : turn < 0.0f ? -w.bank[i] : 0.0f;
        }
    }
    ap->handling = s.handling;
    ap->assists = s.assists;
    // Its speed plan assumes asphalt grip; rally stages are dirt, so it drives them with more margin.
    if (s.car == CarClass::Rally) ap->pace = 0.62f;
    autopilot_plan(ap);
}

bool drive_test_command_line(const AppArgs& args, i32* exit_code) {
    if (!args.has("--drive-test")) return false;
    *exit_code = 2;
    StrBuf report_path = str_copy(args.value("--drive-test"));
    Str style = args.value("--generator", "gp");
    u32 seed = (u32)strtoul(StrBuf(args.value("--seed", "3")).c_str(), nullptr, 10);

    static DriveTrack track;  // large; the session keeps pointers into it
    TrackDoc doc;
    u32 circuit_hash = 0;
    if (args.has("--circuit")) {
        track_library_load();
        i32 idx = track_find(args.value("--circuit"));
        if (idx < 0 || !drive_circuit_doc(track_get((u32)idx), &doc, &circuit_hash)) {
            printf("Drive test: unknown circuit\n");
            return true;
        }
        // The real elevation, as in the game (--flat-land drives the circuit without it).
        if (!args.has("--flat-land") && track_detail_load(track_get((u32)idx), &track.detail)) {
            track.layout_cum.copy_from(track_get((u32)idx).cum);
            track_tunnels_apply(track_get((u32)idx), &track.tunnels);
        }
        style = args.value("--circuit");
    } else if (args.has("--track-file")) {
        StrBuf text;
        if (!plat::file_read_text(args.value("--track-file"), &text) || !track_from_json(text.str(), &doc)) {
            printf("Drive test: could not read the track file\n");
            return true;
        }
        track_doc_sanitize(&doc);
        style = Str("file");
    } else if (!drive_doc_generate(style, seed, &doc)) {
        printf("Drive test: unknown generator '%s'\n", StrBuf(style).c_str());
        return true;
    }
    if (!drive_track_build(doc, &track)) {
        printf("Drive test: the track could not be built\n");
        return true;
    }
    if (circuit_hash) track.hash = circuit_hash;
    if (args.has("--class")) {
        Str c = args.value("--class");
        if (str_eq_nocase(c, "formula")) track.car = CarClass::Formula;
        else if (str_eq_nocase(c, "kart")) track.car = CarClass::Kart;
        else if (str_eq_nocase(c, "rally")) track.car = CarClass::Rally;
        else {
            printf("Drive test: unknown class\n");
            return true;
        }
    }
    Handling handling = str_eq_nocase(args.value("--handling", "standard"), "beta") ? Handling::FormulaBeta : Handling::Standard;
    u32 laps = (u32)Max(1, atoi(StrBuf(args.value("--laps", track.world.closed ? "2" : "1")).c_str()));
    if (!track.world.closed) laps = 1;

    Assists assists;
    static DriveSession s;
    drive_session_start(&s, &track, handling, assists, laps);

    static Autopilot ap;
    drive_autopilot_setup(&ap, s);
    Array<ScriptLine> script;
    bool scripted = args.has("--script");
    if (scripted && !load_script(args.value("--script"), &script)) {
        printf("Drive test: could not read the input script\n");
        return true;
    }
    bool want_pos = args.has("--poslog");
    StrBuf poslog;
    if (want_pos) poslog.append("tick,time,phase,x,y,z,heading_deg,speed_kmh,gear,s,lateral,on_road,laps,lap_valid,timer,resets,wall,wheels_on_ground,events\n");

    bool want_telemetry = args.has("--telemetry");
    StrBuf telemetry;
    if (want_telemetry) car_telemetry_header(&telemetry);

    StrBuf rep = str_format("track %s seed %u length %.1f class %s handling %s laps %u\n", StrBuf(style).c_str(), seed,
                            (f64)track.world.length, class_name(s.car),
                            handling == Handling::FormulaBeta ? "beta" : "standard", laps);
    {
        f32 lo = 1e30f, hi = -1e30f;
        for (f32 h : track.world.height) {
            lo = Min(lo, h);
            hi = Max(hi, h);
        }
        rep.append(str_format("elevation %.1f..%.1f m, %u crossings\n", (f64)lo, (f64)hi, track.world.levels.count).str());
    }
    // Generous limit: an average of 15 m/s plus a minute (loops: the out lap as well).
    u32 driven = laps + (track.world.closed ? 1u : 0u);
    u32 max_ticks = (u32)(((f32)driven * track.world.length / 15.0f + 60.0f) * (f32)TIMING_TICK_HZ);
    if (args.has("--max-seconds")) max_ticks = DRIVE_GO_TICK + seconds_to_ticks(atof(StrBuf(args.value("--max-seconds")).c_str()));
    u32 completed = 0;
    u32 nan_tick = 0;
    bool impossible = false;  // a lap faster than 120 m/s on average was counted wrongly (a short cut or reversing)
    while (s.phase != DrivePhase::Finished && s.tick < max_ticks) {
        CarInput in;
        if (s.phase == DrivePhase::Countdown && !scripted) in.throttle = drive_session_launch_throttle(s);
        if (s.phase == DrivePhase::Running) {
            if (!scripted) {
                in = autopilot_drive(&ap, s.state);
            } else {
                u32 t = s.tick - DRIVE_GO_TICK;
                for (const ScriptLine& l : script) {
                    if (t < l.from || t >= l.to) continue;
                    if (l.reset) drive_session_reset_car(&s);
                    else if (l.autopilot) in = autopilot_drive(&ap, s.state);
                    else in = l.in;
                }
            }
        }
        drive_session_step(&s, in);
        if (!nan_tick && !state_finite(s.state)) nan_tick = s.tick;
        if (want_pos && (s.tick % 12 == 0 || s.events)) {
            const CarState& c = s.state;
            poslog.appendf("%u,%.3f,%d,%.2f,%.3f,%.2f,%.1f,%.1f,%d,%.2f,%.2f,%d,%u,%d,%d,%u,%d,%d,%u\n", s.tick,
                           (f64)s.tick / TIMING_TICK_HZ, (int)s.phase, (f64)c.pos.x, (f64)c.pos.y, (f64)c.pos.z,
                           (f64)(car_heading(c) * 57.29578f), (f64)c.speed_kmh, c.gear, (f64)s.pos.s, (f64)s.pos.lateral,
                           s.pos.on_road ? 1 : 0, s.timer.laps, s.timer.lap_valid ? 1 : 0, (int)s.timer.state, s.resets,
                           c.wall_contact ? 1 : 0, c.wheels_on_ground, (u32)s.events);
        }
        if (want_telemetry && s.phase != DrivePhase::Countdown) car_telemetry_row(s.state, in, &telemetry);
        if ((s.events & LAP_EVENT_STARTED) && !(s.events & LAP_EVENT_COMPLETED) && !s.timer.out_lap && s.timer.laps == 0 &&
            track.world.closed)
            rep.append(str_format("out lap done %.2f s\n", (f64)(s.tick - DRIVE_GO_TICK) / TIMING_TICK_HZ).str());
        if (s.events & LAP_EVENT_COMPLETED) {
            completed++;
            if ((f32)s.timer.last_ms < track.world.length / 120.0f * 1000.0f) impossible = true;
            rep.append(str_format("lap %u %u.%03u %s\n", completed, s.timer.last_ms / 1000, s.timer.last_ms % 1000,
                                  s.timer.last_valid ? "valid" : "invalid")
                           .str());
        }
    }
    bool ok = s.phase == DrivePhase::Finished && nan_tick == 0 && !impossible;
    if (impossible) rep.append("impossible lap time\n");
    if (nan_tick) rep.append(str_format("nan at tick %u\n", nan_tick).str());
    if (s.timer.best_ms) rep.append(str_format("best %u.%03u\n", s.timer.best_ms / 1000, s.timer.best_ms % 1000).str());
    rep.append(str_format("track_hash %08x\n", track.hash).str());
    rep.append(str_format("ghost_frames %u\n", s.ghost.best.frames.count).str());
    rep.append(str_format("ticks %u\n", s.tick).str());
    rep.append(str_format("hash %016llx\n", (unsigned long long)car_state_hash(s.state)).str());
    rep.append(ok ? "result ok\n" : "result incomplete\n");

    printf("%s", rep.c_str());
    if (!plat::file_write_atomic(report_path.str(), rep.c_str(), rep.len())) {
        printf("Drive test: could not write %s\n", report_path.c_str());
        ok = false;
    }
    if (want_pos && !plat::file_write_atomic(args.value("--poslog"), poslog.c_str(), poslog.len())) printf("Drive test: could not write the position log\n");
    if (args.has("--ghost-out") && s.ghost.best.lap_ms) {
        Array<u8> bytes;
        ghost_write(s.ghost.best, &bytes);
        if (!plat::file_write_atomic(args.value("--ghost-out"), bytes.data, bytes.count)) printf("Drive test: could not write the ghost\n");
    }
    if (want_telemetry) {
        StrBuf tp = str_copy(args.value("--telemetry"));
        if (!plat::file_write_atomic(tp.str(), telemetry.c_str(), telemetry.len())) printf("Drive test: could not write %s\n", tp.c_str());
    }
    LOG_INFO("Drive test finished: %s", ok ? "ok" : "incomplete");
    *exit_code = ok ? 0 : 1;
    return true;
}
