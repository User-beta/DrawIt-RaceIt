// Scenery placement (the model; meshes in scenery_mesh.cpp). See scenery.h.
#include "scenery.h"

#include "terrain.h"
#include "track_structures.h"

namespace {

// ---------------------------------------------------------------------------------------------
// Helpers

inline u32 hash3(u32 x, u32 y, u32 seed) {
    u32 h = x * 0x8da6b343u ^ y * 0xd8163841u ^ seed * 0xcb1ab31fu;
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    h *= 0x297a2d39u;
    h ^= h >> 15;
    return h;
}
inline f32 unit(u32 h) { return (f32)(h >> 8) * (1.0f / 16777216.0f); }
inline f32 rnd(u32 a, u32 b, u32 seed) { return unit(hash3(a, b, seed)); }

constexpr u32 rgba(u32 r, u32 g, u32 b) { return r | (g << 8) | (b << 16) | 0xFF000000u; }
inline u32 scale_rgb(u32 c, f32 k) {
    auto ch = [&](u32 v) { return (u32)Clamp((f32)v * k, 0.0f, 255.0f); };
    return ch(c & 0xFF) | (ch((c >> 8) & 0xFF) << 8) | (ch((c >> 16) & 0xFF) << 16) | 0xFF000000u;
}

inline Vec2 right_of(Vec2 d) { return Vec2(d.y, -d.x); }

f32 side_edge(const TrackWorld& w, u32 i, int sd) {
    const TrackSide& t = w.side[sd][i];
    return Max(t.outer, t.wall > 0.0f ? t.wall + TRACK_WALL_T : 0.0f);
}

Vec2 side_normal(const TrackWorld& w, u32 i, int sd) { return sd ? right_of(w.dir[i]) : -right_of(w.dir[i]); }

// Internal point index at lap distance s (loops wrap; rally clamps).
u32 index_at(const TrackWorld& w, f32 s) {
    f32 si = s + w.s0;
    if (w.closed && w.length > 0.0f) {
        si = fmodf(si, w.length);
        if (si < 0.0f) si += w.length;
    }
    u32 lo = 0, hi = w.pts.count - 1;
    if (si <= w.cum[0]) return 0;
    while (lo < hi) {
        u32 mid = (lo + hi + 1) / 2;
        if (w.cum[mid] <= si) lo = mid;
        else hi = mid - 1;
    }
    return lo;
}

f32 ground(const Scenery& s, Vec2 q) { return terrain_height(s.world->terrain, q); }

bool point_in_polygon(const Vec2* p, u32 n, Vec2 q) {
    bool in = false;
    for (u32 i = 0, j = n - 1; i < n; j = i++)
        if ((p[i].y > q.y) != (p[j].y > q.y) && q.x < (p[j].x - p[i].x) * (q.y - p[i].y) / (p[j].y - p[i].y) + p[i].x) in = !in;
    return in;
}

// Smallest-area rectangle around a polygon (over its edge directions): centre, unit long axis, half
// sizes (long, short).
void min_rect(const Vec2* p, u32 n, Vec2* c, Vec2* axis, f32* hl, f32* hs) {
    f32 best = 1e30f;
    for (u32 i = 0; i < n; i++) {
        Vec2 e = p[(i + 1) % n] - p[i];
        if (length_sq(e) < 1e-4f) continue;
        Vec2 u = normalize(e), v = perp(u);
        f32 u0 = 1e30f, u1 = -1e30f, v0 = 1e30f, v1 = -1e30f;
        for (u32 k = 0; k < n; k++) {
            f32 a = dot(p[k], u), b = dot(p[k], v);
            u0 = Min(u0, a);
            u1 = Max(u1, a);
            v0 = Min(v0, b);
            v1 = Max(v1, b);
        }
        f32 area = (u1 - u0) * (v1 - v0);
        if (area < best) {
            best = area;
            Vec2 cc = u * ((u0 + u1) * 0.5f) + v * ((v0 + v1) * 0.5f);
            bool long_u = (u1 - u0) >= (v1 - v0);
            *c = cc;
            *axis = long_u ? u : v;
            *hl = (long_u ? (u1 - u0) : (v1 - v0)) * 0.5f;
            *hs = (long_u ? (v1 - v0) : (u1 - u0)) * 0.5f;
        }
    }
}

// ---------------------------------------------------------------------------------------------
// Rasters (the blocked mask, the leaf-type raster)

struct Grid8 {
    Vec2 origin;
    f32 cell = 2;
    i32 w = 0, h = 0;
    Array<u8>* cells = nullptr;
    bool or_bits = true;  // OR the value in (mask) or overwrite (leaf raster)

    void put(i32 x, i32 y, u8 v) {
        u8& c = (*cells)[(u32)(y * w + x)];
        c = or_bits ? (u8)(c | v) : v;
    }
};

void fill_polygon(Grid8& g, const Vec2* const* rings, const u32* counts, u32 nrings, u8 value) {
    Vec2 mn(1e30f, 1e30f), mx(-1e30f, -1e30f);
    for (u32 i = 0; i < counts[0]; i++) {
        mn = Vec2(Min(mn.x, rings[0][i].x), Min(mn.y, rings[0][i].y));
        mx = Vec2(Max(mx.x, rings[0][i].x), Max(mx.y, rings[0][i].y));
    }
    i32 y0 = Max(0, (i32)floorf((mn.y - g.origin.y) / g.cell)), y1 = Min(g.h - 1, (i32)ceilf((mx.y - g.origin.y) / g.cell));
    if (y0 > y1) return;
    Array<f32> xs;
    for (i32 y = y0; y <= y1; y++) {
        f32 cy = g.origin.y + ((f32)y + 0.5f) * g.cell;
        xs.clear();
        for (u32 k = 0; k < nrings; k++)
            for (u32 i = 0; i < counts[k]; i++) {
                Vec2 a = rings[k][i], b = rings[k][(i + 1) % counts[k]];
                if ((a.y <= cy) == (b.y <= cy)) continue;
                xs.push(a.x + (cy - a.y) / (b.y - a.y) * (b.x - a.x));
            }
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
            i32 x0 = Max(0, (i32)ceilf((xs[i] - g.origin.x) / g.cell - 0.5f));
            i32 x1 = Min(g.w - 1, (i32)floorf((xs[i + 1] - g.origin.x) / g.cell - 0.5f));
            for (i32 x = x0; x <= x1; x++) g.put(x, y, value);
        }
    }
}

void fill_poly1(Grid8& g, const Vec2* p, u32 n, u8 value) {
    const Vec2* rings[1] = {p};
    u32 counts[1] = {n};
    fill_polygon(g, rings, counts, 1, value);
}

// Cells whose centre is within half of the segment a-b.
void fill_capsule(Grid8& g, Vec2 a, Vec2 b, f32 half, u8 value) {
    f32 r = half + g.cell * 0.5f;
    Vec2 mn(Min(a.x, b.x) - r, Min(a.y, b.y) - r), mx(Max(a.x, b.x) + r, Max(a.y, b.y) + r);
    i32 x0 = Max(0, (i32)floorf((mn.x - g.origin.x) / g.cell)), x1 = Min(g.w - 1, (i32)floorf((mx.x - g.origin.x) / g.cell));
    i32 y0 = Max(0, (i32)floorf((mn.y - g.origin.y) / g.cell)), y1 = Min(g.h - 1, (i32)floorf((mx.y - g.origin.y) / g.cell));
    Vec2 ab = b - a;
    f32 l2 = Max(dot(ab, ab), 1e-6f);
    f32 lim = half * half;
    for (i32 y = y0; y <= y1; y++)
        for (i32 x = x0; x <= x1; x++) {
            Vec2 c = g.origin + Vec2(((f32)x + 0.5f) * g.cell, ((f32)y + 0.5f) * g.cell);
            f32 t = Clamp(dot(c - a, ab) / l2, 0.0f, 1.0f);
            if (length_sq(c - (a + ab * t)) <= lim) g.put(x, y, value);
        }
}

// Cells whose centre is inside the triangle (either winding).
void fill_triangle(Grid8& g, Vec2 a, Vec2 b, Vec2 c, u8 value) {
    Vec2 mn(Min(a.x, Min(b.x, c.x)), Min(a.y, Min(b.y, c.y))), mx(Max(a.x, Max(b.x, c.x)), Max(a.y, Max(b.y, c.y)));
    i32 x0 = Max(0, (i32)floorf((mn.x - g.origin.x) / g.cell)), x1 = Min(g.w - 1, (i32)floorf((mx.x - g.origin.x) / g.cell));
    i32 y0 = Max(0, (i32)floorf((mn.y - g.origin.y) / g.cell)), y1 = Min(g.h - 1, (i32)floorf((mx.y - g.origin.y) / g.cell));
    f32 area = cross(b - a, c - a);
    if (fabsf(area) < 1e-6f) return;
    f32 sg = area > 0.0f ? 1.0f : -1.0f;
    for (i32 y = y0; y <= y1; y++)
        for (i32 x = x0; x <= x1; x++) {
            Vec2 q = g.origin + Vec2(((f32)x + 0.5f) * g.cell, ((f32)y + 0.5f) * g.cell);
            f32 e0 = cross(b - a, q - a) * sg, e1 = cross(c - b, q - b) * sg, e2 = cross(a - c, q - c) * sg;
            if (e0 >= 0.0f && e1 >= 0.0f && e2 >= 0.0f) g.put(x, y, value);
        }
}

Grid8 mask_grid(Scenery& s) {
    Grid8 g;
    g.origin = s.mask_origin;
    g.cell = s.mask_cell;
    g.w = s.mask_w;
    g.h = s.mask_h;
    g.cells = &s.mask;
    return g;
}

// The fine mask (around the track) and the coarse one (the whole area): things outside the track's
// corridor are marked in both.
struct MaskGrids {
    Grid8 g[2];
    u32 n = 0;
    Grid8* begin() { return g; }
    Grid8* end() { return g + n; }
};
MaskGrids mask_grids(Scenery& s) {
    MaskGrids m;
    m.g[m.n++] = mask_grid(s);
    if (s.cmask.count) {
        Grid8& c = m.g[m.n++];
        c.origin = s.cmask_origin;
        c.cell = s.cmask_cell;
        c.w = s.cmask_w;
        c.h = s.cmask_h;
        c.cells = &s.cmask;
    }
    return m;
}

bool blocked(const Scenery& s, Vec2 q, u8 bits) { return (scenery_mask_at(s, q) & bits) != 0; }

// ---------------------------------------------------------------------------------------------
// Climate and looks

// Upland: wooded hills of central Europe (the Eifel, the Ardennes, Styria): white and cream rendered
// villages under dark slate roofs.
enum class Region : u8 { North, Central, Mediterranean, Desert, Tropical, Other, Upland };

Region region_of(const CircuitDetail* d) {
    if (!d) return Region::Central;
    f64 lat = d->lat, lon = d->lon, al = fabs(lat);
    if ((lat > 20 && lat < 34 && lon > 34 && lon < 60) || (lat > 34 && lat < 38 && lon > -118 && lon < -112)) return Region::Desert;
    if (al < 27) return Region::Tropical;
    if (lat > 35 && lat < 45.5 && lon > -10 && lon < 30) return Region::Mediterranean;
    if (lat > 50 && lon > -10 && lon < 10) return Region::North;
    if (lat > 45.5 && lon > -10 && lon < 25) return Region::Central;
    return Region::Other;
}

const u32 WALLS_NORTH[] = {rgba(150, 82, 60), rgba(168, 98, 72), rgba(132, 72, 54), rgba(226, 222, 212), rgba(196, 190, 176), rgba(186, 120, 90)};
const u32 WALLS_CENTRAL[] = {rgba(232, 226, 210), rgba(222, 210, 180), rgba(236, 228, 206), rgba(204, 196, 182), rgba(226, 214, 196), rgba(176, 172, 166)};
const u32 WALLS_MED[] = {rgba(238, 222, 190), rgba(226, 186, 128), rgba(228, 176, 146), rgba(242, 238, 228), rgba(236, 214, 160), rgba(222, 200, 172)};
const u32 WALLS_UPLAND[] = {rgba(238, 236, 228), rgba(226, 220, 204), rgba(232, 226, 208), rgba(214, 210, 202), rgba(222, 206, 178), rgba(196, 186, 170)};
const u32 WALLS_DESERT[] = {rgba(222, 202, 166), rgba(238, 234, 222), rgba(212, 192, 160), rgba(230, 218, 196), rgba(204, 184, 150), rgba(242, 240, 234)};
const u32 WALLS_OTHER[] = {rgba(232, 230, 224), rgba(204, 202, 196), rgba(222, 212, 196), rgba(186, 186, 184), rgba(240, 238, 232), rgba(214, 206, 192)};
const u32 ROOFS_TILE[] = {rgba(176, 88, 58), rgba(156, 78, 52), rgba(190, 104, 70), rgba(140, 70, 50)};
const u32 ROOFS_SLATE[] = {rgba(74, 76, 84), rgba(92, 90, 92), rgba(120, 64, 48), rgba(84, 86, 96)};
const u32 ROOFS_FLAT[] = {rgba(112, 110, 106), rgba(134, 132, 126), rgba(96, 96, 98), rgba(150, 148, 142)};
const u32 STONE[] = {rgba(150, 140, 124), rgba(136, 130, 122), rgba(164, 150, 128)};
const u32 CLAD[] = {rgba(206, 208, 210), rgba(160, 172, 186), rgba(186, 190, 176), rgba(226, 226, 222), rgba(140, 150, 160)};
const u32 SEATS[][2] = {{rgba(40, 90, 170), rgba(220, 222, 226)}, {rgba(180, 40, 40), rgba(220, 220, 220)},
                        {rgba(40, 120, 70), rgba(222, 200, 60)},  {rgba(120, 124, 130), rgba(40, 90, 170)},
                        {rgba(224, 120, 30), rgba(110, 110, 116)}};

u32 pick(const u32* list, u32 n, u32 h) { return list[h % n]; }

// ---------------------------------------------------------------------------------------------
// Building

struct Builder {
    Scenery& s;
    const TrackWorld& w;
    const CircuitDetail* d;
    Region region = Region::Central;
    // Landscape file's buildings (rgba; counts 0 = the region's colours), roof style (-1 built in,
    // 0 pitched, 1 flat, 2 mixed with pitched_share) and the height of buildings without a tagged one.
    u32 walls[LANDSCAPE_MAX_COLORS], roofs[LANDSCAPE_MAX_COLORS];
    u32 wall_count = 0, roof_count = 0;
    u32 offices[LANDSCAPE_MAX_COLORS], flat_roofs[LANDSCAPE_MAX_COLORS];
    u32 office_count = 0, flat_roof_count = 0;
    i8 roof_style = -1;
    f32 pitched_share = 1.0f;
    f32 height_scale = 1.0f;
    Grid8 leaf;            // woods' leaf type: 0 none, 1 needle, 2 broad, 3 mixed
    Array<u8> leaf_cells;

    Builder(Scenery& sc, const TrackWorld& wo, const CircuitDetail* de) : s(sc), w(wo), d(de) {}

    Vec2 tr(Vec2 p) const { return circuit_detail_to_track(p, w.terrain.pivot, w.terrain.scale); }
    Str type(u16 t) const { return d ? circuit_detail_type(*d, t) : Str(); }

    void add_to_chunk(Vec2 q, u32 idx, Array<u32> SceneryChunk::*list) {
        i32 cx, cy;
        scenery_chunk_of(s, q, &cx, &cy);
        (s.chunks[(u32)(cy * s.cw + cx)].*list).push(idx);
    }
};

// ---- The blocked mask: the corridor and the structures

void mask_corridor(Builder& b) {
    Scenery& s = b.s;
    const TrackWorld& w = b.w;
    Grid8 g = mask_grid(s);
    u32 segs = w.segment_count();
    for (u32 i = 0; i < segs; i++) {
        u32 j = i + 1 < w.pts.count ? i + 1 : 0;
        Vec2 p = w.pts[i], q = w.pts[j];
        fill_capsule(g, p, q, w.half_width + TRACK_KERB_W + 1.0f, SCENERY_CORRIDOR);
        for (int sd = 0; sd < 2; sd++) {
            f32 ei = side_edge(w, i, sd) + 1.0f, ej = side_edge(w, j, sd) + 1.0f;
            Vec2 a = p + side_normal(w, i, sd) * ei, c = q + side_normal(w, j, sd) * ej;
            fill_triangle(g, p, q, c, SCENERY_CORRIDOR);
            fill_triangle(g, p, c, a, SCENERY_CORRIDOR);
            fill_capsule(g, a, c, 1.0f, SCENERY_CORRIDOR);
        }
    }
    // The barriers themselves (they may stand a little outside the run-off's reach).
    for (const TrackWallSeg& ws : w.walls) {
        fill_capsule(g, ws.a, ws.b, 1.0f, SCENERY_CORRIDOR);
        fill_capsule(g, ws.a2, ws.b2, 1.0f, SCENERY_CORRIDOR);
    }
    for (const TrackStructure& st : w.structures) {
        f32 half = st.half_w + (st.kind == TrackStructKind::Overpass ? 3.0f : 12.5f);
        for (u32 k = 0; k + 1 < st.count; k++)
            fill_capsule(g, w.struct_pts[st.first + k].p, w.struct_pts[st.first + k + 1].p, half, SCENERY_STRUCTURE);
    }
}

// The trackside TV cameras (track_tv_spots) look at the road over the ground between the camera and
// the road's edge, out to about the next camera along the lap: no trees there (woods that reach the
// barriers would fill the zoomed picture). Only trees give way.
void mask_tv_views(Builder& b) {
    Scenery& s = b.s;
    const TrackWorld& w = b.w;
    Grid8 g = mask_grid(s);
    Array<TrackTvSpot> spots;
    track_tv_spots(w, &spots);
    const f32 reach = track_tv_spacing(w) * 0.6f, step = 8.0f;
    Array<Vec2> fan;
    for (const TrackTvSpot& sp : spots) {
        Vec2 c = world_to_track(sp.pos);
        fill_capsule(g, c, c, 12.0f, SCENERY_TV_VIEW);
        fan.clear();
        fan.push(c);
        for (f32 d = -reach; d <= reach + 0.01f; d += step) {
            f32 sd = sp.s + d;
            if (!w.closed && (sd < 0.0f || sd > w.length)) continue;
            Vec3 p, f, r;
            track_frame(w, sd, &p, &f, &r);
            fan.push(world_to_track(p + r * (sp.side * w.half_width)));
        }
        if (fan.count >= 3) fill_poly1(g, fan.data, fan.count, SCENERY_TV_VIEW);
    }
}

// ---- Lines

struct RawLine {
    Array<Vec2> p;
    Array<f32> lift;
    SceneryLineKind kind = SceneryLineKind::Road;
    bool bridge = false;
    bool major = false;
    f32 half_w = 3;
    f32 height = 1;
    u32 color = 0xFFFFFFFFu;
    f32 clear = 5.5f;      // bridges: headroom over a way under them
    f32 grade = 0.08f;     // ramps to bridges
};

void resample(const Array<Vec2>& in, f32 step, Array<Vec2>* out) {
    out->clear();
    if (!in.count) return;
    out->push(in[0]);
    for (u32 i = 0; i + 1 < in.count; i++) {
        Vec2 a = in[i], c = in[i + 1];
        f32 l = distance(a, c);
        u32 n = Max(1u, (u32)ceilf(l / step));
        for (u32 k = 1; k <= n; k++) out->push(lerp(a, c, (f32)k / (f32)n));
    }
}

bool classify_road(Str t, SceneryLineKind* kind, f32* half_w, bool* major, u32* color) {
    struct R {
        const char* t;
        SceneryLineKind k;
        f32 w;
        bool major;
    };
    static const R map[] = {
        {"motorway", SceneryLineKind::Road, 14, true},       {"motorway_link", SceneryLineKind::Road, 7, true},
        {"trunk", SceneryLineKind::Road, 12, true},          {"trunk_link", SceneryLineKind::Road, 7, true},
        {"primary", SceneryLineKind::Road, 10, true},        {"primary_link", SceneryLineKind::Road, 6, true},
        {"secondary", SceneryLineKind::Road, 8, true},       {"secondary_link", SceneryLineKind::Road, 6, true},
        {"tertiary", SceneryLineKind::Road, 7, false},       {"tertiary_link", SceneryLineKind::Road, 5, false},
        {"unclassified", SceneryLineKind::Road, 6, false},   {"residential", SceneryLineKind::Road, 6, false},
        {"living_street", SceneryLineKind::Road, 5, false},  {"service", SceneryLineKind::Road, 4, false},
        {"road", SceneryLineKind::Road, 6, false},           {"raceway", SceneryLineKind::Road, 10, false},
        {"pedestrian", SceneryLineKind::Path, 5, false},     {"footway", SceneryLineKind::Path, 2, false},
        {"path", SceneryLineKind::Path, 1.6f, false},        {"cycleway", SceneryLineKind::Path, 2.2f, false},
        {"steps", SceneryLineKind::Path, 2, false},          {"bridleway", SceneryLineKind::Dirt, 2.5f, false},
        {"track", SceneryLineKind::Dirt, 3, false},
    };
    for (const R& r : map)
        if (str_eq(t, r.t)) {
            *kind = r.k;
            *half_w = r.w * 0.5f;
            *major = r.major;
            *color = r.k == SceneryLineKind::Path ? rgba(196, 192, 184)
                     : r.k == SceneryLineKind::Dirt ? rgba(255, 255, 255)
                     : r.major ? rgba(232, 232, 236)
                               : rgba(246, 246, 248);
            return true;
        }
    return false;
}

bool classify_barrier(Str t, f32 tagged_h, SceneryLineKind* kind, f32* half, f32* h, u32* color) {
    if (str_eq(t, "wall") || str_eq(t, "city_wall") || str_eq(t, "retaining_wall") || str_eq(t, "jersey_barrier") ||
        str_eq(t, "block") || str_eq(t, "concrete")) {
        *kind = SceneryLineKind::Wall;
        *half = str_eq(t, "jersey_barrier") ? 0.3f : 0.18f;
        *h = str_eq(t, "jersey_barrier") ? 0.9f : str_eq(t, "retaining_wall") ? 1.2f : 1.6f;
        *color = str_eq(t, "wall") || str_eq(t, "city_wall") ? rgba(214, 204, 186) : rgba(196, 194, 188);
    } else if (str_eq(t, "fence") || str_eq(t, "chain_link") || str_eq(t, "metal") || str_eq(t, "security_fence") ||
               str_eq(t, "debris_fence") || str_eq(t, "railing")) {
        *kind = SceneryLineKind::Fence;
        *half = 0.04f;
        *h = str_eq(t, "railing") ? 1.1f : 2.0f;
        *color = rgba(150, 154, 156);
    } else if (str_eq(t, "wood_fence") || str_eq(t, "picket_fence")) {
        *kind = SceneryLineKind::WoodFence;
        *half = 0.05f;
        *h = 1.2f;
        *color = rgba(150, 112, 76);
    } else if (str_eq(t, "hedge") || str_eq(t, "hedge_bank")) {
        *kind = SceneryLineKind::Hedge;
        *half = 0.55f;
        *h = 1.7f;
        *color = rgba(78, 112, 52);
    } else if (str_eq(t, "guard_rail") || str_eq(t, "cable_barrier")) {
        *kind = SceneryLineKind::GuardRail;
        *half = 0.1f;
        *h = 0.8f;
        *color = rgba(200, 204, 206);
    } else {
        return false;
    }
    if (tagged_h > 0.2f && tagged_h < 8.0f) *h = tagged_h;
    return true;
}

// Pushes a finished line as pieces of at most 16 segments, cutting it where it is blocked. Surfaces
// are tested at both edges as well as the middle.
void emit_line(Builder& b, const RawLine& rl, const Array<f32>& y, u8 block_bits) {
    Scenery& s = b.s;
    u32 n = rl.p.count;
    if (n < 2) return;
    bool surface = rl.kind <= SceneryLineKind::PitLane;
    Array<u8> ok;
    ok.resize(n);
    for (u32 k = 0; k < n; k++) {
        Vec2 dir = normalize(rl.p[Min(k + 1, n - 1)] - rl.p[k > 0 ? k - 1 : 0]);
        Vec2 nn = right_of(dir);
        bool bad = blocked(s, rl.p[k], block_bits);
        if (surface && !bad) bad = blocked(s, rl.p[k] + nn * rl.half_w, block_bits) || blocked(s, rl.p[k] - nn * rl.half_w, block_bits);
        ok[k] = bad ? 0 : 1;
    }
    u32 k = 0;
    while (k < n) {
        while (k < n && !ok[k]) k++;
        u32 start = k;
        while (k < n && ok[k]) k++;
        u32 end = k;  // [start, end)
        if (end - start < 2) continue;
        for (u32 a = start; a + 1 < end; a += 16) {
            u32 c = Min(a + 16, end - 1);
            SceneryLine ln;
            ln.first = s.line_pts.count;
            ln.count = c - a + 1;
            ln.kind = rl.kind;
            ln.major = rl.major ? 1 : 0;
            ln.bridge = rl.bridge ? 1 : 0;
            ln.half_w = rl.half_w;
            ln.height = rl.height;
            ln.color = rl.color;
            for (u32 i = a; i <= c; i++) {
                s.line_pts.push(rl.p[i]);
                s.line_y.push(y[i]);
                s.line_lift.push(rl.lift.count ? rl.lift[i] : 0.0f);
            }
            Vec2 mid = rl.p[(a + c) / 2];
            s.lines.push(ln);
            b.add_to_chunk(mid, s.lines.count - 1, &SceneryChunk::lines);
        }
        if (surface) {
            for (Grid8& g : mask_grids(s))
                for (u32 i = start; i + 1 < end; i++) fill_capsule(g, rl.p[i], rl.p[i + 1], rl.half_w + 0.8f, SCENERY_WAY);
        }
    }
}

f32 surface_offset(const RawLine& rl) {
    switch (rl.kind) {
        case SceneryLineKind::Road: return rl.major ? 0.13f : 0.11f;
        case SceneryLineKind::Path: return 0.08f;
        case SceneryLineKind::Dirt: return 0.06f;
        case SceneryLineKind::Rail: return 0.15f;
        case SceneryLineKind::PitLane: return 0.12f;
        default: return 0.0f;
    }
}

// Segments a-b and c-d cross: t along a-b and the point.
bool seg_hit(Vec2 a, Vec2 b, Vec2 c, Vec2 d, f32* t, Vec2* x) {
    Vec2 r = b - a, sv = d - c;
    f32 den = cross(r, sv);
    if (fabsf(den) < 1e-9f) return false;
    f32 tt = cross(c - a, sv) / den, u = cross(c - a, r) / den;
    if (tt < 0.0f || tt > 1.0f || u < 0.0f || u > 1.0f) return false;
    *t = tt;
    *x = a + r * tt;
    return true;
}

void build_ways(Builder& b) {
    const CircuitDetail& d = *b.d;
    Array<RawLine> lines;
    Array<Vec2> tmp;
    for (const DetailShape& sh : d.shapes) {
        if (sh.tunnel) continue;
        RawLine rl;
        if (sh.layer == DetailLayer::Road) {
            if (!classify_road(b.type(sh.type), &rl.kind, &rl.half_w, &rl.major, &rl.color)) continue;
            if (sh.w > 0.5f && sh.w < 40.0f) rl.half_w = sh.w * 0.5f;
        } else if (sh.layer == DetailLayer::Railway) {
            Str t = b.type(sh.type);
            if (!(str_eq(t, "rail") || str_eq(t, "light_rail") || str_eq(t, "narrow_gauge") || str_eq(t, "tram") ||
                  str_eq(t, "preserved") || str_eq(t, "funicular")))
                continue;
            rl.kind = SceneryLineKind::Rail;
            rl.half_w = 1.6f;
            rl.clear = 6.5f;
            rl.grade = 0.035f;
            rl.major = true;
        } else {
            continue;
        }
        rl.bridge = sh.bridge != 0;
        tmp.clear();
        for (u32 i = 0; i < sh.count; i++) tmp.push(b.tr(d.pts[sh.first + i]));
        resample(tmp, 4.0f, &rl.p);
        rl.lift.resize(rl.p.count);
        for (f32& v : rl.lift) v = 0;
        lines.push_move(static_cast<RawLine&&>(rl));
    }

    // Bridges: the deck runs straight between its ends and rises until it clears the lowest ground
    // under it by its headroom (ways under it) or 1.5 m (water, valleys); connected bridge ways share
    // their lift. The ways leading to a bridge ramp up to it.
    struct End {
        Vec2 p;
        f32 lift;
        f32 grade;
    };
    Array<End> ends;
    Array<f32> add;
    add.resize(lines.count);
    // Bounding boxes: a bridge only looks at the ways near it (the wide surroundings have thousands).
    Array<Vec2> box_min, box_max;
    box_min.resize(lines.count);
    box_max.resize(lines.count);
    for (u32 i = 0; i < lines.count; i++) {
        Vec2 mn(1e30f, 1e30f), mx(-1e30f, -1e30f);
        for (Vec2 q : lines[i].p) {
            mn = Vec2(Min(mn.x, q.x), Min(mn.y, q.y));
            mx = Vec2(Max(mx.x, q.x), Max(mx.y, q.y));
        }
        box_min[i] = mn;
        box_max[i] = mx;
    }
    for (u32 i = 0; i < lines.count; i++) {
        add[i] = 0;
        RawLine& rl = lines[i];
        if (!rl.bridge || rl.p.count < 2) continue;
        // Headroom over every way that passes under it (surface to surface), 1.5 m over water and
        // valleys elsewhere.
        u32 n = rl.p.count;
        f32 h0 = ground(b.s, rl.p[0]), h1 = ground(b.s, rl.p[n - 1]);
        f32 len = 0;
        Array<f32> cu;
        cu.push(0);
        for (u32 k = 0; k + 1 < n; k++) cu.push(len += distance(rl.p[k], rl.p[k + 1]));
        f32 need = 0;
        for (u32 k = 0; k < n; k++) {
            f32 t = cu[k] / Max(len, 1e-3f);
            if (n > 4 && (t < 0.12f || t > 0.88f)) continue;
            need = Max(need, 1.5f - (lerpf(h0, h1, t) - ground(b.s, rl.p[k])));
        }
        for (u32 j = 0; j < lines.count; j++) {
            if (j == i || lines[j].bridge) continue;
            if (box_min[j].x > box_max[i].x || box_max[j].x < box_min[i].x || box_min[j].y > box_max[i].y || box_max[j].y < box_min[i].y)
                continue;
            const RawLine& o = lines[j];
            f32 clear = o.kind == SceneryLineKind::Rail ? 6.2f : o.kind == SceneryLineKind::Road ? 5.2f : 3.2f;
            for (u32 k = 0; k + 1 < n; k++)
                for (u32 m = 0; m + 1 < o.p.count; m++) {
                    Vec2 x;
                    f32 tk;
                    if (!seg_hit(rl.p[k], rl.p[k + 1], o.p[m], o.p[m + 1], &tk, &x)) continue;
                    f32 t = (cu[k] + tk * (cu[k + 1] - cu[k])) / Max(len, 1e-3f);
                    need = Max(need, clear - (lerpf(h0, h1, t) - ground(b.s, x)));
                }
        }
        add[i] = Min(need, 14.0f);
    }
    // Connected bridge ways: the highest lift of the group (a few passes).
    for (int pass = 0; pass < 4; pass++)
        for (u32 i = 0; i < lines.count; i++) {
            if (!lines[i].bridge) continue;
            for (u32 j = 0; j < lines.count; j++) {
                if (j == i || !lines[j].bridge) continue;
                const RawLine &a = lines[i], &c = lines[j];
                Vec2 ea[2] = {a.p[0], a.p[a.p.count - 1]}, ec[2] = {c.p[0], c.p[c.p.count - 1]};
                bool touch = false;
                for (Vec2 x : ea)
                    for (Vec2 y : ec) touch = touch || distance(x, y) < 1.5f;
                if (touch) add[i] = add[j] = Max(add[i], add[j]);
            }
        }
    for (u32 i = 0; i < lines.count; i++) {
        RawLine& rl = lines[i];
        if (!rl.bridge) continue;
        u32 n = rl.p.count;
        f32 h0 = ground(b.s, rl.p[0]), h1 = ground(b.s, rl.p[n - 1]);
        for (u32 k = 0; k < n; k++) {
            f32 deck = lerpf(h0, h1, (f32)k / (f32)(n - 1)) + add[i];
            rl.lift[k] = Max(0.0f, deck - ground(b.s, rl.p[k]));
        }
        if (add[i] > 0.3f) {
            ends.push(End{rl.p[0], rl.lift[0], rl.grade});
            ends.push(End{rl.p[n - 1], rl.lift[n - 1], rl.grade});
        }
    }
    for (RawLine& rl : lines) {
        if (rl.bridge) continue;
        u32 n = rl.p.count;
        for (const End& e : ends) {
            for (int side = 0; side < 2; side++) {
                Vec2 endp = side ? rl.p[n - 1] : rl.p[0];
                if (distance(endp, e.p) > 1.5f) continue;
                f32 along = 0;
                for (u32 k = 0; k < n; k++) {
                    u32 idx = side ? n - 1 - k : k;
                    if (k > 0) along += distance(rl.p[idx], rl.p[side ? idx + 1 : idx - 1]);
                    f32 l = e.lift - along * e.grade;
                    if (l <= 0.0f) break;
                    rl.lift[idx] = Max(rl.lift[idx], l);
                }
            }
        }
    }

    Array<f32> y;
    for (const RawLine& rl : lines) {
        y.resize(rl.p.count);
        f32 off = surface_offset(rl);
        for (u32 k = 0; k < rl.p.count; k++) y[k] = ground(b.s, rl.p[k]) + rl.lift[k] + off;
        emit_line(b, rl, y, SCENERY_CORRIDOR | SCENERY_STRUCTURE);
    }
}

void build_barriers(Builder& b) {
    const CircuitDetail& d = *b.d;
    Array<Vec2> tmp;
    Array<f32> y;
    for (const DetailShape& sh : d.shapes) {
        if (sh.layer != DetailLayer::Barrier) continue;
        RawLine rl;
        if (!classify_barrier(b.type(sh.type), sh.h, &rl.kind, &rl.half_w, &rl.height, &rl.color)) continue;
        tmp.clear();
        for (u32 i = 0; i < sh.count; i++) tmp.push(b.tr(d.pts[sh.first + i]));
        resample(tmp, 4.0f, &rl.p);
        y.resize(rl.p.count);
        for (u32 k = 0; k < rl.p.count; k++) y[k] = ground(b.s, rl.p[k]);
        emit_line(b, rl, y, SCENERY_CORRIDOR | SCENERY_STRUCTURE | SCENERY_WAY);
    }
}

// Pit lanes of the map: the surface, and a pit wall on the side towards the track.
void build_pit_lanes(Builder& b) {
    const CircuitDetail& d = *b.d;
    Array<Vec2> tmp;
    Array<f32> y;
    for (const DetailShape& sh : d.shapes) {
        if (sh.layer != DetailLayer::PitLane || sh.tunnel || sh.bridge) continue;
        RawLine rl;
        rl.kind = SceneryLineKind::PitLane;
        rl.half_w = sh.w > 4.0f && sh.w < 30.0f ? sh.w * 0.5f : 6.0f;
        rl.color = rgba(236, 236, 240);
        tmp.clear();
        for (u32 i = 0; i < sh.count; i++) tmp.push(b.tr(d.pts[sh.first + i]));
        resample(tmp, 4.0f, &rl.p);
        u32 n = rl.p.count;
        if (n < 2) continue;
        y.resize(n);
        for (u32 k = 0; k < n; k++) y[k] = ground(b.s, rl.p[k]) + 0.12f;
        emit_line(b, rl, y, SCENERY_CORRIDOR | SCENERY_STRUCTURE);
        // The wall: on the side whose offset point lies nearer the track.
        RawLine wl;
        wl.kind = SceneryLineKind::PitWall;
        wl.half_w = 0.25f;
        wl.height = 1.1f;
        wl.color = rgba(226, 226, 222);
        wl.p.resize(n);
        for (u32 k = 0; k < n; k++) {
            Vec2 dir = normalize(rl.p[Min(k + 1, n - 1)] - rl.p[k > 0 ? k - 1 : 0]);
            Vec2 nn = right_of(dir) * (rl.half_w + 0.4f);
            TrackPos pa = track_locate(b.w, track_to_world(rl.p[k] + nn), TRACK_NO_HINT);
            TrackPos pb = track_locate(b.w, track_to_world(rl.p[k] - nn), TRACK_NO_HINT);
            wl.p[k] = fabsf(pa.lateral) < fabsf(pb.lateral) ? rl.p[k] + nn : rl.p[k] - nn;
            y[k] = ground(b.s, wl.p[k]);
        }
        emit_line(b, wl, y, SCENERY_CORRIDOR | SCENERY_STRUCTURE);
    }
}

// ---- Buildings

bool any_blocked(const Scenery& s, const Vec2* p, u32 n, u8 bits) {
    Vec2 c(0, 0);
    for (u32 i = 0; i < n; i++) {
        c += p[i];
        if (blocked(s, p[i], bits) || blocked(s, (p[i] + p[(i + 1) % n]) * 0.5f, bits)) return true;
    }
    return blocked(s, c / (f32)n, bits);
}

BuildingStyle style_of(Str t, f32 area, f32 h, bool pit) {
    if (pit) return BuildingStyle::Garage;
    static const char* const houses[] = {"house", "detached", "semidetached_house", "terrace", "bungalow", "farm",
                                         "cabin", "hut", "static_caravan", "villa", "dormitory"};
    static const char* const industry[] = {"industrial", "warehouse", "hangar", "barn", "manufacture", "factory",
                                           "storage_tank", "silo", "garages", "service", "farm_auxiliary", "cowshed",
                                           "stable", "greenhouse", "transportation", "train_station", "construction"};
    static const char* const offices[] = {"commercial", "retail", "office", "public", "civic", "hospital", "school",
                                          "university", "college", "government", "hotel", "supermarket", "stadium"};
    static const char* const sheds[] = {"shed", "garage", "toilets", "kiosk", "carport", "container", "bunker",
                                        "transformer_tower", "ruins"};
    if (str_eq(t, "roof")) return BuildingStyle::Canopy;
    if (str_eq(t, "church") || str_eq(t, "chapel") || str_eq(t, "cathedral")) return BuildingStyle::Church;
    if ((str_eq(t, "castle") || str_eq(t, "tower")) && area < 400.0f && h >= 8.0f) return BuildingStyle::Tower;
    for (const char* x : sheds)
        if (str_eq(t, x)) return BuildingStyle::Shed;
    for (const char* x : houses)
        if (str_eq(t, x)) return h > 13.0f ? BuildingStyle::Apartment : BuildingStyle::House;
    for (const char* x : industry)
        if (str_eq(t, x)) return BuildingStyle::Industrial;
    for (const char* x : offices)
        if (str_eq(t, x)) return h > 9.0f || area > 600.0f ? BuildingStyle::Office : BuildingStyle::Apartment;
    if (area < 40.0f && h < 5.0f) return BuildingStyle::Shed;
    if (area < 260.0f && h <= 10.0f) return BuildingStyle::House;
    if (area > 3000.0f && h < 16.0f) return BuildingStyle::Industrial;
    return h > 40.0f ? BuildingStyle::Office : BuildingStyle::Apartment;
}

// Adds a building from a footprint (track space, any winding). False when it is dropped.
bool add_building(Builder& b, const Vec2* fp, u32 n, f32 h, BuildingStyle style, Str roof_tag, u32 hseed, i32 door_edge_hint,
                  Vec2 door_towards) {
    Scenery& s = b.s;
    if (n < 3) return false;
    f32 area = polygon_area(fp, n);
    if (fabsf(area) < 12.0f) return false;
    if (any_blocked(s, fp, n, SCENERY_CORRIDOR | SCENERY_STRUCTURE)) {
        s.dropped_buildings++;
        return false;
    }
    SceneryBuilding bd;
    bd.first = s.pts.count;
    bd.count = n;
    // Counter-clockwise in track space.
    for (u32 i = 0; i < n; i++) s.pts.push(area > 0.0f ? fp[i] : fp[n - 1 - i]);
    const Vec2* p = &s.pts[bd.first];
    area = fabsf(area);
    Vec2 c(0, 0);
    f32 gmin = 1e30f, gmax = -1e30f;
    for (u32 i = 0; i < n; i++) {
        c += p[i];
        f32 gh = ground(s, p[i]);
        gmin = Min(gmin, gh);
        gmax = Max(gmax, gh);
    }
    c = c / (f32)n;
    f32 gc = ground(s, c);
    gmin = Min(gmin, gc);
    gmax = Max(gmax, gc);
    bd.center = c;
    for (u32 i = 0; i < n; i++) bd.radius = Max(bd.radius, distance(c, p[i]));
    bd.style = style;
    bd.base = gmin - 0.3f;
    bd.eave = Max(gmax + 2.2f, gmin + h + (gmax - gmin) * 0.5f);
    u32 h1 = hash3(hseed, n, 0x51u), h2 = hash3(hseed, 7u, 0x77u);
    const u32* walls = WALLS_CENTRAL;
    switch (b.region) {
        case Region::North: walls = WALLS_NORTH; break;
        case Region::Central: walls = WALLS_CENTRAL; break;
        case Region::Upland: walls = WALLS_UPLAND; break;
        case Region::Mediterranean: walls = WALLS_MED; break;
        case Region::Desert: walls = WALLS_DESERT; break;
        default: walls = WALLS_OTHER; break;
    }
    u32 nwalls = 6;
    if (b.wall_count) walls = b.walls, nwalls = b.wall_count;
    bool tiles = b.region == Region::Mediterranean || b.region == Region::Central || b.region == Region::Tropical;
    // Pitched roofs: the landscape file's colours, else tiles or slate by region.
    auto roof_color = [&](u32 hh, bool slate) {
        if (b.roof_count) return pick(b.roofs, b.roof_count, hh);
        return slate ? pick(ROOFS_SLATE, 4, hh) : pick(ROOFS_TILE, 4, hh);
    };
    // Flat roofs: the landscape file's, else greys.
    auto flat_roof = [&](u32 hh) { return b.flat_roof_count ? pick(b.flat_roofs, b.flat_roof_count, hh) : pick(ROOFS_FLAT, 4, hh); };
    switch (style) {
        case BuildingStyle::House:
            bd.wall = pick(walls, nwalls, h1);
            bd.roof = roof_color(h2, !tiles);
            bd.bay = 2.8f + 0.6f * unit(h2);
            bd.floor_h = 3.0f;
            break;
        case BuildingStyle::Apartment:
            // Towers (40 m and more): glass and concrete like offices when the file gives their colours.
            bd.wall = b.office_count && h >= 40.0f ? pick(b.offices, b.office_count, h1) : pick(walls, nwalls, h1);
            bd.roof = flat_roof(h2);
            bd.bay = 3.0f + 0.8f * unit(h2);
            bd.floor_h = 3.1f;
            break;
        case BuildingStyle::Office:
            bd.wall = b.office_count ? pick(b.offices, b.office_count, h1) : scale_rgb(pick(WALLS_OTHER, 6, h1), 0.95f);
            bd.roof = flat_roof(h2);
            bd.bay = 1.8f + 0.5f * unit(h2);
            bd.floor_h = 3.6f;
            break;
        case BuildingStyle::Industrial:
        case BuildingStyle::Garage:
            bd.wall = style == BuildingStyle::Garage ? rgba(236, 238, 240) : pick(CLAD, 5, h1);
            bd.roof = flat_roof(h2);
            break;
        case BuildingStyle::Shed:
        case BuildingStyle::Canopy:
            bd.wall = style == BuildingStyle::Canopy ? rgba(200, 200, 198) : scale_rgb(pick(walls, nwalls, h1), 0.92f);
            bd.roof = roof_color(h2, !tiles);
            break;
        case BuildingStyle::Church:
            bd.wall = pick(walls, Min(nwalls, 3u), h1);
            bd.roof = b.roof_count ? pick(b.roofs, b.roof_count, h2) : tiles ? pick(ROOFS_TILE, 4, h2) : rgba(70, 74, 84);
            break;
        case BuildingStyle::Tower:
            bd.wall = pick(STONE, 3, h1);
            bd.roof = bd.wall;
            break;
    }
    // Pitched roofs on near-rectangular houses and sheds (and where the map says so).
    bool pitched_tag = str_eq(roof_tag, "gabled") || str_eq(roof_tag, "hipped") || str_eq(roof_tag, "pitched") ||
                       str_eq(roof_tag, "half-hipped") || str_eq(roof_tag, "gambrel") || str_eq(roof_tag, "mansard");
    bool flat_tag = str_eq(roof_tag, "flat");
    Vec2 rc, ax;
    f32 hl = 0, hs = 0;
    min_rect(p, n, &rc, &ax, &hl, &hs);
    bool rectish = area > 0.8f * (4.0f * hl * hs);
    bool want_pitch = !flat_tag && (pitched_tag || ((style == BuildingStyle::House || style == BuildingStyle::Shed) &&
                                                     b.region != Region::Desert && area < 400.0f));
    // Eifel villages: guest houses, small blocks, barns and workshops under pitched slate roofs too.
    bool upland_pitch = !flat_tag && b.region == Region::Upland && h < 22.0f &&
                        (((style == BuildingStyle::Apartment || style == BuildingStyle::Office || style == BuildingStyle::House ||
                           style == BuildingStyle::Shed) && area < 2500.0f) ||
                         (style == BuildingStyle::Industrial && area < 1400.0f));
    if (b.roof_style >= 0 && !flat_tag && !pitched_tag) {
        // The landscape file's roofs: pitched on houses, small blocks, sheds and barns (as in the Eifel),
        // flat, or a share of them pitched.
        bool candidate = h < 22.0f && (((style == BuildingStyle::Apartment || style == BuildingStyle::Office ||
                                         style == BuildingStyle::House || style == BuildingStyle::Shed) && area < 2500.0f) ||
                                       (style == BuildingStyle::Industrial && area < 1400.0f));
        upland_pitch = false;
        want_pitch = false;
        if (candidate && (b.roof_style == 0 || (b.roof_style == 2 && unit(hash3(hseed, 0x9u, 0x7e1u)) < b.pitched_share))) {
            want_pitch = true;
            if (style != BuildingStyle::House && style != BuildingStyle::Shed) bd.roof = roof_color(h2, true);
        } else if (style == BuildingStyle::House || style == BuildingStyle::Shed) {
            bd.roof = flat_roof(h2);
        }
    }
    if (upland_pitch) {
        want_pitch = true;
        bd.roof = roof_color(h2, true);
    }
    if (style == BuildingStyle::Tower) want_pitch = false;
    if (style == BuildingStyle::Church) want_pitch = true;
    if (want_pitch && rectish && hs > 1.5f && hs < 12.0f) {
        // Slate country builds steeper roofs.
        f32 k = b.region == Region::Upland || b.region == Region::North ? 0.85f : 0.62f;
        if (style == BuildingStyle::Industrial) k = 0.45f;  // barns and halls: lower roofs
        bd.ridge = Clamp(hs * (style == BuildingStyle::Church ? 1.1f : k), 1.0f, style == BuildingStyle::Church ? 9.0f : 5.5f);
        bd.ridge_dir = ax;
        // Churches: a square tower at one end of the nave, on the side away from the hash.
        if (style == BuildingStyle::Church && hl > 4.0f) {
            bd.tower = Clamp(hs * 1.15f, 3.5f, 8.0f);
            f32 end = (h1 & 1u) ? 1.0f : -1.0f;
            bd.tower_c = rc + ax * (end * (hl - bd.tower * 0.5f));
        }
    }
    if (style == BuildingStyle::Church && !bd.ridge) bd.style = style = BuildingStyle::House;
    // Garages: doors on the edge facing door_towards (the pit lane or the track).
    if (style == BuildingStyle::Garage) {
        if (door_edge_hint >= 0) {
            bd.door_edge = area > 0.0f ? door_edge_hint : door_edge_hint;
        } else {
            f32 best = 1e30f;
            for (u32 i = 0; i < n; i++) {
                Vec2 m = (p[i] + p[(i + 1) % n]) * 0.5f;
                f32 dd = distance(m, door_towards);
                if (distance(p[i], p[(i + 1) % n]) > 6.0f && dd < best) {
                    best = dd;
                    bd.door_edge = (i32)i;
                }
            }
        }
    }
    s.buildings.push(bd);
    u32 idx = s.buildings.count - 1;
    b.add_to_chunk(c, idx, &SceneryChunk::buildings);
    for (Grid8& g : mask_grids(s)) fill_poly1(g, p, n, SCENERY_BUILT);
    if (style == BuildingStyle::Tower) {
        // A castle keep stands in an open courtyard inside its curtain wall, on a clearing on its hill top.
        Vec2 ring[16];
        f32 rr = scenery_keep_wall_radius(bd) + 70.0f;
        s.keeps.push(c);
        for (int k = 0; k < 16; k++) ring[k] = c + Vec2(cosf((f32)k * 0.3926991f), sinf((f32)k * 0.3926991f)) * rr;
        for (Grid8& g : mask_grids(s)) fill_poly1(g, ring, 16, SCENERY_BUILT);
    }
    return true;
}

// Nearest point of the map's pit lanes to q (or q itself if there are none).
Vec2 nearest_pit_point(const Builder& b, Vec2 q) {
    const CircuitDetail& d = *b.d;
    f32 best = 1e30f;
    Vec2 out = q;
    for (const DetailShape& sh : d.shapes) {
        if (sh.layer != DetailLayer::PitLane) continue;
        for (u32 i = 0; i < sh.count; i++) {
            Vec2 p = b.tr(d.pts[sh.first + i]);
            f32 dd = length_sq(p - q);
            if (dd < best) {
                best = dd;
                out = p;
            }
        }
    }
    if (best > 1e29f) {
        TrackPos tp = track_locate(b.w, track_to_world(q), TRACK_NO_HINT);
        Vec3 pos;
        track_frame(b.w, tp.s, &pos, nullptr, nullptr);
        out = world_to_track(pos);
    }
    return out;
}

void build_buildings(Builder& b) {
    const CircuitDetail& d = *b.d;
    Array<Vec2> fp;
    u32 k = 0;
    for (const DetailShape& sh : d.shapes) {
        k++;
        bool pit = sh.layer == DetailLayer::PitBuilding;
        if (!(sh.layer == DetailLayer::Building || pit) || !sh.area) continue;
        fp.clear();
        for (u32 i = 0; i < sh.count; i++) {
            Vec2 q = b.tr(d.pts[sh.first + i]);
            if (fp.count && distance(fp[fp.count - 1], q) < 0.3f) continue;
            fp.push(q);
        }
        if (fp.count < 3) continue;
        f32 area = fabsf(polygon_area(fp.data, fp.count));
        Str t = b.type(sh.type);
        f32 h = sh.h > 0.5f ? Min(sh.h, 320.0f) : (pit ? 8.0f : 6.0f * b.height_scale);
        BuildingStyle st = style_of(t, area, h, pit);
        if (st == BuildingStyle::Canopy && sh.h <= 0.5f) h = 4.5f;
        Vec2 c(0, 0);
        for (Vec2 q : fp) c += q;
        c = c / (f32)fp.count;
        Vec2 towards = pit ? nearest_pit_point(b, c) : c;
        // Low parts of a castle or a ruin: bare stone walls without a roof.
        bool ruin = st != BuildingStyle::Tower && (str_eq(t, "castle") || str_eq(t, "ruins"));
        if (add_building(b, fp.data, fp.count, h, st, ruin ? Str("flat") : b.type(sh.sub), hash3(k, sh.first, 0xb1d9u), -1, towards) && ruin)
            b.s.buildings[b.s.buildings.count - 1].wall = b.s.buildings[b.s.buildings.count - 1].roof = pick(STONE, 3, k);
    }
}

// ---- Grandstands

bool add_stand(Builder& b, Vec2 f0, Vec2 f1, Vec2 back, f32 depth, f32 top, bool roof, u32 hseed) {
    Scenery& s = b.s;
    const u8 bits = SCENERY_CORRIDOR | SCENERY_STRUCTURE | SCENERY_BUILT;
    // Move the front back until it is clear of the corridor (at most half the depth).
    for (int tries = 0;; tries++) {
        Vec2 pts[4] = {f0, f1, f1 + back * depth, f0 + back * depth};
        bool bad = any_blocked(s, pts, 4, bits);
        for (int k = 1; k < 4 && !bad; k++) bad = blocked(s, lerp(f0, f1, (f32)k / 4.0f), bits);
        if (!bad) break;
        if (tries >= 12 || depth < 6.0f) return false;
        f0 += back;
        f1 += back;
        depth -= 1.0f;
    }
    if (distance(f0, f1) < 6.0f) return false;
    SceneryStand st;
    st.f0 = f0;
    st.f1 = f1;
    st.back = back;
    st.depth = depth;
    f32 gmin = 1e30f;
    Vec2 corners[4] = {f0, f1, f1 + back * depth, f0 + back * depth};
    for (Vec2 q : corners) gmin = Min(gmin, ground(s, q));
    st.base = gmin - 0.2f;
    st.top = Clamp(top, 2.5f, 40.0f);
    st.roof = roof;
    u32 h = hash3(hseed, 3u, 0x5eedu) % 5u;
    st.seat[0] = SEATS[h][0];
    st.seat[1] = SEATS[h][1];
    s.stands.push(st);
    b.add_to_chunk((f0 + f1) * 0.5f + back * (depth * 0.5f), s.stands.count - 1, &SceneryChunk::stands);
    for (Grid8& g : mask_grids(s)) fill_poly1(g, corners, 4, SCENERY_BUILT);
    return true;
}

void build_stands(Builder& b) {
    const CircuitDetail& d = *b.d;
    Array<Vec2> fp;
    u32 k = 0;
    for (const DetailShape& sh : d.shapes) {
        k++;
        if (sh.layer != DetailLayer::Grandstand || !sh.area) continue;
        fp.clear();
        for (u32 i = 0; i < sh.count; i++) fp.push(b.tr(d.pts[sh.first + i]));
        Vec2 c, ax;
        f32 hl = 0, hs = 0;
        min_rect(fp.data, fp.count, &c, &ax, &hl, &hs);
        if (hl < 3.0f || hs < 1.5f) continue;
        Vec2 v = perp(ax);
        // Front: the side nearest the track (a long side, unless the stand is about square).
        Vec2 mids[4] = {c + v * hs, c - v * hs, c + ax * hl, c - ax * hl};
        f32 best = 1e30f;
        int front = 0;
        int sides = hl > hs * 1.3f ? 2 : 4;
        for (int i = 0; i < sides; i++) {
            TrackPos tp = track_locate(b.w, track_to_world(mids[i]), TRACK_NO_HINT);
            f32 dd = fabsf(tp.lateral);
            if (dd < best) {
                best = dd;
                front = i;
            }
        }
        Vec2 fdir = front < 2 ? ax : v, back = front == 0 ? -v : front == 1 ? v : front == 2 ? -ax : ax;
        f32 half_len = front < 2 ? hl : hs, depth = front < 2 ? hs * 2.0f : hl * 2.0f;
        Vec2 f0 = mids[front] - fdir * half_len, f1 = mids[front] + fdir * half_len;
        f32 top = sh.h > 1.0f ? sh.h - 3.0f : depth * 0.55f;
        add_stand(b, f0, f1, back, depth, top, depth >= 7.0f, hash3(k, 0x77u, 0x31u));
    }
}

// ---- Trees from the map

// How a landscape file's species looks: the tree mesh it uses, its size and its leaves' tint.
struct SpeciesLook {
    TreeKind kind;
    f32 height, width;
    f32 r, g, b;
};
const SpeciesLook SPECIES_LOOK[(int)TreeSpecies::Count] = {
    {TreeKind::Conifer, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f},    // spruce
    {TreeKind::Conifer, 1.00f, 1.08f, 0.92f, 0.96f, 1.00f},    // fir: a little wider and darker
    {TreeKind::Pine, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f},       // pine: bare trunk, crown on top
    {TreeKind::Broadleaf, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f},  // beech
    {TreeKind::Broadleaf, 0.92f, 1.12f, 0.95f, 0.95f, 0.90f},  // oak: broad, darker
    {TreeKind::Broadleaf, 0.95f, 0.72f, 1.15f, 1.12f, 0.95f},  // birch: slim, light
    {TreeKind::Broadleaf, 1.25f, 0.45f, 1.05f, 1.08f, 0.95f},  // poplar: tall and narrow
    {TreeKind::Broadleaf, 1.05f, 1.15f, 1.05f, 1.05f, 0.95f},  // plane
    {TreeKind::Palm, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f},       // palm
    {TreeKind::Conifer, 0.85f, 0.48f, 0.85f, 0.92f, 0.85f},    // cypress: a dark column
    {TreeKind::Broadleaf, 0.50f, 0.85f, 1.12f, 1.00f, 1.18f},  // olive: small, grey-green
    {TreeKind::Broadleaf, 1.20f, 0.78f, 1.20f, 0.96f, 1.40f},  // eucalyptus: tall, open, blue-grey
    {TreeKind::Broadleaf, 0.90f, 1.05f, 1.00f, 1.00f, 0.95f},  // maple
    {TreeKind::Bush, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f},       // scrub
    {TreeKind::Bush, 0.80f, 0.55f, 0.90f, 1.00f, 0.90f},       // cactus
};

enum SpeciesGroup { GROUP_NEEDLE, GROUP_BROAD, GROUP_PALM, GROUP_LOW };
SpeciesGroup group_of(TreeSpecies k) {
    TreeKind kind = SPECIES_LOOK[(int)k].kind;
    return kind == TreeKind::Conifer || kind == TreeKind::Pine ? GROUP_NEEDLE
           : kind == TreeKind::Broadleaf                       ? GROUP_BROAD
           : kind == TreeKind::Palm                            ? GROUP_PALM
                                                               : GROUP_LOW;
}
f32 group_share(const Scenery& s, SpeciesGroup g) {
    f32 sum = 0;
    for (const LandscapeSpecies& sp : s.species)
        if (group_of(sp.kind) == g) sum += sp.share;
    return sum;
}

// A species of the group, weighted by the shares (Count when the file has none in it).
TreeSpecies pick_species(const Scenery& s, SpeciesGroup g, u32 h) {
    f32 total = group_share(s, g);
    if (total <= 0.0f) return TreeSpecies::Count;
    f32 r = unit(h) * total;
    TreeSpecies last = TreeSpecies::Count;
    for (const LandscapeSpecies& sp : s.species) {
        if (group_of(sp.kind) != g) continue;
        last = sp.kind;
        if (r < sp.share) return sp.kind;
        r -= sp.share;
    }
    return last;
}

// Size and tint of a species on a tree made for its mesh kind.
void apply_species(SceneryTree* t, TreeSpecies k) {
    if (k == TreeSpecies::Count) return;
    const SpeciesLook& l = SPECIES_LOOK[(int)k];
    t->height *= l.height;
    t->width *= l.width;
    u32 c = t->color;
    auto ch = [](u32 v, f32 f) { return (u32)Clamp((f32)v * f + 0.5f, 0.0f, 255.0f); };
    t->color = ch(c & 255u, l.r) | (ch((c >> 8) & 255u, l.g) << 8) | (ch((c >> 16) & 255u, l.b) << 16) | (c & 0xFF000000u);
}

TreeKind pick_kind(const Scenery& s, u32 h, bool wood, u8 leaf) {
    f32 r = unit(h);
    if (wood) {
        if (leaf == 1) return r < 0.9f ? TreeKind::Conifer : TreeKind::Broadleaf;
        if (leaf == 2) return r < 0.95f ? TreeKind::Broadleaf : TreeKind::Conifer;
        if (leaf == 3) return r < Max(0.5f, s.conifer_share) ? TreeKind::Conifer : TreeKind::Broadleaf;
        return r < s.conifer_share ? TreeKind::Conifer : TreeKind::Broadleaf;
    }
    if (r < s.palm_share) return TreeKind::Palm;
    return unit(h * 0x9e3779b9u) < s.conifer_share * 0.5f ? TreeKind::Conifer : TreeKind::Broadleaf;
}

// A tree of the landscape file's species: the kind as pick_kind decides it (conifer_share and palm_share
// come from the species), then a species of that kind. low: scrub land (bushes).
TreeSpecies pick_tree_species(const Scenery& s, u32 h, bool wood, u8 leaf, bool low, TreeKind* kind) {
    if (low) {
        // Scrub land: mostly the file's low species (or bushes), some of its trees.
        if (rnd(h, 14, 0x9u) < 0.8f) {
            *kind = TreeKind::Bush;
            return pick_species(s, GROUP_LOW, hash3(h, 16u, 0xdu));
        }
    } else if (!wood && unit(hash3(h, 17u, 0xfu)) < group_share(s, GROUP_LOW)) {
        // Open land: the file's scrub and cacti among the scattered trees.
        *kind = TreeKind::Bush;
        return pick_species(s, GROUP_LOW, hash3(h, 16u, 0xdu));
    }
    *kind = pick_kind(s, hash3(h, 15u, 0xbu), wood, leaf);
    SpeciesGroup g = *kind == TreeKind::Conifer ? GROUP_NEEDLE : *kind == TreeKind::Palm ? GROUP_PALM : GROUP_BROAD;
    TreeSpecies k = pick_species(s, g, hash3(h, 18u, 0x11u));
    if (k != TreeSpecies::Count) *kind = SPECIES_LOOK[(int)k].kind;  // pines: their own mesh
    if (k == TreeSpecies::Count && wood) {
        // Woods of a kind the file does not list (a map's leaf tag): its other trees.
        k = pick_species(s, g == GROUP_NEEDLE ? GROUP_BROAD : GROUP_NEEDLE, hash3(h, 18u, 0x11u));
        if (k == TreeSpecies::Count) k = pick_species(s, GROUP_PALM, hash3(h, 18u, 0x11u));
        if (k != TreeSpecies::Count) *kind = SPECIES_LOOK[(int)k].kind;
    }
    return k;
}

// A tree's tint times the landscape's crown factor.
u32 tint_color(u32 c, Vec3 k) {
    if (k.x == 1.0f && k.y == 1.0f && k.z == 1.0f) return c;
    auto ch = [](u32 v, f32 f) { return (u32)Clamp((f32)v * f + 0.5f, 0.0f, 255.0f); };
    return ch(c & 255u, k.x) | (ch((c >> 8) & 255u, k.y) << 8) | (ch((c >> 16) & 255u, k.z) << 16) | (c & 0xFF000000u);
}

SceneryTree make_tree(TreeKind kind, Vec3 pos, u32 h, bool wood) {
    SceneryTree t;
    t.kind = kind;
    t.pos = pos;
    f32 a = rnd(h, 1, 0x11u), bb = rnd(h, 2, 0x13u), c = rnd(h, 3, 0x17u), e = rnd(h, 4, 0x19u);
    t.yaw = a * 6.2831853f;
    switch (kind) {
        case TreeKind::Broadleaf:
            t.height = wood ? 13.0f + 8.0f * bb : 8.0f + 8.0f * bb;
            t.width = Min(t.height * (0.52f + 0.22f * c), 13.0f);
            break;
        case TreeKind::Conifer:
            t.height = wood ? 15.0f + 10.0f * bb : 9.0f + 9.0f * bb;
            t.width = t.height * (0.30f + 0.10f * c);
            break;
        case TreeKind::Palm:
            t.height = 7.0f + 7.0f * bb;
            t.width = 6.0f + 2.5f * c;
            break;
        case TreeKind::Pine:
            t.height = wood ? 14.0f + 8.0f * bb : 8.0f + 8.0f * bb;
            t.width = t.height * (0.42f + 0.22f * c);
            break;
        case TreeKind::Bush:
            t.height = 1.3f + 1.8f * bb;
            t.width = t.height * (1.1f + 0.6f * c);
            break;
        default: break;
    }
    // Foliage tint: brightness and a little warmth / coolness.
    f32 k = 0.80f + 0.32f * e;
    f32 warm = (rnd(h, 5, 0x23u) - 0.5f) * 0.16f;
    Vec3 col(k * (1.0f + warm), k, k * (1.0f - warm * 1.4f));
    auto ch = [](f32 v) { return (u32)Clamp(v * 230.0f, 0.0f, 255.0f); };
    t.color = ch(col.x) | (ch(col.y) << 8) | (ch(col.z) << 16) | 0xFF000000u;
    t.rank = (u8)(hash3(h, 6u, 0x29u) >> 24);
    return t;
}

bool tree_spot_free(const Scenery& s, Vec2 q, f32 crown) {
    if (blocked(s, q, SCENERY_ANY | SCENERY_TV_VIEW)) return false;
    f32 r = crown * 0.35f;
    const Vec2 o[4] = {Vec2(r, 0), Vec2(-r, 0), Vec2(0, r), Vec2(0, -r)};
    for (Vec2 v : o)
        if (blocked(s, q + v, SCENERY_CORRIDOR | SCENERY_STRUCTURE | SCENERY_BUILT | SCENERY_TV_VIEW)) return false;
    return true;
}

void add_fixed_tree(Builder& b, Vec2 q, u32 h, bool row) {
    Scenery& s = b.s;
    TreeKind kind = pick_kind(s, h, false, 0);
    TreeSpecies sp = TreeSpecies::Count;
    if (s.species.count) {
        // Rows and single trees: the file's trees (no scrub).
        SpeciesGroup g = kind == TreeKind::Conifer ? GROUP_NEEDLE : kind == TreeKind::Palm ? GROUP_PALM : GROUP_BROAD;
        sp = pick_species(s, g, hash3(h, 18u, 0x11u));
        if (sp != TreeSpecies::Count) kind = SPECIES_LOOK[(int)sp].kind;
    }
    SceneryTree t = make_tree(kind, Vec3(0, 0, 0), h, false);
    apply_species(&t, sp);
    t.height *= s.tree_height;
    t.width *= s.tree_height;
    t.color = tint_color(t.color, s.crown_tint);
    if (!tree_spot_free(s, q, t.width)) return;
    Vec3 pos = track_to_world(q);
    pos.y = ground(s, q) - 0.15f;
    t.pos = pos;
    t.rank = row ? (u8)(t.rank / 3) : t.rank;  // rows stay longer at lower densities
    s.trees.push(t);
    b.add_to_chunk(q, s.trees.count - 1, &SceneryChunk::trees);
}

void build_map_trees(Builder& b) {
    const CircuitDetail& d = *b.d;
    Array<Vec2> tmp, rs;
    u32 k = 0;
    for (const DetailShape& sh : d.shapes) {
        k++;
        if (sh.layer != DetailLayer::TreeRow) continue;
        tmp.clear();
        for (u32 i = 0; i < sh.count; i++) tmp.push(b.tr(d.pts[sh.first + i]));
        f32 spacing = 7.0f + 3.0f * rnd(k, 1, 0x71u);
        resample(tmp, spacing, &rs);
        for (u32 i = 0; i < rs.count; i++) add_fixed_tree(b, rs[i], hash3(k, i, 0x7177u), true);
    }
    for (u32 i = 0; i < d.tree_points.count; i++) add_fixed_tree(b, b.tr(d.tree_points[i]), hash3(i, 0x5151u, 0x7173u), false);
}

void build_leaf_raster(Builder& b) {
    const CircuitDetail& d = *b.d;
    Vec2 mn = b.tr(d.area_min), mx = b.tr(d.area_max);
    if (!(mx.x > mn.x && mx.y > mn.y)) return;
    b.leaf.origin = mn;
    b.leaf.cell = 16.0f;
    b.leaf.w = (i32)ceilf((mx.x - mn.x) / 16.0f);
    b.leaf.h = (i32)ceilf((mx.y - mn.y) / 16.0f);
    b.leaf_cells.resize((u32)(b.leaf.w * b.leaf.h));
    for (u8& v : b.leaf_cells) v = 0;
    b.leaf.cells = &b.leaf_cells;
    b.leaf.or_bits = false;
    Array<Vec2> ring;
    u16 needle = circuit_detail_find_type(d, "needleleaved"), broad = circuit_detail_find_type(d, "broadleaved"),
        mixed = circuit_detail_find_type(d, "mixed");
    for (const DetailShape& sh : d.shapes) {
        if (sh.layer != DetailLayer::TreeArea || !sh.sub) continue;
        u8 v = sh.sub == needle ? 1 : sh.sub == broad ? 2 : sh.sub == mixed ? 3 : 0;
        if (!v) continue;
        ring.clear();
        for (u32 i = 0; i < sh.count; i++) ring.push(b.tr(d.pts[sh.first + i]));
        fill_poly1(b.leaf, ring.data, ring.count, v);
    }
}

// ---- Our own kit (drawn and generated tracks; real circuits without stands or a pit building)

struct Frame {
    Vec2 p, dir;
    u32 i;
};

Frame frame_at(const TrackWorld& w, f32 s) {
    Vec3 pos, fwd, right;
    track_frame(w, s, &pos, &fwd, &right);
    Frame f;
    f.p = world_to_track(pos);
    f.dir = normalize(Vec2(fwd.x, -fwd.z));
    f.i = index_at(w, s);
    return f;
}

f32 edge_over(const TrackWorld& w, f32 s0, f32 s1, int sd) {
    f32 e = w.half_width + TRACK_KERB_W;
    for (f32 s = s0; s <= s1; s += 4.0f) e = Max(e, side_edge(w, index_at(w, s), sd));
    return e;
}

// A row of garages along the track before the start line, with an apron in front.
void kit_pit_building(Builder& b, int sd) {
    Scenery& s = b.s;
    const TrackWorld& w = b.w;
    bool kart = w.kind == TrackKind::Kart;
    f32 seg = 20.0f;
    u32 count = kart ? 2 : 7;
    f32 depth = kart ? 10.0f : 15.0f, height = kart ? 4.5f : 7.5f, apron = kart ? 7.0f : 12.0f;
    f32 placed0 = 1e30f, placed1 = -1e30f;
    for (u32 k = 0; k < count; k++) {
        f32 sa = -30.0f - seg * (f32)(k + 1), sb = sa + seg;
        if (!w.closed && sa < -w.s0 + 5.0f) break;
        f32 e = edge_over(w, sa, sb, sd) + 1.0f;
        Frame fa = frame_at(w, sa), fb = frame_at(w, sb);
        Vec2 na = sd ? right_of(fa.dir) : -right_of(fa.dir), nb = sd ? right_of(fb.dir) : -right_of(fb.dir);
        Vec2 q[4] = {fa.p + na * (e + apron), fb.p + nb * (e + apron), fb.p + nb * (e + apron + depth), fa.p + na * (e + apron + depth)};
        f32 g0 = 1e30f, g1 = -1e30f;
        for (Vec2 x : q) {
            f32 gh = ground(s, x);
            g0 = Min(g0, gh);
            g1 = Max(g1, gh);
        }
        if (g1 - g0 > 3.0f || any_blocked(s, q, 4, SCENERY_ANY)) continue;
        if (add_building(b, q, 4, height, BuildingStyle::Garage, Str(), hash3(k, 0x9172u, 0x13u), -1, (fa.p + fb.p) * 0.5f)) {
            placed0 = Min(placed0, sa);
            placed1 = Max(placed1, sb);
        }
    }
    if (placed0 > placed1) return;
    // The apron (pit lane) between the barrier and the garages.
    RawLine rl;
    rl.kind = SceneryLineKind::PitLane;
    rl.half_w = apron * 0.5f - 0.6f;
    rl.color = rgba(236, 236, 240);
    Array<f32> y;
    for (f32 sx = placed0; sx <= placed1 + 0.01f; sx += 4.0f) {
        Frame f = frame_at(w, sx);
        f32 e = edge_over(w, sx - 4.0f, sx + 4.0f, sd) + 1.0f;
        Vec2 n = sd ? right_of(f.dir) : -right_of(f.dir);
        rl.p.push(f.p + n * (e + apron * 0.5f));
    }
    y.resize(rl.p.count);
    for (u32 k = 0; k < rl.p.count; k++) y[k] = ground(s, rl.p[k]) + 0.12f;
    emit_line(b, rl, y, SCENERY_CORRIDOR | SCENERY_STRUCTURE | SCENERY_BUILT);
}

// A stand along the track between lap distances s0 and s1 (its front follows the straight line between
// the two ends).
bool kit_stand(Builder& b, f32 s0, f32 s1, int sd, f32 gap, f32 depth, f32 top, bool roof, u32 seed) {
    const TrackWorld& w = b.w;
    Frame fa = frame_at(w, s0), fb = frame_at(w, s1);
    f32 e = edge_over(w, s0, s1, sd) + gap;
    Vec2 na = sd ? right_of(fa.dir) : -right_of(fa.dir), nb = sd ? right_of(fb.dir) : -right_of(fb.dir);
    Vec2 f0 = fa.p + na * e, f1 = fb.p + nb * e;
    Vec2 along = f1 - f0;
    if (length(along) < 10.0f) return false;
    Vec2 back = normalize(sd ? right_of(normalize(along)) : -right_of(normalize(along)));
    if (dot(back, na + nb) < 0.0f) back = -back;
    return add_stand(b, sd ? f0 : f1, sd ? f1 : f0, back, depth, top, roof, seed);
}

void kit_track(Builder& b, bool want_pit, bool want_stands) {
    const TrackWorld& w = b.w;
    if (w.kind == TrackKind::Rally) return;
    bool kart = w.kind == TrackKind::Kart;
    // The pit side: the side with more free space before the line.
    f32 free_l = 0, free_r = 0;
    for (f32 s = -170.0f; s <= 0.0f; s += 10.0f) {
        u32 i = index_at(w, s);
        free_l += w.side[0][i].limit;
        free_r += w.side[1][i].limit;
    }
    int pit_side = free_r >= free_l ? 1 : 0;
    if (want_pit) kit_pit_building(b, pit_side);
    if (!want_stands) return;
    f32 depth = kart ? 8.0f : 14.0f, top = kart ? 4.0f : 10.0f;
    kit_stand(b, -70.0f, -10.0f, 1 - pit_side, 3.0f, depth, top, !kart, 1);
    kit_stand(b, 0.0f, 60.0f, 1 - pit_side, 3.0f, depth, top, !kart, 2);
    if (kart || !w.closed) return;
    // The outside of the two sharpest corners (away from the start).
    struct C {
        f32 s, turn;
    };
    C best[2] = {{0, 0}, {0, 0}};
    for (f32 s = 200.0f; s < w.length - 200.0f; s += 10.0f) {
        Frame f0 = frame_at(w, s - 30.0f), f1 = frame_at(w, s + 30.0f);
        f32 turn = cross(f0.dir, f1.dir);
        f32 a = fabsf(turn);
        for (int k = 0; k < 2; k++)
            if (a > fabsf(best[k].turn)) {
                bool near_other = k == 1 && fabsf(s - best[0].s) < 300.0f;
                if (k == 0 && fabsf(s - best[0].s) >= 300.0f) best[1] = best[0];
                if (!near_other) best[k] = C{s, turn};
                break;
            }
    }
    for (int k = 0; k < 2; k++) {
        if (fabsf(best[k].turn) < 0.3f) continue;
        int outside = best[k].turn > 0.0f ? 1 : 0;  // a left turn (positive) has its outside on the right
        kit_stand(b, best[k].s - 22.0f, best[k].s + 22.0f, outside, 5.0f, 12.0f, 8.0f, true, 10 + (u32)k);
    }
}

// ---- Every track: the gantry, marshal posts, catch fences

void build_gantry(Builder& b) {
    const TrackWorld& w = b.w;
    Vec3 pos, fwd, right;
    track_frame(w, 0.0f, &pos, &fwd, &right);
    u32 i = index_at(w, 0.0f);
    SceneryProp pr;
    pr.kind = PropKind::Gantry;
    pr.pos = pos;
    pr.right = right;
    auto span = [&](int sd) {
        const TrackSide& t = w.side[sd][i];
        return t.wall > 0.0f ? t.wall + TRACK_WALL_T + 0.6f : w.half_width + TRACK_KERB_W + 2.5f;
    };
    pr.span_l = span(0);
    pr.span_r = span(1);
    b.s.props.push(pr);
    b.add_to_chunk(world_to_track(pos), b.s.props.count - 1, &SceneryChunk::props);
}

void build_marshal_posts(Builder& b) {
    const TrackWorld& w = b.w;
    Scenery& s = b.s;
    if (w.kind != TrackKind::Circuit || !w.closed) return;
    u32 k = 0;
    for (f32 sl = 160.0f; sl < w.length - 80.0f; sl += 320.0f, k++) {
        u32 i = index_at(w, sl);
        for (int t = 0; t < 2; t++) {
            int sd = (int)((k + (u32)t) & 1u);
            if (w.side[sd][i].wall <= 0.0f) continue;
            Vec2 n = side_normal(w, i, sd);
            Vec2 q = w.pts[i] + n * (side_edge(w, i, sd) + 2.6f);
            Vec2 a = perp(n);
            Vec2 box[4] = {q + a * 1.4f + n * 1.4f, q - a * 1.4f + n * 1.4f, q - a * 1.4f - n * 1.4f, q + a * 1.4f - n * 1.4f};
            if (any_blocked(s, box, 4, SCENERY_ANY)) continue;
            SceneryProp pr;
            pr.kind = PropKind::MarshalPost;
            pr.pos = track_to_world(q);
            pr.pos.y = ground(s, q) - 0.1f;
            pr.right = track_dir_to_world(n);
            s.props.push(pr);
            b.add_to_chunk(q, s.props.count - 1, &SceneryChunk::props);
            for (Grid8& g : mask_grids(s)) fill_poly1(g, box, 4, SCENERY_BUILT);
            break;
        }
    }
}

void build_catch_fences(Builder& b) {
    const TrackWorld& w = b.w;
    Scenery& s = b.s;
    if (w.kind == TrackKind::Rally || !w.walls.count) return;
    Array<u8> want;
    want.resize(w.walls.count);
    for (u32 k = 0; k < w.walls.count; k++) {
        const TrackWallSeg& ws = w.walls[k];
        Vec2 m = (ws.a + ws.b) * 0.5f;
        bool yes = false;
        for (const SceneryStand& st : s.stands) {
            Vec2 ab = st.f1 - st.f0;
            f32 t = Clamp(dot(m - st.f0, ab) / Max(dot(ab, ab), 1e-6f), 0.0f, 1.0f);
            if (distance(m, st.f0 + ab * t) < 32.0f) {
                yes = true;
                break;
            }
        }
        if (!yes && w.closed) {
            TrackPos tp = track_locate(w, track_to_world(m), TRACK_NO_HINT);
            f32 sd = tp.s > w.length * 0.5f ? w.length - tp.s : tp.s;
            yes = sd < 230.0f;
        }
        want[k] = yes ? 1 : 0;
    }
    Array<f32> y;
    u32 k = 0;
    while (k < w.walls.count) {
        if (!want[k]) {
            k++;
            continue;
        }
        RawLine rl;
        rl.kind = SceneryLineKind::CatchFence;
        rl.half_w = 0.05f;
        rl.height = 3.2f;
        rl.color = rgba(150, 156, 160);
        y.clear();
        const TrackWallSeg& w0 = w.walls[k];
        rl.p.push((w0.a + w0.a2) * 0.5f);
        y.push(w0.ya + TRACK_WALL_H);
        while (k < w.walls.count && want[k]) {
            const TrackWallSeg& ws = w.walls[k];
            Vec2 pb = (ws.b + ws.b2) * 0.5f;
            if (distance(rl.p[rl.p.count - 1], (ws.a + ws.a2) * 0.5f) > 0.5f) break;
            rl.p.push(pb);
            y.push(ws.yb + TRACK_WALL_H);
            k++;
            if (ws.cap_b) break;
        }
        if (rl.p.count >= 2) emit_line(b, rl, y, SCENERY_STRUCTURE);
        if (rl.p.count < 2) k++;
    }
}

}  // namespace

// ---------------------------------------------------------------------------------------------

u8 scenery_mask_at(const Scenery& s, Vec2 q) {
    i32 x = (i32)floorf((q.x - s.mask_origin.x) / s.mask_cell), y = (i32)floorf((q.y - s.mask_origin.y) / s.mask_cell);
    if (x >= 0 && y >= 0 && x < s.mask_w && y < s.mask_h) return s.mask[(u32)(y * s.mask_w + x)];
    if (!s.cmask.count) return 0;
    x = (i32)floorf((q.x - s.cmask_origin.x) / s.cmask_cell);
    y = (i32)floorf((q.y - s.cmask_origin.y) / s.cmask_cell);
    if (x < 0 || y < 0 || x >= s.cmask_w || y >= s.cmask_h) return 0;
    return s.cmask[(u32)(y * s.cmask_w + x)];
}

void scenery_chunk_of(const Scenery& s, Vec2 q, i32* cx, i32* cy) {
    *cx = Clamp((i32)floorf((q.x - s.origin.x) / SCENERY_CHUNK), 0, Max(s.cw - 1, 0));
    *cy = Clamp((i32)floorf((q.y - s.origin.y) / SCENERY_CHUNK), 0, Max(s.ch - 1, 0));
}

void scenery_chunk_rect(const Scenery& s, i32 cx, i32 cy, Vec2* mn, Vec2* mx) {
    *mn = s.origin + Vec2((f32)cx, (f32)cy) * SCENERY_CHUNK;
    *mx = *mn + Vec2(SCENERY_CHUNK, SCENERY_CHUNK);
}

void scenery_build(const TrackWorld& w, const CircuitDetail* detail, Scenery* out) {
    *out = Scenery();
    Scenery& s = *out;
    s.world = &w;
    s.seed = w.terrain.seed ^ 0x5ce4e7u;
    bool real = detail && detail->valid && w.terrain.mode == TerrainMode::Real;
    s.real = real;
    Builder b(s, w, real ? detail : nullptr);
    b.region = region_of(b.d);
    if (real && w.terrain.landscape == TerrainLandscape::ForestHills && (b.region == Region::North || b.region == Region::Central))
        b.region = Region::Upland;

    // Chunks over the terrain's main area.
    Vec2 amin = w.terrain.area_min, amax = w.terrain.area_max;
    if (!(amax.x > amin.x && amax.y > amin.y)) {
        amin = w.min - Vec2(600, 600);
        amax = w.max + Vec2(600, 600);
    }
    s.origin = amin;
    s.cw = Max(1, (i32)ceilf((amax.x - amin.x) / SCENERY_CHUNK));
    s.ch = Max(1, (i32)ceilf((amax.y - amin.y) / SCENERY_CHUNK));
    s.chunks.resize((u32)(s.cw * s.ch));

    // The fine mask covers the main detail area (cells grow on very large maps); with wide surroundings a
    // coarse mask covers the rest.
    Vec2 fmin = amin, fmax = amax;
    if (real && detail->has_wide) {
        Vec2 a = b.tr(detail->area_min), c = b.tr(detail->area_max);
        fmin = Vec2(Max(Min(a.x, c.x), amin.x), Max(Min(a.y, c.y), amin.y));
        fmax = Vec2(Min(Max(a.x, c.x), amax.x), Min(Max(a.y, c.y), amax.y));
        f32 cext = Max(amax.x - amin.x, amax.y - amin.y);
        s.cmask_cell = Max(8.0f, cext / 3072.0f);
        s.cmask_origin = amin;
        s.cmask_w = (i32)ceilf((amax.x - amin.x) / s.cmask_cell);
        s.cmask_h = (i32)ceilf((amax.y - amin.y) / s.cmask_cell);
        s.cmask.resize((u32)(s.cmask_w * s.cmask_h));
        memset(s.cmask.data, 0, s.cmask.count);
    }
    f32 ext = Max(fmax.x - fmin.x, fmax.y - fmin.y);
    s.mask_cell = Max(SCENERY_MASK_CELL, ext / 4096.0f);
    s.mask_origin = fmin;
    s.mask_w = (i32)ceilf((fmax.x - fmin.x) / s.mask_cell);
    s.mask_h = (i32)ceilf((fmax.y - fmin.y) / s.mask_cell);
    s.mask.resize((u32)(s.mask_w * s.mask_h));
    memset(s.mask.data, 0, s.mask.count);
    mask_corridor(b);

    // Climate.
    switch (b.region) {
        case Region::Desert: s.palm_share = 0.65f; s.conifer_share = 0.05f; break;
        case Region::Tropical: s.palm_share = 0.40f; s.conifer_share = 0.05f; break;
        case Region::Mediterranean: s.palm_share = 0.10f; s.conifer_share = 0.35f; break;
        default: {
            f32 lat = detail ? (f32)fabs(detail->lat) : 47.0f;
            s.palm_share = 0.0f;
            s.conifer_share = Clamp((lat - 30.0f) / 45.0f, 0.12f, 0.5f);
        }
    }
    if (real && fabs(detail->lat) > 32.0 && fabs(detail->lat) < 40.0 && b.region == Region::Other) s.palm_share = 0.12f;  // Las Vegas, Melbourne-like
    if (!real) s.conifer_share = 0.25f + 0.25f * rnd(s.seed, 1u, 0xc0u);
    // The landscape preset decides the woods without a leaf tag: the Eifel and the Ardennes are mostly
    // spruce and fir with some beech and oak.
    if (real && w.terrain.landscape == TerrainLandscape::ForestHills) {
        s.conifer_share = 0.75f;
        // Tall, close-standing spruce: the woods read as a wall beside the road.
        s.wood_height = 1.22f;
        s.wood_width = 1.08f;
        s.clumped = true;
    }

    // The landscape file over the region's look.
    if (real && detail->landscape.valid) {
        const Landscape& l = detail->landscape;
        auto to_rgba = [](Vec3 c) { return rgba((u32)(c.x * 255.0f + 0.5f), (u32)(c.y * 255.0f + 0.5f), (u32)(c.z * 255.0f + 0.5f)); };
        for (u32 i = 0; i < l.wall_count; i++) b.walls[i] = to_rgba(l.walls[i]);
        for (u32 i = 0; i < l.roof_count; i++) b.roofs[i] = to_rgba(l.roofs[i]);
        for (u32 i = 0; i < l.office_count; i++) b.offices[i] = to_rgba(l.offices[i]);
        for (u32 i = 0; i < l.flat_roof_count; i++) b.flat_roofs[i] = to_rgba(l.flat_roofs[i]);
        b.wall_count = l.wall_count;
        b.roof_count = l.roof_count;
        b.office_count = l.office_count;
        b.flat_roof_count = l.flat_roof_count;
        b.roof_style = l.roof_style;
        if (l.pitched_share >= 0.0f) {
            b.pitched_share = l.pitched_share;
            if (b.roof_style < 0) b.roof_style = 2;
        }
        b.height_scale = l.height_scale;
        if (l.species.count) {
            s.species.copy_from(l.species);
            f32 needle = group_share(s, GROUP_NEEDLE), broad = group_share(s, GROUP_BROAD), palm = group_share(s, GROUP_PALM);
            if (needle + broad > 0.0f) s.conifer_share = needle / (needle + broad);
            // Palms among the scattered trees (pick_kind) as their share of the trees.
            s.palm_share = needle + broad + palm > 0.0f ? palm / (needle + broad + palm) : 0.0f;
            if (needle + broad <= 0.0f && palm > 0.0f) s.conifer_share = 0.0f;
        }
        s.tree_density = l.tree_density;
        s.tree_height = l.tree_height;
        if (l.clumped >= 0) s.clumped = l.clumped != 0;
        if (l.has_canopy_near) {
            // The leaves' average colour: the meshes' greens times the trees' tints (about 0.87).
            const Vec3 ref = Vec3(67.0f, 105.0f, 53.0f) * (0.866f / 255.0f);
            s.crown_tint = Vec3(l.canopy_near.x / ref.x, l.canopy_near.y / ref.y, l.canopy_near.z / ref.z);
        }
    }

    if (real) {
        build_leaf_raster(b);
        build_pit_lanes(b);
        build_ways(b);
        build_buildings(b);
        build_stands(b);
    }
    bool has_pit = false;
    for (const SceneryBuilding& bd : s.buildings) has_pit = has_pit || bd.style == BuildingStyle::Garage;
    kit_track(b, !has_pit, s.stands.count == 0);
    if (real) {
        build_barriers(b);
        build_map_trees(b);
    }
    build_gantry(b);
    build_marshal_posts(b);
    build_catch_fences(b);
    mask_tv_views(b);

    // Leaf raster for the woods (kept in the mask's spare bits would be cramped: store it in the chunks'
    // tree generation through a copy).
    if (b.leaf_cells.count) {
        // Encode the leaf type into bits 4..5 of the mask (cells of 2 m read the 16 m raster).
        for (i32 y = 0; y < s.mask_h; y++)
            for (i32 x = 0; x < s.mask_w; x++) {
                Vec2 q = s.mask_origin + Vec2(((f32)x + 0.5f) * s.mask_cell, ((f32)y + 0.5f) * s.mask_cell);
                i32 lx = (i32)floorf((q.x - b.leaf.origin.x) / b.leaf.cell), ly = (i32)floorf((q.y - b.leaf.origin.y) / b.leaf.cell);
                if (lx < 0 || ly < 0 || lx >= b.leaf.w || ly >= b.leaf.h) continue;
                u8 v = b.leaf_cells[(u32)(ly * b.leaf.w + lx)];
                if (v) s.mask[(u32)(y * s.mask_w + x)] |= (u8)(v << 4);
            }
    }
}

constexpr f32 KEEP_LOW_WOODS_M = 260.0f;

void scenery_chunk_trees(const Scenery& s, i32 cx, i32 cy, SceneryDensity d, Array<SceneryTree>* out) {
    out->clear();
    if (!s.world || cx < 0 || cy < 0 || cx >= s.cw || cy >= s.ch) return;
    u8 keep = d == SceneryDensity::High ? 255 : d == SceneryDensity::Medium ? 175 : 100;
    const SceneryChunk& c = s.chunks[(u32)(cy * s.cw + cx)];
    for (u32 i : c.trees)  // (placed before the TV cameras' views were marked: those give way here)
        if (s.trees[i].rank < keep && !blocked(s, world_to_track(s.trees[i].pos), SCENERY_TV_VIEW)) out->push(s.trees[i]);
    // Woods and scattered trees: a jittered 7 m grid, kept by land class.
    const f32 sp = 7.0f;
    Vec2 mn, mx;
    scenery_chunk_rect(s, cx, cy, &mn, &mx);
    i32 gx0 = (i32)floorf(mn.x / sp), gx1 = (i32)floorf(mx.x / sp) - 1;
    i32 gy0 = (i32)floorf(mn.y / sp), gy1 = (i32)floorf(mx.y / sp) - 1;
    const TrackTerrain& t = s.world->terrain;
    for (i32 gy = gy0; gy <= gy1; gy++)
        for (i32 gx = gx0; gx <= gx1; gx++) {
            u32 h = hash3((u32)gx, (u32)gy, s.seed);
            if ((u8)(h >> 24) >= keep) continue;
            Vec2 q((f32)gx * sp + sp * (0.12f + 0.76f * rnd(h, 11, 0x3u)), (f32)gy * sp + sp * (0.12f + 0.76f * rnd(h, 12, 0x5u)));
            TerrainLand land = terrain_land(t, q);
            f32 p = 0;
            bool wood = false;
            switch (land) {
                case TerrainLand::Forest: p = 0.9f; wood = true; break;
                case TerrainLand::Scrub: p = 0.35f; break;
                case TerrainLand::Meadow: p = s.real ? 0.035f : 0.05f; break;
                case TerrainLand::Residential: p = 0.06f; break;
                case TerrainLand::Grass: p = s.real ? 0.010f : 0.025f; break;
                case TerrainLand::Farmland: p = 0.003f; break;
                default: p = 0; break;
            }
            p *= s.tree_density;
            if (p > 0.0f && !wood && s.clumped) {
                // Open land of wooded hills: no lone trees scattered over the meadows (that reads as
                // savanna), but copses and hedgerows.
                f32 n = terrain_noise(s.seed ^ 0x6c0bu, q * (1.0f / 70.0f));
                p *= n > 0.74f ? 7.0f : 0.12f;
            }
            if (p <= 0.0f || rnd(h, 13, 0x7u) >= p) continue;
            u8 m = scenery_mask_at(s, q);
            if (m & (0x0F | SCENERY_TV_VIEW)) continue;
            // Leaf type: the detail area's woods (mask bits), else the wide raster or the landscape preset.
            if (wood && s.real && !((m >> 4) & 3)) m |= (u8)(terrain_leaf(t, q) << 4);
            TreeKind kind;
            TreeSpecies sp = TreeSpecies::Count;
            if (s.species.count) {
                sp = pick_tree_species(s, h, wood, (u8)((m >> 4) & 3), land == TerrainLand::Scrub, &kind);
            } else {
                kind = land == TerrainLand::Scrub ? (rnd(h, 14, 0x9u) < 0.8f ? TreeKind::Bush : TreeKind::Broadleaf)
                                                  : pick_kind(s, hash3(h, 15u, 0xbu), wood, (u8)((m >> 4) & 3));
            }
            SceneryTree tr = make_tree(kind, Vec3(0, 0, 0), h, wood);
            apply_species(&tr, sp);
            tr.height *= s.tree_height;
            tr.width *= s.tree_height;
            tr.color = tint_color(tr.color, s.crown_tint);
            if (wood) {
                tr.height *= s.wood_height;
                tr.width *= s.wood_width;
                // Lower woods on a castle hill: the keep stands above them, seen from afar.
                for (Vec2 kp : s.keeps) {
                    f32 dk = distance(kp, q);
                    f32 u = dk / KEEP_LOW_WOODS_M;
                    if (u < 1.0f) tr.height *= 0.25f + 0.75f * u * sqrtf(u);
                }
            }
            if (!tree_spot_free(s, q, tr.width)) continue;
            // Trees on steep rock or in water would look wrong: skip slopes over 45 degrees.
            Vec3 pos = track_to_world(q);
            pos.y = terrain_height(t, q) - 0.15f;
            tr.pos = pos;
            out->push(tr);
        }
}
