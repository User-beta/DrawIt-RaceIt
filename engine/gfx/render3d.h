// 3D renderer: lit, textured meshes with one sun, cascaded shadow maps, a procedural sky, distance
// fog, an endless-looking grass plane, MSAA and sRGB-correct output. Engine level: it knows meshes
// (mesh_data.h) and materials, nothing about tracks or cars.
//
// A frame:
//   render3d::begin_frame(camera, environment);
//   render3d::draw_mesh(mesh, model_matrix);   // any number; recorded, drawn in end_frame
//   render3d::end_frame();                     // shadows -> opaque -> sky -> transparent -> back buffer
//   ...then draw the 2D interface with draw2d as usual (it lands on top).
//
// Depth is reversed (near = 1, far = 0) with an infinite far plane. Colours are lit in linear space
// with some headroom, then tonemapped and sRGB-encoded when the frame is copied to the back buffer.
// Vertex colours and textures are treated as sRGB.
#pragma once

#include "gfx.h"
#include "mesh_data.h"

namespace render3d {

// Graphics presets (the same order as Settings::graphics: 0 full, 1 low, 2 lowest).
//   Full    3 shadow cascades (2048, up to 150 m), MSAA 4x
//   Low     1 shadow cascade  (2048, up to ~70 m), MSAA 2x
//   Lowest  no shadows, no MSAA
// MSAA falls back to what the device supports (also under WARP). The scene is drawn into a packed HDR
// target (11-11-10 bit floats). The game scales its own detail (terrain, trees) with the preset too.
enum class Quality : u8 { Full, Low, Lowest };

struct Mesh {
    u32 id = 0;
};
inline bool valid(Mesh m) { return m.id != 0; }

// One copy of an instanced mesh (trees, posts): the mesh is scaled (x and z by width, y by height),
// turned about +Y by yaw (radians, the same sense as a model matrix rotation about +Y) and moved to pos.
// color (sRGB RGBA8) multiplies the colours of the vertices whose MeshVertex::blend red byte is 255.
struct Instance {
    Vec3 pos;
    f32 yaw = 0;
    f32 width = 1, height = 1;
    u32 color = 0xFFFFFFFFu;
    u32 pad = 0;
};
static_assert(sizeof(Instance) == 32, "Instance layout is shared with the shaders");

// A GPU buffer of instances (immutable).
struct Instances {
    u32 id = 0;
};
inline bool valid(Instances b) { return b.id != 0; }

struct Camera {
    Vec3 position = Vec3(0, 2, -8);
    Vec3 forward = Vec3(0, 0, 1);  // look direction (normalised by the renderer)
    Vec3 up = Vec3(0, 1, 0);
    f32 fov_y = 60.0f * DEG_TO_RAD;  // vertical field of view
    f32 near_z = 0.1f;               // metres; there is no far plane
};

// Light, sky and fog. Colours are linear RGB; "intensity" values scale them.
struct Environment {
    Vec3 sun_dir = Vec3(-0.52f, 0.62f, -0.59f);   // towards the sun (normalised by the renderer)
    Vec3 sun_color = Vec3(1.00f, 0.93f, 0.82f);
    f32 sun_intensity = 2.7f;
    Vec3 sky_zenith = Vec3(0.16f, 0.34f, 0.72f);
    Vec3 sky_horizon = Vec3(0.62f, 0.74f, 0.88f);
    f32 sky_intensity = 1.6f;                     // brightness of the visible sky
    Vec3 ambient_ground = Vec3(0.30f, 0.29f, 0.22f);  // light bounced up from the ground
    f32 ambient_intensity = 0.55f;                // hemispheric ambient (sky above, ground below)
    f32 fog_density = 0.0015f;                    // per metre; distant things fade into the sky colour
    f32 fog_height_falloff = 0.0f;                // 1/m: thinner fog higher up (0 = the same everywhere)
    f32 exposure = 0.95f;
    f32 shadow_strength = 0.85f;                  // 0 = no visible shadows, 1 = only ambient in shadow
    bool ground_plane = true;                     // the endless grass plane
    f32 ground_height = 0.0f;                     // put it a little below track/terrain meshes
    f32 time = 0.0f;                              // seconds, for moving water
    // Far woods: terrain vertices in woods (MeshVertex::u) rise into a canopy of this height between
    // canopy_near and canopy_far metres from the camera (where the instanced trees end). 0 = off.
    f32 canopy_near = 0.0f, canopy_far = 0.0f, canopy_height = 20.0f;
    // The far woods' average colour and the colour of deep water (linear; 0 = the shader's own).
    Vec3 canopy_color = Vec3(0, 0, 0);
    Vec3 water_color = Vec3(0, 0, 0);
};

void init(Quality q);
void shutdown();
void set_quality(Quality q);  // recreates shadow maps and render targets as needed
Quality quality();
i32 msaa_samples();  // samples in use (1 = none)

// Dynamic resolution: when the GPU needs more than target_ms per frame (timestamp queries), the 3D view
// is drawn with fewer pixels (down to min_scale per axis) and stretched to its place; it goes back up
// when there is time to spare. target_ms <= 0: always the full resolution (default).
void set_dynamic_resolution(f32 target_ms, f32 min_scale = 0.5f);
f32 resolution_scale();  // of the current frame (1 = full)

// Uploads every part of the mesh (one GPU vertex and index buffer per mesh). chunk_size > 0 (metres):
// the triangles are grouped into square cells of the XZ plane, each culled on its own against the view
// and the shadow cascades (large meshes such as a whole track).
Mesh mesh_create(const MeshData& data, f32 chunk_size = 0.0f);
void mesh_destroy(Mesh m);

// viewport: pixels in the back buffer; empty = the whole back buffer.
void begin_frame(const Camera& camera, const Environment& env, Rect viewport = Rect());
// tint multiplies the vertex colours (sRGB RGBA8, byte 0 = red). Alpha below 255 draws the mesh
// see-through after the opaque scene (ghost cars); see-through meshes cast no shadows.
// depth_pull > 0: every vertex is drawn this many metres per metre of distance (plus 3 cm) closer to the
// camera, so meshes draped on the terrain (roads, paths) stay on top of its coarser far patches.
void draw_mesh(Mesh m, const Mat4& model, u32 tint = 0xFFFFFFFFu, bool cast_shadow = true, f32 depth_pull = 0.0f);

Instances instances_create(const Instance* data, u32 count);
void instances_destroy(Instances b);
// Draws instances first .. first + count - 1 of b with mesh m (opaque only). center / radius: a world
// bounding sphere of all of them (frustum and shadow culling). shadow_far (optional): a simpler mesh
// for the shadow cascades after the first (their texels are too big for the details).
void draw_instanced(Mesh m, Instances b, u32 first, u32 count, Vec3 center, f32 radius, bool cast_shadow = true,
                    Mesh shadow_far = Mesh());
void end_frame();

// Matrices of the current frame (valid after begin_frame).
const Mat4& view_matrix();
const Mat4& view_proj();
// Projects a world point to back buffer pixels; false if it is behind the camera.
bool world_to_screen(Vec3 p, Vec2* out);

// The procedural texture used for a material (for 2D previews).
gfx::Texture material_texture(MeshMaterial m);

}  // namespace render3d
