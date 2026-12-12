// CPU-side mesh data shared by the mesh builders (track, terrain, cars) and the 3D renderer
// (engine/gfx/render3d.*). Builders fill these arrays; the renderer uploads them to the GPU.
#pragma once

#include "../base/array.h"
#include "../math/math.h"

// One vertex of a lit, textured 3D mesh. 40 bytes.
struct MeshVertex {
    Vec3 pos;       // world (or model) space, metres, +Y up
    Vec3 normal;    // unit length
    f32 u = 0, v = 0;  // texture coordinates; textures repeat, so u/v may grow along the track
    u32 color = 0xFFFFFFFF;  // RGBA8 (byte 0 = red) tint, multiplied with the texture; alpha = ambient
                             // occlusion (255 = open, lower = less ambient light and reflection)
    f32 pad = 0;
};
static_assert(sizeof(MeshVertex) == 40, "MeshVertex layout is shared with the shaders");

// Which surface texture a mesh part uses. The renderer owns one procedural texture per material.
enum class MeshMaterial : u8 {
    Asphalt, Kerb, Grass, Gravel, Dirt, Barrier, Line /* painted white lines and the start/finish band */,
    CarBody /* car paint: metallic flakes under a clear coat */, CarDark /* satin black plastic */,
    CarGlass /* tinted, see-through, reflective */, Plain /* untextured, vertex color only */,
    CarCarbon /* woven carbon fibre under a clear coat */, CarMetal /* brushed / painted metal, rims */,
    CarChrome /* polished metal, mirrors, visors */, CarRubber /* tyres: see proctex.h for the layout */,
    CarLight /* glowing lens (head, tail and rain lights) */, CarDecal /* race number digits */,
    CarSuit /* race suit fabric, seats, belts */, Count
};

struct MeshPart {
    MeshMaterial material = MeshMaterial::Plain;
    Array<MeshVertex> verts;
    Array<u32> indices;  // triangle list, counter-clockwise front faces seen from outside / above
};

struct MeshData {
    Array<MeshPart> parts;
    MeshPart* part(MeshMaterial m) {  // finds or adds the part for a material
        for (u32 i = 0; i < parts.count; i++)
            if (parts[i].material == m) return &parts[i];
        MeshPart* p = &parts.push();
        p->material = m;
        return p;
    }
};
