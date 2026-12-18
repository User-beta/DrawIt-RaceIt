// Small rendering API. The platform implements it on top of the native GPU API
// (Direct3D 11 on Windows; Metal and OpenGL ES later).
#pragma once

#include "../base/array.h"
#include "../base/str.h"

namespace gfx {

struct Buffer { u32 id = 0; };
struct Texture { u32 id = 0; };
struct Pipeline { u32 id = 0; };

inline bool valid(Buffer b) { return b.id != 0; }
inline bool valid(Texture t) { return t.id != 0; }
inline bool valid(Pipeline p) { return p.id != 0; }

enum class BufferType : u8 { Vertex, Index16, Index32, Constant };
enum class Usage : u8 { Immutable, Dynamic };

// RG11B10F: packed unsigned floats without alpha (HDR colour at half the size of RGBA16F).
enum class Format : u8 { R8, RGBA8, RGBA8_SRGB, RGBA16F, R32F, Depth32F, RG11B10F };

struct TextureDesc {
    i32 width = 1, height = 1;
    Format format = Format::RGBA8;
    bool render_target = false;
    bool mipmaps = false;
    i32 samples = 1;
};

enum class VertexFormat : u8 { Float1, Float2, Float3, Float4, UByte4Norm };

struct VertexAttr {
    const char* semantic = "TEXCOORD";
    u8 semantic_index = 0;
    VertexFormat format = VertexFormat::Float2;
    u16 offset = 0;
    u8 slot = 0;  // 0 = per vertex (bind_vertex_buffer), 1 = per instance (bind_instance_buffer)
};

enum class Blend : u8 { Opaque, Alpha, Premultiplied, Additive };
enum class Cull : u8 { None, Back, Front };
enum class Depth : u8 { None, Test, TestWrite, TestGreater, TestGreaterWrite };
// Shadow: a comparison sampler for depth textures (SampleCmp, "lit when reference <= stored depth"),
// with bilinear filtering of the comparison results.
enum class Filter : u8 { Linear, Nearest, Anisotropic, Shadow };
enum class Wrap : u8 { Clamp, Repeat };

struct PipelineDesc {
    const char* shader = nullptr;  // file name in data/shaders without extension
    const char* vs_entry = "vs_main";  // vertex shader function (the pixel shader is always ps_main)
    VertexAttr attrs[12];
    u32 attr_count = 0;
    u32 stride = 0;
    u32 instance_stride = 0;  // bytes per instance of the slot 1 attributes (instanced pipelines)
    Blend blend = Blend::Opaque;
    Cull cull = Cull::Back;
    Depth depth = Depth::None;
    bool scissor = false;
    bool wireframe = false;
    i32 samples = 1;
    // Depth bias in the rasterizer (shadow maps): constant (in the depth format's units) and
    // scaled by the triangle's depth slope.
    i32 depth_bias = 0;
    f32 slope_depth_bias = 0.0f;
    // false: geometry outside the near/far range is clamped instead of clipped ("pancaking" casters
    // that lie between the sun and a shadow cascade).
    bool depth_clip = true;
};

struct Stats {
    u32 draw_calls = 0;
    u32 triangles = 0;
};

// ---- Resources
Buffer buffer_create(BufferType type, Usage usage, usize size, const void* initial_data);
void buffer_update(Buffer b, const void* data, usize size);  // Dynamic buffers only
void buffer_destroy(Buffer b);
usize buffer_size(Buffer b);

Texture texture_create(const TextureDesc& desc, const void* pixels);
void texture_update(Texture t, i32 x, i32 y, i32 w, i32 h, const void* pixels, i32 row_bytes);
void texture_destroy(Texture t);
void texture_size(Texture t, i32* w, i32* h);

Pipeline pipeline_create(const PipelineDesc& desc);
void pipeline_destroy(Pipeline p);

// ---- Frame
void backbuffer_size(i32* w, i32* h);
// Starts drawing into the back buffer (color == 0) or into textures. color == 0 with a depth texture
// is a depth-only pass (shadow maps): no colour target is bound.
void begin_pass(Texture color, Texture depth, const f32* clear_rgba, bool clear_depth, f32 depth_value = 1.0f);
void set_viewport(f32 x, f32 y, f32 w, f32 h);
void set_scissor(i32 x, i32 y, i32 w, i32 h);
void bind_pipeline(Pipeline p);
void bind_vertex_buffer(Buffer b, u32 offset_bytes = 0);
// Per-instance data (slot 1) for an instanced pipeline: a Vertex buffer of instance_stride records.
void bind_instance_buffer(Buffer b, u32 offset_bytes = 0);
void bind_index_buffer(Buffer b, u32 offset_bytes = 0);
void bind_constants(u32 slot, Buffer b);  // visible to vertex and pixel shaders
void bind_texture(u32 slot, Texture t, Filter filter = Filter::Linear, Wrap wrap = Wrap::Clamp);
void draw(u32 vertex_count, u32 first_vertex);
void draw_indexed(u32 index_count, u32 first_index, i32 base_vertex);
void draw_indexed_instanced(u32 index_count, u32 first_index, i32 base_vertex, u32 instance_count, u32 first_instance);
void resolve(Texture msaa_source, Texture target);
// Highest multisample count <= wanted (1, 2, 4 or 8) that render targets of both formats support.
i32 msaa_supported(Format color, Format depth, i32 wanted);

Stats stats();  // counters of the previous frame

// ---- GPU timing (timestamp queries). The platform writes mark 0 when a frame starts and
// GPU_MARK_END when it is presented; render3d writes the marks in between. Results arrive a few
// frames late; gpu_times reads the latest finished frame: ms[i] = milliseconds from the previous
// written mark to mark i (0 when mark i was not written). Off until enabled (costs a little).
// The span up to GPU_MARK_SCENE holds the clear of the back buffer, where the GPU waits for the swap
// chain to give the buffer back (with VSync most of a frame): it is waiting, not work.
enum GpuMark : u32 {
    GPU_MARK_START = 0,
    GPU_MARK_SCENE,        // start of the 3D scene (render3d::end_frame)
    GPU_MARK_SHADOW,       // end of the shadow maps
    GPU_MARK_OPAQUE,       // end of the opaque scene
    GPU_MARK_SKY,
    GPU_MARK_TRANSPARENT,
    GPU_MARK_POST,         // end of tonemapping into the back buffer
    GPU_MARK_END,          // end of the frame (2D interface included)
    GPU_MARK_COUNT
};
void gpu_timing_enable(bool on);
void gpu_mark(GpuMark m);
bool gpu_times(f64 ms[GPU_MARK_COUNT]);
// Copies the back buffer into RGBA8 pixels (for tests and screenshots).
bool read_backbuffer(Array<u8>* rgba, i32* width, i32* height);
// Re-compiles shaders whose files changed (development builds).
void reload_changed_shaders();
Str adapter_name();

}  // namespace gfx
