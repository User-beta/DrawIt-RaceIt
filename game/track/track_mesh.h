// Track meshes (CPU side): road ribbon, painted lines, start / finish band, kerbs, grass and gravel
// strips beside the road and the barriers, all from the TrackWorld layout so what you see is what the
// physics feels. The renderer (engine/gfx/render3d.*) uploads the parts; a big ground plane under
// everything is the renderer's job.
//
// Elevation: everything follows the road height of each point (TrackWorld::height); the run-off strips
// slope from the kerb to TrackSide::edge_h and barriers stand on them. Bridge decks, tunnels and the
// other structures are added by track_structures_mesh (track_structures.h); in tunnels the road and
// run-off get little ambient light (vertex alpha).
// Heights (no z-fighting): grass -0.03, gravel -0.02, road 0 (the later road at a crossing +0.004),
// lines +0.01, start / finish band +0.012, kerbs rise to TRACK_KERB_H. Grass and gravel use world-
// planar texture coordinates (x / 8 m, z / 8 m) so overlapping pieces look identical. Road, line
// and kerb coordinates are u across, v along the road, both in metres divided by the texture size
// (road 10 m, kerb 1.2 m across / 2 m along). Barriers: u along the run / 2 m, v = height / 1 m.
// Kerb stripes (1 m) and the chequered band use vertex colors (red / white, black / white).
#pragma once

#include "../../engine/gfx/mesh_data.h"
#include "track_world.h"

// Replaces out's parts with: Asphalt or Dirt (road), Line, Kerb, Grass, Gravel (circuits only when
// any), Barrier, then the structures' parts (Plain, Terrain, Lamp, ...).
void track_mesh_build(const TrackWorld& w, MeshData* out);
