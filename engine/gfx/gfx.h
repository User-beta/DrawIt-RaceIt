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

enum class Format : u8 { R8, RGBA8, RGBA8_SRGB, RGBA16F, R32F, Depth32F };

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
};

enum class Blend : u8 { Opaque, Alpha, Premultiplied, Additive };
enum class Cull : u8 { None, Back, Front };
enum class Depth : u8 { None, Test, TestWrite, TestGreater, TestGreaterWrite };
enum class Filter : u8 { Linear, Nearest, Anisotropic };
enum class Wrap : u8 { Clamp, Repeat };

struct PipelineDesc {
    const char* shader = nullptr;  // file name in data/shaders without extension
    VertexAttr attrs[10];
    u32 attr_count = 0;
    u32 stride = 0;
    Blend blend = Blend::Opaque;
    Cull cull = Cull::Back;
    Depth depth = Depth::None;
    bool scissor = false;
    bool wireframe = false;
    i32 samples = 1;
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
// Starts drawing into the back buffer (color == 0) or into textures.
void begin_pass(Texture color, Texture depth, const f32* clear_rgba, bool clear_depth, f32 depth_value = 1.0f);
void set_viewport(f32 x, f32 y, f32 w, f32 h);
void set_scissor(i32 x, i32 y, i32 w, i32 h);
void bind_pipeline(Pipeline p);
void bind_vertex_buffer(Buffer b, u32 offset_bytes = 0);
void bind_index_buffer(Buffer b, u32 offset_bytes = 0);
void bind_constants(u32 slot, Buffer b);  // visible to vertex and pixel shaders
void bind_texture(u32 slot, Texture t, Filter filter = Filter::Linear, Wrap wrap = Wrap::Clamp);
void draw(u32 vertex_count, u32 first_vertex);
void draw_indexed(u32 index_count, u32 first_index, i32 base_vertex);
void resolve(Texture msaa_source, Texture target);

Stats stats();  // counters of the previous frame
// Copies the back buffer into RGBA8 pixels (for tests and screenshots).
bool read_backbuffer(Array<u8>* rgba, i32* width, i32* height);
// Re-compiles shaders whose files changed (development builds).
void reload_changed_shaders();
Str adapter_name();

}  // namespace gfx
