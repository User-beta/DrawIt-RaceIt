#include "render3d.h"

#include "../base/log.h"
#include "../perf.h"
#include "../platform.h"
#include "proctex.h"

#include <stdlib.h>
#include <string.h>

#include "../base/hashmap.h"

namespace render3d {

namespace {

constexpr u32 MAX_CASCADES = 3;
constexpr i32 SHADOW_SIZE = 2048;
constexpr f32 SHADOW_BACK = 250.0f;  // how far towards the sun casters are collected (metres)
constexpr f32 GROUND_RADIUS = 9000.0f;

// Must match the Frame block in mesh.hlsl and sky.hlsl.
struct FrameConstants {
    Mat4 view_proj;
    Mat4 inv_view_proj;
    Mat4 shadow_vp[MAX_CASCADES];
    Vec4 camera_pos;
    Vec4 camera_fwd;
    Vec4 sun_dir;
    Vec4 sun_color;
    Vec4 sky_zenith;
    Vec4 sky_horizon;
    Vec4 ambient_sky;
    Vec4 ambient_ground;
    Vec4 fog;
    Vec4 cascade_far;
    Vec4 cascade_texel;
    Vec4 shadow_params;
    Vec4 canopy;  // x where the woods' canopy starts to rise, y where it is full, z its height (metres)
    Vec4 canopy_color;  // rgb linear, w 1 = use it (else the shader's greens)
    Vec4 water_color;   // rgb linear, w 1 = use it
};

// Must match the Draw block in mesh.hlsl and shadow.hlsl.
struct DrawConstants {
    Mat4 model;
    Mat4 normal_mat;
    Vec4 tint;
    Vec4 material;
    Vec4 uv_params;
    Vec4 surface;   // x clear coat, y metallic flakes, z emission, w metalness
    Vec4 surface2;  // x opacity (< 1: drawn see-through after the opaque scene), y texture alpha as a
                    // specular mask, z 1 = terrain (uv_params = 1 / repeat of grass, dirt, gravel, asphalt),
                    // w depth pull (metres towards the camera per metre of distance)
};

struct MaterialLook {
    f32 specular, gloss, reflection, variation;
    f32 clear_coat = 0, flakes = 0, emission = 0, metal = 0;
    f32 opacity = 1, spec_mask = 0;
};

// Per material: specular strength, gloss exponent, sky reflection, large-scale variation, then the
// car surface terms (see DrawConstants::surface).
const MaterialLook LOOKS[(int)MeshMaterial::Count] = {
    {0.05f, 18.0f, 0.00f, 0.10f},   // Asphalt
    {0.08f, 24.0f, 0.00f, 0.00f},   // Kerb
    {0.015f, 6.0f, 0.00f, 0.22f},   // Grass
    {0.03f, 10.0f, 0.00f, 0.15f},   // Gravel
    {0.02f, 8.0f, 0.00f, 0.18f},    // Dirt
    {0.12f, 32.0f, 0.06f, 0.00f},   // Barrier
    {0.06f, 20.0f, 0.00f, 0.00f},   // Line
    {0.30f, 40.0f, 0.00f, 0.00f, 1.00f, 0.55f, 0.0f, 0.15f},          // CarBody: paint under a clear coat
    {0.10f, 22.0f, 0.04f, 0.00f},                                    // CarDark: satin plastic
    {0.90f, 300.0f, 0.00f, 0.00f, 1.00f, 0.0f, 0.0f, 0.0f, 0.42f},    // CarGlass: see-through
    {0.20f, 40.0f, 0.08f, 0.00f},                                    // Plain
    {0.35f, 30.0f, 0.00f, 0.00f, 0.50f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f},// CarCarbon: weave under a clear coat
    {0.55f, 36.0f, 0.00f, 0.00f, 0.25f, 0.0f, 0.0f, 0.75f},           // CarMetal
    {0.90f, 260.0f, 0.00f, 0.00f, 0.60f, 0.0f, 0.0f, 1.00f},          // CarChrome
    {0.06f, 12.0f, 0.02f, 0.00f},                                    // CarRubber
    {0.60f, 120.0f, 0.00f, 0.00f, 0.50f, 0.0f, 1.6f, 0.0f},           // CarLight: glows
    {0.25f, 50.0f, 0.00f, 0.00f, 0.70f, 0.0f, 0.0f, 0.0f},            // CarDecal: under the clear coat
    {0.04f, 10.0f, 0.00f, 0.00f},                                    // CarSuit
    {0.015f, 6.0f, 0.00f, 0.22f},                                    // Terrain: like grass (water: shader)
    {0.03f, 8.0f, 0.00f, 0.00f},                                     // Foliage
    {0.30f, 60.0f, 0.22f, 0.00f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f}, // Facade: glass (texture alpha) is shiny
    {0.10f, 20.0f, 0.03f, 0.00f},                                    // Cladding
    {0.04f, 10.0f, 0.00f, 0.00f},                                    // Roof
    {0.03f, 10.0f, 0.00f, 0.00f},                                    // Railbed
    {0.04f, 12.0f, 0.00f, 0.00f},                                    // Concrete
    {0.10f, 20.0f, 0.00f, 0.00f, 0.0f, 0.0f, 2.2f, 0.0f},             // Lamp: glows
};

bool see_through(MeshMaterial m) { return LOOKS[(int)m].opacity < 1.0f; }

// Ground surfaces lie on the land: their shadows would fall on themselves (and they fill large areas
// of the shadow maps), so they cast none. Bridge decks are Plain or Concrete and still cast.
bool casts_shadow(MeshMaterial m) {
    switch (m) {
        case MeshMaterial::Asphalt:
        case MeshMaterial::Kerb:
        case MeshMaterial::Grass:
        case MeshMaterial::Gravel:
        case MeshMaterial::Dirt:
        case MeshMaterial::Line:
        case MeshMaterial::Terrain:
        case MeshMaterial::Lamp:
        case MeshMaterial::Railbed: return false;
        default: return true;
    }
}

struct PartRec {
    u32 first_index = 0, index_count = 0;
    MeshMaterial material = MeshMaterial::Plain;
};

// A spatial piece of a mesh (mesh_create with a chunk size): its parts' index ranges are contiguous,
// so the shadow pass draws a chunk with one call.
struct ChunkRec {
    Vec3 center;  // bounding sphere in model space
    f32 radius = 0;
    u32 first_part = 0, part_count = 0;
    u32 first_index = 0, index_count = 0;
    u32 shadow_count = 0;  // indices from first_index that cast shadows (those parts come first)
    bool opaque = false, see_through = false;  // has parts of either kind
};

struct MeshRec {
    bool used = false;
    gfx::Buffer vb, ib;
    u32 index_count = 0;
    Array<PartRec> parts;    // chunk by chunk
    Array<ChunkRec> chunks;  // at least one
    bool has_see_through = false;  // some part is drawn in the transparent pass
    bool ground = false;           // only terrain: drawn after the other opaque meshes (they hide much of it)
    Vec3 center;  // bounding sphere in model space
    f32 radius = 0;
};

struct DrawItem {
    u32 mesh = 0;
    Mat4 model;
    Mat4 normal_mat;  // inverse transpose of model
    Vec4 tint;
    Vec3 center;  // world bounding sphere
    f32 radius = 0;
    f32 scale = 1;          // largest scale of model (chunk spheres)
    bool identity = false;  // model is the identity (chunk spheres need no transform)
    f32 world_uv = 0;  // > 0: texture coordinates from world XZ times this
    f32 depth_pull = 0;
    u32 inst = 0;      // gfx buffer of instances (instanced draws), else 0
    u32 inst_first = 0, inst_count = 0;
    u32 shadow_far = 0;  // instanced: a simpler mesh for the shadow cascades after the first
    bool shadow = true;
    bool transparent = false;
};

struct Plane {
    Vec3 n;
    f32 d = 0;
};

struct State {
    bool ready = false;
    Quality quality = Quality::Full;
    i32 samples = 1;
    u32 cascades = 0;

    gfx::Pipeline mesh_pipe, alpha_pipe, shadow_pipe, sky_pipe, post_pipe, post_ms_pipe;
    gfx::Pipeline mesh_inst_pipe, shadow_inst_pipe;  // instanced meshes (trees)
    gfx::Pipeline upscale_pipe;
    gfx::Buffer upscale_cb;
    gfx::Texture ldr;  // dynamic resolution: the tonemapped view before it is stretched
    // Dynamic resolution (set_dynamic_resolution).
    f32 dyn_target_ms = 0, dyn_min = 0.5f;
    f32 res_scale = 1.0f;
    f32 gpu_ema = 0;
    u32 dyn_frames = 0;
    gfx::Buffer frame_cb, draw_cb, shadow_cb, post_cb;
    gfx::Texture textures[(int)MeshMaterial::Count];
    gfx::Texture shadow_map;
    gfx::Texture hdr, depth;
    i32 target_w = 0, target_h = 0, target_samples = 0;
    gfx::Format hdr_format = gfx::Format::RG11B10F;

    Array<MeshRec> meshes;
    Mesh ground;

    // Current frame
    bool in_frame = false;
    Camera cam;
    Environment env;
    Rect viewport;  // where the view goes in the back buffer
    Rect scene_vp;  // where it is drawn in the scene targets (smaller with dynamic resolution)
    Mat4 view, proj, view_proj;
    Vec3 cam_fwd;
    Plane frustum[5];
    Array<DrawItem> items;
    // Per pass: the visible (item, chunk) pairs, sorted by distance.
    struct Vis {
        u32 item = 0, chunk = 0;
        f32 key = 0;
    };
    Array<Vis> vis;
    u32 bound_tex[5] = {};  // texture bound per slot in the scene pass (redundant binds are skipped)
};

State g;

const Mat4 MAT4_IDENTITY = Mat4::identity();

Vec4 color_to_linear(u32 c) {
    auto ch = [](u32 v) { return powf((f32)v / 255.0f, 2.2f); };
    return Vec4(ch(c & 0xFF), ch((c >> 8) & 0xFF), ch((c >> 16) & 0xFF), (f32)(c >> 24) / 255.0f);
}

f32 max_scale(const Mat4& m) {
    f32 sx = length(m.col(0).xyz()), sy = length(m.col(1).xyz()), sz = length(m.col(2).xyz());
    return Max(sx, Max(sy, sz));
}

Plane make_plane(Vec4 p) {
    f32 l = length(p.xyz());
    if (l < 1e-12f) return Plane{Vec3(0, 0, 0), 1.0f};
    return Plane{p.xyz() / l, p.w / l};
}

Vec4 row(const Mat4& m, int r) { return Vec4(m.at(r, 0), m.at(r, 1), m.at(r, 2), m.at(r, 3)); }

void build_frustum(const Mat4& vp, Plane out[5]) {
    Vec4 r0 = row(vp, 0), r1 = row(vp, 1), r2 = row(vp, 2), r3 = row(vp, 3);
    out[0] = make_plane(r3 + r0);
    out[1] = make_plane(r3 - r0);
    out[2] = make_plane(r3 + r1);
    out[3] = make_plane(r3 - r1);
    out[4] = make_plane(r3 - r2);  // near plane (reversed depth: z <= w); the far plane is at infinity
}

bool sphere_visible(const Plane* planes, u32 count, Vec3 c, f32 r) {
    for (u32 i = 0; i < count; i++)
        if (dot(planes[i].n, c) + planes[i].d < -r) return false;
    return true;
}

void create_pipelines() {
    gfx::PipelineDesc d;
    d.shader = "mesh";
    d.stride = sizeof(MeshVertex);
    d.attrs[0] = {"POSITION", 0, gfx::VertexFormat::Float3, (u16)offsetof(MeshVertex, pos)};
    d.attrs[1] = {"NORMAL", 0, gfx::VertexFormat::Float3, (u16)offsetof(MeshVertex, normal)};
    d.attrs[2] = {"TEXCOORD", 0, gfx::VertexFormat::Float2, (u16)offsetof(MeshVertex, u)};
    d.attrs[3] = {"COLOR", 0, gfx::VertexFormat::UByte4Norm, (u16)offsetof(MeshVertex, color)};
    d.attrs[4] = {"COLOR", 1, gfx::VertexFormat::UByte4Norm, (u16)offsetof(MeshVertex, blend)};
    d.attr_count = 5;
    d.blend = gfx::Blend::Opaque;
    d.cull = gfx::Cull::Back;
    d.depth = gfx::Depth::TestGreaterWrite;
    d.samples = 4;
    g.mesh_pipe = gfx::pipeline_create(d);

    // Instanced: the same vertex plus a per-instance record (render3d::Instance).
    gfx::PipelineDesc di = d;
    di.vs_entry = "vs_inst";
    di.instance_stride = sizeof(Instance);
    di.attrs[5] = {"TEXCOORD", 1, gfx::VertexFormat::Float4, (u16)offsetof(Instance, pos), 1};
    di.attrs[6] = {"TEXCOORD", 2, gfx::VertexFormat::Float2, (u16)offsetof(Instance, width), 1};
    di.attrs[7] = {"COLOR", 2, gfx::VertexFormat::UByte4Norm, (u16)offsetof(Instance, color), 1};
    di.attr_count = 8;
    g.mesh_inst_pipe = gfx::pipeline_create(di);

    d.blend = gfx::Blend::Alpha;
    d.depth = gfx::Depth::TestGreater;
    g.alpha_pipe = gfx::pipeline_create(d);

    gfx::PipelineDesc s;
    s.shader = "shadow";
    s.stride = sizeof(MeshVertex);
    s.attrs[0] = {"POSITION", 0, gfx::VertexFormat::Float3, (u16)offsetof(MeshVertex, pos)};
    s.attr_count = 1;
    s.cull = gfx::Cull::None;  // open meshes (walls, wings) must cast from both sides
    s.depth = gfx::Depth::TestWrite;
    s.slope_depth_bias = 1.5f;
    s.depth_clip = false;  // casters between the sun and the cascade are flattened onto its near plane
    g.shadow_pipe = gfx::pipeline_create(s);
    s.vs_entry = "vs_inst";
    s.instance_stride = sizeof(Instance);
    s.attrs[1] = {"TEXCOORD", 1, gfx::VertexFormat::Float4, (u16)offsetof(Instance, pos), 1};
    s.attrs[2] = {"TEXCOORD", 2, gfx::VertexFormat::Float2, (u16)offsetof(Instance, width), 1};
    s.attr_count = 3;
    g.shadow_inst_pipe = gfx::pipeline_create(s);

    gfx::PipelineDesc k;
    k.shader = "sky";
    k.cull = gfx::Cull::None;
    k.depth = gfx::Depth::TestGreater;  // only where the depth is still the cleared far value
    k.samples = 4;
    g.sky_pipe = gfx::pipeline_create(k);

    gfx::PipelineDesc p;
    p.shader = "post";
    p.cull = gfx::Cull::None;
    p.depth = gfx::Depth::None;
    g.post_pipe = gfx::pipeline_create(p);
    p.shader = "post_msaa";
    g.post_ms_pipe = gfx::pipeline_create(p);
    p.shader = "upscale";
    g.upscale_pipe = gfx::pipeline_create(p);
}

void create_textures() {
    // Generated on all cores (each material on its own), uploaded here.
    proctex::Image imgs[(int)MeshMaterial::Count];
    plat::parallel_for((u32)MeshMaterial::Count, [](void* user, u32 i) {
        MeshMaterial m = (MeshMaterial)i;
        proctex::generate(m, proctex::default_size(m), &((proctex::Image*)user)[i]);
    }, imgs);
    for (int i = 0; i < (int)MeshMaterial::Count; i++) {
        const proctex::Image& img = imgs[i];
        gfx::TextureDesc td;
        td.width = img.width;
        td.height = img.height;
        td.format = gfx::Format::RGBA8_SRGB;
        td.mipmaps = true;
        g.textures[i] = gfx::texture_create(td, img.pixels.data);
    }
}

// A flat grass grid around the origin whose cells grow with the distance (fine near the camera
// so interpolation stays exact, a few big cells far away). It follows the camera in big steps.
void create_ground() {
    MeshData md;
    MeshPart* p = md.part(MeshMaterial::Grass);
    const i32 n = 32;  // cells per side
    for (i32 j = 0; j <= n; j++) {
        for (i32 i = 0; i <= n; i++) {
            auto warp = [](i32 k) {
                f32 t = (f32)k / (f32)n * 2.0f - 1.0f;  // -1..1
                return sign_of(t) * t * t * GROUND_RADIUS;
            };
            MeshVertex& v = p->verts.push();
            v.pos = Vec3(warp(i), 0.0f, warp(j));
            v.normal = Vec3(0, 1, 0);
        }
    }
    for (i32 j = 0; j < n; j++) {
        for (i32 i = 0; i < n; i++) {
            u32 a = (u32)(j * (n + 1) + i), b = a + 1, c = a + (u32)(n + 1), d = c + 1;
            // Counter-clockwise seen from above (+Y): a(-x,-z) -> c(-x,+z) -> d(+x,+z).
            u32 idx[6] = {a, c, d, a, d, b};
            p->indices.push_many(idx, 6);
        }
    }
    g.ground = mesh_create(md);
}

void destroy_targets() {
    gfx::texture_destroy(g.hdr);
    gfx::texture_destroy(g.depth);
    gfx::texture_destroy(g.ldr);
    g.hdr = gfx::Texture();
    g.depth = gfx::Texture();
    g.ldr = gfx::Texture();
    g.target_w = g.target_h = g.target_samples = 0;
}

void ensure_targets() {
    i32 w, h;
    gfx::backbuffer_size(&w, &h);
    w = Max(w, 1);
    h = Max(h, 1);
    if (w == g.target_w && h == g.target_h && g.samples == g.target_samples && valid(g.hdr)) return;
    destroy_targets();
    gfx::TextureDesc td;
    td.width = w;
    td.height = h;
    td.format = g.hdr_format;
    td.render_target = true;
    td.samples = g.samples;
    g.hdr = gfx::texture_create(td, nullptr);
    gfx::TextureDesc dd;
    dd.width = w;
    dd.height = h;
    dd.format = gfx::Format::Depth32F;
    dd.samples = g.samples;
    g.depth = gfx::texture_create(dd, nullptr);
    g.target_w = w;
    g.target_h = h;
    g.target_samples = g.samples;
}

// The tonemapped view at reduced resolution (made on first use).
void ensure_ldr() {
    if (valid(g.ldr)) return;
    gfx::TextureDesc td;
    td.width = g.target_w;
    td.height = g.target_h;
    td.format = gfx::Format::RGBA8;
    td.render_target = true;
    g.ldr = gfx::texture_create(td, nullptr);
}

// Picks this frame's resolution scale from the GPU time of recent frames: down quickly when over the
// target, up slowly when well under it. Steps of 1/40 so that it does not change every frame.
void update_resolution_scale() {
    if (g.dyn_target_ms <= 0.0f) {
        g.res_scale = 1.0f;
        return;
    }
    f64 ms[gfx::GPU_MARK_COUNT];
    if (!gfx::gpu_times(ms)) return;
    // Work only: from the start of the scene (the wait for the back buffer before it would read as a
    // GPU at its limit whenever VSync holds the frame rate).
    f64 total = 0;
    for (u32 i = gfx::GPU_MARK_SCENE + 1; i < gfx::GPU_MARK_COUNT; i++) total += ms[i];
    if (total <= 0.0) return;
    g.gpu_ema = g.gpu_ema <= 0.0f ? (f32)total : g.gpu_ema * 0.85f + (f32)total * 0.15f;
    if (++g.dyn_frames < 12) return;
    g.dyn_frames = 0;
    f32 t = g.dyn_target_ms, s = g.res_scale;
    if (g.gpu_ema > t) s *= Clamp(sqrtf(t * 0.92f / g.gpu_ema), 0.8f, 0.975f);
    else if (g.gpu_ema < t * 0.72f && s < 1.0f) s *= Min(sqrtf(t * 0.8f / g.gpu_ema), 1.05f);
    s = Clamp(roundf(s * 40.0f) / 40.0f, g.dyn_min, 1.0f);
    g.res_scale = s;
}

void apply_quality() {
    i32 want = g.quality == Quality::Full ? 4 : g.quality == Quality::Low ? 2 : 1;
    if (perf::skip('m')) want = 1;
    if (perf::skip('2')) want = 2;
    g.hdr_format = perf::skip('f') ? gfx::Format::RGBA16F : gfx::Format::RG11B10F;
    g.samples = gfx::msaa_supported(g.hdr_format, gfx::Format::Depth32F, want);
    u32 cascades = g.quality == Quality::Full ? 3u : g.quality == Quality::Low ? 1u : 0u;
    if (cascades != g.cascades || (cascades && !valid(g.shadow_map))) {
        gfx::texture_destroy(g.shadow_map);
        g.shadow_map = gfx::Texture();
        g.cascades = cascades;
        if (cascades) {
            gfx::TextureDesc td;
            td.width = SHADOW_SIZE * (i32)cascades;
            td.height = SHADOW_SIZE;
            td.format = gfx::Format::Depth32F;
            g.shadow_map = gfx::texture_create(td, nullptr);
        }
    }
    LOG_INFO("3D quality %d: MSAA %dx, %u shadow cascade(s)", (int)g.quality, g.samples, g.cascades);
}

// Bounding sphere of the slice [d0, d1] of the view frustum, in view depth along the axis. The
// radius only depends on the slice and the projection, so it does not change when the camera turns
// (stable shadow edges).
void slice_sphere(f32 d0, f32 d1, f32 tan_x, f32 tan_y, f32* center_depth, f32* radius) {
    f32 k2 = tan_x * tan_x + tan_y * tan_y;
    f32 c = (d0 + d1) * (1.0f + k2) * 0.5f;
    if (c > d1) c = d1;
    f32 r0 = sqrtf(square(d0 - c) + d0 * d0 * k2);
    f32 r1 = sqrtf(square(d1 - c) + d1 * d1 * k2);
    *center_depth = c;
    *radius = ceilf(Max(r0, r1) * 16.0f) / 16.0f;
}

struct Cascade {
    Mat4 light_vp;
    Vec3 center_ls;  // centre in light space (after snapping)
    f32 radius = 0;
    f32 far_ls = 0;  // farthest light-space distance that still receives
    f32 end_depth = 0;
    f32 texel = 0;
};

// Whether a caster's bounding sphere can throw a shadow into the cascade.
bool caster_in_cascade(const Mat4& light_rot, const Cascade& c, Vec3 center, f32 radius) {
    Vec3 p = transform_point(light_rot, center);
    if (fabsf(p.x - c.center_ls.x) > c.radius + radius) return false;
    if (fabsf(p.y - c.center_ls.y) > c.radius + radius) return false;
    if (-p.z - radius > c.far_ls) return false;
    return true;
}

void fill_draw_constants(DrawConstants* dc, const DrawItem& it, MeshMaterial m) {
    dc->model = it.model;
    dc->normal_mat = it.normal_mat;
    dc->tint = it.tint;
    const MaterialLook& l = LOOKS[(int)m];
    dc->material = Vec4(l.specular, l.gloss, l.reflection, l.variation);
    dc->uv_params = Vec4(it.world_uv, 0, 0, 0);
    dc->surface = Vec4(l.clear_coat, l.flakes, l.emission, l.metal);
    dc->surface2 = Vec4(l.opacity, l.spec_mask, 0, it.depth_pull);
}

// World bounding sphere of one chunk of an item.
void chunk_sphere(const DrawItem& it, const MeshRec& m, const ChunkRec& c, Vec3* center, f32* radius) {
    if (it.inst || m.chunks.count == 1) {
        *center = it.center;
        *radius = it.radius;
    } else if (it.identity) {
        *center = c.center;
        *radius = c.radius;
    } else {
        *center = transform_point(it.model, c.center);
        *radius = c.radius * it.scale;
    }
}

int vis_near_first(const void* a, const void* b) {
    f32 ka = ((const State::Vis*)a)->key, kb = ((const State::Vis*)b)->key;
    return ka < kb ? -1 : ka > kb ? 1 : 0;
}

int vis_far_first(const void* a, const void* b) { return vis_near_first(b, a); }

void bind_scene_texture(u32 slot, gfx::Texture t) {
    if (g.bound_tex[slot] == t.id) return;
    g.bound_tex[slot] = t.id;
    gfx::bind_texture(slot, t, gfx::Filter::Anisotropic, gfx::Wrap::Repeat);
}

// Opaque pass: the opaque parts of opaque items, nearest chunks first (fewer hidden pixels shaded).
// Transparent pass: see-through items (all parts) and the see-through parts (glass) of opaque items,
// farthest first. instanced: only the instanced items (opaque pass, with the instanced pipeline bound),
// else only the others.
void draw_items(bool transparent, bool instanced = false) {
    f64 cull_t0 = perf::enabled() ? plat::now_seconds() : 0.0;
    g.vis.clear();
    Vec3 eye = g.cam.position;
    for (u32 ii = 0; ii < g.items.count; ii++) {
        const DrawItem& it = g.items[ii];
        if ((it.inst != 0) != instanced) continue;
        const MeshRec& m = g.meshes[it.mesh];
        if (it.transparent != transparent && !(transparent && m.has_see_through)) continue;
        if (!sphere_visible(g.frustum, 5, it.center, it.radius)) continue;
        for (u32 ci = 0; ci < m.chunks.count; ci++) {
            const ChunkRec& c = m.chunks[ci];
            if (!it.transparent && !(transparent ? c.see_through : c.opaque)) continue;
            Vec3 center;
            f32 radius;
            chunk_sphere(it, m, c, &center, &radius);
            if (m.chunks.count > 1 && !sphere_visible(g.frustum, 5, center, radius)) continue;
            State::Vis& v = g.vis.push();
            v.item = ii;
            v.chunk = ci;
            v.key = length(center - eye) - radius;
            // The ground after everything standing on it: the road, buildings and trees cover much of
            // it, and the pixels they cover are then not shaded twice.
            if (m.ground && !transparent) v.key += 1e7f;
        }
    }
    if (g.vis.count > 1) qsort(g.vis.data, g.vis.count, sizeof(State::Vis), transparent ? vis_far_first : vis_near_first);
    if (perf::enabled()) perf::add(perf::Cull, plat::now_seconds() - cull_t0);

    u32 bound_mesh = 0, bound_inst = 0, const_item = ~0u;
    MeshMaterial const_mat = MeshMaterial::Count;
    for (const State::Vis& v : g.vis) {
        const DrawItem& it = g.items[v.item];
        const MeshRec& m = g.meshes[it.mesh];
        const ChunkRec& c = m.chunks[v.chunk];
        if (bound_mesh != it.mesh) {
            gfx::bind_vertex_buffer(m.vb);
            gfx::bind_index_buffer(m.ib);
            bound_mesh = it.mesh;
        }
        if (instanced && bound_inst != it.inst) {
            gfx::bind_instance_buffer(gfx::Buffer{it.inst});
            bound_inst = it.inst;
        }
        for (u32 pi = c.first_part; pi < c.first_part + c.part_count; pi++) {
            const PartRec& p = m.parts[pi];
            bool part_transparent = it.transparent || see_through(p.material);
            if (part_transparent != transparent) continue;
            if (const_item != v.item || const_mat != p.material) {
                DrawConstants dc;
                fill_draw_constants(&dc, it, p.material);
                if (p.material == MeshMaterial::Terrain) {
                    // Ground textures mixed per vertex (MeshVertex::blend), world-planar coordinates.
                    dc.uv_params = Vec4(1.0f / proctex::metres_per_repeat(MeshMaterial::Grass),
                                        1.0f / proctex::metres_per_repeat(MeshMaterial::Dirt),
                                        1.0f / proctex::metres_per_repeat(MeshMaterial::Gravel),
                                        1.0f / proctex::metres_per_repeat(MeshMaterial::Asphalt));
                    dc.surface2.z = 1.0f;
                }
                gfx::buffer_update(g.draw_cb, &dc, sizeof(dc));
                const_item = v.item;
                const_mat = p.material;
            }
            if (p.material == MeshMaterial::Terrain) {
                bind_scene_texture(0, g.textures[(int)MeshMaterial::Grass]);
                bind_scene_texture(2, g.textures[(int)MeshMaterial::Dirt]);
                bind_scene_texture(3, g.textures[(int)MeshMaterial::Gravel]);
                bind_scene_texture(4, g.textures[(int)MeshMaterial::Asphalt]);
            } else {
                bind_scene_texture(0, g.textures[(int)p.material]);
            }
            if (instanced) gfx::draw_indexed_instanced(p.index_count, p.first_index, 0, it.inst_count, it.inst_first);
            else gfx::draw_indexed(p.index_count, p.first_index, 0);
        }
    }
}

}  // namespace

// ---------------------------------------------------------------------------------------------

void init(Quality q) {
    if (g.ready) return;
    g.quality = q;
    f64 t0 = plat::now_seconds();
    create_pipelines();
    f64 t1 = plat::now_seconds();
    g.frame_cb = gfx::buffer_create(gfx::BufferType::Constant, gfx::Usage::Dynamic, sizeof(FrameConstants), nullptr);
    g.draw_cb = gfx::buffer_create(gfx::BufferType::Constant, gfx::Usage::Dynamic, sizeof(DrawConstants), nullptr);
    g.shadow_cb = gfx::buffer_create(gfx::BufferType::Constant, gfx::Usage::Dynamic, sizeof(Mat4), nullptr);
    g.post_cb = gfx::buffer_create(gfx::BufferType::Constant, gfx::Usage::Dynamic, sizeof(Vec4), nullptr);
    g.upscale_cb = gfx::buffer_create(gfx::BufferType::Constant, gfx::Usage::Dynamic, sizeof(Vec4) * 2, nullptr);
    create_textures();
    LOG_INFO("3D renderer: shaders %.0f ms, textures %.0f ms", (t1 - t0) * 1000.0, (plat::now_seconds() - t1) * 1000.0);
    g.ready = true;
    create_ground();
    apply_quality();
}

void shutdown() {
    if (!g.ready) return;
    for (u32 i = 1; i < g.meshes.count; i++)
        if (g.meshes[i].used) mesh_destroy(Mesh{i});
    for (gfx::Texture& t : g.textures) gfx::texture_destroy(t);
    gfx::texture_destroy(g.shadow_map);
    destroy_targets();
    gfx::Pipeline pipes[] = {g.mesh_pipe, g.alpha_pipe, g.shadow_pipe, g.sky_pipe, g.post_pipe, g.post_ms_pipe,
                             g.mesh_inst_pipe, g.shadow_inst_pipe, g.upscale_pipe};
    for (gfx::Pipeline p : pipes) gfx::pipeline_destroy(p);
    gfx::Buffer bufs[] = {g.frame_cb, g.draw_cb, g.shadow_cb, g.post_cb, g.upscale_cb};
    for (gfx::Buffer b : bufs) gfx::buffer_destroy(b);
    g.~State();
    new (&g) State();
}

void set_quality(Quality q) {
    if (!g.ready) {
        g.quality = q;
        return;
    }
    if (q == g.quality) return;
    g.quality = q;
    apply_quality();
}

Quality quality() { return g.quality; }

void set_dynamic_resolution(f32 target_ms, f32 min_scale) {
    g.dyn_target_ms = Max(target_ms, 0.0f);
    g.dyn_min = Clamp(min_scale, 0.25f, 1.0f);
    if (g.dyn_target_ms > 0.0f) gfx::gpu_timing_enable(true);
    else g.res_scale = 1.0f;
}

f32 resolution_scale() { return g.res_scale; }
i32 msaa_samples() { return g.samples; }

namespace {

void finish_chunk(MeshRec& r, ChunkRec& c, const Array<MeshVertex>& verts, const Array<u32>& indices) {
    c.part_count = r.parts.count - c.first_part;
    c.index_count = indices.count - c.first_index;
    Vec3 bmin(1e30f, 1e30f, 1e30f), bmax(-1e30f, -1e30f, -1e30f);
    for (u32 k = c.first_index; k < indices.count; k++) {
        Vec3 p = verts[indices[k]].pos;
        bmin = vmin(bmin, p);
        bmax = vmax(bmax, p);
    }
    c.center = (bmin + bmax) * 0.5f;
    c.radius = length(bmax - bmin) * 0.5f;
    c.shadow_count = 0;
    for (u32 pi = c.first_part; pi < r.parts.count; pi++) {
        if (see_through(r.parts[pi].material)) c.see_through = true;
        else c.opaque = true;
        if (casts_shadow(r.parts[pi].material)) c.shadow_count = r.parts[pi].first_index + r.parts[pi].index_count - c.first_index;
    }
}

}  // namespace

Mesh mesh_create(const MeshData& data, f32 chunk_size) {
    u32 total_v = 0, total_i = 0;
    for (const MeshPart& p : data.parts) {
        total_v += p.verts.count;
        total_i += p.indices.count;
    }
    if (total_v == 0 || total_i == 0) return Mesh();
    Array<MeshVertex> verts;
    Array<u32> indices;
    verts.reserve(total_v);
    indices.reserve(total_i);
    if (g.meshes.count == 0) g.meshes.push();  // slot 0 is "no mesh"
    u32 slot = 0;
    for (u32 i = 1; i < g.meshes.count; i++)
        if (!g.meshes[i].used) {
            slot = i;
            break;
        }
    if (!slot) {
        g.meshes.push();
        slot = g.meshes.count - 1;
    }
    MeshRec& r = g.meshes[slot];
    r.used = true;
    r.parts.clear();
    r.chunks.clear();
    r.has_see_through = false;
    Array<u32> part_base;  // first vertex of each MeshPart
    for (const MeshPart& p : data.parts) {
        part_base.push(verts.count);
        verts.push_many(p.verts.data, p.verts.count);
    }
    Vec3 bmin(1e30f, 1e30f, 1e30f), bmax(-1e30f, -1e30f, -1e30f);
    for (const MeshVertex& v : verts) {
        bmin = vmin(bmin, v.pos);
        bmax = vmax(bmax, v.pos);
    }
    auto material_of = [](const MeshPart& p) { return p.material < MeshMaterial::Count ? p.material : MeshMaterial::Plain; };
    // Parts that cast shadows first, so that a chunk's casters are one index range.
    Array<u32> order;
    for (u32 pi = 0; pi < data.parts.count; pi++)
        if (casts_shadow(material_of(data.parts[pi]))) order.push(pi);
    for (u32 pi = 0; pi < data.parts.count; pi++)
        if (!casts_shadow(material_of(data.parts[pi]))) order.push(pi);

    if (chunk_size <= 0.0f) {
        ChunkRec& c = r.chunks.push();
        for (u32 pi : order) {
            const MeshPart& p = data.parts[pi];
            if (p.indices.count == 0) continue;
            PartRec& pr = r.parts.push();
            pr.first_index = indices.count;
            pr.index_count = p.indices.count;
            pr.material = material_of(p);
            for (u32 k = 0; k < p.indices.count; k++) indices.push(p.indices[k] + part_base[pi]);
        }
        finish_chunk(r, c, verts, indices);
        c.center = (bmin + bmax) * 0.5f;
        c.radius = length(bmax - bmin) * 0.5f;
    } else {
        // Triangles into square cells (XZ) by their centre; per cell, its triangles part by part.
        HashMap64<u32> cell_of;
        Array<u32> tri_cell;  // per triangle (all parts in order): cell number
        tri_cell.reserve(total_i / 3);
        u32 cells = 0;
        for (u32 pi = 0; pi < data.parts.count; pi++) {
            const MeshPart& p = data.parts[pi];
            for (u32 k = 0; k + 2 < p.indices.count; k += 3) {
                Vec3 c3 = (p.verts[p.indices[k]].pos + p.verts[p.indices[k + 1]].pos + p.verts[p.indices[k + 2]].pos) * (1.0f / 3.0f);
                i32 cx = (i32)floorf(c3.x / chunk_size), cz = (i32)floorf(c3.z / chunk_size);
                u64 key = ((u64)(u32)cx << 32) | (u64)(u32)cz;
                bool is_new = false;
                u32* id = cell_of.insert(key, &is_new);
                if (is_new) *id = cells++;
                tri_cell.push(*id);
            }
        }
        // Counting sort of the triangles by (cell, part).
        u32 np = data.parts.count;
        Array<u32> start;
        start.resize(cells * np + 1);
        for (u32& v : start) v = 0;
        {
            u32 t = 0;
            for (u32 pi = 0; pi < np; pi++)
                for (u32 k = 0; k + 2 < data.parts[pi].indices.count; k += 3) start[tri_cell[t++] * np + pi + 1]++;
        }
        for (u32 i = 1; i < start.count; i++) start[i] += start[i - 1];
        Array<u32> fill;
        fill.copy_from(start);
        indices.resize(start[cells * np] * 3);
        {
            u32 t = 0;
            for (u32 pi = 0; pi < np; pi++) {
                const MeshPart& p = data.parts[pi];
                for (u32 k = 0; k + 2 < p.indices.count; k += 3) {
                    u32 at = fill[tri_cell[t++] * np + pi]++ * 3;
                    indices[at] = p.indices[k] + part_base[pi];
                    indices[at + 1] = p.indices[k + 1] + part_base[pi];
                    indices[at + 2] = p.indices[k + 2] + part_base[pi];
                }
            }
        }
        Array<u32> all;
        all.copy_from(indices);
        indices.clear();
        for (u32 cell = 0; cell < cells; cell++) {
            ChunkRec& c = r.chunks.push();
            c.first_part = r.parts.count;
            c.first_index = indices.count;
            for (u32 pi : order) {
                u32 t0 = start[cell * np + pi], t1 = start[cell * np + pi + 1];
                if (t1 == t0) continue;
                PartRec& pr = r.parts.push();
                pr.first_index = indices.count;
                pr.index_count = (t1 - t0) * 3;
                pr.material = material_of(data.parts[pi]);
                indices.push_many(all.data + t0 * 3, (t1 - t0) * 3);
            }
            finish_chunk(r, r.chunks[r.chunks.count - 1], verts, indices);
        }
    }
    r.ground = r.parts.count > 0;
    for (const PartRec& pr : r.parts) {
        if (see_through(pr.material)) r.has_see_through = true;
        if (pr.material != MeshMaterial::Terrain) r.ground = false;
    }
    r.vb = gfx::buffer_create(gfx::BufferType::Vertex, gfx::Usage::Immutable, verts.bytes(), verts.data);
    r.ib = gfx::buffer_create(gfx::BufferType::Index32, gfx::Usage::Immutable, indices.bytes(), indices.data);
    r.index_count = indices.count;
    r.center = (bmin + bmax) * 0.5f;
    r.radius = length(bmax - bmin) * 0.5f;
    return Mesh{slot};
}

void mesh_destroy(Mesh m) {
    if (!m.id || m.id >= g.meshes.count || !g.meshes[m.id].used) return;
    MeshRec& r = g.meshes[m.id];
    gfx::buffer_destroy(r.vb);
    gfx::buffer_destroy(r.ib);
    r.vb = gfx::Buffer();
    r.ib = gfx::Buffer();
    r.parts.release();
    r.chunks.release();
    r.used = false;
    r.index_count = 0;
}

void begin_frame(const Camera& camera, const Environment& env, Rect viewport) {
    if (!g.ready) init(Quality::Full);
    ensure_targets();
    g.in_frame = true;
    g.cam = camera;
    g.env = env;
    if (viewport.w <= 0 || viewport.h <= 0) viewport = Rect(0, 0, (f32)g.target_w, (f32)g.target_h);
    g.viewport = viewport;
    g.items.clear();
    update_resolution_scale();
    if (g.res_scale < 1.0f) {
        // Drawn into the top-left corner of the targets, then stretched (end_frame).
        g.scene_vp = Rect(0, 0, Max(1.0f, roundf(viewport.w * g.res_scale)), Max(1.0f, roundf(viewport.h * g.res_scale)));
    } else {
        g.scene_vp = viewport;
    }

    Vec3 fwd = normalize(camera.forward);
    if (length_sq(fwd) < 0.5f) fwd = Vec3(0, 0, 1);
    Vec3 up = camera.up;
    if (fabsf(dot(normalize(up), fwd)) > 0.999f) up = fabsf(fwd.y) < 0.9f ? Vec3(0, 1, 0) : Vec3(0, 0, 1);
    g.cam_fwd = fwd;
    g.view = mat4_look_at(camera.position, camera.position + fwd, up);
    f32 aspect = viewport.w / Max(viewport.h, 1.0f);
    g.proj = mat4_perspective_reversed_infinite(camera.fov_y, aspect, Max(camera.near_z, 0.01f));
    g.view_proj = g.proj * g.view;
    build_frustum(g.view_proj, g.frustum);
}

void draw_mesh(Mesh m, const Mat4& model, u32 tint, bool cast_shadow, f32 depth_pull) {
    if (!g.in_frame || !m.id || m.id >= g.meshes.count || !g.meshes[m.id].used) return;
    const MeshRec& r = g.meshes[m.id];
    DrawItem& it = g.items.push();
    it.mesh = m.id;
    it.model = model;
    Mat4 inv;
    mat4_inverse(model, &inv);
    it.normal_mat = mat4_transpose(inv);
    it.tint = color_to_linear(tint);
    it.center = transform_point(model, r.center);
    it.scale = max_scale(model);
    it.radius = r.radius * it.scale;
    it.identity = memcmp(&model, &MAT4_IDENTITY, sizeof(Mat4)) == 0;
    it.transparent = (tint >> 24) < 255;
    it.shadow = cast_shadow && !it.transparent;
    it.depth_pull = Max(depth_pull, 0.0f);
}

Instances instances_create(const Instance* data, u32 count) {
    if (!data || !count) return Instances();
    gfx::Buffer b = gfx::buffer_create(gfx::BufferType::Vertex, gfx::Usage::Immutable, sizeof(Instance) * count, data);
    return Instances{b.id};
}

void instances_destroy(Instances b) {
    if (b.id) gfx::buffer_destroy(gfx::Buffer{b.id});
}

void draw_instanced(Mesh m, Instances b, u32 first, u32 count, Vec3 center, f32 radius, bool cast_shadow, Mesh shadow_far) {
    if (!g.in_frame || !m.id || m.id >= g.meshes.count || !g.meshes[m.id].used || !b.id || !count) return;
    DrawItem& it = g.items.push();
    it.mesh = m.id;
    it.model = Mat4::identity();
    it.normal_mat = Mat4::identity();
    it.tint = Vec4(1, 1, 1, 1);
    it.center = center;
    it.radius = radius;
    it.inst = b.id;
    it.inst_first = first;
    it.inst_count = count;
    it.transparent = false;
    it.shadow = cast_shadow;
    if (shadow_far.id && shadow_far.id < g.meshes.count && g.meshes[shadow_far.id].used) it.shadow_far = shadow_far.id;
}

void end_frame() {
    if (!g.in_frame) return;
    perf::Scope ps(perf::Render);
    g.in_frame = false;
    perf::count(perf::MeshItems, g.items.count);
    gfx::gpu_mark(gfx::GPU_MARK_SCENE);
    const Environment& e = g.env;
    Vec3 sun = normalize(e.sun_dir);
    if (length_sq(sun) < 0.5f) sun = Vec3(0, 1, 0);

    // The ground plane follows the camera in 64 m steps (its texture coordinates come from world XZ).
    if (e.ground_plane && valid(g.ground)) {
        f32 step = 64.0f;
        Vec3 at(floorf(g.cam.position.x / step) * step, e.ground_height, floorf(g.cam.position.z / step) * step);
        DrawItem& it = g.items.push();
        it.mesh = g.ground.id;
        it.model = mat4_translate(at);
        it.normal_mat = Mat4::identity();
        it.tint = Vec4(1, 1, 1, 1);
        it.center = at;
        it.radius = GROUND_RADIUS * 1.5f;
        it.world_uv = 1.0f / proctex::metres_per_repeat(MeshMaterial::Grass);
        it.shadow = false;
        it.transparent = false;
    }

    // ---- Shadow cascades
    Cascade cs[MAX_CASCADES];
    u32 nc = perf::skip('h') ? 0u : g.cascades;
    f32 shadow_end = 0;
    if (nc) {
        f32 splits[MAX_CASCADES + 1];
        if (nc == 3) {
            splits[0] = g.cam.near_z;
            splits[1] = 14.0f;
            splits[2] = 45.0f;
            splits[3] = 150.0f;
        } else {
            splits[0] = g.cam.near_z;
            splits[1] = 70.0f;
        }
        shadow_end = splits[nc];
        f32 tan_y = tanf(g.cam.fov_y * 0.5f);
        f32 tan_x = tan_y * g.viewport.w / Max(g.viewport.h, 1.0f);  // (the aspect of the unscaled view)
        Vec3 up_hint = fabsf(sun.y) > 0.99f ? Vec3(0, 0, 1) : Vec3(0, 1, 0);
        Mat4 light_rot = mat4_look_at(Vec3(0, 0, 0), -sun, up_hint);
        for (u32 c = 0; c < nc; c++) {
            f32 cd, r;
            slice_sphere(splits[c], splits[c + 1], tan_x, tan_y, &cd, &r);
            Vec3 center = g.cam.position + g.cam_fwd * cd;
            Vec3 ls = transform_point(light_rot, center);
            f32 texel = 2.0f * r / (f32)SHADOW_SIZE;
            ls.x = floorf(ls.x / texel) * texel;
            ls.y = floorf(ls.y / texel) * texel;
            f32 zn = -ls.z - r - SHADOW_BACK, zf = -ls.z + r;
            Mat4 ortho = mat4_ortho(ls.x - r, ls.x + r, ls.y - r, ls.y + r, zn, zf);
            cs[c].light_vp = ortho * light_rot;
            cs[c].center_ls = ls;
            cs[c].radius = r;
            cs[c].far_ls = zf;
            cs[c].end_depth = splits[c + 1];
            cs[c].texel = texel;
        }

        gfx::begin_pass(gfx::Texture(), g.shadow_map, nullptr, true, 1.0f);
        gfx::bind_constants(1, g.draw_cb);
        gfx::bind_constants(2, g.shadow_cb);
        for (u32 c = 0; c < nc; c++) {
            gfx::set_viewport((f32)(c * SHADOW_SIZE), 0, (f32)SHADOW_SIZE, (f32)SHADOW_SIZE);
            gfx::buffer_update(g.shadow_cb, &cs[c].light_vp, sizeof(Mat4));
            for (int pass = 0; pass < 2; pass++) {
                gfx::bind_pipeline(pass ? g.shadow_inst_pipe : g.shadow_pipe);
                for (const DrawItem& it : g.items) {
                    if (!it.shadow || (it.inst != 0) != (pass == 1)) continue;
                    if (!caster_in_cascade(light_rot, cs[c], it.center, it.radius)) continue;
                    const MeshRec& m = g.meshes[(c > 0 && it.shadow_far) ? it.shadow_far : it.mesh];
                    bool constants = false;
                    for (const ChunkRec& ch : m.chunks) {
                        if (!ch.shadow_count) continue;
                        Vec3 center;
                        f32 radius;
                        chunk_sphere(it, m, ch, &center, &radius);
                        if (m.chunks.count > 1 && !caster_in_cascade(light_rot, cs[c], center, radius)) continue;
                        if (!constants) {
                            DrawConstants dc;
                            fill_draw_constants(&dc, it, MeshMaterial::Plain);
                            gfx::buffer_update(g.draw_cb, &dc, sizeof(dc));
                            gfx::bind_vertex_buffer(m.vb);
                            gfx::bind_index_buffer(m.ib);
                            if (it.inst) gfx::bind_instance_buffer(gfx::Buffer{it.inst});
                            constants = true;
                        }
                        perf::count(perf::ShadowDraws, 1);
                        if (it.inst) gfx::draw_indexed_instanced(ch.shadow_count, ch.first_index, 0, it.inst_count, it.inst_first);
                        else gfx::draw_indexed(ch.shadow_count, ch.first_index, 0);
                    }
                }
            }
        }
    }

    gfx::gpu_mark(gfx::GPU_MARK_SHADOW);

    // ---- Frame constants
    FrameConstants fc;
    memset(&fc, 0, sizeof(fc));
    fc.view_proj = g.view_proj;
    mat4_inverse(g.view_proj, &fc.inv_view_proj);
    for (u32 c = 0; c < MAX_CASCADES; c++) fc.shadow_vp[c] = c < nc ? cs[c].light_vp : Mat4::identity();
    fc.camera_pos = Vec4(g.cam.position, 1.0f);
    fc.camera_fwd = Vec4(g.cam_fwd, 0.0f);
    fc.sun_dir = Vec4(sun, cosf(0.65f * DEG_TO_RAD));
    fc.sun_color = Vec4(e.sun_color * e.sun_intensity, 0.0f);
    fc.sky_zenith = Vec4(e.sky_zenith * e.sky_intensity, 0.0f);
    fc.sky_horizon = Vec4(e.sky_horizon * e.sky_intensity, 0.0f);
    fc.ambient_sky = Vec4(lerp(e.sky_horizon, e.sky_zenith, 0.6f) * e.ambient_intensity, 0.0f);
    fc.ambient_ground = Vec4(e.ambient_ground * e.ambient_intensity, 0.0f);
    fc.fog = Vec4(e.fog_density, e.exposure, saturate(e.shadow_strength), Max(e.fog_height_falloff, 0.0f));
    fc.cascade_far = Vec4(nc > 0 ? cs[0].end_depth : 0, nc > 1 ? cs[1].end_depth : 0, nc > 2 ? cs[2].end_depth : 0,
                          shadow_end);
    fc.cascade_texel = Vec4(nc > 0 ? cs[0].texel : 0, nc > 1 ? cs[1].texel : 0, nc > 2 ? cs[2].texel : 0, e.time);
    fc.shadow_params = Vec4((f32)nc, 1.0f / (f32)SHADOW_SIZE, nc ? 1.0f / (f32)nc : 1.0f, 0.0f);
    fc.canopy = Vec4(e.canopy_near, Max(e.canopy_far, e.canopy_near + 1.0f), e.canopy_near > 0.0f ? e.canopy_height : 0.0f, 0.0f);
    fc.canopy_color = Vec4(e.canopy_color, e.canopy_color.x + e.canopy_color.y + e.canopy_color.z > 0.0f ? 1.0f : 0.0f);
    fc.water_color = Vec4(e.water_color, e.water_color.x + e.water_color.y + e.water_color.z > 0.0f ? 1.0f : 0.0f);
    gfx::buffer_update(g.frame_cb, &fc, sizeof(fc));

    // ---- Opaque scene, sky, see-through meshes (linear HDR, multisampled)
    Vec3 clear_c = e.sky_horizon * e.sky_intensity;
    f32 clear[4] = {clear_c.x, clear_c.y, clear_c.z, 1.0f};
    gfx::begin_pass(g.hdr, g.depth, clear, true, 0.0f);
    const Rect& sv = g.scene_vp;
    gfx::set_viewport(sv.x, sv.y, sv.w, sv.h);
    gfx::bind_pipeline(g.mesh_pipe);
    gfx::bind_constants(0, g.frame_cb);
    gfx::bind_constants(1, g.draw_cb);
    gfx::bind_texture(1, g.shadow_map, gfx::Filter::Shadow, gfx::Wrap::Clamp);
    for (u32& t : g.bound_tex) t = 0;
    draw_items(false);
    gfx::bind_pipeline(g.mesh_inst_pipe);
    draw_items(false, true);
    gfx::gpu_mark(gfx::GPU_MARK_OPAQUE);

    gfx::bind_pipeline(g.sky_pipe);
    gfx::draw(3, 0);
    gfx::gpu_mark(gfx::GPU_MARK_SKY);

    gfx::bind_pipeline(g.alpha_pipe);
    draw_items(true);
    gfx::gpu_mark(gfx::GPU_MARK_TRANSPARENT);

    // ---- Into the back buffer: exposure, tonemapping, sRGB (at reduced resolution: into the LDR
    // texture first, then stretched)
    bool scaled = g.res_scale < 1.0f;
    if (scaled) {
        ensure_ldr();
        gfx::begin_pass(g.ldr, gfx::Texture(), nullptr, false);
        gfx::set_viewport(sv.x, sv.y, sv.w, sv.h);
    } else {
        gfx::begin_pass(gfx::Texture(), gfx::Texture(), nullptr, false);
        gfx::set_viewport(g.viewport.x, g.viewport.y, g.viewport.w, g.viewport.h);
    }
    gfx::bind_pipeline(g.samples > 1 ? g.post_ms_pipe : g.post_pipe);
    Vec4 pc(e.exposure, 0, 0, 0);
    gfx::buffer_update(g.post_cb, &pc, sizeof(pc));
    gfx::bind_constants(0, g.post_cb);
    gfx::bind_texture(0, g.hdr, gfx::Filter::Nearest, gfx::Wrap::Clamp);
    gfx::draw(3, 0);
    if (scaled) {
        gfx::begin_pass(gfx::Texture(), gfx::Texture(), nullptr, false);
        gfx::set_viewport(g.viewport.x, g.viewport.y, g.viewport.w, g.viewport.h);
        gfx::bind_pipeline(g.upscale_pipe);
        f32 tw = (f32)g.target_w, th = (f32)g.target_h;
        Vec4 uc[2] = {Vec4(sv.w / g.viewport.w / tw, sv.h / g.viewport.h / th, g.viewport.x, g.viewport.y),
                      Vec4((sv.w - 0.5f) / tw, (sv.h - 0.5f) / th, 0, 0)};
        gfx::buffer_update(g.upscale_cb, uc, sizeof(uc));
        gfx::bind_constants(0, g.upscale_cb);
        gfx::bind_texture(0, g.ldr, gfx::Filter::Linear, gfx::Wrap::Clamp);
        gfx::draw(3, 0);
    }
    gfx::gpu_mark(gfx::GPU_MARK_POST);
    gfx::bind_texture(0, gfx::Texture());
    gfx::set_viewport(0, 0, (f32)g.target_w, (f32)g.target_h);
    g.items.clear();
}

const Mat4& view_matrix() { return g.view; }
const Mat4& view_proj() { return g.view_proj; }

bool world_to_screen(Vec3 p, Vec2* out) {
    Vec4 c = g.view_proj * Vec4(p, 1.0f);
    if (c.w <= 1e-4f) return false;
    f32 x = c.x / c.w, y = c.y / c.w;
    *out = Vec2(g.viewport.x + (x * 0.5f + 0.5f) * g.viewport.w, g.viewport.y + (0.5f - y * 0.5f) * g.viewport.h);
    return true;
}

gfx::Texture material_texture(MeshMaterial m) {
    if (m >= MeshMaterial::Count) return gfx::Texture();
    return g.textures[(int)m];
}

}  // namespace render3d
