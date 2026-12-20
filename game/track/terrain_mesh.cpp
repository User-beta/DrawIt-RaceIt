// Terrain patch and far ring meshes. See terrain_mesh.h.
#include "terrain_mesh.h"

#include "../../engine/gfx/proctex.h"

namespace {

constexpr f32 FAR_EXTRA_M = 15000.0f;  // the far ring reaches this far beyond the root square
constexpr i32 FAR_INNER = 16;          // ring vertices along the root square's side
constexpr i32 FAR_OUTER = 24;          // rings outwards (growing quadratically)

constexpr u32 rgb(u32 r, u32 g, u32 b) { return r | (g << 8) | (b << 16) | 0xFF000000u; }

// Terrain vertex colours are stored divided by this (sRGB) and mesh.hlsl multiplies terrain by its linear
// value (3): tints up to three times the texture's brightness, so a landscape file's light ground is possible.
constexpr f32 TERRAIN_GAIN_LIN = 3.0f;
constexpr f32 TERRAIN_GAIN_SRGB = 1.6476816f;  // 3^(1/2.2)

// What a land class looks like: tint (sRGB) and texture weights (dirt, gravel, asphalt, water; 0..1).
struct LandLook {
    f32 r, g, b;
    f32 dirt, gravel, asphalt, water;
};
const LandLook LOOKS[(int)TerrainLand::Count] = {
    {0.93f, 0.95f, 0.86f, 0.00f, 0.00f, 0.00f, 0.0f},  // Grass
    {0.90f, 0.98f, 0.76f, 0.05f, 0.00f, 0.00f, 0.0f},  // Meadow: lusher
    {0.92f, 0.84f, 0.58f, 0.55f, 0.00f, 0.00f, 0.0f},  // Farmland: fields
    {0.80f, 0.82f, 0.74f, 0.10f, 0.00f, 0.30f, 0.0f},  // Residential: gardens and yards
    {0.82f, 0.82f, 0.80f, 0.05f, 0.10f, 0.70f, 0.0f},  // Industrial
    {0.86f, 0.85f, 0.82f, 0.00f, 0.00f, 0.95f, 0.0f},  // Paved: concrete and asphalt
    {1.00f, 0.90f, 0.70f, 0.15f, 0.85f, 0.00f, 0.0f},  // Sand
    {0.52f, 0.55f, 0.40f, 0.60f, 0.00f, 0.00f, 0.0f},  // Forest floor
    {0.70f, 0.72f, 0.48f, 0.25f, 0.00f, 0.00f, 0.0f},  // Scrub
    {0.60f, 0.66f, 0.62f, 0.30f, 0.30f, 0.00f, 1.0f},  // Water (the bed under it: mud)
    {0.70f, 0.68f, 0.64f, 0.10f, 0.55f, 0.35f, 0.0f},  // Rock
    {0.88f, 0.86f, 0.82f, 0.00f, 1.00f, 0.00f, 0.0f},  // Gravel (run-off, ballast, shingle)
};

// Landscape presets that change a class's look (TerrainLandscape order); other classes keep LOOKS.
const LandLook& preset_look(const TrackTerrain& t, TerrainLand c) {
    static const LandLook GREEN_GRASS = {0.84f, 0.95f, 0.72f, 0.00f, 0.00f, 0.00f, 0.0f};
    static const LandLook GREEN_MEADOW = {0.80f, 0.96f, 0.64f, 0.04f, 0.00f, 0.00f, 0.0f};
    static const LandLook PASTURE = {0.88f, 0.93f, 0.62f, 0.22f, 0.00f, 0.00f, 0.0f};
    static const LandLook DRY_GRASS = {1.00f, 0.93f, 0.66f, 0.18f, 0.00f, 0.00f, 0.0f};
    static const LandLook DRY_SCRUB = {0.86f, 0.80f, 0.56f, 0.40f, 0.05f, 0.00f, 0.0f};
    static const LandLook NEEDLE_FLOOR = {0.46f, 0.47f, 0.36f, 0.70f, 0.00f, 0.00f, 0.0f};
    // The Eifel in summer: deep green meadows and pastures, darker and bluer than lowland lawns.
    static const LandLook EIFEL_GRASS = {0.74f, 0.88f, 0.62f, 0.02f, 0.00f, 0.00f, 0.0f};
    static const LandLook EIFEL_MEADOW = {0.70f, 0.86f, 0.55f, 0.06f, 0.00f, 0.00f, 0.0f};
    static const LandLook EIFEL_FIELD = {0.76f, 0.87f, 0.54f, 0.12f, 0.00f, 0.00f, 0.0f};  // mostly green crops and leys
    switch (t.landscape) {
        case TerrainLandscape::ForestHills:
            if (t.mode != TerrainMode::Real) break;
            if (c == TerrainLand::Grass) return EIFEL_GRASS;
            if (c == TerrainLand::Meadow) return EIFEL_MEADOW;
            if (c == TerrainLand::Farmland) return EIFEL_FIELD;
            if (c == TerrainLand::Forest) return NEEDLE_FLOOR;
            break;
        case TerrainLandscape::Temperate:
            if (t.mode != TerrainMode::Real) break;
            if (c == TerrainLand::Grass) return GREEN_GRASS;
            if (c == TerrainLand::Meadow) return GREEN_MEADOW;
            if (c == TerrainLand::Farmland) return PASTURE;
            break;
        case TerrainLandscape::Mediterranean:
            if (c == TerrainLand::Grass) return DRY_GRASS;
            if (c == TerrainLand::Scrub) return DRY_SCRUB;
            break;
        default: break;
    }
    return LOOKS[(int)c];
}

// The look of a class: the preset's, with the landscape file's tint where it gives the class a colour.
LandLook look_of(const TrackTerrain& t, TerrainLand c) {
    LandLook l = preset_look(t, c);
    if (t.ground_set & (1u << (int)c)) {
        const Vec3& k = t.ground_tint[(int)c];
        l.r = k.x;
        l.g = k.y;
        l.b = k.z;
        // More bare earth and stones where the colour needs them (dry grass, dirt), taken from the green.
        l.dirt = t.ground_dirt[(int)c];
        l.gravel = t.ground_gravel[(int)c];
    }
    return l;
}

// Average linear colour of the ground textures (grass, dirt, gravel, asphalt), measured once.
struct TextureMeans {
    Vec3 m[4];
};
const TextureMeans& texture_means() {
    static const TextureMeans means = [] {
        TextureMeans tm;
        const MeshMaterial mats[4] = {MeshMaterial::Grass, MeshMaterial::Dirt, MeshMaterial::Gravel, MeshMaterial::Asphalt};
        proctex::Image img;
        for (int i = 0; i < 4; i++) {
            proctex::generate(mats[i], 64, &img);
            Vec3 sum(0, 0, 0);
            for (u32 px : img.pixels) {
                Vec3 c((f32)(px & 255u) / 255.0f, (f32)((px >> 8) & 255u) / 255.0f, (f32)((px >> 16) & 255u) / 255.0f);
                sum += landscape_to_linear(c);
            }
            tm.m[i] = img.pixels.count ? sum / (f32)img.pixels.count : Vec3(0.5f, 0.5f, 0.5f);
        }
        return tm;
    }();
    return means;
}

// Linear colour of a look's texture mix (before its tint), as the terrain shader blends them.
Vec3 texture_mix(const LandLook& l) {
    const TextureMeans& tm = texture_means();
    f32 wg = saturate(1.0f - l.dirt - l.gravel - l.asphalt);
    return tm.m[0] * wg + tm.m[1] * l.dirt + tm.m[2] * l.gravel + tm.m[3] * l.asphalt;
}

struct Look {
    f32 r = 0, g = 0, b = 0, dirt = 0, gravel = 0, asphalt = 0, water = 0;
    void add(const LandLook& l, f32 k) {
        r += l.r * k;
        g += l.g * k;
        b += l.b * k;
        dirt += l.dirt * k;
        gravel += l.gravel * k;
        asphalt += l.asphalt * k;
        water += l.water * k;
    }
};

u8 to_u8(f32 v) { return (u8)(saturate(v) * 255.0f + 0.5f); }

// Land look at q, filtered over +-r (3 x 3 samples), turned to rock on steep slopes (ny = normal.y).
// forest (optional): the share of woods around q (0..1), for the canopy of far woods.
void land_look(const TrackTerrain& t, Vec2 q, f32 r, f32 ny, u32* color, u32* blend, f32* forest = nullptr) {
    Look lk;
    f32 fo = 0, fa = 0;
    for (i32 j = -1; j <= 1; j++)
        for (i32 i = -1; i <= 1; i++) {
            f32 k = (i == 0 && j == 0) ? 0.2f : 0.1f;
            TerrainLand c = terrain_land(t, q + Vec2((f32)i * r, (f32)j * r));
            lk.add(look_of(t, c), k);
            if (c == TerrainLand::Forest) fo += k;
            if (c == TerrainLand::Farmland) fa += k;
        }
    if (forest) *forest = fo;
    if (fa > 0.0f && t.landscape == TerrainLandscape::ForestHills && t.mode == TerrainMode::Real) {
        // A patchwork of fields: some ripening grain (straw yellow) among the green crops and pastures.
        f32 k = smoothstep(0.62f, 0.70f, terrain_noise(t.seed ^ 0x51e1du, q * (1.0f / 150.0f))) * fa;
        lk.r += 0.20f * k;
        lk.g += 0.05f * k;
        lk.b += 0.02f * k;
        lk.dirt += 0.10f * k;
    }
    f32 rock = smoothstep(0.80f, 0.62f, ny) * (1.0f - lk.water);
    if (rock > 0.0f) {
        Look mixed;
        mixed.add(LandLook{lk.r, lk.g, lk.b, lk.dirt, lk.gravel, lk.asphalt, lk.water}, 1.0f - rock);
        mixed.add(look_of(t, TerrainLand::Rock), rock);
        lk = mixed;
    }
    *color = rgb(to_u8(lk.r / TERRAIN_GAIN_SRGB), to_u8(lk.g / TERRAIN_GAIN_SRGB), to_u8(lk.b / TERRAIN_GAIN_SRGB));
    *blend = (u32)to_u8(lk.dirt) | ((u32)to_u8(lk.gravel) << 8) | ((u32)to_u8(lk.asphalt) << 16) | ((u32)to_u8(lk.water) << 24);
}

// Triangle wound so its face points along `want`; degenerate ones are skipped.
void tri_facing(MeshPart* p, u32 a, u32 b, u32 c, Vec3 want) {
    Vec3 pa = p->verts[a].pos, pb = p->verts[b].pos, pc = p->verts[c].pos;
    f32 d = dot(cross(pb - pa, pc - pa), want);
    if (fabsf(d) < 1e-9f) return;
    p->indices.push(a);
    p->indices.push(d > 0.0f ? b : c);
    p->indices.push(d > 0.0f ? c : b);
}

// The canopy of the woods, seen from far away (mesh.hlsl lifts it beyond the trees' draw distance):
// u = share of woods around q, v = share of needle trees (darker, bluer green).
void canopy_uv(const TrackTerrain& t, Vec2 q, f32 forest, f32* u, f32* v) {
    // No canopy over the track's own ground (a clearing along the road, as in the real woods).
    if (forest > 0.0f) forest *= 1.0f - terrain_carve_weight(t, q);
    *u = forest;
    *v = 0.0f;
    if (forest <= 0.0f) return;
    u8 leaf = terrain_leaf(t, q);
    if (leaf == 1) *v = 0.92f;
    else if (leaf == 2) *v = 0.08f;
    else if (t.needle_share >= 0.0f) *v = leaf == 3 ? Clamp(t.needle_share * 0.96f, 0.3f, 0.75f) : t.needle_share * 0.93f;  // landscape file
    else if (leaf == 3) *v = t.landscape == TerrainLandscape::ForestHills ? 0.72f : 0.55f;
    else *v = t.landscape == TerrainLandscape::ForestHills ? 0.7f : t.landscape == TerrainLandscape::Mediterranean ? 0.6f : 0.3f;
}

}  // namespace

void terrain_vertex_look(const TrackTerrain& t, Vec2 q, f32 ny, u32* color, u32* blend) { land_look(t, q, 2.0f, ny, color, blend); }

u32 terrain_grass_color(const TrackTerrain& t) {
    // Only the landscapes whose grass differs from the plain texture (the rest keep white).
    if (t.mode != TerrainMode::Real) return 0xFFFFFFFFu;
    if (t.landscape != TerrainLandscape::ForestHills && !(t.ground_set & (1u << (int)TerrainLand::Grass))) return 0xFFFFFFFFu;
    LandLook l = look_of(t, TerrainLand::Grass);
    l.r = Min(l.r, 1.0f), l.g = Min(l.g, 1.0f), l.b = Min(l.b, 1.0f);  // the verges' grass texture has no gain
    return rgb(to_u8(l.r), to_u8(l.g), to_u8(l.b));
}

bool terrain_verge_look(const TrackTerrain& t, u32* color, u32* blend) {
    if (t.mode != TerrainMode::Real) return false;
    TerrainLand c = TerrainLand::Grass;
    switch (t.verge) {
        case LandscapeVerge::Sand: c = TerrainLand::Sand; break;
        case LandscapeVerge::Paved: c = TerrainLand::Paved; break;
        case LandscapeVerge::Gravel: c = TerrainLand::Gravel; break;
        case LandscapeVerge::Grass: break;
        default:
            // The file's grass colour: as the land beside the track (the plain grass texture cannot reach
            // dry or tan colours, the terrain's mix of grass, earth and stones can).
            if (!(t.ground_set & (1u << (int)TerrainLand::Grass))) return false;
            break;
    }
    LandLook l = look_of(t, c);
    *color = rgb(to_u8(l.r / TERRAIN_GAIN_SRGB), to_u8(l.g / TERRAIN_GAIN_SRGB), to_u8(l.b / TERRAIN_GAIN_SRGB));
    *blend = (u32)to_u8(l.dirt) | ((u32)to_u8(l.gravel) << 8) | ((u32)to_u8(l.asphalt) << 16);
    return true;
}

void terrain_set_ground_colors(TrackTerrain* t, const Landscape& land) {
    // File keys -> land classes (urban: houses and works).
    static const TerrainLand CLASSES[(int)LandscapeGround::Count][2] = {
        {TerrainLand::Grass, TerrainLand::Count},    {TerrainLand::Meadow, TerrainLand::Count},
        {TerrainLand::Farmland, TerrainLand::Count}, {TerrainLand::Forest, TerrainLand::Count},
        {TerrainLand::Scrub, TerrainLand::Count},    {TerrainLand::Sand, TerrainLand::Count},
        {TerrainLand::Rock, TerrainLand::Count},     {TerrainLand::Residential, TerrainLand::Industrial},
    };
    t->ground_set = 0;
    u32 set = 0;
    for (int g = 0; g < (int)LandscapeGround::Count; g++) {
        if (!(land.ground_set & (1u << g))) continue;
        Vec3 want = landscape_to_linear(land.ground[g]);
        for (TerrainLand c : CLASSES[g]) {
            if (c == TerrainLand::Count) continue;
            // The least bare earth and stone (dirt and gravel textures, taken from the green) whose mix the
            // tint can bring to the colour: green grass stays grass, dry, brown or grey ground gets more.
            LandLook base = preset_look(*t, c);
            f32 room = Max(1.0f - base.dirt - base.gravel - base.asphalt, 0.0f);
            f32 best_d = 0, best_g = 0, best_over = 1e30f, best_add = 1e30f;
            for (int i = 0; i <= 10; i++)
                for (int j = 0; j <= 10; j++) {
                    f32 add_d = 0.1f * (f32)i, add_g = 0.1f * (f32)j;
                    if (add_d + add_g > room + 1e-4f) continue;
                    LandLook l = base;
                    l.dirt += add_d;
                    l.gravel += add_g;
                    Vec3 mix = texture_mix(l);
                    f32 over = Max(Max(want.x / Max(mix.x, 1e-4f), want.y / Max(mix.y, 1e-4f)), want.z / Max(mix.z, 1e-4f)) / TERRAIN_GAIN_LIN;
                    f32 add = add_d + add_g * 1.5f;  // earth before stones
                    bool ok = over <= 1.0f, best_ok = best_over <= 1.0f;
                    if ((ok && (!best_ok || add < best_add - 1e-4f)) || (!ok && !best_ok && over < best_over - 1e-4f))
                        best_over = over, best_add = add, best_d = add_d, best_g = add_g;
                }
            LandLook l = base;
            l.dirt += best_d;
            l.gravel += best_g;
            Vec3 mix = texture_mix(l);
            Vec3 k(want.x / Max(mix.x, 1e-4f), want.y / Max(mix.y, 1e-4f), want.z / Max(mix.z, 1e-4f));
            // At most the gain: colours brighter than that stay at the brightest the textures give.
            k = Vec3(Min(k.x, TERRAIN_GAIN_LIN), Min(k.y, TERRAIN_GAIN_LIN), Min(k.z, TERRAIN_GAIN_LIN));
            t->ground_tint[(int)c] = landscape_to_srgb(k);
            t->ground_dirt[(int)c] = l.dirt;
            t->ground_gravel[(int)c] = l.gravel;
            set |= 1u << (int)c;
        }
    }
    t->ground_set = set;
}

Vec3 terrain_ground_color(const TrackTerrain& t, TerrainLand c) {
    LandLook l = look_of(t, c);
    Vec3 k = landscape_to_linear(Vec3(l.r, l.g, l.b));
    Vec3 mix = texture_mix(l);
    return landscape_to_srgb(Vec3(k.x * mix.x, k.y * mix.y, k.z * mix.z));
}

void terrain_layout(const TrackTerrain& t, TerrainLayout* out) {
    Vec2 size = t.area_max - t.area_min;
    f32 need = Max(Max(size.x, size.y), TERRAIN_LEAF_SIZE);
    f32 root = TERRAIN_LEAF_SIZE;
    i32 levels = 1;
    while (root < need && levels < 12) {
        root *= 2.0f;
        levels++;
    }
    Vec2 c = (t.area_min + t.area_max) * 0.5f;
    // Snap the corner to the leaf grid so patches do not move between builds of nearby tracks.
    out->origin = Vec2(floorf((c.x - root * 0.5f) / TERRAIN_LEAF_SIZE) * TERRAIN_LEAF_SIZE,
                       floorf((c.y - root * 0.5f) / TERRAIN_LEAF_SIZE) * TERRAIN_LEAF_SIZE);
    out->root_size = root;
    out->levels = levels;
    out->far_radius = root * 0.5f + FAR_EXTRA_M;
}

void terrain_patch_rect(const TerrainLayout& L, i32 level, i32 x, i32 y, Vec2* mn, Vec2* mx) {
    f32 size = L.root_size / (f32)(1 << level);
    *mn = L.origin + Vec2((f32)x, (f32)y) * size;
    *mx = *mn + Vec2(size, size);
}

void terrain_patch_build(const TrackWorld& w, const TerrainLayout& L, i32 level, i32 x, i32 y, MeshData* out) {
    out->parts.clear();
    const TrackTerrain& t = w.terrain;
    const i32 N = TERRAIN_PATCH_CELLS;
    Vec2 mn, mx;
    terrain_patch_rect(L, level, x, y, &mn, &mx);
    f32 cell = (mx.x - mn.x) / (f32)N;
    // Heights with a one-cell border for the normals.
    const i32 S = N + 3;
    Array<f32> h;
    h.resize((u32)(S * S));
    for (i32 j = 0; j < S; j++)
        for (i32 i = 0; i < S; i++) h[(u32)(j * S + i)] = terrain_height(t, mn + Vec2((f32)(i - 1), (f32)(j - 1)) * cell);
    auto H = [&](i32 i, i32 j) { return h[(u32)((j + 1) * S + (i + 1))]; };

    MeshPart* p = out->part(MeshMaterial::Terrain);
    p->verts.reserve((u32)((N + 1) * (N + 1) + 4 * (N + 1)));
    f32 look_r = Max(3.0f, cell * 0.5f);
    for (i32 j = 0; j <= N; j++)
        for (i32 i = 0; i <= N; i++) {
            Vec2 q = mn + Vec2((f32)i, (f32)j) * cell;
            MeshVertex& v = p->verts.push();
            v.pos = track_to_world(q);
            v.pos.y = H(i, j);
            f32 dx = (H(i + 1, j) - H(i - 1, j)) / (2.0f * cell);
            f32 dy = (H(i, j + 1) - H(i, j - 1)) / (2.0f * cell);
            v.normal = normalize(Vec3(-dx, 1.0f, dy));  // world z = -track y
            f32 forest = 0;
            land_look(t, q, look_r, v.normal.y, &v.color, &v.blend, &forest);
            canopy_uv(t, q, forest, &v.u, &v.v);
        }
    const Vec3 UP(0, 1, 0);
    for (i32 j = 0; j < N; j++)
        for (i32 i = 0; i < N; i++) {
            u32 a = (u32)(j * (N + 1) + i), b = a + 1, c = a + (u32)(N + 1), d = c + 1;
            tri_facing(p, a, b, c, UP);
            tri_facing(p, b, d, c, UP);
        }
    // Skirts: every edge pulled down, facing outwards.
    f32 depth = cell * 0.6f + 1.5f;
    struct Edge {
        i32 i0, j0, di, dj;
        Vec3 out;
    };
    const Edge edges[4] = {
        {0, 0, 1, 0, Vec3(0, 0, 1)},   // south edge (track -y = world +z)
        {0, N, 1, 0, Vec3(0, 0, -1)},  // north
        {0, 0, 0, 1, Vec3(-1, 0, 0)},  // west
        {N, 0, 0, 1, Vec3(1, 0, 0)},   // east
    };
    for (const Edge& e : edges) {
        u32 prev_top = 0, prev_bot = 0;
        for (i32 k = 0; k <= N; k++) {
            i32 i = e.i0 + e.di * k, j = e.j0 + e.dj * k;
            u32 top = (u32)(j * (N + 1) + i);
            MeshVertex bv = p->verts[top];
            bv.pos.y -= depth;
            p->verts.push(bv);
            u32 bot = p->verts.count - 1;
            if (k > 0) {
                tri_facing(p, prev_top, top, bot, e.out);
                tri_facing(p, prev_top, bot, prev_bot, e.out);
            }
            prev_top = top;
            prev_bot = bot;
        }
    }
}

void terrain_far_build(const TrackWorld& w, const TerrainLayout& L, MeshData* out) {
    out->parts.clear();
    const TrackTerrain& t = w.terrain;
    // Break points along each axis: the root square's side in FAR_INNER steps, then rings outwards.
    Array<f32> xs, ys;
    f32 ext = L.far_radius - L.root_size * 0.5f;
    for (int axis = 0; axis < 2; axis++) {
        Array<f32>& a = axis ? ys : xs;
        f32 lo = axis ? L.origin.y : L.origin.x, hi = lo + L.root_size;
        for (i32 k = FAR_OUTER; k >= 1; k--) {
            f32 u = (f32)k / (f32)FAR_OUTER;
            a.push(lo - ext * u * u);
        }
        for (i32 k = 0; k <= FAR_INNER; k++) a.push(lo + (hi - lo) * (f32)k / (f32)FAR_INNER);
        for (i32 k = 1; k <= FAR_OUTER; k++) {
            f32 u = (f32)k / (f32)FAR_OUTER;
            a.push(hi + ext * u * u);
        }
    }
    i32 nx = (i32)xs.count, ny = (i32)ys.count;
    MeshPart* p = out->part(MeshMaterial::Terrain);
    for (i32 j = 0; j < ny; j++)
        for (i32 i = 0; i < nx; i++) {
            Vec2 q(xs[(u32)i], ys[(u32)j]);
            f32 step = Max(8.0f, 0.5f * Min(i + 1 < nx ? xs[(u32)i + 1] - xs[(u32)i] : xs[(u32)i] - xs[(u32)i - 1],
                                            j + 1 < ny ? ys[(u32)j + 1] - ys[(u32)j] : ys[(u32)j] - ys[(u32)j - 1]));
            MeshVertex& v = p->verts.push();
            v.pos = track_to_world(q);
            v.pos.y = terrain_height(t, q);
            v.normal = terrain_normal(t, q, step);
            f32 forest = 0;
            land_look(t, q, step, v.normal.y, &v.color, &v.blend, &forest);
            canopy_uv(t, q, forest, &v.u, &v.v);
        }
    const Vec3 UP(0, 1, 0);
    i32 in0 = FAR_OUTER, in1 = FAR_OUTER + FAR_INNER;  // cells [in0, in1) lie inside the root square
    for (i32 j = 0; j + 1 < ny; j++)
        for (i32 i = 0; i + 1 < nx; i++) {
            if (i >= in0 && i < in1 && j >= in0 && j < in1) continue;
            u32 a = (u32)(j * nx + i), b = a + 1, c = a + (u32)nx, d = c + 1;
            tri_facing(p, a, b, c, UP);
            tri_facing(p, b, d, c, UP);
        }
}
