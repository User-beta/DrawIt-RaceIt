// Terrain view: quadtree patch selection, lazy building and drawing. See terrain_view.h.
#include "terrain_view.h"

#include "../../engine/base/hashmap.h"
#include "../../engine/base/log.h"
#include "../../engine/platform.h"
#include "terrain_mesh.h"

namespace {

constexpr u32 KEEP_MAX = 900;           // patches kept before unused ones are dropped
constexpr u32 KEEP_FRAMES = 240;        // unused this long: may be dropped
constexpr f64 BUILD_BUDGET_S = 0.004;   // patch building per frame (at least one patch)
constexpr i32 PREBUILT_LEVELS = 2;      // levels 0 .. 1 are built up front and never dropped

struct Patch {
    render3d::Mesh mesh;
    u32 last_used = 0;
    bool built = false;
};

struct View {
    const TrackWorld* world = nullptr;
    TerrainLayout L;
    HashMap64<Patch> patches;
    render3d::Mesh far;
    Array<u64> want;
    Array<f32> want_dist;
    u32 frame = 0;
    u32 drawn = 0, built = 0;
    Vec3 cam;
    f32 cam_ground = 0;
    f32 split = 2.0f;
    bool dry = false;  // traverse without drawing (warm-up)
};

View g;

u64 key_of(i32 l, i32 x, i32 y) { return ((u64)(u32)l << 48) | ((u64)(u32)x << 24) | (u64)(u32)y; }

f32 split_for(render3d::Quality q) {
    switch (q) {
        case render3d::Quality::Full: return 2.2f;
        case render3d::Quality::Low: return 1.7f;
        default: return 1.35f;
    }
}

bool ready(i32 l, i32 x, i32 y) {
    Patch* p = g.patches.find(key_of(l, x, y));
    return p && p->built;
}

f32 patch_dist(i32 l, i32 x, i32 y) {
    Vec2 mn, mx;
    terrain_patch_rect(g.L, l, x, y, &mn, &mx);
    Vec2 c = world_to_track(g.cam);
    f32 dx = Max(Max(mn.x - c.x, c.x - mx.x), 0.0f), dy = Max(Max(mn.y - c.y, c.y - mx.y), 0.0f);
    f32 up = Max(g.cam.y - g.cam_ground, 0.0f);
    return sqrtf(dx * dx + dy * dy + up * up);
}

void request(i32 l, i32 x, i32 y) {
    u64 k = key_of(l, x, y);
    for (u64 w : g.want)
        if (w == k) return;
    g.want.push(k);
    g.want_dist.push(patch_dist(l, x, y) + (f32)l * 0.001f);
}

void build_patch(u64 k) {
    i32 l = (i32)(k >> 48), x = (i32)((k >> 24) & 0xFFFFFF), y = (i32)(k & 0xFFFFFF);
    bool is_new = false;
    Patch* p = g.patches.insert(k, &is_new);
    if (p->built) return;
    MeshData md;
    terrain_patch_build(*g.world, g.L, l, x, y, &md);
    p->mesh = render3d::mesh_create(md);
    p->built = true;
    p->last_used = g.frame;
    g.built++;
}

void draw_patch(i32 l, i32 x, i32 y) {
    Patch* p = g.patches.find(key_of(l, x, y));
    if (!p || !p->built) return;
    p->last_used = g.frame;
    if (g.dry) return;
    render3d::draw_mesh(p->mesh, Mat4::identity(), 0xFFFFFFFFu, false);
    g.drawn++;
}

void visit(i32 l, i32 x, i32 y) {
    f32 size = g.L.root_size / (f32)(1 << l);
    f32 d = patch_dist(l, x, y);
    if (l + 1 < g.L.levels && d < g.split * size) {
        bool all = true;
        for (i32 c = 0; c < 4; c++) {
            i32 cx = x * 2 + (c & 1), cy = y * 2 + (c >> 1);
            if (!ready(l + 1, cx, cy)) {
                all = false;
                request(l + 1, cx, cy);
            }
        }
        if (all) {
            for (i32 c = 0; c < 4; c++) visit(l + 1, x * 2 + (c & 1), y * 2 + (c >> 1));
            return;
        }
    }
    draw_patch(l, x, y);
}

void traverse() {
    g.want.clear();
    g.want_dist.clear();
    g.cam_ground = g.world ? terrain_height(g.world->terrain, world_to_track(g.cam)) : 0.0f;
    visit(0, 0, 0);
}

// Builds every wanted patch: the meshes on all cores, the uploads here.
void build_all_wanted() {
    struct Work {
        u64 key;
        MeshData md;
    };
    Array<Work> work;
    work.resize(g.want.count);
    for (u32 i = 0; i < g.want.count; i++) work[i].key = g.want[i];
    plat::parallel_for(work.count, [](void* user, u32 i) {
        Work& w = ((Work*)user)[i];
        i32 l = (i32)(w.key >> 48), x = (i32)((w.key >> 24) & 0xFFFFFF), y = (i32)(w.key & 0xFFFFFF);
        terrain_patch_build(*g.world, g.L, l, x, y, &w.md);
    }, work.data);
    for (Work& w : work) {
        bool is_new = false;
        Patch* p = g.patches.insert(w.key, &is_new);
        if (p->built) continue;
        p->mesh = render3d::mesh_create(w.md);
        p->built = true;
        p->last_used = g.frame;
        g.built++;
    }
    g.want.clear();
    g.want_dist.clear();
}

// Builds the wanted patches nearest first, within the budget (or all when budget <= 0).
void build_wanted(f64 budget) {
    f64 t0 = plat::now_seconds();
    u32 done = 0;
    while (g.want.count) {
        u32 best = 0;
        for (u32 i = 1; i < g.want.count; i++)
            if (g.want_dist[i] < g.want_dist[best]) best = i;
        u64 k = g.want[best];
        g.want[best] = g.want[g.want.count - 1];
        g.want_dist[best] = g.want_dist[g.want_dist.count - 1];
        g.want.count--;
        g.want_dist.count--;
        build_patch(k);
        done++;
        if (budget > 0.0 && plat::now_seconds() - t0 > budget) break;
    }
    (void)done;
}

void evict() {
    if (g.patches.count <= KEEP_MAX) return;
    Array<u64> drop;
    g.patches.for_each([&](u64 k, Patch& p) {
        i32 l = (i32)(k >> 48);
        if (l >= PREBUILT_LEVELS && p.last_used + KEEP_FRAMES < g.frame) drop.push(k);
    });
    for (u64 k : drop) {
        Patch* p = g.patches.find(k);
        if (p && p->built) render3d::mesh_destroy(p->mesh);
        g.patches.remove(k);
    }
}

}  // namespace

void terrain_view_clear() {
    g.patches.for_each([](u64, Patch& p) {
        if (p.built) render3d::mesh_destroy(p.mesh);
    });
    g.patches.clear();
    if (render3d::valid(g.far)) render3d::mesh_destroy(g.far);
    g.far = render3d::Mesh();
    g.world = nullptr;
    g.want.clear();
    g.want_dist.clear();
}

void terrain_view_set(const TrackWorld* world, Vec3 camera, render3d::Quality q) {
    terrain_view_clear();
    g.world = world;
    if (!world) return;
    f64 t0 = plat::now_seconds();
    terrain_layout(world->terrain, &g.L);
    g.split = split_for(q);
    g.frame = 1;
    g.built = 0;
    g.want.clear();
    g.want_dist.clear();
    for (i32 l = 0; l < Min(PREBUILT_LEVELS, g.L.levels); l++)
        for (i32 y = 0; y < (1 << l); y++)
            for (i32 x = 0; x < (1 << l); x++) request(l, x, y);
    build_all_wanted();
    MeshData md;
    terrain_far_build(*world, g.L, &md);
    g.far = render3d::mesh_create(md);
    // Warm up around the first camera: everything it wants, level by level.
    g.cam = camera;
    g.dry = true;
    for (i32 round = 0; round < g.L.levels + 1; round++) {
        traverse();
        if (!g.want.count) break;
        build_all_wanted();
    }
    g.dry = false;
    LOG_INFO("Terrain: %d levels, root %.0f m, %u patches built in %.0f ms", g.L.levels, (f64)g.L.root_size, g.built,
             (plat::now_seconds() - t0) * 1000.0);
}

void terrain_view_draw(Vec3 camera, render3d::Quality q) {
    if (!g.world) return;
    g.frame++;
    g.drawn = 0;
    g.built = 0;
    g.cam = camera;
    g.split = split_for(q);
    traverse();
    if (render3d::valid(g.far)) render3d::draw_mesh(g.far, Mat4::identity(), 0xFFFFFFFFu, false);
    build_wanted(BUILD_BUDGET_S);
    evict();
}

void terrain_view_stats(u32* drawn, u32* built, u32* kept) {
    if (drawn) *drawn = g.drawn;
    if (built) *built = g.built;
    if (kept) *kept = g.patches.count;
}
