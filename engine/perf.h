// Frame profiling: CPU time per frame section, GPU time per render pass (gfx timestamp queries) and
// per-frame counters. With logging on (--perf-log), per-second averages go to the log:
//
//   perf: 60.0 fps 16.6 ms | cpu sim 0.4 terrain 0.3 scenery 0.2 cull 0.1 render 1.2 ui 0.4 | gpu shadow 2.1 ...
//
// Sections may nest (Cull is part of Render).
#pragma once

#include "base/base.h"

namespace perf {

// Sim: physics ticks; Terrain / Scenery: patch and chunk selection, building and draw recording;
// SceneBuild: the other draw recording (track, cars); Render: render3d::end_frame (culling, sorting and
// the draw calls), of which Cull is the culling and sorting; Ui: the 2D interface's draw calls;
// Present: the swap (waits for the GPU when it is behind).
enum Section : u8 { Sim, Terrain, Scenery, SceneBuild, Render, Cull, Ui, Present, SectionCount };
enum Counter : u8 {
    DrawCalls, Triangles, MeshItems, TerrainPatches, TerrainBuilt, SceneryChunks, Trees, ShadowDraws,
    ResPercent,  // 3D resolution scale in percent (dynamic resolution)
    CounterCount
};

void enable(bool log_each_second);  // also turns the GPU timestamps on
bool enabled();

void add(Section s, f64 seconds);
void count(Counter c, u32 n);  // added to this frame's counter

struct Scope {
    Section s;
    f64 t0;
    explicit Scope(Section sec);
    ~Scope();
};

// Once per frame, after presenting: frame_seconds is the wall time of the whole frame.
void end_frame(f64 frame_seconds);

// Diagnostics (--perf-skip <letters>): parts of the scene left out to see what they cost.
//   t track mesh, r terrain, s scenery meshes, w trees, h shadows, c cars
bool skip(char part);
void set_skip(const char* letters);

// Averages over the last full second (for an on-screen readout).
struct Summary {
    f32 fps = 0, frame_ms = 0;
    f32 cpu_ms[SectionCount] = {};
    f32 gpu_ms = 0;  // GPU work of a frame (without the wait for the back buffer, gpu_pass_ms[GPU_MARK_SCENE])
    f32 gpu_pass_ms[8] = {};  // gfx::GpuMark order (index 0 unused)
    f32 counters[CounterCount] = {};
};
const Summary& summary();

}  // namespace perf
