// Scenery view: chunk streaming, level of detail and drawing. See scenery_view.h.
#include "scenery_view.h"

#include "../../engine/base/log.h"
#include "../../engine/perf.h"
#include "../../engine/platform.h"

namespace {

constexpr f64 BUILD_BUDGET_S = 0.003;  // chunk building per frame (at least one chunk)
constexpr u32 DROP_FRAMES = 300;       // out of range this long: meshes are dropped
constexpr f32 TREE_CELL = 128.0f;      // tree groups (level of detail and culling)
constexpr f32 DRAPE_PULL = 0.0009f;    // metres towards the camera per metre of distance
constexpr f32 SKYLINE_M = 7000.0f;     // tall buildings (scenery_chunk_skyline) are drawn this far

struct Ranges {
    f32 major, minor, draped, trees, trees_near;
};

Ranges ranges_for(SceneryDensity d) {
    switch (d) {
        case SceneryDensity::High: return {2600.0f, 650.0f, 1400.0f, 1000.0f, 240.0f};
        case SceneryDensity::Medium: return {1800.0f, 450.0f, 1000.0f, 1000.0f, 160.0f};
        default: return {1100.0f, 280.0f, 700.0f, 600.0f, 100.0f};
    }
}

struct Group {
    u32 first = 0, count = 0;
    Vec3 center;
    f32 radius = 0;
    Vec2 cell_min;  // the 128 m cell (track space)
};

struct Chunk {
    bool built_static = false, built_trees = false;
    render3d::Mesh major, minor, draped;
    render3d::Mesh skyline;  // tall buildings only, drawn beyond the major range
    bool built_skyline = false;
    u32 skyline_used = 0;
    render3d::Instances inst;
    Array<Group> groups[(int)TreeKind::Count];  // per kind: one per 128 m cell
    Group whole[(int)TreeKind::Count];          // per kind: all of the chunk
    u32 trees = 0;
    u32 last_used = 0;
};

struct View {
    const Scenery* s = nullptr;
    SceneryDensity density = SceneryDensity::High;
    Array<Chunk> chunks;
    render3d::Mesh tree[(int)TreeKind::Count][2];
    bool tree_meshes = false;
    u32 frame = 0;
    Array<u8> tall;       // per chunk: 1 = has buildings for the skyline
    Array<u32> want;      // chunk index * 2 + (0 static, 1 trees)
    Array<f32> want_dist;
    SceneryViewStats stats;
    f32 near_scale = 1.0f;  // of Ranges::trees_near
};

View g;

void ensure_tree_meshes() {
    if (g.tree_meshes) return;
    for (int k = 0; k < (int)TreeKind::Count; k++)
        for (int l = 0; l < 2; l++) {
            MeshData md;
            scenery_tree_mesh((TreeKind)k, l, &md);
            g.tree[k][l] = render3d::mesh_create(md);
        }
    g.tree_meshes = true;
}

f32 chunk_dist(i32 cx, i32 cy, Vec2 cam) {
    Vec2 mn, mx;
    scenery_chunk_rect(*g.s, cx, cy, &mn, &mx);
    f32 dx = Max(Max(mn.x - cam.x, cam.x - mx.x), 0.0f), dy = Max(Max(mn.y - cam.y, cam.y - mx.y), 0.0f);
    return sqrtf(dx * dx + dy * dy);
}

f32 rect_dist(Vec2 mn, Vec2 mx, Vec2 cam) {
    f32 dx = Max(Max(mn.x - cam.x, cam.x - mx.x), 0.0f), dy = Max(Max(mn.y - cam.y, cam.y - mx.y), 0.0f);
    return sqrtf(dx * dx + dy * dy);
}

void free_static(Chunk& c) {
    render3d::mesh_destroy(c.major);
    render3d::mesh_destroy(c.minor);
    render3d::mesh_destroy(c.draped);
    c.major = c.minor = c.draped = render3d::Mesh();
    c.built_static = false;
}

void free_skyline(Chunk& c) {
    render3d::mesh_destroy(c.skyline);
    c.skyline = render3d::Mesh();
    c.built_skyline = false;
}

void free_trees(Chunk& c) {
    render3d::instances_destroy(c.inst);
    c.inst = render3d::Instances();
    for (auto& a : c.groups) a.clear();
    c.trees = 0;
    c.built_trees = false;
}

// Meshes of chunk idx (built here unless given).
void build_static(u32 idx, MeshData* major_in = nullptr, MeshData* minor_in = nullptr, MeshData* draped_in = nullptr) {
    Chunk& c = g.chunks[idx];
    if (c.built_static) return;
    i32 cx = (i32)(idx % (u32)g.s->cw), cy = (i32)(idx / (u32)g.s->cw);
    MeshData major, minor, draped;
    if (!major_in) scenery_chunk_mesh(*g.s, cx, cy, &major, &minor, &draped);
    c.major = render3d::mesh_create(major_in ? *major_in : major);
    c.minor = render3d::mesh_create(minor_in ? *minor_in : minor);
    c.draped = render3d::mesh_create(draped_in ? *draped_in : draped);
    c.built_static = true;
    g.stats.built++;
}

Group bounds_of(const Array<render3d::Instance>& in, u32 first, u32 count) {
    Group gr;
    gr.first = first;
    gr.count = count;
    Vec3 mn(1e30f, 1e30f, 1e30f), mx(-1e30f, -1e30f, -1e30f);
    f32 rmax = 0;
    for (u32 i = first; i < first + count; i++) {
        mn = vmin(mn, in[i].pos);
        mx = vmax(mx, in[i].pos + Vec3(0, in[i].height, 0));
        rmax = Max(rmax, in[i].width * 0.6f);
    }
    gr.center = (mn + mx) * 0.5f;
    gr.radius = length(mx - mn) * 0.5f + rmax;
    return gr;
}

// Tree instances of chunk idx (the list is made here unless given).
void build_trees(u32 idx, const Array<SceneryTree>* trees_in = nullptr) {
    Chunk& c = g.chunks[idx];
    if (c.built_trees) return;
    i32 cx = (i32)(idx % (u32)g.s->cw), cy = (i32)(idx / (u32)g.s->cw);
    Array<SceneryTree> own;
    if (!trees_in) scenery_chunk_trees(*g.s, cx, cy, g.density, &own);
    const Array<SceneryTree>& trees = trees_in ? *trees_in : own;
    Vec2 mn, mx;
    scenery_chunk_rect(*g.s, cx, cy, &mn, &mx);
    i32 cells = (i32)(SCENERY_CHUNK / TREE_CELL);
    // Sort by (kind, cell): counting sort.
    u32 nb = (u32)((int)TreeKind::Count * cells * cells);
    Array<u32> counts;
    counts.resize(nb + 1);
    for (u32& v : counts) v = 0;
    auto bucket = [&](const SceneryTree& t) {
        Vec2 q = world_to_track(t.pos);
        i32 x = Clamp((i32)floorf((q.x - mn.x) / TREE_CELL), 0, cells - 1), y = Clamp((i32)floorf((q.y - mn.y) / TREE_CELL), 0, cells - 1);
        return (u32)(((int)t.kind * cells + y) * cells + x);
    };
    for (const SceneryTree& t : trees) counts[bucket(t) + 1]++;
    for (u32 i = 1; i <= nb; i++) counts[i] += counts[i - 1];
    Array<render3d::Instance> inst;
    inst.resize(trees.count);
    Array<u32> fill;
    fill.resize(nb);
    for (u32 i = 0; i < nb; i++) fill[i] = counts[i];
    for (const SceneryTree& t : trees) {
        render3d::Instance& r = inst[fill[bucket(t)]++];
        r.pos = t.pos;
        r.yaw = t.yaw;
        r.width = t.width;
        r.height = t.height;
        r.color = t.color;
    }
    for (int k = 0; k < (int)TreeKind::Count; k++) {
        c.groups[k].clear();
        u32 k0 = counts[(u32)(k * cells * cells)], k1 = counts[(u32)((k + 1) * cells * cells)];
        c.whole[k] = k1 > k0 ? bounds_of(inst, k0, k1 - k0) : Group();
        for (i32 cell = 0; cell < cells * cells; cell++) {
            u32 b = (u32)(k * cells * cells + cell);
            if (counts[b + 1] == counts[b]) continue;
            Group gr = bounds_of(inst, counts[b], counts[b + 1] - counts[b]);
            gr.cell_min = mn + Vec2((f32)(cell % cells), (f32)(cell / cells)) * TREE_CELL;
            c.groups[k].push(gr);
        }
    }
    c.inst = render3d::instances_create(inst.data, inst.count);
    c.trees = inst.count;
    c.built_trees = true;
    g.stats.built++;
}

void request(u32 key, f32 dist) {
    for (u32 w : g.want)
        if (w == key) return;
    g.want.push(key);
    g.want_dist.push(dist);
}

// Builds every wanted chunk: meshes and tree lists on all cores, the uploads here.
void build_all_wanted() {
    struct Work {
        u32 key;
        MeshData major, minor, draped;
        Array<SceneryTree> trees;
    };
    Array<Work> work;
    work.resize(g.want.count);
    for (u32 i = 0; i < g.want.count; i++) work[i].key = g.want[i];
    plat::parallel_for(work.count, [](void* user, u32 i) {
        Work& w = ((Work*)user)[i];
        u32 idx = w.key >> 1;
        i32 cx = (i32)(idx % (u32)g.s->cw), cy = (i32)(idx / (u32)g.s->cw);
        if (w.key & 1u) scenery_chunk_trees(*g.s, cx, cy, g.density, &w.trees);
        else scenery_chunk_mesh(*g.s, cx, cy, &w.major, &w.minor, &w.draped);
    }, work.data);
    for (Work& w : work) {
        if (w.key & 1u) build_trees(w.key >> 1, &w.trees);
        else build_static(w.key >> 1, &w.major, &w.minor, &w.draped);
    }
    g.want.clear();
    g.want_dist.clear();
}

void build_wanted(f64 budget) {
    f64 t0 = plat::now_seconds();
    while (g.want.count) {
        u32 best = 0;
        for (u32 i = 1; i < g.want.count; i++)
            if (g.want_dist[i] < g.want_dist[best]) best = i;
        u32 key = g.want[best];
        g.want.remove_swap(best);
        g.want_dist.remove_swap(best);
        if (key & 1u) build_trees(key >> 1);
        else build_static(key >> 1);
        if (budget > 0.0 && plat::now_seconds() - t0 > budget) break;
    }
}

// Visits the chunks in range: requests missing meshes, draws what is built (unless dry).
void traverse(Vec3 cam, bool dry) {
    const Scenery& s = *g.s;
    Ranges r = ranges_for(g.density);
    r.trees_near *= g.near_scale;
    Vec2 c = world_to_track(cam);
    f32 reach = Max(Max(r.major, r.trees), SKYLINE_M);
    g.want.clear();
    g.want_dist.clear();
    i32 x0, y0, x1, y1;
    scenery_chunk_of(s, c - Vec2(reach, reach), &x0, &y0);
    scenery_chunk_of(s, c + Vec2(reach, reach), &x1, &y1);
    for (i32 cy = y0; cy <= y1; cy++)
        for (i32 cx = x0; cx <= x1; cx++) {
            f32 d = chunk_dist(cx, cy, c);
            if (d > reach) continue;
            u32 idx = (u32)(cy * s.cw + cx);
            Chunk& ch = g.chunks[idx];
            if (d >= r.major) {
                // Beyond the detailed buildings: only the city's towers, on the horizon.
                if (!g.tall[idx] || d >= SKYLINE_M) continue;
                ch.skyline_used = g.frame;
                if (!ch.built_skyline) {
                    MeshData md;
                    scenery_chunk_skyline(s, cx, cy, &md);
                    ch.skyline = render3d::mesh_create(md);
                    ch.built_skyline = true;
                }
                if (!dry && render3d::valid(ch.skyline) && !perf::skip('s')) {
                    render3d::draw_mesh(ch.skyline, Mat4::identity());
                    g.stats.draws++;
                }
                continue;
            }
            bool want_static = d < r.major, want_trees = d < r.trees;
            if (want_static || want_trees) ch.last_used = g.frame;
            if (want_static && !ch.built_static) request(idx * 2, d);
            if (want_trees && !ch.built_trees) request(idx * 2 + 1, d + 1.0f);
            if (dry) continue;
            bool drew = false;
            if (ch.built_static && want_static && !perf::skip('s')) {
                if (render3d::valid(ch.major)) {
                    render3d::draw_mesh(ch.major, Mat4::identity());
                    g.stats.draws++;
                    drew = true;
                }
                if (render3d::valid(ch.minor) && d < r.minor) {
                    render3d::draw_mesh(ch.minor, Mat4::identity());
                    g.stats.draws++;
                }
                if (render3d::valid(ch.draped) && d < r.draped) {
                    render3d::draw_mesh(ch.draped, Mat4::identity(), 0xFFFFFFFFu, false, DRAPE_PULL);
                    g.stats.draws++;
                }
            }
            if (ch.built_trees && want_trees && ch.trees && !perf::skip('w')) {
                bool whole_far = d > r.trees_near + TREE_CELL * 1.5f;
                for (int k = 0; k < (int)TreeKind::Count; k++) {
                    if (whole_far) {
                        const Group& gr = ch.whole[k];
                        if (!gr.count) continue;
                        render3d::draw_instanced(g.tree[k][1], ch.inst, gr.first, gr.count, gr.center, gr.radius, false);
                        g.stats.trees_drawn += gr.count;
                        g.stats.draws++;
                        continue;
                    }
                    for (const Group& gr : ch.groups[k]) {
                        f32 gd = rect_dist(gr.cell_min, gr.cell_min + Vec2(TREE_CELL, TREE_CELL), c);
                        if (gd > r.trees) continue;
                        int lod = gd < r.trees_near ? 0 : 1;
                        render3d::draw_instanced(g.tree[k][lod], ch.inst, gr.first, gr.count, gr.center, gr.radius, lod == 0,
                                                 g.tree[k][1]);
                        g.stats.trees_drawn += gr.count;
                        g.stats.draws++;
                    }
                }
                drew = true;
            }
            if (drew) g.stats.chunks_drawn++;
        }
}

void evict() {
    for (Chunk& c : g.chunks) {
        if (c.built_skyline && c.skyline_used + DROP_FRAMES < g.frame) free_skyline(c);
        if (c.last_used + DROP_FRAMES >= g.frame) continue;
        if (c.built_static) free_static(c);
        if (c.built_trees) free_trees(c);
    }
}

void count_kept() {
    g.stats.kept = 0;
    for (const Chunk& c : g.chunks)
        if (c.built_static || c.built_trees) g.stats.kept++;
}

}  // namespace

void scenery_view_clear() {
    for (Chunk& c : g.chunks) {
        if (c.built_static) free_static(c);
        if (c.built_trees) free_trees(c);
        if (c.built_skyline) free_skyline(c);
    }
    g.chunks.clear();
    g.tall.clear();
    g.s = nullptr;
    g.want.clear();
    g.want_dist.clear();
}

void scenery_view_set(const Scenery* s, Vec3 camera, SceneryDensity d) {
    scenery_view_clear();
    g.s = s;
    if (!s) return;
    ensure_tree_meshes();
    f64 t0 = plat::now_seconds();
    g.density = d;
    g.frame = 1;
    g.stats = SceneryViewStats();
    g.chunks.resize((u32)(s->cw * s->ch));
    g.tall.resize(g.chunks.count);
    for (i32 cy = 0; cy < s->ch; cy++)
        for (i32 cx = 0; cx < s->cw; cx++) g.tall[(u32)(cy * s->cw + cx)] = scenery_chunk_has_skyline(*s, cx, cy) ? 1 : 0;
    traverse(camera, true);
    build_all_wanted();
    count_kept();
    u32 trees = 0;
    for (const Chunk& c : g.chunks) trees += c.trees;
    LOG_INFO("Scenery: %u buildings, %u stands, %u lines, %u fixed trees; %u chunks built (%u trees) in %.0f ms",
             s->buildings.count, s->stands.count, s->lines.count, s->trees.count, g.stats.kept, trees,
             (plat::now_seconds() - t0) * 1000.0);
}

void scenery_view_draw(Vec3 camera, SceneryDensity d, f32 near_scale) {
    if (!g.s) return;
    if (d != g.density) {
        // Another density: the trees (and ranges) change; start the chunks over.
        for (Chunk& c : g.chunks) {
            if (c.built_trees) free_trees(c);
        }
        g.density = d;
    }
    g.frame++;
    u32 built_before = g.stats.built;
    g.stats.chunks_drawn = g.stats.trees_drawn = g.stats.draws = 0;
    g.near_scale = Clamp(near_scale, 0.1f, 1.0f);
    traverse(camera, false);
    build_wanted(BUILD_BUDGET_S);
    g.stats.built -= built_before;
    if ((g.frame & 63u) == 0u) {
        evict();
        count_kept();
    }
}

void scenery_view_canopy(SceneryDensity d, f32* near_m, f32* far_m) {
    Ranges r = ranges_for(d);
    *near_m = r.trees * 0.7f;
    *far_m = r.trees;
}

SceneryViewStats scenery_view_stats() { return g.stats; }
