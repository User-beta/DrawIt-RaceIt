// Frame profiling. See perf.h.
#include "perf.h"

#include <stdio.h>

#include "base/log.h"
#include "gfx/gfx.h"
#include "platform.h"

namespace perf {

namespace {

const char* SECTION_NAMES[SectionCount] = {"sim", "terrain", "scenery", "build", "render", "cull", "ui", "present"};
const char* COUNTER_NAMES[CounterCount] = {"draws", "tris", "items", "patches", "patch_builds", "chunks", "trees", "shadow_draws", "res_pct"};
const char* GPU_NAMES[gfx::GPU_MARK_COUNT] = {"", "wait", "shadow", "opaque", "sky", "transp", "post", "ui"};

struct State {
    bool on = false, log = false;
    f64 cpu[SectionCount] = {};      // this frame
    u64 cnt[CounterCount] = {};      // this frame
    // Sums over the current second.
    f64 sum_cpu[SectionCount] = {};
    f64 sum_cnt[CounterCount] = {};
    f64 sum_gpu[gfx::GPU_MARK_COUNT] = {};
    u32 gpu_frames = 0;
    f64 sum_frame = 0, max_frame = 0;
    u32 frames = 0;
    Summary last;
};

State g;

}  // namespace

void enable(bool log_each_second) {
    g.on = true;
    g.log = log_each_second;
    gfx::gpu_timing_enable(true);
}

bool enabled() { return g.on; }

void add(Section s, f64 seconds) {
    if (g.on && s < SectionCount) g.cpu[s] += seconds;
}

void count(Counter c, u32 n) {
    if (g.on && c < CounterCount) g.cnt[c] += n;
}

Scope::Scope(Section sec) : s(sec), t0(g.on ? plat::now_seconds() : 0.0) {}
Scope::~Scope() {
    if (g.on) add(s, plat::now_seconds() - t0);
}

void end_frame(f64 frame_seconds) {
    if (!g.on) return;
    gfx::Stats st = gfx::stats();  // the previous frame's (counted while it was drawn)
    g.cnt[DrawCalls] += st.draw_calls;
    g.cnt[Triangles] += st.triangles;
    for (u32 i = 0; i < SectionCount; i++) g.sum_cpu[i] += g.cpu[i], g.cpu[i] = 0;
    for (u32 i = 0; i < CounterCount; i++) g.sum_cnt[i] += (f64)g.cnt[i], g.cnt[i] = 0;
    f64 gms[gfx::GPU_MARK_COUNT];
    if (gfx::gpu_times(gms)) {
        for (u32 i = 0; i < gfx::GPU_MARK_COUNT; i++) g.sum_gpu[i] += gms[i];
        g.gpu_frames++;
    }
    g.sum_frame += frame_seconds;
    g.max_frame = Max(g.max_frame, frame_seconds);
    g.frames++;
    if (g.sum_frame < 1.0) return;

    Summary& s = g.last;
    f64 n = (f64)g.frames;
    s.fps = (f32)(n / g.sum_frame);
    s.frame_ms = (f32)(g.sum_frame * 1000.0 / n);
    for (u32 i = 0; i < SectionCount; i++) s.cpu_ms[i] = (f32)(g.sum_cpu[i] * 1000.0 / n);
    for (u32 i = 0; i < CounterCount; i++) s.counters[i] = (f32)(g.sum_cnt[i] / n);
    s.gpu_ms = 0;
    for (u32 i = 0; i < gfx::GPU_MARK_COUNT && i < 8; i++) {
        s.gpu_pass_ms[i] = g.gpu_frames ? (f32)(g.sum_gpu[i] / (f64)g.gpu_frames) : 0.0f;
        if (i > gfx::GPU_MARK_SCENE) s.gpu_ms += s.gpu_pass_ms[i];  // work, not the wait for the back buffer
    }
    if (g.log) {
        char buf[768];
        i32 len = snprintf(buf, sizeof(buf), "perf: %.1f fps %.2f ms (max %.1f) | cpu", (f64)s.fps, (f64)s.frame_ms,
                           g.max_frame * 1000.0);
        for (u32 i = 0; i < SectionCount; i++)
            len += snprintf(buf + len, sizeof(buf) - (usize)len, " %s %.2f", SECTION_NAMES[i], (f64)s.cpu_ms[i]);
        len += snprintf(buf + len, sizeof(buf) - (usize)len, " | gpu %.2f:", (f64)s.gpu_ms);
        for (u32 i = 1; i < gfx::GPU_MARK_COUNT; i++)
            len += snprintf(buf + len, sizeof(buf) - (usize)len, " %s %.2f", GPU_NAMES[i], (f64)s.gpu_pass_ms[i]);
        len += snprintf(buf + len, sizeof(buf) - (usize)len, " |");
        for (u32 i = 0; i < CounterCount; i++)
            len += snprintf(buf + len, sizeof(buf) - (usize)len, " %s %.0f", COUNTER_NAMES[i], (f64)s.counters[i]);
        LOG_INFO("%s", buf);
    }
    for (u32 i = 0; i < SectionCount; i++) g.sum_cpu[i] = 0;
    for (u32 i = 0; i < CounterCount; i++) g.sum_cnt[i] = 0;
    for (u32 i = 0; i < gfx::GPU_MARK_COUNT; i++) g.sum_gpu[i] = 0;
    g.gpu_frames = 0;
    g.sum_frame = g.max_frame = 0;
    g.frames = 0;
}

const Summary& summary() { return g.last; }

namespace {
char g_skip[16] = {};
}

bool skip(char part) {
    for (char c : g_skip)
        if (c == part) return true;
    return false;
}

void set_skip(const char* letters) {
    u32 n = 0;
    for (; letters && letters[n] && n + 1 < sizeof(g_skip); n++) g_skip[n] = letters[n];
    g_skip[n] = 0;
}

}  // namespace perf
