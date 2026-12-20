// Terrain meshes (CPU side): square patches of a quadtree over the main terrain area, and a far ring
// beyond it out to the horizon. Every vertex sits on terrain_height() (terrain.h), so the meshes show
// exactly the ground the physics drives on (between vertices the mesh is linear).
//
// Quadtree: the root square covers the main area (TrackTerrain::area_min/max, enlarged to a power of
// two times the leaf size). A patch at level l has size root / 2^l and TERRAIN_PATCH_CELLS cells per
// side (leaves: 4 m cells). Each patch carries skirts (its edges pulled down) so that neighbours of
// different detail never show a crack. The terrain view (game/track/terrain_view.*) picks the levels
// by distance to the camera and builds patches as they are needed.
//
// Material: MeshMaterial::Terrain. Vertex colour = land-use tint (alpha = 255), MeshVertex::blend =
// texture weights (dirt, gravel, asphalt, water); land use is filtered over a few metres so the classes
// blend smoothly; steep slopes turn to rock.
#pragma once

#include "../../engine/gfx/mesh_data.h"
#include "track_world.h"

constexpr i32 TERRAIN_PATCH_CELLS = 32;
constexpr f32 TERRAIN_LEAF_SIZE = 128.0f;  // 4 m cells

struct TerrainLayout {
    Vec2 origin;          // south-west corner of the root square (track space)
    f32 root_size = 0;
    i32 levels = 1;       // level levels - 1 = leaves
    f32 far_radius = 0;   // the far ring reaches this far from the root square's centre
};

void terrain_layout(const TrackTerrain& t, TerrainLayout* out);
// Square of a patch in track space.
void terrain_patch_rect(const TerrainLayout& L, i32 level, i32 x, i32 y, Vec2* mn, Vec2* mx);
// Replaces out's parts with one Terrain part.
void terrain_patch_build(const TrackWorld& w, const TerrainLayout& L, i32 level, i32 x, i32 y, MeshData* out);
// Vertex colour and texture weights the terrain meshes use at q (normal.y = ny), so that other meshes
// lying on the ground (the lids beside an underpass's trench) match it.
void terrain_vertex_look(const TrackTerrain& t, Vec2 q, f32 ny, u32* color, u32* blend);
// Tint of plain grass under the circuit's landscape (the track's verges use it to match the land).
u32 terrain_grass_color(const TrackTerrain& t);
// The track's verges as terrain (MeshMaterial::Terrain colour and texture weights): the landscape file's
// grass, or the sand, paved or gravel verge it asks for. False: plain grass (terrain_grass_color).
bool terrain_verge_look(const TrackTerrain& t, u32* color, u32* blend);
// The ring from the root square to far_radius (coarse, growing cells), one Terrain part.
void terrain_far_build(const TrackWorld& w, const TerrainLayout& L, MeshData* out);
