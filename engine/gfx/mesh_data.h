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
    u32 blend = 0;  // Terrain only: RGBA8 texture weights (r dirt, g gravel, b asphalt, a water); the
                    // rest is grass. Instanced meshes (render3d::draw_instanced): r = 255 where the
                    // instance colour applies (foliage), 0 where it does not (trunks). Others leave it 0.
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
    CarSuit /* race suit fabric, seats, belts */,
    Terrain /* ground: grass, dirt, gravel and asphalt textures mixed by MeshVertex::blend, tinted by the
               vertex colour, world-planar texture coordinates; u = share of woods (their canopy rises
               beyond Environment::canopy_near), v = share of needle trees in them */,
    Foliage /* leaves (trees, bushes, hedges), tinted by the vertex colour */,
    Facade /* building wall with one window per repeat (u: one bay, v: one floor, v = 0 at the floor's
              top); glass is shiny, the wall is not */,
    Cladding /* corrugated metal panels, ribs along v (industrial buildings, pit garages) */,
    Roof /* roof tiles in rows along u */,
    Railbed /* ballast with sleepers across it: u 0..1 across the bed (3.2 m), sleepers along v */,
    Concrete /* cast concrete with faint stains (walls, stands, bridges) */,
    Lamp /* glowing light fitting, vertex colour only (tunnel lights) */,
    Count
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
