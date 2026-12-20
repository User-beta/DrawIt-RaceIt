// Terrain heights, the track's carve and the land-use raster. See terrain.h.
#include "terrain.h"

#include "track_world.h"

namespace {

// ---------------------------------------------------------------------------------------------
// Noise

inline u32 hash3(u32 x, u32 y, u32 seed) {
    u32 h = x * 0x8da6b343u ^ y * 0xd8163841u ^ seed * 0xcb1ab31fu;
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    h *= 0x297a2d39u;
    h ^= h >> 15;
    return h;
}

inline f32 lattice(i32 x, i32 y, u32 seed) { return (f32)(hash3((u32)x, (u32)y, seed) >> 8) * (1.0f / 16777216.0f); }

inline f32 fade(f32 t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); }

// Catmull-Rom weights for t in 0..1 (samples at -1, 0, 1, 2).
inline void cr_weights(f32 t, f32 w[4]) {
    f32 t2 = t * t, t3 = t2 * t;
    w[0] = -0.5f * t3 + t2 - 0.5f * t;
    w[1] = 1.5f * t3 - 2.5f * t2 + 1.0f;
    w[2] = -1.5f * t3 + 2.0f * t2 + 0.5f * t;
    w[3] = 0.5f * t3 - 0.5f * t2;
}

// ---------------------------------------------------------------------------------------------
// Base terrain

constexpr f32 REAL_FADE_M = 900.0f;   // the real grid fades into generated land over this
constexpr f32 WIDE_BLEND_M = 600.0f;  // the 30 m grid hands over to the wide grid over this
constexpr f32 FULL_EXTRA = 6.0f;      // carve weight 1 this far past the run-off strip
constexpr f32 BLEND_MIN = 16.0f, BLEND_MAX = 100.0f, BLEND_PER_M = 2.2f;

void remove_canopy(TrackTerrain* t, const CircuitDetail& d);  // below, with the rasteriser

f32 grid_at(const TrackTerrain& t, i32 x, i32 y) {
    x = Clamp(x, 0, t.cols - 1);
    y = Clamp(y, 0, t.rows - 1);
    return t.grid_h[(u32)(y * t.cols + x)];
}

// Smooth (Catmull-Rom) height of the real grid at a detail-frame point, clamped at the edges.
f32 grid_bicubic(const TrackTerrain& t, Vec2 p) {
    f32 fx = Clamp((p.x - t.grid_origin.x) / t.grid_step, 0.0f, (f32)(t.cols - 1));
    f32 fy = Clamp((p.y - t.grid_origin.y) / t.grid_step, 0.0f, (f32)(t.rows - 1));
    i32 x0 = (i32)floorf(fx), y0 = (i32)floorf(fy);
    f32 wx[4], wy[4];
    cr_weights(fx - (f32)x0, wx);
    cr_weights(fy - (f32)y0, wy);
    f32 h = 0;
    for (i32 j = 0; j < 4; j++) {
        f32 row = 0;
        for (i32 i = 0; i < 4; i++) row += wx[i] * grid_at(t, x0 - 1 + i, y0 - 1 + j);
        h += wy[j] * row;
    }
    return h;
}

// The same filter on the wide surroundings' coarse grid.
f32 wide_bicubic(const TrackTerrain& t, Vec2 p) {
    f32 fx = Clamp((p.x - t.wide_origin.x) / t.wide_step, 0.0f, (f32)(t.wide_cols - 1));
    f32 fy = Clamp((p.y - t.wide_origin.y) / t.wide_step, 0.0f, (f32)(t.wide_rows - 1));
    i32 x0 = (i32)floorf(fx), y0 = (i32)floorf(fy);
    f32 wx[4], wy[4];
    cr_weights(fx - (f32)x0, wx);
    cr_weights(fy - (f32)y0, wy);
    f32 h = 0;
    for (i32 j = 0; j < 4; j++) {
        i32 yy = Clamp(y0 - 1 + j, 0, t.wide_rows - 1);
        f32 row = 0;
        for (i32 i = 0; i < 4; i++) row += wx[i] * t.wide_h[(u32)(yy * t.wide_cols + Clamp(x0 - 1 + i, 0, t.wide_cols - 1))];
        h += wy[j] * row;
    }
    return h;
}

// How far p (detail frame) lies outside the rectangle mn..mx (negative: inside, by the nearest edge).
f32 outside_rect(Vec2 p, Vec2 mn, Vec2 mx) {
    f32 ox = Max(mn.x - p.x, p.x - mx.x), oy = Max(mn.y - p.y, p.y - mx.y);
    return Max(ox, oy);
}

// Ridges: 1 at the crest lines of the noise, falling off both ways.
f32 ridged(u32 seed, Vec2 p, u32 oct) {
    f32 sum = 0, amp = 0.5f, norm = 0;
    for (u32 o = 0; o < oct; o++) {
        f32 n = 1.0f - fabsf(terrain_noise(seed + o * 101u, p) * 2.0f - 1.0f);
        sum += n * n * amp;
        norm += amp;
        p = Vec2(p.x * 2.03f + p.y * 0.21f, -p.x * 0.21f + p.y * 2.03f);
        amp *= 0.5f;
    }
    return sum / norm;
}

// The background ring: nothing inside far_from, hills rising to far_amp at far_to, mountains beyond.
f32 far_ring(const TrackTerrain& t, Vec2 q) {
    if (t.far_amp <= 0.0f) return 0.0f;
    f32 r = length(q - t.center);
    if (r <= t.far_from) return 0.0f;
    f32 u = smoothstep(t.far_from, t.far_to, r);
    f32 hills = terrain_fbm(t.seed ^ 0x51f0u, q * (1.0f / 1500.0f), 4);
    f32 ridge = ridged(t.seed ^ 0x7a3u, q * (1.0f / 2600.0f), 4);
    f32 m = 0.30f + 0.70f * (0.6f * ridge + 0.4f * hills);
    f32 grow = 1.0f + 0.8f * smoothstep(t.far_to, t.far_to * 2.2f, r);
    return t.far_amp * u * m * grow;
}

f32 hills(const TrackTerrain& t, Vec2 q) {
    if (t.hill_amp <= 0.0f) return 0.0f;
    f32 n = terrain_fbm(t.seed, q * (1.0f / t.hill_scale), 4);
    return t.hill_amp * (n - 0.5f) * 2.0f;
}

// ---------------------------------------------------------------------------------------------
// Carve samples

inline bool carve_sample(const TrackTerrain& t, i32 ix, i32 iy, f32* h, f32* w) {
    if (ix < 0 || iy < 0) return false;
    i32 tx = ix / TERRAIN_CARVE_TILE, ty = iy / TERRAIN_CARVE_TILE;
    if (tx >= t.tiles_w || ty >= t.tiles_h) return false;
    i32 ti = t.tile_index[(u32)(ty * t.tiles_w + tx)];
    if (ti < 0) return false;
    u32 k = (u32)ti * (u32)(TERRAIN_CARVE_TILE * TERRAIN_CARVE_TILE) +
            (u32)((iy - ty * TERRAIN_CARVE_TILE) * TERRAIN_CARVE_TILE + (ix - tx * TERRAIN_CARVE_TILE));
    *h = t.carve[k * 2];
    *w = t.carve[k * 2 + 1];
    return *w > 0.0f;
}

// Bilinear carve at q: sum of c * w * (h - base) and sum of c * w.
void carve_at(const TrackTerrain& t, Vec2 q, f32 base, f32* delta, f32* weight) {
    *delta = 0;
    *weight = 0;
    if (!t.tile_index.count) return;
    f32 fx = (q.x - t.carve_origin.x) / TERRAIN_CARVE_CELL, fy = (q.y - t.carve_origin.y) / TERRAIN_CARVE_CELL;
    if (!(fx > -1.0f && fy > -1.0f && fx < (f32)(t.tiles_w * TERRAIN_CARVE_TILE) && fy < (f32)(t.tiles_h * TERRAIN_CARVE_TILE)))
        return;
    i32 ix = (i32)floorf(fx), iy = (i32)floorf(fy);
    f32 ax = fx - (f32)ix, ay = fy - (f32)iy;
    const f32 c[4] = {(1 - ax) * (1 - ay), ax * (1 - ay), (1 - ax) * ay, ax * ay};
    const i32 ox[4] = {0, 1, 0, 1}, oy[4] = {0, 0, 1, 1};
    for (int k = 0; k < 4; k++) {
        f32 h, w;
        if (!carve_sample(t, ix + ox[k], iy + oy[k], &h, &w)) continue;
        *delta += c[k] * w * (h - base);
        *weight += c[k] * w;
    }
}

// What untagged land is at q under the landscape preset: slope = rise per metre there, track_dist =
// metres to the track (woods keep away from it). leaf (optional): the woods' leaf type.
TerrainLand preset_land(const TrackTerrain& t, Vec2 q, f32 slope, f32 track_dist, u8* leaf) {
    f32 n1 = terrain_fbm(t.seed ^ 0x3e11u, q * (1.0f / 750.0f), 3);
    f32 n2 = terrain_fbm(t.seed ^ 0x77a5u, q * (1.0f / 240.0f), 2);
    if (leaf) *leaf = 0;
    switch (t.landscape) {
        case TerrainLandscape::ForestHills:
            // The Eifel: spruce and fir on the hills and steep valley sides, beech and oak among them,
            // meadows and fields on the gentler ground around the villages.
            if (track_dist > 30.0f && (slope > 0.20f || n1 > 0.47f || (track_dist > 2500.0f && n1 > 0.38f))) {
                if (leaf) *leaf = n2 < 0.56f ? 1 : 3;
                return TerrainLand::Forest;
            }
            return n2 > 0.63f ? TerrainLand::Farmland : TerrainLand::Meadow;
        case TerrainLandscape::Mediterranean:
            if (track_dist > 300.0f && n1 > 0.66f) {
                if (leaf) *leaf = 1;
                return TerrainLand::Forest;
            }
            if (slope > 0.30f || n1 > 0.56f) return TerrainLand::Scrub;
            return n2 > 0.62f ? TerrainLand::Farmland : TerrainLand::Grass;
        case TerrainLandscape::Desert: return n2 > 0.76f ? TerrainLand::Scrub : TerrainLand::Sand;
        case TerrainLandscape::Urban:
            // Town: houses and gardens, works and yards in blocks, parks and verges between.
            if (n1 > 0.62f) return TerrainLand::Industrial;
            if (n2 < 0.30f) return TerrainLand::Grass;
            return TerrainLand::Residential;
        case TerrainLandscape::Tropical:
            if (track_dist > 250.0f && n1 > 0.56f) {
                if (leaf) *leaf = 2;
                return TerrainLand::Forest;
            }
            return n2 > 0.5f ? TerrainLand::Meadow : TerrainLand::Grass;
        case TerrainLandscape::Temperate:
        default:
            if (track_dist > 300.0f && (n1 > 0.64f || slope > 0.35f)) {
                if (leaf) *leaf = n2 < 0.35f ? 3 : 2;
                return TerrainLand::Forest;
            }
            if (track_dist > 150.0f && n2 > 0.58f) return TerrainLand::Farmland;
            return n2 < 0.36f ? TerrainLand::Meadow : TerrainLand::Grass;
    }
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// Public queries

f32 terrain_noise(u32 seed, Vec2 p) {
    f32 fx = floorf(p.x), fy = floorf(p.y);
    i32 x = (i32)fx, y = (i32)fy;
    f32 tx = fade(p.x - fx), ty = fade(p.y - fy);
    f32 a = lattice(x, y, seed), b = lattice(x + 1, y, seed);
    f32 c = lattice(x, y + 1, seed), d = lattice(x + 1, y + 1, seed);
    return lerpf(lerpf(a, b, tx), lerpf(c, d, tx), ty);
}

f32 terrain_fbm(u32 seed, Vec2 p, u32 octaves) {
    f32 sum = 0, amp = 0.5f, norm = 0;
    for (u32 o = 0; o < octaves; o++) {
        sum += terrain_noise(seed + o * 7919u, p) * amp;
        norm += amp;
        // Rotate between octaves so the lattices do not line up.
        p = Vec2(p.x * 1.6f - p.y * 1.2f, p.x * 1.2f + p.y * 1.6f) + Vec2(17.3f, -9.1f);
        amp *= 0.5f;
    }
    return norm > 0.0f ? sum / norm : 0.5f;
}

f32 terrain_base_height(const TrackTerrain& t, Vec2 q) {
    switch (t.mode) {
        case TerrainMode::Flat: return far_ring(t, q);
        case TerrainMode::Hills: return hills(t, q) + far_ring(t, q);
        case TerrainMode::Real: {
            if (!t.grid_h.count) return far_ring(t, q);
            Vec2 p = circuit_track_to_detail(q, t.pivot, t.scale);
            f32 h;
            f32 outside;
            if (t.wide_h.count) {
                // The 30 m grid near the track, the wide grid beyond: they meet over the last 600 m of the
                // 30 m grid's area.
                f32 in = -outside_rect(p, t.data_min, t.data_max);
                f32 k = smoothstep(0.0f, WIDE_BLEND_M, in);
                f32 hw = k < 1.0f ? wide_bicubic(t, p) : 0.0f;
                h = k > 0.0f ? lerpf(hw, grid_bicubic(t, p), k) : hw;
                outside = outside_rect(p, t.wide_min, t.wide_max);
            } else {
                h = grid_bicubic(t, p);
                outside = outside_rect(p, t.data_min, t.data_max);
            }
            // Sea stays flat: hills and mountains only grow on land.
            f32 land = t.has_sea ? smoothstep(t.sea_h + 0.5f, t.sea_h + 25.0f, h) : 1.0f;
            if (outside > 0.0f) h += smoothstep(0.0f, REAL_FADE_M, outside) * land * hills(t, q);
            return h + land * far_ring(t, q);
        }
    }
    return 0.0f;
}

f32 terrain_height(const TrackTerrain& t, Vec2 q) {
    f32 b = terrain_base_height(t, q);
    f32 d, w;
    carve_at(t, q, b, &d, &w);
    return b + d;
}

f32 terrain_carve_weight(const TrackTerrain& t, Vec2 q) {
    f32 d, w;
    carve_at(t, q, 0.0f, &d, &w);
    return w;
}

Vec3 terrain_normal(const TrackTerrain& t, Vec2 q, f32 step) {
    f32 hx0 = terrain_height(t, q - Vec2(step, 0)), hx1 = terrain_height(t, q + Vec2(step, 0));
    f32 hy0 = terrain_height(t, q - Vec2(0, step)), hy1 = terrain_height(t, q + Vec2(0, step));
    // Track (x, y) is world (x, -z): dh/dz = -dh/dy.
    f32 dx = (hx1 - hx0) / (2.0f * step), dz = -(hy1 - hy0) / (2.0f * step);
    return normalize(Vec3(-dx, 1.0f, -dz));
}

TerrainLand terrain_land(const TrackTerrain& t, Vec2 q) {
    if (t.land.count) {
        Vec2 p = t.mode == TerrainMode::Real ? circuit_track_to_detail(q, t.pivot, t.scale) : q;
        i32 x = (i32)floorf((p.x - t.land_origin.x) / t.land_cell), y = (i32)floorf((p.y - t.land_origin.y) / t.land_cell);
        if (x >= 0 && y >= 0 && x < t.land_w && y < t.land_h) {
            u8 v = t.land[(u32)(y * t.land_w + x)];
            if (v < (u8)TerrainLand::Count) return (TerrainLand)v;
        }
        if (t.coarse_land.count) {
            x = (i32)floorf((p.x - t.coarse_origin.x) / t.coarse_cell);
            y = (i32)floorf((p.y - t.coarse_origin.y) / t.coarse_cell);
            if (x >= 0 && y >= 0 && x < t.coarse_w && y < t.coarse_h) return (TerrainLand)t.coarse_land[(u32)(y * t.coarse_w + x)];
        }
        if (t.has_sea && terrain_base_height(t, q) <= t.sea_h + 0.6f) return TerrainLand::Water;
        if (t.mode == TerrainMode::Real) return preset_land(t, q, 0.0f, 1e9f, nullptr);
    }
    // Generated land: grass with fields and woods.
    f32 n = terrain_fbm(t.seed ^ 0xf00du, q * (1.0f / 420.0f), 3);
    if (n > 0.64f) return TerrainLand::Forest;
    f32 m = terrain_fbm(t.seed ^ 0xfa12u, q * (1.0f / 160.0f), 2);
    if (n < 0.42f && m > 0.56f) return TerrainLand::Farmland;
    if (m < 0.33f) return TerrainLand::Meadow;
    return TerrainLand::Grass;
}

u8 terrain_leaf(const TrackTerrain& t, Vec2 q) {
    if (t.mode != TerrainMode::Real) return 0;
    Vec2 p = circuit_track_to_detail(q, t.pivot, t.scale);
    i32 x = (i32)floorf((p.x - t.coarse_origin.x) / t.coarse_cell), y = (i32)floorf((p.y - t.coarse_origin.y) / t.coarse_cell);
    if (t.coarse_leaf.count && x >= 0 && y >= 0 && x < t.coarse_w && y < t.coarse_h) return t.coarse_leaf[(u32)(y * t.coarse_w + x)];
    u8 leaf = 0;
    preset_land(t, q, 0.0f, 1e9f, &leaf);
    return leaf;
}

TerrainLandscape terrain_landscape_for(const CircuitDetail* d) {
    if (!d) return TerrainLandscape::Temperate;
    Str id = d->id.str();
    if (str_eq(id, "nordschleife") || str_eq(id, "nurburg_gp") || str_eq(id, "francorchamps")) return TerrainLandscape::ForestHills;
    f64 lat = d->lat, lon = d->lon, al = fabs(lat);
    if ((lat > 20 && lat < 34 && lon > 34 && lon < 60) || (lat > 34 && lat < 38 && lon > -118 && lon < -112)) return TerrainLandscape::Desert;
    if (al < 27) return TerrainLandscape::Tropical;
    if (lat > 35 && lat < 44.2 && lon > -10 && lon < 30) return TerrainLandscape::Mediterranean;
    if (lat < -30 && lat > -40) return TerrainLandscape::Mediterranean;  // Melbourne's dry summers
    if (lat > 46 && lat < 48 && lon > 13 && lon < 16) return TerrainLandscape::ForestHills;  // Styria
    return TerrainLandscape::Temperate;
}

void terrain_apply_landscape(TrackTerrain* t, const Landscape& l) {
    switch (l.untagged) {
        case LandscapeUntagged::Forest: t->landscape = TerrainLandscape::ForestHills; break;
        case LandscapeUntagged::Meadow: t->landscape = TerrainLandscape::Temperate; break;
        case LandscapeUntagged::Grass: t->landscape = TerrainLandscape::Tropical; break;  // grass, meadows, a few woods
        case LandscapeUntagged::Scrub: t->landscape = TerrainLandscape::Mediterranean; break;
        case LandscapeUntagged::Sand: t->landscape = TerrainLandscape::Desert; break;
        case LandscapeUntagged::Urban: t->landscape = TerrainLandscape::Urban; break;
        default: break;
    }
    if (l.species.count) {
        f32 needle = 0, trees = 0;
        for (const LandscapeSpecies& s : l.species) {
            bool n = s.kind == TreeSpecies::Spruce || s.kind == TreeSpecies::Fir || s.kind == TreeSpecies::Pine ||
                     s.kind == TreeSpecies::Cypress;
            bool tree = s.kind != TreeSpecies::Scrub && s.kind != TreeSpecies::Cactus;
            if (n) needle += s.share;
            if (tree) trees += s.share;
        }
        if (trees > 0.0f) t->needle_share = needle / trees;
    }
    t->verge = l.verge;
    terrain_set_ground_colors(t, l);
}

// ---------------------------------------------------------------------------------------------
// Building

void terrain_setup_base(TrackTerrain* t, TerrainMode mode, u32 seed, Vec2 bmin, Vec2 bmax, const TrackLand* land) {
    *t = TrackTerrain();
    t->mode = mode;
    t->seed = seed * 2654435761u + 0x1234567u;
    Vec2 c = (bmin + bmax) * 0.5f;
    f32 rad = length(bmax - bmin) * 0.5f;
    const CircuitDetail* d = land ? land->detail : nullptr;
    if (mode == TerrainMode::Real && d && d->has_grid) {
        t->pivot = land->pivot;
        t->scale = land->scale;
        t->grid_origin = d->grid_origin;
        t->grid_step = d->grid_step;
        t->cols = d->cols;
        t->rows = d->rows;
        t->grid_h.copy_from(d->grid_h);
        remove_canopy(t, *d);
        t->landscape = terrain_landscape_for(d);
        if (d->landscape.valid) terrain_apply_landscape(t, d->landscape);
        if (d->has_wide && d->wide_h.count) {
            t->wide_origin = d->wide_grid_origin;
            t->wide_step = d->wide_grid_step;
            t->wide_cols = d->wide_cols;
            t->wide_rows = d->wide_rows;
            t->wide_h.copy_from(d->wide_h);
            t->wide_min = d->wide_grid_origin;
            t->wide_max = d->wide_grid_origin + Vec2((f32)(d->wide_cols - 1), (f32)(d->wide_rows - 1)) * d->wide_grid_step;
        }
        t->data_min = d->grid_origin;
        t->data_max = d->grid_origin + Vec2((f32)(d->cols - 1), (f32)(d->rows - 1)) * d->grid_step;
        f32 sum = 0;
        u32 n = 0;
        for (i32 x = 0; x < d->cols; x++) {
            sum += grid_at(*t, x, 0) + grid_at(*t, x, d->rows - 1);
            n += 2;
        }
        for (i32 y = 0; y < d->rows; y++) {
            sum += grid_at(*t, 0, y) + grid_at(*t, d->cols - 1, y);
            n += 2;
        }
        t->edge_h = n ? sum / (f32)n : 0.0f;
        t->relief = d->grid_max - d->grid_min;
        // Sea: the lowest heights are at sea level (heights are relative to the start line; an inland
        // sea such as the Caspian has its own level, sea_level_m).
        f32 sea_rel = d->sea_level_m - d->start_line_m;
        t->sea_h = sea_rel;
        t->has_sea = d->grid_min - sea_rel < 3.0f;
        if (t->has_sea) t->sea_h = Max(sea_rel, d->grid_min);
        t->hill_amp = Clamp(t->relief * 0.15f, 3.0f, 60.0f);
        t->hill_scale = 900.0f;
        t->far_amp = Clamp(t->relief * 1.2f, 40.0f, 700.0f);
        Vec2 a = circuit_detail_to_track(t->wide_h.count ? t->wide_min : t->data_min, t->pivot, t->scale);
        Vec2 b = circuit_detail_to_track(t->wide_h.count ? t->wide_max : t->data_max, t->pivot, t->scale);
        t->area_min = Vec2(Min(Min(a.x, b.x), bmin.x - 600.0f), Min(Min(a.y, b.y), bmin.y - 600.0f));
        t->area_max = Vec2(Max(Max(a.x, b.x), bmax.x + 600.0f), Max(Max(a.y, b.y), bmax.y + 600.0f));
        c = (t->area_min + t->area_max) * 0.5f;
        t->center = c;
        t->far_from = length(t->area_max - t->area_min) * 0.5f + 300.0f;
        t->far_to = t->far_from + 4500.0f;
        return;
    }
    if (mode == TerrainMode::Real) t->mode = mode = TerrainMode::Hills;  // no grid: generated land
    t->hill_amp = mode == TerrainMode::Hills ? 10.0f : 0.0f;
    t->hill_scale = 700.0f;
    t->far_amp = mode == TerrainMode::Hills ? 170.0f : 110.0f;
    t->area_min = bmin - Vec2(1200.0f, 1200.0f);
    t->area_max = bmax + Vec2(1200.0f, 1200.0f);
    t->center = c;
    t->far_from = rad + 900.0f;
    t->far_to = t->far_from + 3500.0f;
}

namespace {

// ---- Land use raster (real circuits)

TerrainLand landuse_class(Str t) {
    struct M {
        const char* t;
        TerrainLand c;
    };
    static const M map[] = {
        {"grass", TerrainLand::Grass},          {"greenery", TerrainLand::Grass},      {"grassland", TerrainLand::Grass},
        {"village_green", TerrainLand::Grass},  {"flowerbed", TerrainLand::Meadow},    {"meadow", TerrainLand::Meadow},
        {"meadow;grass", TerrainLand::Meadow},  {"park", TerrainLand::Meadow},         {"garden", TerrainLand::Meadow},
        {"recreation_ground", TerrainLand::Meadow}, {"golf_course", TerrainLand::Meadow}, {"cemetery", TerrainLand::Meadow},
        {"pitch", TerrainLand::Meadow},         {"playground", TerrainLand::Meadow},   {"allotments", TerrainLand::Farmland},
        {"orchard", TerrainLand::Meadow},       {"vineyard", TerrainLand::Farmland},   {"plant_nursery", TerrainLand::Farmland},
        {"greenfield", TerrainLand::Meadow},    {"farmland", TerrainLand::Farmland},   {"farmyard", TerrainLand::Residential},
        {"residential", TerrainLand::Residential}, {"static_caravan", TerrainLand::Residential},
        {"religious", TerrainLand::Residential}, {"school", TerrainLand::Residential}, {"education", TerrainLand::Residential},
        {"university", TerrainLand::Residential}, {"industrial", TerrainLand::Industrial}, {"commercial", TerrainLand::Industrial},
        {"retail", TerrainLand::Industrial},    {"works", TerrainLand::Industrial},
        {"railway", TerrainLand::Industrial},   {"construction", TerrainLand::Industrial}, {"brownfield", TerrainLand::Industrial},
        {"quarry", TerrainLand::Rock},          {"bare_rock", TerrainLand::Rock},      {"paved", TerrainLand::Paved},
        {"parking", TerrainLand::Paved},        {"square", TerrainLand::Paved},        {"marina", TerrainLand::Paved},
        {"stadium", TerrainLand::Paved},        {"sand", TerrainLand::Sand},           {"beach", TerrainLand::Sand},
        {"shingle", TerrainLand::Gravel},       {"scrub", TerrainLand::Scrub},         {"heath", TerrainLand::Scrub},
        {"shrubbery", TerrainLand::Scrub},      {"wetland", TerrainLand::Scrub},       {"sports_centre", TerrainLand::Meadow},
        {"track", TerrainLand::Meadow},
    };
    for (const M& m : map)
        if (str_eq(t, m.t)) return m.c;
    return TerrainLand::Count;  // not painted
}

struct Raster {
    Vec2 origin;
    f32 cell = 6;
    i32 w = 0, h = 0;
    Array<u8>* cells = nullptr;
};

// Even-odd scanline fill of a polygon (outer ring plus holes) at cell centres.
void fill_polygon(Raster& r, const CircuitDetail& d, const DetailShape& s, u8 value) {
    if (!s.area || s.count < 3) return;
    Vec2 mn = d.pts[s.first], mx = mn;
    for (u32 i = 0; i < s.count; i++) {
        Vec2 p = d.pts[s.first + i];
        mn = Vec2(Min(mn.x, p.x), Min(mn.y, p.y));
        mx = Vec2(Max(mx.x, p.x), Max(mx.y, p.y));
    }
    i32 y0 = Max(0, (i32)floorf((mn.y - r.origin.y) / r.cell)), y1 = Min(r.h - 1, (i32)ceilf((mx.y - r.origin.y) / r.cell));
    if (y0 > y1) return;
    Array<f32> xs;
    struct RingRef {
        u32 first, count;
    };
    RingRef rings[64];
    u32 nr = 0;
    rings[nr++] = {s.first, s.count};
    for (u32 k = 0; k < s.hole_count && nr < 64; k++) {
        const DetailRing& hr = d.rings[s.hole_first + k];
        rings[nr++] = {hr.first, hr.count};
    }
    for (i32 y = y0; y <= y1; y++) {
        f32 cy = r.origin.y + ((f32)y + 0.5f) * r.cell;
        xs.clear();
        for (u32 k = 0; k < nr; k++) {
            for (u32 i = 0; i < rings[k].count; i++) {
                Vec2 a = d.pts[rings[k].first + i];
                Vec2 b = d.pts[rings[k].first + (i + 1) % rings[k].count];
                if ((a.y <= cy) == (b.y <= cy)) continue;
                xs.push(a.x + (cy - a.y) / (b.y - a.y) * (b.x - a.x));
            }
        }
        // Insertion sort: rows cross few edges.
        for (u32 i = 1; i < xs.count; i++) {
            f32 v = xs[i];
            u32 j = i;
            while (j > 0 && xs[j - 1] > v) {
                xs[j] = xs[j - 1];
                j--;
            }
            xs[j] = v;
        }
        for (u32 i = 0; i + 1 < xs.count; i += 2) {
            i32 x0 = Max(0, (i32)ceilf((xs[i] - r.origin.x) / r.cell - 0.5f));
            i32 x1 = Min(r.w - 1, (i32)floorf((xs[i + 1] - r.origin.x) / r.cell - 0.5f));
            for (i32 x = x0; x <= x1; x++) (*r.cells)[(u32)(y * r.w + x)] = value;
        }
    }
}

// Cells within half_w of a polyline.
void fill_line(Raster& r, const CircuitDetail& d, const DetailShape& s, f32 half_w, u8 value) {
    for (u32 i = 0; i + 1 < s.count; i++) {
        Vec2 a = d.pts[s.first + i], b = d.pts[s.first + i + 1];
        Vec2 mn(Min(a.x, b.x) - half_w, Min(a.y, b.y) - half_w), mx(Max(a.x, b.x) + half_w, Max(a.y, b.y) + half_w);
        i32 x0 = Max(0, (i32)floorf((mn.x - r.origin.x) / r.cell)), x1 = Min(r.w - 1, (i32)floorf((mx.x - r.origin.x) / r.cell));
        i32 y0 = Max(0, (i32)floorf((mn.y - r.origin.y) / r.cell)), y1 = Min(r.h - 1, (i32)floorf((mx.y - r.origin.y) / r.cell));
        Vec2 ab = b - a;
        f32 l2 = Max(dot(ab, ab), 1e-6f);
        f32 lim = square(half_w + r.cell * 0.35f);
        for (i32 y = y0; y <= y1; y++)
            for (i32 x = x0; x <= x1; x++) {
                Vec2 c = r.origin + Vec2(((f32)x + 0.5f) * r.cell, ((f32)y + 0.5f) * r.cell);
                f32 tt = Clamp(dot(c - a, ab) / l2, 0.0f, 1.0f);
                if (length_sq(c - (a + ab * tt)) <= lim) (*r.cells)[(u32)(y * r.w + x)] = value;
            }
    }
}

f32 road_width(Str t, f32 tagged) {
    if (tagged > 0.0f) return Min(tagged, 30.0f);
    struct W {
        const char* t;
        f32 w;
    };
    static const W map[] = {
        {"motorway", 14}, {"motorway_link", 7}, {"trunk", 12}, {"trunk_link", 7}, {"primary", 10}, {"primary_link", 6},
        {"secondary", 8}, {"secondary_link", 6}, {"tertiary", 7}, {"tertiary_link", 5}, {"unclassified", 6},
        {"residential", 6}, {"living_street", 5}, {"service", 4}, {"pedestrian", 5}, {"raceway", 10}, {"track", 3},
    };
    for (const W& m : map)
        if (str_eq(t, m.t)) return m.w;
    return 0.0f;  // footways, paths, steps, cycleways: too thin to paint
}

f32 polygon_area(const CircuitDetail& d, const DetailShape& s) {
    f32 a = 0;
    for (u32 i = 0; i < s.count; i++) {
        Vec2 p = d.pts[s.first + i], q = d.pts[s.first + (i + 1) % s.count];
        a += cross(p, q);
    }
    return fabsf(a) * 0.5f;
}

void build_land_raster(TrackTerrain* t, const CircuitDetail& d) {
    Vec2 mn = d.area_min, mx = d.area_max;
    if (!(mx.x > mn.x && mx.y > mn.y)) return;
    f32 cell = Max(6.0f, Max(mx.x - mn.x, mx.y - mn.y) / 2048.0f);
    Raster r;
    r.origin = mn;
    r.cell = cell;
    r.w = (i32)ceilf((mx.x - mn.x) / cell);
    r.h = (i32)ceilf((mx.y - mn.y) / cell);
    t->land.resize((u32)(r.w * r.h));
    for (u8& v : t->land) v = (u8)TerrainLand::Count;  // untagged: the coarse raster decides
    r.cells = &t->land;
    t->land_origin = mn;
    t->land_cell = cell;
    t->land_w = r.w;
    t->land_h = r.h;

    // Built-up areas without a land-use polygon read as residential: building density over ~25 m.
    {
        Array<u8> built;
        built.resize(t->land.count);
        for (u8& v : built) v = 0;
        Raster br = r;
        br.cells = &built;
        for (const DetailShape& s : d.shapes)
            if (s.layer == DetailLayer::Building || s.layer == DetailLayer::Grandstand) fill_polygon(br, d, s, 1);
        // Summed-area table, then cells with more than 18% built within +-4 cells.
        Array<u32> sat;
        sat.resize((u32)((r.w + 1) * (r.h + 1)));
        for (u32& v : sat) v = 0;
        for (i32 y = 0; y < r.h; y++)
            for (i32 x = 0; x < r.w; x++)
                sat[(u32)((y + 1) * (r.w + 1) + x + 1)] = built[(u32)(y * r.w + x)] + sat[(u32)(y * (r.w + 1) + x + 1)] +
                                                          sat[(u32)((y + 1) * (r.w + 1) + x)] - sat[(u32)(y * (r.w + 1) + x)];
        const i32 k = 4;
        for (i32 y = 0; y < r.h; y++)
            for (i32 x = 0; x < r.w; x++) {
                i32 xa = Max(0, x - k), xb = Min(r.w, x + k + 1), ya = Max(0, y - k), yb = Min(r.h, y + k + 1);
                u32 sum = sat[(u32)(yb * (r.w + 1) + xb)] - sat[(u32)(ya * (r.w + 1) + xb)] - sat[(u32)(yb * (r.w + 1) + xa)] +
                          sat[(u32)(ya * (r.w + 1) + xa)];
                if ((f32)sum > 0.18f * (f32)((xb - xa) * (yb - ya))) t->land[(u32)(y * r.w + x)] = (u8)TerrainLand::Residential;
            }
    }

    // Land use, largest first so smaller polygons on top win.
    Array<u32> order;
    Array<f32> areas;
    for (u32 i = 0; i < d.shapes.count; i++)
        if (d.shapes[i].layer == DetailLayer::Landuse && d.shapes[i].area) {
            order.push(i);
            areas.push(polygon_area(d, d.shapes[i]));
        }
    for (u32 i = 1; i < order.count; i++) {  // insertion sort by area, descending (stable)
        u32 v = order[i];
        f32 a = areas[i];
        u32 j = i;
        while (j > 0 && areas[j - 1] < a) {
            order[j] = order[j - 1];
            areas[j] = areas[j - 1];
            j--;
        }
        order[j] = v;
        areas[j] = a;
    }
    for (u32 i : order) {
        TerrainLand c = landuse_class(circuit_detail_type(d, d.shapes[i].type));
        if (c != TerrainLand::Count) fill_polygon(r, d, d.shapes[i], (u8)c);
    }
    // Grass run-off under the woods: the map's run-off areas often reach behind the barriers into the
    // woods, which stand right behind them (the scenery keeps trees off the track's own run-off strip).
    auto runoff_class = [&](const DetailShape& s) {
        Str sf = circuit_detail_type(d, s.sub);
        return str_eq(sf, "gravel") || str_eq(sf, "sand")       ? TerrainLand::Gravel
               : str_eq(sf, "asphalt") || str_eq(sf, "concrete") ? TerrainLand::Paved
               : str_eq(sf, "dirt")                              ? TerrainLand::Farmland
                                                                 : TerrainLand::Grass;
    };
    for (const DetailShape& s : d.shapes)
        if (s.layer == DetailLayer::Runoff && runoff_class(s) == TerrainLand::Grass) fill_polygon(r, d, s, (u8)TerrainLand::Grass);
    for (const DetailShape& s : d.shapes)
        if (s.layer == DetailLayer::TreeArea) fill_polygon(r, d, s, (u8)TerrainLand::Forest);
    // Sea: the low, flat heights at sea level.
    if (t->has_sea) {
        for (i32 y = 0; y < r.h; y++)
            for (i32 x = 0; x < r.w; x++) {
                Vec2 c = r.origin + Vec2(((f32)x + 0.5f) * cell, ((f32)y + 0.5f) * cell);
                if (grid_bicubic(*t, c) <= t->sea_h + 0.6f) t->land[(u32)(y * r.w + x)] = (u8)TerrainLand::Water;
            }
    }
    // Castle keeps (Nurburg's) stand in a grassy clearing on their hill top, above the woods.
    {
        u16 castle = circuit_detail_find_type(d, "castle");
        for (const DetailShape& s : d.shapes) {
            if (!castle || s.layer != DetailLayer::Building || s.type != castle || s.h < 8.0f || polygon_area(d, s) > 400.0f) continue;
            Vec2 c(0, 0);
            for (u32 i = 0; i < s.count; i++) c += d.pts[s.first + i];
            c = c / (f32)s.count;
            // As wide as the scenery's tree-free ring around the keep (its wall radius + 70 m), so no bare
            // forest floor shows between the grass and the woods.
            const f32 R = 112.0f;
            i32 x0 = Max(0, (i32)floorf((c.x - R - 2.0f - r.origin.x) / cell)), x1 = Min(r.w - 1, (i32)floorf((c.x + R + 2.0f - r.origin.x) / cell));
            i32 y0 = Max(0, (i32)floorf((c.y - R - 2.0f - r.origin.y) / cell)), y1 = Min(r.h - 1, (i32)floorf((c.y + R + 2.0f - r.origin.y) / cell));
            for (i32 y = y0; y <= y1; y++)
                for (i32 x = x0; x <= x1; x++) {
                    Vec2 q = r.origin + Vec2(((f32)x + 0.5f) * cell, ((f32)y + 0.5f) * cell);
                    // An irregular edge, 92..114 m out.
                    f32 an = atan2f(q.y - c.y, q.x - c.x);
                    f32 rr = R - 9.0f + 7.0f * sinf(3.0f * an + 1.3f) + 4.0f * sinf(5.0f * an + 0.4f);
                    if (length_sq(q - c) < rr * rr) t->land[(u32)(y * r.w + x)] = (u8)TerrainLand::Grass;
                }
        }
    }
    for (const DetailShape& s : d.shapes)
        if (s.layer == DetailLayer::WaterArea) fill_polygon(r, d, s, (u8)TerrainLand::Water);
    for (const DetailShape& s : d.shapes)
        if (s.layer == DetailLayer::WaterLine && !s.tunnel && s.w >= 3.0f) fill_line(r, d, s, s.w * 0.5f, (u8)TerrainLand::Water);
    for (const DetailShape& s : d.shapes)
        if (s.layer == DetailLayer::Parking) fill_polygon(r, d, s, (u8)TerrainLand::Paved);
    for (const DetailShape& s : d.shapes) {
        if (s.layer != DetailLayer::Runoff) continue;
        TerrainLand c = runoff_class(s);
        if (c != TerrainLand::Grass) fill_polygon(r, d, s, (u8)c);
    }
    for (const DetailShape& s : d.shapes) {
        if (s.layer == DetailLayer::Road && !s.tunnel && !s.bridge) {
            f32 w = road_width(circuit_detail_type(d, s.type), s.w);
            if (w > 0.0f) fill_line(r, d, s, w * 0.5f, (u8)(str_eq(circuit_detail_type(d, s.type), "track") ? TerrainLand::Gravel : TerrainLand::Paved));
        } else if (s.layer == DetailLayer::Railway && !s.tunnel && !s.bridge) {
            Str rt = circuit_detail_type(d, s.type);
            if (str_eq(rt, "rail") || str_eq(rt, "light_rail") || str_eq(rt, "narrow_gauge")) fill_line(r, d, s, 2.5f, (u8)TerrainLand::Gravel);
        }
    }
    for (const DetailShape& s : d.shapes)
        if (s.layer == DetailLayer::Building || s.layer == DetailLayer::Grandstand || s.layer == DetailLayer::PitBuilding)
            fill_polygon(r, d, s, (u8)TerrainLand::Paved);
}

// ---- The coarse land raster (25 m) over the whole main area: wide classes, else the preset

TerrainLand land_of_detail(DetailLand c, u8* leaf) {
    *leaf = 0;
    switch (c) {
        case DetailLand::Grass: return TerrainLand::Grass;
        case DetailLand::Meadow: return TerrainLand::Meadow;
        case DetailLand::Farmland: return TerrainLand::Farmland;
        case DetailLand::Residential: return TerrainLand::Residential;
        case DetailLand::Industrial: return TerrainLand::Industrial;
        case DetailLand::Paved: return TerrainLand::Paved;
        case DetailLand::Scrub: return TerrainLand::Scrub;
        case DetailLand::Water: return TerrainLand::Water;
        case DetailLand::Rock: return TerrainLand::Rock;
        case DetailLand::Sand: return TerrainLand::Sand;
        case DetailLand::ForestNeedle: *leaf = 1; return TerrainLand::Forest;
        case DetailLand::ForestBroad: *leaf = 2; return TerrainLand::Forest;
        case DetailLand::ForestMixed: *leaf = 3; return TerrainLand::Forest;
        case DetailLand::ForestUnknown: return TerrainLand::Forest;  // leaf 0: the landscape's own mix
        default: return TerrainLand::Count;
    }
}

void build_coarse_land(TrackWorld& w, const CircuitDetail* d) {
    TrackTerrain& t = w.terrain;
    Vec2 a = circuit_track_to_detail(t.area_min, t.pivot, t.scale), b = circuit_track_to_detail(t.area_max, t.pivot, t.scale);
    Vec2 mn(Min(a.x, b.x), Min(a.y, b.y)), mx(Max(a.x, b.x), Max(a.y, b.y));
    const f32 cell = 25.0f;
    t.coarse_origin = mn;
    t.coarse_cell = cell;
    t.coarse_w = (i32)ceilf((mx.x - mn.x) / cell);
    t.coarse_h = (i32)ceilf((mx.y - mn.y) / cell);
    i32 W = t.coarse_w, Hh = t.coarse_h;
    if (W <= 0 || Hh <= 0 || (i64)W * Hh > 4000000) return;
    u32 n = (u32)(W * Hh);
    t.coarse_land.resize(n);
    t.coarse_leaf.resize(n);
    // Base heights at the cell centres (for slopes), distance to the track (chamfer, in cells).
    Array<f32> h, dist;
    h.resize(n);
    dist.resize(n);
    for (i32 y = 0; y < Hh; y++)
        for (i32 x = 0; x < W; x++) {
            Vec2 p = mn + Vec2(((f32)x + 0.5f) * cell, ((f32)y + 0.5f) * cell);
            h[(u32)(y * W + x)] = terrain_base_height(t, circuit_detail_to_track(p, t.pivot, t.scale));
            dist[(u32)(y * W + x)] = 1e6f;
        }
    for (u32 i = 0; i < w.pts.count; i++) {
        Vec2 p = circuit_track_to_detail(w.pts[i], t.pivot, t.scale);
        i32 x = (i32)floorf((p.x - mn.x) / cell), y = (i32)floorf((p.y - mn.y) / cell);
        if (x >= 0 && y >= 0 && x < W && y < Hh) dist[(u32)(y * W + x)] = 0.0f;
    }
    auto relax = [&](i32 x, i32 y, i32 nx, i32 ny, f32 c) {
        if (nx < 0 || ny < 0 || nx >= W || ny >= Hh) return;
        f32& v = dist[(u32)(y * W + x)];
        v = Min(v, dist[(u32)(ny * W + nx)] + c);
    };
    for (i32 y = 0; y < Hh; y++)
        for (i32 x = 0; x < W; x++) {
            relax(x, y, x - 1, y, 1.0f);
            relax(x, y, x, y - 1, 1.0f);
            relax(x, y, x - 1, y - 1, 1.4142f);
            relax(x, y, x + 1, y - 1, 1.4142f);
        }
    for (i32 y = Hh - 1; y >= 0; y--)
        for (i32 x = W - 1; x >= 0; x--) {
            relax(x, y, x + 1, y, 1.0f);
            relax(x, y, x, y + 1, 1.0f);
            relax(x, y, x + 1, y + 1, 1.4142f);
            relax(x, y, x - 1, y + 1, 1.4142f);
        }
    for (i32 y = 0; y < Hh; y++)
        for (i32 x = 0; x < W; x++) {
            u32 k = (u32)(y * W + x);
            Vec2 p = mn + Vec2(((f32)x + 0.5f) * cell, ((f32)y + 0.5f) * cell);
            u8 leaf = 0;
            TerrainLand c = d ? land_of_detail(circuit_detail_wide_land(*d, p), &leaf) : TerrainLand::Count;
            if (c == TerrainLand::Count) {
                if (t.has_sea && h[k] <= t.sea_h + 0.6f) c = TerrainLand::Water;
                else {
                    i32 x0 = Max(x - 1, 0), x1 = Min(x + 1, W - 1), y0 = Max(y - 1, 0), y1 = Min(y + 1, Hh - 1);
                    f32 gx = (h[(u32)(y * W + x1)] - h[(u32)(y * W + x0)]) / ((f32)(x1 - x0) * cell);
                    f32 gy = (h[(u32)(y1 * W + x)] - h[(u32)(y0 * W + x)]) / ((f32)(y1 - y0) * cell);
                    c = preset_land(t, circuit_detail_to_track(p, t.pivot, t.scale), sqrtf(gx * gx + gy * gy), dist[k] * cell, &leaf);
                }
            }
            t.coarse_land[k] = (u8)c;
            t.coarse_leaf[k] = leaf;
        }
}

// ---- Forest canopy

// The Copernicus DEM is a surface model: woods stand in it as raised blocks (their canopy; the detail
// build's filter removes only narrower things). Trees are placed on the ground, so the grid is lowered
// under the woods by the canopy step measured at their edges (the median rise from 90 m outside to
// 90 m inside, about 5-10 m on the circuits), fading in over the first 90 m inside a wood.
void remove_canopy(TrackTerrain* t, const CircuitDetail& d) {
    i32 C = t->cols, R = t->rows;
    if (C < 8 || R < 8) return;
    Array<u8> mask;
    mask.resize((u32)(C * R));
    for (u8& v : mask) v = 0;
    Raster r;
    r.origin = t->grid_origin - Vec2(t->grid_step, t->grid_step) * 0.5f;
    r.cell = t->grid_step;
    r.w = C;
    r.h = R;
    r.cells = &mask;
    bool any = false;
    for (const DetailShape& s : d.shapes)
        if (s.layer == DetailLayer::TreeArea) {
            fill_polygon(r, d, s, 1);
            any = true;
        }
    if (!any) return;
    auto in = [&](i32 x, i32 y) { return mask[(u32)(y * C + x)] != 0; };
    // The step: histogram of rises across the edges (0.25 m bins from -50 to +50 m).
    const i32 K = 3, BINS = 400;
    u32 hist[BINS] = {};
    u32 pairs = 0;
    const i32 dirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (i32 y = K; y < R - K; y++)
        for (i32 x = K; x < C - K; x++) {
            if (!in(x, y)) continue;
            for (const auto& dd : dirs) {
                bool ok = true;
                for (i32 j = 1; j <= K && ok; j++) ok = in(x + dd[0] * j, y + dd[1] * j) && !in(x - dd[0] * j, y - dd[1] * j);
                if (!ok) continue;
                f32 rise = grid_at(*t, x + dd[0] * K, y + dd[1] * K) - grid_at(*t, x - dd[0] * K, y - dd[1] * K);
                i32 b = Clamp((i32)floorf((rise + 50.0f) * 4.0f), 0, BINS - 1);
                hist[b]++;
                pairs++;
            }
        }
    if (pairs < 40) return;
    u32 acc = 0;
    f32 step = 0;
    for (i32 b = 0; b < BINS; b++) {
        acc += hist[b];
        if (acc * 2 >= pairs) {
            step = ((f32)b + 0.5f) * 0.25f - 50.0f;
            break;
        }
    }
    step = Clamp(step, 0.0f, 20.0f);
    if (step < 0.5f) return;
    // Distance into the wood in cells (chamfer 3-4, two passes), then the fade-in.
    Array<f32> dist;
    dist.resize(mask.count);
    for (u32 i = 0; i < mask.count; i++) dist[i] = mask[i] ? 1e6f : 0.0f;
    auto relax = [&](i32 x, i32 y, i32 nx, i32 ny, f32 c) {
        if (nx < 0 || ny < 0 || nx >= C || ny >= R) return;
        f32& v = dist[(u32)(y * C + x)];
        v = Min(v, dist[(u32)(ny * C + nx)] + c);
    };
    for (i32 y = 0; y < R; y++)
        for (i32 x = 0; x < C; x++) {
            relax(x, y, x - 1, y, 1.0f);
            relax(x, y, x, y - 1, 1.0f);
            relax(x, y, x - 1, y - 1, 1.4142f);
            relax(x, y, x + 1, y - 1, 1.4142f);
        }
    for (i32 y = R - 1; y >= 0; y--)
        for (i32 x = C - 1; x >= 0; x--) {
            relax(x, y, x + 1, y, 1.0f);
            relax(x, y, x, y + 1, 1.0f);
            relax(x, y, x + 1, y + 1, 1.4142f);
            relax(x, y, x - 1, y + 1, 1.4142f);
        }
    for (u32 i = 0; i < mask.count; i++) {
        if (!mask[i]) continue;
        f32 w = smoothstep(0.5f, 3.0f, Min(dist[i], 1e3f));
        t->grid_h[i] -= step * w;
    }
}

// ---- Carve

struct Stamp {
    f32 sum_wt, sum_w, kmax;
    f32 in_h[2], in_d[2];
    i32 in_i[2];
};

// Points of the same stretch of road are closer than this along the line (so two legs of a
// crossing or a hairpin count separately).
constexpr u32 SAME_LEG_PTS = 40;

}  // namespace

void terrain_build_track(TrackWorld* wp, const TrackLand* land, bool land_use) {
    TrackWorld& w = *wp;
    TrackTerrain& t = w.terrain;
    if (land_use && t.mode == TerrainMode::Real && land && land->detail) {
        build_land_raster(&t, *land->detail);
        build_coarse_land(w, land->detail);
    }

    u32 n = w.pts.count;
    if (n < 2) return;
    // Per point: blend length and reach.
    Array<f32> blend, reach;
    blend.resize(n);
    reach.resize(n);
    f32 rmax = 0;
    for (u32 i = 0; i < n; i++) {
        Vec2 r = Vec2(w.dir[i].y, -w.dir[i].x);
        f32 dh = 0, out = 0;
        for (int sd = 0; sd < 2; sd++) {
            const TrackSide& s = w.side[sd][i];
            Vec2 e = w.pts[i] + r * ((sd ? 1.0f : -1.0f) * (s.outer + FULL_EXTRA));
            dh = Max(dh, fabsf(terrain_base_height(t, e) - s.edge_h));
            out = Max(out, s.outer);
        }
        blend[i] = Clamp(BLEND_MIN + BLEND_PER_M * dh, BLEND_MIN, BLEND_MAX);
        reach[i] = out + FULL_EXTRA + blend[i];
        rmax = Max(rmax, reach[i]);
    }
    const f32 cell = TERRAIN_CARVE_CELL;
    const i32 T = TERRAIN_CARVE_TILE;
    Vec2 mn = w.pts[0], mx = mn;
    for (Vec2 p : w.pts) {
        mn = Vec2(Min(mn.x, p.x), Min(mn.y, p.y));
        mx = Vec2(Max(mx.x, p.x), Max(mx.y, p.y));
    }
    mn = mn - Vec2(rmax + cell, rmax + cell);
    mx = mx + Vec2(rmax + cell, rmax + cell);
    t.carve_origin = Vec2(floorf(mn.x / cell) * cell, floorf(mn.y / cell) * cell);
    i32 sw = (i32)ceilf((mx.x - t.carve_origin.x) / cell) + 1, sh = (i32)ceilf((mx.y - t.carve_origin.y) / cell) + 1;
    t.tiles_w = (sw + T - 1) / T;
    t.tiles_h = (sh + T - 1) / T;
    t.tile_index.resize((u32)(t.tiles_w * t.tiles_h));
    for (i32& v : t.tile_index) v = -1;
    t.carve.clear();

    // Points into the tiles their reach overlaps (every second point: the samples are 4 m apart).
    Array<u32> tile_count, tile_start, tile_items;
    tile_count.resize((u32)(t.tiles_w * t.tiles_h) + 1);
    for (u32& v : tile_count) v = 0;
    auto tile_range = [&](u32 i, i32* x0, i32* x1, i32* y0, i32* y1) {
        Vec2 p = w.pts[i];
        f32 r = reach[i];
        *x0 = Max(0, (i32)floorf((p.x - r - t.carve_origin.x) / cell) / T);
        *x1 = Min(t.tiles_w - 1, (i32)floorf((p.x + r - t.carve_origin.x) / cell) / T);
        *y0 = Max(0, (i32)floorf((p.y - r - t.carve_origin.y) / cell) / T);
        *y1 = Min(t.tiles_h - 1, (i32)floorf((p.y + r - t.carve_origin.y) / cell) / T);
    };
    // Points on a bridge deck (track_world.h).
    Array<u8> deck;
    deck.resize(n);
    for (u32 i = 0; i < n; i++) deck[i] = i < w.part.count && w.part[i] == (u8)TrackPart::Deck ? 1 : 0;
    const u32 stride = 2;
    for (int pass = 0; pass < 2; pass++) {
        if (pass == 1) {
            tile_start.resize(tile_count.count);
            u32 sum = 0;
            for (u32 k = 0; k < tile_count.count; k++) {
                tile_start[k] = sum;
                sum += tile_count[k];
                tile_count[k] = 0;
            }
            tile_items.resize(sum);
        }
        for (u32 i = 0; i < n; i += stride) {
            i32 x0, x1, y0, y1;
            tile_range(i, &x0, &x1, &y0, &y1);
            for (i32 y = y0; y <= y1; y++)
                for (i32 x = x0; x <= x1; x++) {
                    u32 k = (u32)(y * t.tiles_w + x);
                    if (pass == 0) tile_count[k]++;
                    else tile_items[tile_start[k] + tile_count[k]++] = i;
                }
        }
    }

    Array<Stamp> st;
    st.resize((u32)(T * T));
    for (i32 ty = 0; ty < t.tiles_h; ty++)
        for (i32 tx = 0; tx < t.tiles_w; tx++) {
            u32 tk = (u32)(ty * t.tiles_w + tx);
            if (!tile_count[tk]) continue;
            for (Stamp& s : st) s = Stamp{0, 0, 0, {1e30f, 1e30f}, {1e30f, 1e30f}, {-1, -1}};
            Vec2 torg = t.carve_origin + Vec2((f32)(tx * T), (f32)(ty * T)) * cell;
            for (u32 it = 0; it < tile_count[tk]; it++) {
                u32 i = tile_items[tile_start[tk] + it];
                Vec2 p = w.pts[i];
                Vec2 rt = Vec2(w.dir[i].y, -w.dir[i].x);
                f32 r = reach[i];
                i32 x0 = Max(0, (i32)floorf((p.x - r - torg.x) / cell)), x1 = Min(T - 1, (i32)ceilf((p.x + r - torg.x) / cell));
                i32 y0 = Max(0, (i32)floorf((p.y - r - torg.y) / cell)), y1 = Min(T - 1, (i32)ceilf((p.y + r - torg.y) / cell));
                for (i32 y = y0; y <= y1; y++)
                    for (i32 x = x0; x <= x1; x++) {
                        Vec2 q = torg + Vec2((f32)x, (f32)y) * cell;
                        // Nearest place on the two segments next to point i (the points are stamped
                        // every second one, so together they cover every segment).
                        f32 best = 1e30f, ft = 0;
                        u32 sa = i, sb = i;
                        Vec2 foot = p;
                        for (int o = -1; o <= 0; o++) {
                            i32 k = (i32)i + o;
                            if (w.closed) k = (k + (i32)n) % (i32)n;
                            else if (k < 0 || k + 1 >= (i32)n) continue;
                            u32 ka = (u32)k, kb = (u32)(k + 1) % n;
                            // Bridge decks span open ground: the land under them is not raised to the road.
                            if (deck[ka] || deck[kb]) continue;
                            Vec2 ab = w.pts[kb] - w.pts[ka];
                            f32 l2 = length_sq(ab);
                            f32 tt = l2 > 1e-8f ? saturate(dot(q - w.pts[ka], ab) / l2) : 0.0f;
                            Vec2 f = w.pts[ka] + ab * tt;
                            f32 d2 = length_sq(q - f);
                            if (d2 < best) {
                                best = d2;
                                sa = ka;
                                sb = kb;
                                ft = tt;
                                foot = f;
                            }
                        }
                        if (best >= 1e29f) continue;
                        f32 d = sqrtf(best);
                        int sd = dot(q - foot, rt) >= 0.0f ? 1 : 0;
                        TrackSide side = w.side[sd][sa];
                        side.outer = lerpf(w.side[sd][sa].outer, w.side[sd][sb].outer, ft);
                        side.edge_h = lerpf(w.side[sd][sa].edge_h, w.side[sd][sb].edge_h, ft);
                        Stamp& s = st[(u32)(y * T + x)];
                        if (d <= side.outer) {
                            // Under the strip: the nearest point of each leg, the lowest leg wins.
                            f32 h = lerpf(track_side_height(w, sa, sd, d), track_side_height(w, sb, sd, d), ft) - TERRAIN_UNDER_ROAD;
                            // A banked road curves across the carve cells (a cone in a corner) and the
                            // cells past its low edge average the corner's edges: sink by tan(bank)
                            // metres more so the interpolated land stays under the low kerb.
                            if (w.bank.count) h -= fabsf(tanf(lerpf(w.bank[sa], w.bank[sb], ft)));
                            int slot = -1;
                            for (int k = 0; k < 2; k++) {
                                if (s.in_i[k] < 0) continue;
                                u32 gap = (u32)abs(s.in_i[k] - (i32)i);
                                if (w.closed) gap = Min(gap, n - gap);
                                if (gap <= SAME_LEG_PTS) slot = k;
                            }
                            if (slot < 0) slot = s.in_i[0] < 0 ? 0 : s.in_i[1] < 0 ? 1 : (s.in_h[0] > s.in_h[1] ? 0 : 1);
                            if (s.in_i[slot] < 0 || d < s.in_d[slot]) {
                                s.in_i[slot] = (i32)i;
                                s.in_d[slot] = d;
                                s.in_h[slot] = h;
                            }
                            continue;
                        }
                        f32 e = d - side.outer - FULL_EXTRA;
                        if (e > blend[i]) continue;
                        f32 k = e <= 0.0f ? 1.0f : 1.0f - smoothstep(0.0f, blend[i], e);
                        f32 wt = expf(-Max(e, -FULL_EXTRA) * (1.0f / 3.0f));
                        s.sum_wt += wt * (side.edge_h - TERRAIN_UNDER_ROAD);
                        s.sum_w += wt;
                        s.kmax = Max(s.kmax, k);
                    }
            }
            bool any = false;
            for (const Stamp& s : st) any = any || s.kmax > 0.0f || s.in_i[0] >= 0;
            if (!any) continue;
            t.tile_index[tk] = (i32)(t.carve.count / (u32)(2 * T * T));
            u32 base = t.carve.count;
            t.carve.resize(base + (u32)(2 * T * T));
            for (i32 k = 0; k < T * T; k++) {
                const Stamp& s = st[(u32)k];
                f32 h = 0, wgt = 0;
                if (s.in_i[0] >= 0 || s.in_i[1] >= 0) {
                    h = Min(s.in_i[0] >= 0 ? s.in_h[0] : 1e30f, s.in_i[1] >= 0 ? s.in_h[1] : 1e30f);
                    wgt = 1.0f;
                } else if (s.sum_w > 0.0f) {
                    h = s.sum_wt / s.sum_w;
                    wgt = s.kmax;
                }
                t.carve[base + (u32)k * 2] = h;
                t.carve[base + (u32)k * 2 + 1] = wgt;
            }
        }
}

void terrain_apply_cuts(TrackTerrain* t, const TerrainCut* cuts, u32 count, bool (*keep)(void* user, Vec2 q), void* user) {
    if (!t->tiles_w || !t->tiles_h) return;
    const f32 cell = TERRAIN_CARVE_CELL;
    const i32 T = TERRAIN_CARVE_TILE;
    const i32 sw = t->tiles_w * T, sh = t->tiles_h * T;
    for (u32 c = 0; c < count; c++) {
        const TerrainCut& k = cuts[c];
        Vec2 lo(Min(k.a.x, k.b.x) - k.half, Min(k.a.y, k.b.y) - k.half);
        Vec2 hi(Max(k.a.x, k.b.x) + k.half, Max(k.a.y, k.b.y) + k.half);
        i32 x0 = Max(0, (i32)ceilf((lo.x - t->carve_origin.x) / cell)), x1 = Min(sw - 1, (i32)floorf((hi.x - t->carve_origin.x) / cell));
        i32 y0 = Max(0, (i32)ceilf((lo.y - t->carve_origin.y) / cell)), y1 = Min(sh - 1, (i32)floorf((hi.y - t->carve_origin.y) / cell));
        Vec2 ab = k.b - k.a;
        f32 l2 = length_sq(ab);
        for (i32 y = y0; y <= y1; y++)
            for (i32 x = x0; x <= x1; x++) {
                Vec2 q = t->carve_origin + Vec2((f32)x, (f32)y) * cell;
                f32 raw = l2 > 1e-8f ? dot(q - k.a, ab) / l2 : 0.0f;
                if (k.square && (raw < 0.0f || raw > 1.0f)) continue;
                f32 tt = saturate(raw);
                if (length_sq(q - (k.a + ab * tt)) > k.half * k.half) continue;
                if (keep && keep(user, q)) continue;
                i32 tx = x / T, ty = y / T;
                u32 tk = (u32)(ty * t->tiles_w + tx);
                if (t->tile_index[tk] < 0) {
                    t->tile_index[tk] = (i32)(t->carve.count / (u32)(2 * T * T));
                    u32 base = t->carve.count;
                    t->carve.resize(base + (u32)(2 * T * T));
                    for (u32 i = base; i < t->carve.count; i++) t->carve[i] = 0.0f;
                }
                u32 si = ((u32)t->tile_index[tk] * (u32)(T * T) + (u32)((y - ty * T) * T + (x - tx * T))) * 2;
                f32 base_h = terrain_base_height(*t, q);
                f32 h = t->carve[si], wgt = t->carve[si + 1];
                f32 now = base_h + wgt * (h - base_h);
                f32 want = lerpf(k.ha, k.hb, tt);
                t->carve[si] = Min(now, want);
                t->carve[si + 1] = 1.0f;
            }
    }
}
