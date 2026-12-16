#include "render3d.h"

#include "../base/log.h"
#include "proctex.h"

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
};

bool see_through(MeshMaterial m) { return LOOKS[(int)m].opacity < 1.0f; }

struct PartRec {
    u32 first_index = 0, index_count = 0;
    MeshMaterial material = MeshMaterial::Plain;
};

struct MeshRec {
    bool used = false;
    gfx::Buffer vb, ib;
    u32 index_count = 0;
    Array<PartRec> parts;
    bool has_see_through = false;  // some part is drawn in the transparent pass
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
    f32 world_uv = 0;  // > 0: texture coordinates from world XZ times this
    f32 depth_pull = 0;
    u32 inst = 0;      // gfx buffer of instances (instanced draws), else 0
    u32 inst_first = 0, inst_count = 0;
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
    gfx::Buffer frame_cb, draw_cb, shadow_cb, post_cb;
    gfx::Texture textures[(int)MeshMaterial::Count];
    gfx::Texture shadow_map;
    gfx::Texture hdr, depth;
    i32 target_w = 0, target_h = 0, target_samples = 0;

    Array<MeshRec> meshes;
    Mesh ground;

    // Current frame
    bool in_frame = false;
    Camera cam;
    Environment env;
    Rect viewport;
    Mat4 view, proj, view_proj;
    Vec3 cam_fwd;
    Plane frustum[5];
    Array<DrawItem> items;
};

State g;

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
}

void create_textures() {
    proctex::Image img;
    for (int i = 0; i < (int)MeshMaterial::Count; i++) {
        MeshMaterial m = (MeshMaterial)i;
        proctex::generate(m, proctex::default_size(m), &img);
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
    g.hdr = gfx::Texture();
    g.depth = gfx::Texture();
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
    td.format = gfx::Format::RGBA16F;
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

void apply_quality() {
    i32 want = g.quality == Quality::Full ? 4 : g.quality == Quality::Low ? 2 : 1;
    g.samples = gfx::msaa_supported(gfx::Format::RGBA16F, gfx::Format::Depth32F, want);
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

// Opaque pass: opaque items without their see-through parts. Transparent pass: see-through items
// (all parts) and the see-through parts (glass) of opaque items. instanced: only the instanced items
// (opaque pass, with the instanced pipeline bound), else only the others.
void draw_items(bool transparent, bool instanced = false) {
    for (const DrawItem& it : g.items) {
        if ((it.inst != 0) != instanced) continue;
        MeshRec& m = g.meshes[it.mesh];
        if (it.transparent != transparent && !(transparent && m.has_see_through)) continue;
        if (!sphere_visible(g.frustum, 5, it.center, it.radius)) continue;
        gfx::bind_vertex_buffer(m.vb);
        gfx::bind_index_buffer(m.ib);
        if (instanced) gfx::bind_instance_buffer(gfx::Buffer{it.inst});
        for (const PartRec& p : m.parts) {
            bool part_transparent = it.transparent || see_through(p.material);
            if (part_transparent != transparent) continue;
            DrawConstants dc;
            fill_draw_constants(&dc, it, p.material);
            if (p.material == MeshMaterial::Terrain) {
                // Ground textures mixed per vertex (MeshVertex::blend), world-planar coordinates.
                dc.uv_params = Vec4(1.0f / proctex::metres_per_repeat(MeshMaterial::Grass),
                                    1.0f / proctex::metres_per_repeat(MeshMaterial::Dirt),
                                    1.0f / proctex::metres_per_repeat(MeshMaterial::Gravel),
                                    1.0f / proctex::metres_per_repeat(MeshMaterial::Asphalt));
                dc.surface2.z = 1.0f;
                gfx::bind_texture(0, g.textures[(int)MeshMaterial::Grass], gfx::Filter::Anisotropic, gfx::Wrap::Repeat);
                gfx::bind_texture(2, g.textures[(int)MeshMaterial::Dirt], gfx::Filter::Anisotropic, gfx::Wrap::Repeat);
                gfx::bind_texture(3, g.textures[(int)MeshMaterial::Gravel], gfx::Filter::Anisotropic, gfx::Wrap::Repeat);
                gfx::bind_texture(4, g.textures[(int)MeshMaterial::Asphalt], gfx::Filter::Anisotropic, gfx::Wrap::Repeat);
            } else {
                gfx::bind_texture(0, g.textures[(int)p.material], gfx::Filter::Anisotropic, gfx::Wrap::Repeat);
            }
            gfx::buffer_update(g.draw_cb, &dc, sizeof(dc));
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
    create_pipelines();
    g.frame_cb = gfx::buffer_create(gfx::BufferType::Constant, gfx::Usage::Dynamic, sizeof(FrameConstants), nullptr);
    g.draw_cb = gfx::buffer_create(gfx::BufferType::Constant, gfx::Usage::Dynamic, sizeof(DrawConstants), nullptr);
    g.shadow_cb = gfx::buffer_create(gfx::BufferType::Constant, gfx::Usage::Dynamic, sizeof(Mat4), nullptr);
    g.post_cb = gfx::buffer_create(gfx::BufferType::Constant, gfx::Usage::Dynamic, sizeof(Vec4), nullptr);
    create_textures();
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
                             g.mesh_inst_pipe, g.shadow_inst_pipe};
    for (gfx::Pipeline p : pipes) gfx::pipeline_destroy(p);
    gfx::Buffer bufs[] = {g.frame_cb, g.draw_cb, g.shadow_cb, g.post_cb};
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
i32 msaa_samples() { return g.samples; }

Mesh mesh_create(const MeshData& data) {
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
    r.has_see_through = false;
    Vec3 bmin(1e30f, 1e30f, 1e30f), bmax(-1e30f, -1e30f, -1e30f);
    for (const MeshPart& p : data.parts) {
        if (p.indices.count == 0) continue;
        u32 base = verts.count;
        verts.push_many(p.verts.data, p.verts.count);
        PartRec& pr = r.parts.push();
        pr.first_index = indices.count;
        pr.index_count = p.indices.count;
        pr.material = p.material < MeshMaterial::Count ? p.material : MeshMaterial::Plain;
        if (see_through(pr.material)) r.has_see_through = true;
        for (u32 k = 0; k < p.indices.count; k++) indices.push(p.indices[k] + base);
        for (const MeshVertex& v : p.verts) {
            bmin = vmin(bmin, v.pos);
            bmax = vmax(bmax, v.pos);
        }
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
    it.radius = r.radius * max_scale(model);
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

void draw_instanced(Mesh m, Instances b, u32 first, u32 count, Vec3 center, f32 radius, bool cast_shadow) {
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
}

void end_frame() {
    if (!g.in_frame) return;
    g.in_frame = false;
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
    u32 nc = g.cascades;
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
        f32 tan_x = tan_y * g.viewport.w / Max(g.viewport.h, 1.0f);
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
                    Vec3 p = transform_point(light_rot, it.center);
                    if (fabsf(p.x - cs[c].center_ls.x) > cs[c].radius + it.radius) continue;
                    if (fabsf(p.y - cs[c].center_ls.y) > cs[c].radius + it.radius) continue;
                    if (-p.z - it.radius > cs[c].far_ls) continue;
                    MeshRec& m = g.meshes[it.mesh];
                    DrawConstants dc;
                    fill_draw_constants(&dc, it, MeshMaterial::Plain);
                    gfx::buffer_update(g.draw_cb, &dc, sizeof(dc));
                    gfx::bind_vertex_buffer(m.vb);
                    gfx::bind_index_buffer(m.ib);
                    if (it.inst) {
                        gfx::bind_instance_buffer(gfx::Buffer{it.inst});
                        gfx::draw_indexed_instanced(m.index_count, 0, 0, it.inst_count, it.inst_first);
                    } else {
                        gfx::draw_indexed(m.index_count, 0, 0);
                    }
                }
            }
        }
    }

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
    gfx::buffer_update(g.frame_cb, &fc, sizeof(fc));

    // ---- Opaque scene, sky, see-through meshes (linear HDR, multisampled)
    Vec3 clear_c = e.sky_horizon * e.sky_intensity;
    f32 clear[4] = {clear_c.x, clear_c.y, clear_c.z, 1.0f};
    gfx::begin_pass(g.hdr, g.depth, clear, true, 0.0f);
    gfx::set_viewport(g.viewport.x, g.viewport.y, g.viewport.w, g.viewport.h);
    gfx::bind_pipeline(g.mesh_pipe);
    gfx::bind_constants(0, g.frame_cb);
    gfx::bind_constants(1, g.draw_cb);
    gfx::bind_texture(1, g.shadow_map, gfx::Filter::Shadow, gfx::Wrap::Clamp);
    draw_items(false);
    gfx::bind_pipeline(g.mesh_inst_pipe);
    draw_items(false, true);

    gfx::bind_pipeline(g.sky_pipe);
    gfx::draw(3, 0);

    gfx::bind_pipeline(g.alpha_pipe);
    draw_items(true);

    // ---- Into the back buffer: exposure, tonemapping, sRGB
    gfx::begin_pass(gfx::Texture(), gfx::Texture(), nullptr, false);
    gfx::set_viewport(g.viewport.x, g.viewport.y, g.viewport.w, g.viewport.h);
    gfx::bind_pipeline(g.samples > 1 ? g.post_ms_pipe : g.post_pipe);
    Vec4 pc(e.exposure, 0, 0, 0);
    gfx::buffer_update(g.post_cb, &pc, sizeof(pc));
    gfx::bind_constants(0, g.post_cb);
    gfx::bind_texture(0, g.hdr, gfx::Filter::Nearest, gfx::Wrap::Clamp);
    gfx::draw(3, 0);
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
