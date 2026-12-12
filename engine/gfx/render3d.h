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
//   Full    3 shadow cascades (2048), MSAA 4x
//   Low     1 shadow cascade  (2048, up to ~70 m), MSAA 2x
//   Lowest  no shadows, no MSAA
// MSAA falls back to what the device supports (also under WARP).
enum class Quality : u8 { Full, Low, Lowest };

struct Mesh {
    u32 id = 0;
};
inline bool valid(Mesh m) { return m.id != 0; }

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
    f32 exposure = 0.95f;
    f32 shadow_strength = 0.85f;                  // 0 = no visible shadows, 1 = only ambient in shadow
    bool ground_plane = true;                     // the endless grass plane
    f32 ground_height = 0.0f;                     // put it a little below track/terrain meshes
};

void init(Quality q);
void shutdown();
void set_quality(Quality q);  // recreates shadow maps and render targets as needed
Quality quality();
i32 msaa_samples();  // samples in use (1 = none)

// Uploads every part of the mesh (one GPU vertex and index buffer per mesh).
Mesh mesh_create(const MeshData& data);
void mesh_destroy(Mesh m);

// viewport: pixels in the back buffer; empty = the whole back buffer.
void begin_frame(const Camera& camera, const Environment& env, Rect viewport = Rect());
// tint multiplies the vertex colours (sRGB RGBA8, byte 0 = red). Alpha below 255 draws the mesh
// see-through after the opaque scene (ghost cars); see-through meshes cast no shadows.
void draw_mesh(Mesh m, const Mat4& model, u32 tint = 0xFFFFFFFFu, bool cast_shadow = true);
void end_frame();

// Matrices of the current frame (valid after begin_frame).
const Mat4& view_matrix();
const Mat4& view_proj();
// Projects a world point to back buffer pixels; false if it is behind the camera.
bool world_to_screen(Vec3 p, Vec2* out);

// The procedural texture used for a material (for 2D previews).
gfx::Texture material_texture(MeshMaterial m);

}  // namespace render3d
