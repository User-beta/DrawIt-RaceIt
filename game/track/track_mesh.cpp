// Track mesh builder. See track_mesh.h for heights, texture coordinates and colors.
#include "track_mesh.h"

#include "track_structures.h"
#include "terrain_mesh.h"

namespace {

constexpr f32 GRASS_Y = -0.03f;
constexpr f32 GRAVEL_Y = -0.02f;
constexpr f32 LINE_Y = 0.01f;
constexpr f32 BAND_Y = 0.012f;
constexpr f32 KERB_EDGE_Y = 0.003f;   // kerb inner edge, just above the road
constexpr f32 ROAD_TEX_M = 10.0f;
constexpr f32 GROUND_TEX_M = 8.0f;
constexpr f32 KERB_TEX_ACROSS_M = 1.2f;
constexpr f32 KERB_TEX_ALONG_M = 2.0f;
constexpr f32 WALL_TEX_M = 2.0f;
constexpr f32 LINE_IN_M = 0.45f;      // edge line from this far inside the road edge ...
constexpr f32 LINE_OUT_M = 0.15f;     // ... to this far inside
constexpr f32 BAND_LEN_M = 2.0f;      // start / finish band along the road
constexpr f32 BAND_SQUARE_M = 1.0f;

constexpr u32 rgba(u32 r, u32 g, u32 b) { return r | (g << 8) | (b << 16) | 0xFF000000u; }
constexpr u32 WHITE = rgba(255, 255, 255);
constexpr u32 PAINT = rgba(240, 240, 236);
constexpr u32 KERB_RED = rgba(206, 34, 30);
constexpr u32 KERB_WHITE = rgba(236, 236, 230);
constexpr u32 BAND_BLACK = rgba(22, 22, 24);
const Vec3 UP(0, 1, 0);

struct EdgeVert {
    Vec3 pos;
    Vec3 normal = Vec3(0, 1, 0);
    f32 u = 0, v = 0;
    u32 color = 0xFFFFFFFFu;
};

u32 add_vert(MeshPart* p, const EdgeVert& e) {
    MeshVertex& v = p->verts.push();
    v.pos = e.pos;
    v.normal = e.normal;
    v.u = e.u;
    v.v = e.v;
    v.color = e.color;
    return p->verts.count - 1;
}

u32 add_vert(MeshPart* p, Vec3 pos, Vec3 n, f32 u, f32 v, u32 color) {
    EdgeVert e;
    e.pos = pos;
    e.normal = n;
    e.u = u;
    e.v = v;
    e.color = color;
    return add_vert(p, e);
}

// Triangle wound so its face points along `want` (counter-clockwise seen from that side).
// Degenerate triangles are skipped.
void tri_facing(MeshPart* p, u32 a, u32 b, u32 c, Vec3 want) {
    Vec3 pa = p->verts[a].pos, pb = p->verts[b].pos, pc = p->verts[c].pos;
    f32 d = dot(cross(pb - pa, pc - pa), want);
    if (fabsf(d) < 1e-9f) return;
    p->indices.push(a);
    p->indices.push(d > 0.0f ? b : c);
    p->indices.push(d > 0.0f ? c : b);
}

// Quad a0-b0 (one end) to a1-b1 (other end).
void quad_facing(MeshPart* p, u32 a0, u32 b0, u32 a1, u32 b1, Vec3 want) {
    tri_facing(p, a0, b0, b1, want);
    tri_facing(p, a0, b1, a1, want);
}

inline Vec2 right_of(Vec2 d) { return Vec2(d.y, -d.x); }
inline f32 sgn(int side) { return side ? 1.0f : -1.0f; }

// Point at offset e on one side of centre-line point i, lifted to height y.
Vec3 side_pos(const TrackWorld& w, u32 i, int side, f32 e, f32 y) {
    Vec2 p = w.pts[i] + right_of(w.dir[i]) * (sgn(side) * e);
    Vec3 r = track_to_world(p);
    r.y = y;
    return r;
}
Vec3 side_dir(const TrackWorld& w, u32 i, int side) { return track_dir_to_world(right_of(w.dir[i]) * sgn(side)); }

u32 next_pt(const TrackWorld& w, u32 i) { return i + 1 < w.pts.count ? i + 1 : 0; }

// Road surface normal at point i: tilted along the travel by the grade and across by the bank (unless
// banked is false: the run-off strips have their own cross slope).
Vec3 road_normal(const TrackWorld& w, u32 i, bool banked = true) {
    u32 n = w.pts.count;
    u32 a = i, b = i;
    if (w.closed) {
        a = (i + n - 1) % n;
        b = (i + 1) % n;
    } else {
        a = i > 0 ? i - 1 : 0;
        b = i + 1 < n ? i + 1 : n - 1;
    }
    f32 ds = distance(w.pts[a], w.pts[b]);
    f32 slope = ds > 1e-3f ? (w.height[b] - w.height[a]) / ds : 0.0f;
    f32 bank = banked && i < w.bank.count ? tanf(w.bank[i]) : 0.0f;
    return normalize(Vec3(0, 1, 0) - track_dir_to_world(w.dir[i]) * slope - side_dir(w, i, 1) * bank);
}

// Normal of a run-off strip sloping from height h0 at offset e0 to h1 at e1 on one side.
Vec3 strip_normal(const TrackWorld& w, u32 i, int side, f32 e0, f32 h0, f32 e1, f32 h1) {
    Vec3 n = road_normal(w, i, false);
    f32 cs = e1 - e0 > 0.01f ? (h1 - h0) / (e1 - e0) : 0.0f;
    return normalize(n - side_dir(w, i, side) * cs);
}

// A strip along the whole line. fn(i, s, a, b) fills the two edge vertices at point i (s = lap
// distance) and returns false where the strip is not drawn; consecutive visible points are joined.
template <class Fn> void strip(MeshPart* part, const TrackWorld& w, Fn&& fn) {
    u32 segs = w.segment_count();
    bool have = false;
    u32 ia = 0, ib = 0;
    for (u32 k = 0; k < segs; k++) {
        u32 i0 = k, i1 = next_pt(w, k);
        EdgeVert a, b;
        if (!have) {
            if (!fn(i0, w.cum[k] - w.s0, &a, &b)) continue;
            ia = add_vert(part, a);
            ib = add_vert(part, b);
            have = true;
        }
        if (!fn(i1, w.cum[k + 1] - w.s0, &a, &b)) {
            have = false;
            continue;
        }
        u32 ja = add_vert(part, a), jb = add_vert(part, b);
        quad_facing(part, ia, ib, ja, jb, UP);
        ia = ja;
        ib = jb;
    }
}

f32 road_edge(const TrackWorld& w, u32 i, int side) {
    return Min(w.half_width, w.side[side][i].fold - 0.02f);
}

void build_road(const TrackWorld& w, MeshPart* part) {
    strip(part, w, [&](u32 i, f32 s, EdgeVert* a, EdgeVert* b) {
        f32 el = road_edge(w, i, 0), er = road_edge(w, i, 1);
        f32 y = w.height[i] + w.lift[i];
        a->pos = side_pos(w, i, 0, el, y + track_bank_rise(w, i, 0, el));
        b->pos = side_pos(w, i, 1, er, y + track_bank_rise(w, i, 1, er));
        a->normal = b->normal = road_normal(w, i);
        a->u = -el / ROAD_TEX_M;
        b->u = er / ROAD_TEX_M;
        a->v = b->v = s / ROAD_TEX_M;
        return true;
    });
}

void build_lines(const TrackWorld& w, MeshPart* part) {
    f32 hw = w.half_width;
    for (int sd = 0; sd < 2; sd++) {
        strip(part, w, [&](u32 i, f32 s, EdgeVert* a, EdgeVert* b) {
            if (!w.side[sd][i].line) return false;
            f32 y = w.height[i] + w.lift[i] + LINE_Y;
            a->pos = side_pos(w, i, sd, hw - LINE_IN_M, y + track_bank_rise(w, i, sd, hw - LINE_IN_M));
            b->pos = side_pos(w, i, sd, hw - LINE_OUT_M, y + track_bank_rise(w, i, sd, hw - LINE_OUT_M));
            a->normal = b->normal = road_normal(w, i);
            a->u = (hw - LINE_IN_M) / ROAD_TEX_M;
            b->u = (hw - LINE_OUT_M) / ROAD_TEX_M;
            a->v = b->v = s / ROAD_TEX_M;
            a->color = b->color = PAINT;
            return true;
        });
    }
}

f32 lift_at(const TrackWorld& w, f32 s) {
    // Nearest point's lift (only matters if a crossing is right at the line).
    f32 x = s + w.s0;
    u32 best = 0;
    f32 bd = 1e30f;
    for (u32 i = 0; i < w.pts.count; i++) {
        f32 d = fabsf(w.cum[i] - x);
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    return w.lift[best];
}

// Chequered band across the road centred on lap distance s.
void build_band(const TrackWorld& w, MeshPart* part, f32 s) {
    u32 cols = Max(2u, (u32)(w.width / BAND_SQUARE_M + 0.5f));
    u32 rows = (u32)(BAND_LEN_M / BAND_SQUARE_M + 0.5f);
    f32 y = lift_at(w, s) + BAND_Y;  // plus the road height at each row
    f32 hw = w.half_width;
    for (u32 r = 0; r < rows; r++) {
        f32 s0 = s - BAND_LEN_M * 0.5f + (f32)r * BAND_SQUARE_M;
        f32 s1 = s0 + BAND_SQUARE_M;
        Vec3 p0, f0, r0, p1, f1, r1;
        track_frame(w, s0, &p0, &f0, &r0);
        track_frame(w, s1, &p1, &f1, &r1);
        f32 bank0 = tanf(track_bank_at(w, s0)), bank1 = tanf(track_bank_at(w, s1));
        for (u32 c = 0; c < cols; c++) {
            f32 l0 = -hw + w.width * (f32)c / (f32)cols;
            f32 l1 = -hw + w.width * (f32)(c + 1) / (f32)cols;
            u32 color = ((r + c) & 1) ? BAND_BLACK : PAINT;
            Vec3 q[4] = {p0 + r0 * l0, p0 + r0 * l1, p1 + r1 * l0, p1 + r1 * l1};
            u32 id[4];
            for (int k = 0; k < 4; k++) {
                q[k].y = ((k & 2) ? p1.y : p0.y) + y + ((k & 1) ? l1 : l0) * ((k & 2) ? bank1 : bank0);
                id[k] = add_vert(part, q[k], UP, (k & 1) ? 1.0f : 0.0f, (k & 2) ? 1.0f : 0.0f, color);
            }
            quad_facing(part, id[0], id[1], id[2], id[3], UP);
        }
    }
}

// Kerbs: 1 m stripes, a ramp from the road edge up to the top, the flat top and the outer face.
void build_kerbs(const TrackWorld& w, MeshPart* part) {
    f32 hw = w.half_width;
    u32 segs = w.segment_count();
    f32 slope = (TRACK_KERB_H - KERB_EDGE_Y) / TRACK_KERB_RAMP;
    const f32 offs[3] = {hw, hw + TRACK_KERB_RAMP, hw + TRACK_KERB_W};
    for (int sd = 0; sd < 2; sd++) {
        for (u32 k = 0; k < segs; k++) {
            u32 i0 = k, i1 = next_pt(w, k);
            if (!w.side[sd][i0].kerb || !w.side[sd][i1].kerb) continue;
            f32 sa = w.cum[k] - w.s0, sb = w.cum[k + 1] - w.s0;
            for (int half = 0; half < 2; half++) {
                f32 f0 = half * 0.5f, f1 = f0 + 0.5f;
                u32 stripe = (u32)(Max(0.0f, sa + (sb - sa) * f0) + 0.5f);
                u32 color = (stripe & 1) ? KERB_WHITE : KERB_RED;
                f32 v0 = lerpf(sa, sb, f0) / KERB_TEX_ALONG_M, v1 = lerpf(sa, sb, f1) / KERB_TEX_ALONG_M;
                Vec3 away0 = side_dir(w, i0, sd), away1 = side_dir(w, i1, sd);
                Vec3 away = normalize(lerp(away0, away1, (f0 + f1) * 0.5f));
                Vec3 top_n = road_normal(w, f0 < 0.5f ? i0 : i1);  // the kerb lies on the banked plane
                Vec3 ramp_n = normalize(top_n - away * slope);
                // Cross-section points at both ends of the stripe.
                Vec3 pa[3], pb[3];
                for (int c = 0; c < 3; c++) {
                    Vec3 x0 = side_pos(w, i0, sd, offs[c], 0.0f), x1 = side_pos(w, i1, sd, offs[c], 0.0f);
                    pa[c] = lerp(x0, x1, f0);
                    pb[c] = lerp(x0, x1, f1);
                }
                f32 ys[3] = {KERB_EDGE_Y, TRACK_KERB_H, TRACK_KERB_H};
                f32 lift0 = lerpf(w.lift[i0] + w.height[i0], w.lift[i1] + w.height[i1], f0);
                f32 lift1 = lerpf(w.lift[i0] + w.height[i0], w.lift[i1] + w.height[i1], f1);
                f32 rise0[3], rise1[3];
                for (int c = 0; c < 3; c++) {
                    f32 r0 = track_bank_rise(w, i0, sd, offs[c]), r1 = track_bank_rise(w, i1, sd, offs[c]);
                    rise0[c] = lerpf(r0, r1, f0);
                    rise1[c] = lerpf(r0, r1, f1);
                    pa[c].y = ys[c] + lift0 + rise0[c];
                    pb[c].y = ys[c] + lift1 + rise1[c];
                }
                f32 us[3] = {0.0f, TRACK_KERB_RAMP / KERB_TEX_ACROSS_M, TRACK_KERB_W / KERB_TEX_ACROSS_M};
                // Ramp.
                u32 a0 = add_vert(part, pa[0], ramp_n, us[0], v0, color);
                u32 b0 = add_vert(part, pa[1], ramp_n, us[1], v0, color);
                u32 a1 = add_vert(part, pb[0], ramp_n, us[0], v1, color);
                u32 b1 = add_vert(part, pb[1], ramp_n, us[1], v1, color);
                quad_facing(part, a0, b0, a1, b1, UP);
                // Top.
                a0 = add_vert(part, pa[1], top_n, us[1], v0, color);
                b0 = add_vert(part, pa[2], top_n, us[2], v0, color);
                a1 = add_vert(part, pb[1], top_n, us[1], v1, color);
                b1 = add_vert(part, pb[2], top_n, us[2], v1, color);
                quad_facing(part, a0, b0, a1, b1, UP);
                // Outer face down into the grass.
                Vec3 da = pa[2], db = pb[2];
                da.y = lift0 + rise0[2] + GRASS_Y;
                db.y = lift1 + rise1[2] + GRASS_Y;
                a0 = add_vert(part, pa[2], away, us[2], v0, color);
                b0 = add_vert(part, da, away, us[2] + 0.05f, v0, color);
                a1 = add_vert(part, pb[2], away, us[2], v1, color);
                b1 = add_vert(part, db, away, us[2] + 0.05f, v1, color);
                quad_facing(part, a0, b0, a1, b1, away);
            }
        }
    }
}

void planar_uv(EdgeVert* e) {
    e->u = e->pos.x / GROUND_TEX_M;
    e->v = e->pos.z / GROUND_TEX_M;
}

void build_grass(const TrackWorld& w, MeshPart* part) {
    f32 hw = w.half_width;
    f32 ka = hw + TRACK_KERB_W;
    u32 tint = terrain_grass_color(w.terrain);  // as the land beside it
    for (int sd = 0; sd < 2; sd++) {
        // Flat under the kerb (from under the road edge), then sloping to the outer edge height.
        strip(part, w, [&](u32 i, f32, EdgeVert* a, EdgeVert* b) {
            const TrackSide& t = w.side[sd][i];
            if (t.outer <= hw + 0.1f) return false;
            f32 e1 = Min(ka, t.outer);
            f32 h1 = track_side_height(w, i, sd, e1);
            a->pos = side_pos(w, i, sd, hw - 0.3f, w.height[i] + track_bank_rise(w, i, sd, hw - 0.3f) + GRASS_Y);
            b->pos = side_pos(w, i, sd, e1, h1 + GRASS_Y);
            a->normal = b->normal = road_normal(w, i);
            a->color = b->color = tint;
            planar_uv(a);
            planar_uv(b);
            return true;
        });
        strip(part, w, [&](u32 i, f32, EdgeVert* a, EdgeVert* b) {
            const TrackSide& t = w.side[sd][i];
            if (t.outer <= ka + 0.1f) return false;
            f32 h0 = track_side_height(w, i, sd, ka);  // the banked kerb edge
            a->pos = side_pos(w, i, sd, ka, h0 + GRASS_Y);
            b->pos = side_pos(w, i, sd, t.outer, t.edge_h + GRASS_Y);
            a->normal = b->normal = strip_normal(w, i, sd, ka, h0, t.outer, t.edge_h);
            a->color = b->color = tint;
            planar_uv(a);
            planar_uv(b);
            return true;
        });
    }
}

void build_gravel(const TrackWorld& w, MeshPart* part) {
    for (int sd = 0; sd < 2; sd++) {
        strip(part, w, [&](u32 i, f32, EdgeVert* a, EdgeVert* b) {
            const TrackSide& t = w.side[sd][i];
            if (!t.gravel) return false;
            f32 h0 = track_side_height(w, i, sd, w.gravel_from), h1 = track_side_height(w, i, sd, t.outer);
            a->pos = side_pos(w, i, sd, w.gravel_from, h0 + GRAVEL_Y);
            b->pos = side_pos(w, i, sd, t.outer, h1 + GRAVEL_Y);
            a->normal = b->normal = strip_normal(w, i, sd, w.gravel_from, h0, t.outer, h1);
            planar_uv(a);
            planar_uv(b);
            return true;
        });
    }
}

// Where the upper road of a crossing spans an underpass (it is well above the ground under it), a
// concrete deck: its underside and both sides, so the road is not a sheet in the air.
constexpr f32 DECK_T = 1.1f;
constexpr u32 DECK_COLOR = rgba(178, 176, 170);
bool deck_at(const TrackWorld& w, u32 i) {
    if (!w.level_leg.count || w.level_leg[i] != 1) return false;
    return w.height[i] - terrain_height(w.terrain, w.pts[i]) > 2.0f;
}

void build_decks(const TrackWorld& w, MeshPart* part) {
    // Underside (facing down) and both sides.
    u32 segs = w.segment_count();
    const Vec3 DOWN(0, -1, 0);
    for (u32 k = 0; k < segs; k++) {
        u32 i0 = k, i1 = next_pt(w, k);
        if (!deck_at(w, i0) || !deck_at(w, i1)) continue;
        Vec3 l0 = side_pos(w, i0, 0, w.side[0][i0].outer, w.height[i0] - DECK_T);
        Vec3 r0 = side_pos(w, i0, 1, w.side[1][i0].outer, w.height[i0] - DECK_T);
        Vec3 l1 = side_pos(w, i1, 0, w.side[0][i1].outer, w.height[i1] - DECK_T);
        Vec3 r1 = side_pos(w, i1, 1, w.side[1][i1].outer, w.height[i1] - DECK_T);
        u32 a0 = add_vert(part, l0, DOWN, 0, 0, DECK_COLOR), b0 = add_vert(part, r0, DOWN, 1, 0, DECK_COLOR);
        u32 a1 = add_vert(part, l1, DOWN, 0, 1, DECK_COLOR), b1 = add_vert(part, r1, DOWN, 1, 1, DECK_COLOR);
        quad_facing(part, a0, b0, a1, b1, DOWN);
    }
    for (int sd = 0; sd < 2; sd++)
        for (u32 k = 0; k < segs; k++) {
            u32 i0 = k, i1 = next_pt(w, k);
            if (!deck_at(w, i0) || !deck_at(w, i1)) continue;
            Vec3 out = side_dir(w, i0, sd);
            f32 e0 = w.side[sd][i0].outer, e1 = w.side[sd][i1].outer;
            Vec3 t0 = side_pos(w, i0, sd, e0, w.side[sd][i0].edge_h + GRASS_Y), t1 = side_pos(w, i1, sd, e1, w.side[sd][i1].edge_h + GRASS_Y);
            Vec3 b0 = side_pos(w, i0, sd, e0, w.height[i0] - DECK_T), b1 = side_pos(w, i1, sd, e1, w.height[i1] - DECK_T);
            u32 a0 = add_vert(part, t0, out, 0, 0, DECK_COLOR), a1 = add_vert(part, t1, out, 1, 0, DECK_COLOR);
            u32 c0 = add_vert(part, b0, out, 0, 1, DECK_COLOR), c1 = add_vert(part, b1, out, 1, 1, DECK_COLOR);
            quad_facing(part, a0, c0, a1, c1, out);
        }
}

// Barriers: a box per segment (track face, top, back face; end caps where a run starts or stops).
void build_barriers(const TrackWorld& w, MeshPart* part) {
    f32 u = 0.0f;
    for (const TrackWallSeg& s : w.walls) {
        if (s.cap_a) u = 0.0f;
        Vec3 a = track_to_world(s.a), b = track_to_world(s.b);
        Vec3 a2 = track_to_world(s.a2), b2 = track_to_world(s.b2);
        a.y = a2.y = s.ya;
        b.y = b2.y = s.yb;
        f32 len = distance(a, b);
        f32 u0 = u / WALL_TEX_M, u1 = (u + len) / WALL_TEX_M;
        u += len;
        Vec3 along = normalize(b - a);
        Vec3 face_n = normalize(cross(along, UP));
        if (dot(face_n, (a - a2) + (b - b2)) < 0.0f) face_n = -face_n;  // towards the track
        Vec3 h(0, TRACK_WALL_H, 0);
        // Track face.
        u32 i0 = add_vert(part, a, face_n, u0, 0, WHITE), i1 = add_vert(part, a + h, face_n, u0, 1, WHITE);
        u32 i2 = add_vert(part, b, face_n, u1, 0, WHITE), i3 = add_vert(part, b + h, face_n, u1, 1, WHITE);
        quad_facing(part, i0, i1, i2, i3, face_n);
        // Top.
        i0 = add_vert(part, a + h, UP, u0, 1, WHITE);
        i1 = add_vert(part, a2 + h, UP, u0, 1.3f, WHITE);
        i2 = add_vert(part, b + h, UP, u1, 1, WHITE);
        i3 = add_vert(part, b2 + h, UP, u1, 1.3f, WHITE);
        quad_facing(part, i0, i1, i2, i3, UP);
        // Back face.
        Vec3 back_n = -face_n;
        i0 = add_vert(part, a2, back_n, u0, 0, WHITE);
        i1 = add_vert(part, a2 + h, back_n, u0, 1, WHITE);
        i2 = add_vert(part, b2, back_n, u1, 0, WHITE);
        i3 = add_vert(part, b2 + h, back_n, u1, 1, WHITE);
        quad_facing(part, i0, i1, i2, i3, back_n);
        // Caps.
        for (int end = 0; end < 2; end++) {
            if (!(end ? s.cap_b : s.cap_a)) continue;
            Vec3 p = end ? b : a, p2 = end ? b2 : a2;
            Vec3 n = end ? along : -along;
            i0 = add_vert(part, p, n, 0, 0, WHITE);
            i1 = add_vert(part, p + h, n, 0, 1, WHITE);
            i2 = add_vert(part, p2, n, 0.15f, 0, WHITE);
            i3 = add_vert(part, p2 + h, n, 0.15f, 1, WHITE);
            quad_facing(part, i0, i1, i2, i3, n);
        }
    }
}

}  // namespace

void track_mesh_build(const TrackWorld& w, MeshData* out) {
    out->parts.clear();
    if (w.pts.count < 2) return;
    MeshMaterial road = w.kind == TrackKind::Rally ? MeshMaterial::Dirt : MeshMaterial::Asphalt;
    bool any_gravel = false, any_kerb = false;
    for (int sd = 0; sd < 2; sd++)
        for (const TrackSide& t : w.side[sd]) {
            any_gravel = any_gravel || t.gravel;
            any_kerb = any_kerb || t.kerb;
        }
    // Create every part first: MeshData::part() may move the array, so pointers are taken after.
    out->part(road);
    out->part(MeshMaterial::Line);
    if (any_kerb) out->part(MeshMaterial::Kerb);
    out->part(MeshMaterial::Grass);
    if (any_gravel) out->part(MeshMaterial::Gravel);
    out->part(MeshMaterial::Barrier);
    bool any_deck = false;
    for (u32 i = 0; i < w.pts.count && !any_deck; i++) any_deck = deck_at(w, i);
    if (any_deck) out->part(MeshMaterial::Plain);

    build_road(w, out->part(road));
    MeshPart* lines = out->part(MeshMaterial::Line);
    build_lines(w, lines);
    build_band(w, lines, 0.0f);
    if (!w.closed) build_band(w, lines, w.length);
    if (any_kerb) build_kerbs(w, out->part(MeshMaterial::Kerb));
    build_grass(w, out->part(MeshMaterial::Grass));
    if (any_gravel) build_gravel(w, out->part(MeshMaterial::Gravel));
    build_barriers(w, out->part(MeshMaterial::Barrier));
    if (any_deck) build_decks(w, out->part(MeshMaterial::Plain));
    track_structures_mesh(w, out);
}
