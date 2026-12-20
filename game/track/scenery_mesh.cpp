// Scenery meshes: a chunk's buildings, stands, ways, barriers and props, and the tree models. See
// scenery.h.
#include "../../engine/gfx/proctex.h"
#include "scenery.h"
#include "terrain.h"

namespace {

constexpr u32 rgba(u32 r, u32 g, u32 b) { return r | (g << 8) | (b << 16) | 0xFF000000u; }
inline u32 with_ao(u32 c, u32 ao) { return (c & 0x00FFFFFFu) | (ao << 24); }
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
inline Vec2 right_of(Vec2 d) { return Vec2(d.y, -d.x); }
const Vec3 UP(0, 1, 0);

constexpr u32 CONCRETE = rgba(196, 194, 188);
constexpr u32 STEEL = rgba(150, 154, 158);
constexpr u32 DARK = rgba(52, 54, 58);
constexpr u32 TRUNK = rgba(92, 74, 58);

Vec3 at(Vec2 q, f32 y) { return Vec3(q.x, y, -q.y); }
u32 scale_rgb(u32 c, f32 k) {
    auto ch = [&](u32 sh) { return (u32)Clamp((f32)((c >> sh) & 255u) * k, 0.0f, 255.0f) << sh; };
    return ch(0) | ch(8) | ch(16) | (c & 0xFF000000u);
}

u32 vert(MeshPart* p, Vec3 pos, Vec3 n, f32 u, f32 v, u32 color, u32 blend = 0) {
    MeshVertex& m = p->verts.push();
    m.pos = pos;
    m.normal = n;
    m.u = u;
    m.v = v;
    m.color = color;
    m.blend = blend;
    return p->verts.count - 1;
}

void tri_facing(MeshPart* p, u32 a, u32 b, u32 c, Vec3 want) {
    Vec3 pa = p->verts[a].pos, pb = p->verts[b].pos, pc = p->verts[c].pos;
    f32 d = dot(cross(pb - pa, pc - pa), want);
    if (fabsf(d) < 1e-12f) return;
    // Counter-clockwise front faces (render3d culls back faces): flip when needed.
    p->indices.push(a);
    p->indices.push(d > 0.0f ? b : c);
    p->indices.push(d > 0.0f ? c : b);
}

// A flat quad (corners in order around it) facing `want`, texture coordinates given per corner.
void quad_uv(MeshPart* p, const Vec3 c[4], const Vec2 uv[4], Vec3 want, u32 color, u32 color_top = 0) {
    Vec3 n = cross(c[1] - c[0], c[3] - c[0]);
    if (length_sq(n) < 1e-12f) n = cross(c[2] - c[1], c[0] - c[1]);
    if (length_sq(n) < 1e-12f) return;
    n = normalize(n);
    if (dot(n, want) < 0.0f) n = -n;
    u32 ct = color_top ? color_top : color;
    u32 i[4];
    for (int k = 0; k < 4; k++) i[k] = vert(p, c[k], n, uv[k].x, uv[k].y, (k >= 2) ? ct : color);
    tri_facing(p, i[0], i[1], i[2], n);
    tri_facing(p, i[0], i[2], i[3], n);
}

void quad(MeshPart* p, Vec3 a, Vec3 b, Vec3 c, Vec3 d, Vec3 want, u32 color, f32 tex = 4.0f) {
    Vec3 cs[4] = {a, b, c, d};
    f32 la = distance(a, b), lb = distance(a, d);
    Vec2 uv[4] = {Vec2(0, 0), Vec2(la / tex, 0), Vec2(la / tex, lb / tex), Vec2(0, lb / tex)};
    quad_uv(p, cs, uv, want, color);
}

// A box standing on a quadrilateral footprint (track space, any order around it) from y0 to y1; top
// and sides (no bottom).
void prism(MeshPart* p, const Vec2 fp[4], f32 y0, f32 y1, u32 color, f32 tex = 2.0f, bool top = true) {
    Vec2 c = (fp[0] + fp[1] + fp[2] + fp[3]) * 0.25f;
    for (int i = 0; i < 4; i++) {
        Vec2 a = fp[i], b = fp[(i + 1) % 4];
        Vec2 mid = (a + b) * 0.5f;
        Vec3 out = Vec3(mid.x - c.x, 0, -(mid.y - c.y));
        quad(p, at(a, y0), at(b, y0), at(b, y1), at(a, y1), out, color, tex);
    }
    if (top) quad(p, at(fp[0], y1), at(fp[1], y1), at(fp[2], y1), at(fp[3], y1), UP, color, tex);
}

// A box along a segment: half width across it, from the heights ya / yb plus h0 .. h1.
void beam(MeshPart* p, Vec2 a, Vec2 b, f32 ya, f32 yb, f32 half, f32 h0, f32 h1, u32 color, bool caps, f32 tex = 2.0f) {
    Vec2 d = b - a;
    if (length_sq(d) < 1e-6f) return;
    Vec2 n = right_of(normalize(d)) * half;
    Vec3 l0 = at(a - n, ya + h0), l1 = at(b - n, yb + h0), l2 = at(b - n, yb + h1), l3 = at(a - n, ya + h1);
    Vec3 r0 = at(a + n, ya + h0), r1 = at(b + n, yb + h0), r2 = at(b + n, yb + h1), r3 = at(a + n, ya + h1);
    Vec3 nw = Vec3(n.x, 0, -n.y);
    quad(p, l0, l1, l2, l3, -nw, color, tex);
    quad(p, r0, r1, r2, r3, nw, color, tex);
    quad(p, l3, l2, r2, r3, UP, color, tex);
    if (caps) {
        Vec3 dw = Vec3(d.x, 0, -d.y);
        quad(p, l0, r0, r3, l3, -dw, color, tex);
        quad(p, l1, r1, r2, l2, dw, color, tex);
    }
}

// An upright post: square section of half size hs at q, from y0 to y1.
void post(MeshPart* p, Vec2 q, f32 hs, f32 y0, f32 y1, u32 color, bool top = true) {
    Vec2 fp[4] = {q + Vec2(-hs, -hs), q + Vec2(hs, -hs), q + Vec2(hs, hs), q + Vec2(-hs, hs)};
    prism(p, fp, y0, y1, color, 1.0f, top);
}

// ---------------------------------------------------------------------------------------------
// Buildings

// Ear clipping of a counter-clockwise polygon (track space). Appends triangles (indices into p).
void triangulate(const Vec2* p, u32 n, Array<u32>* tris) {
    Array<u32> idx;
    for (u32 i = 0; i < n; i++) idx.push(i);
    u32 guard = 0;
    while (idx.count > 3 && guard++ < n * n + 16) {
        bool cut = false;
        for (u32 k = 0; k < idx.count; k++) {
            u32 ia = idx[(k + idx.count - 1) % idx.count], ib = idx[k], ic = idx[(k + 1) % idx.count];
            Vec2 a = p[ia], b = p[ib], c = p[ic];
            if (cross(b - a, c - b) <= 1e-6f) continue;  // reflex or flat
            bool inside = false;
            for (u32 m = 0; m < idx.count && !inside; m++) {
                u32 iq = idx[m];
                if (iq == ia || iq == ib || iq == ic) continue;
                Vec2 q = p[iq];
                inside = cross(b - a, q - a) > 0.0f && cross(c - b, q - b) > 0.0f && cross(a - c, q - c) > 0.0f;
            }
            if (inside) continue;
            tris->push(ia);
            tris->push(ib);
            tris->push(ic);
            idx.remove_ordered(k);
            cut = true;
            break;
        }
        if (!cut) break;  // degenerate: give up on the rest
    }
    if (idx.count == 3) {
        tris->push(idx[0]);
        tris->push(idx[1]);
        tris->push(idx[2]);
    }
}

void flat_roof(MeshPart* p, const Vec2* fp, u32 n, f32 y, u32 color, bool both_sides = false) {
    Array<u32> tris;
    triangulate(fp, n, &tris);
    u32 base = p->verts.count;
    for (u32 i = 0; i < n; i++) vert(p, at(fp[i], y), UP, fp[i].x * 0.25f, fp[i].y * 0.25f, color);
    for (u32 k = 0; k + 2 < tris.count; k += 3) tri_facing(p, base + tris[k], base + tris[k + 1], base + tris[k + 2], UP);
    if (both_sides) {
        u32 b2 = p->verts.count;
        for (u32 i = 0; i < n; i++) vert(p, at(fp[i], y - 0.25f), -UP, fp[i].x * 0.25f, fp[i].y * 0.25f, color);
        for (u32 k = 0; k + 2 < tris.count; k += 3) tri_facing(p, b2 + tris[k], b2 + tris[k + 1], b2 + tris[k + 2], -UP);
    }
}

void pitched_roof(MeshData* md, const SceneryBuilding& b, const Vec2* fp, u32 hash) {
    Vec2 u = b.ridge_dir, v = perp(u);
    f32 u0 = 1e30f, u1 = -1e30f, v0 = 1e30f, v1 = -1e30f;
    for (u32 i = 0; i < b.count; i++) {
        u0 = Min(u0, dot(fp[i], u));
        u1 = Max(u1, dot(fp[i], u));
        v0 = Min(v0, dot(fp[i], v));
        v1 = Max(v1, dot(fp[i], v));
    }
    const f32 over = 0.35f;
    u0 -= over;
    u1 += over;
    v0 -= over;
    v1 += over;
    f32 vc = (v0 + v1) * 0.5f, hs = (v1 - v0) * 0.5f;
    f32 y0 = b.eave - over * (b.ridge / Max(hs - over, 0.5f)), y1 = b.eave + b.ridge;
    bool hipped = (hash & 3u) == 0u && (u1 - u0) > 2.4f * hs;
    f32 r0 = hipped ? u0 + hs : u0, r1 = hipped ? u1 - hs : u1;
    auto P = [&](f32 a, f32 c, f32 y) { return at(u * a + v * c, y); };
    MeshPart* roof = md->part(MeshMaterial::Roof);
    MeshPart* gable = md->part(MeshMaterial::Concrete);
    f32 slope = sqrtf(hs * hs + b.ridge * b.ridge) / 3.0f;
    for (int side = 0; side < 2; side++) {
        f32 ve = side ? v1 : v0;
        Vec3 c[4] = {P(u0, ve, y0), P(u1, ve, y0), P(r1, vc, y1), P(r0, vc, y1)};
        Vec2 uv[4] = {Vec2(u0 / 3.0f, slope), Vec2(u1 / 3.0f, slope), Vec2(r1 / 3.0f, 0), Vec2(r0 / 3.0f, 0)};
        Vec3 out = at(v * (side ? 1.0f : -1.0f), 0) + UP;
        quad_uv(roof, c, uv, out, b.roof);
    }
    for (int end = 0; end < 2; end++) {
        f32 ue = end ? u1 : u0, ur = end ? r1 : r0;
        Vec3 out = at(u * (end ? 1.0f : -1.0f), 0);
        if (hipped) {
            u32 i0 = vert(roof, P(ue, v0, y0), normalize(out + UP), 0, 0, b.roof);
            u32 i1 = vert(roof, P(ue, v1, y0), normalize(out + UP), (v1 - v0) / 3.0f, 0, b.roof);
            u32 i2 = vert(roof, P(ur, vc, y1), normalize(out + UP), hs / 3.0f, slope, b.roof);
            tri_facing(roof, i0, i1, i2, out + UP);
        } else {
            // The gable wall, set back to the wall line.
            f32 uw = end ? u1 - over : u0 + over;
            Vec3 n = normalize(out);
            u32 i0 = vert(gable, P(uw, v0 + over, b.eave), n, 0, 0, b.wall);
            u32 i1 = vert(gable, P(uw, v1 - over, b.eave), n, (hs * 2.0f) / 4.0f, 0, b.wall);
            u32 i2 = vert(gable, P(uw, vc, y1 - 0.05f), n, hs / 4.0f, b.ridge / 4.0f, b.wall);
            tri_facing(gable, i0, i1, i2, out);
        }
    }
}

// A round stone keep (octagon) with battlements: Nurburg's castle and other towers of the map.
void build_keep(MeshData* md, const Scenery& s, const SceneryBuilding& b) {
    MeshPart* p = md->part(MeshMaterial::Concrete);
    const int SIDES = 10;
    f32 r = Max(2.0f, b.radius * 0.78f);
    Vec2 c = b.center;
    Vec2 ring[SIDES];
    for (int i = 0; i < SIDES; i++) {
        f32 a = (f32)i * (6.2831853f / (f32)SIDES);
        ring[i] = c + Vec2(cosf(a), sinf(a)) * r;
    }
    u32 dark = scale_rgb(b.wall, 0.82f);
    for (int i = 0; i < SIDES; i++) {
        Vec2 a = ring[i], e = ring[(i + 1) % SIDES];
        Vec2 o = right_of(normalize(e - a));
        quad(p, at(a, b.base), at(e, b.base), at(e, b.eave), at(a, b.eave), at(o, 0), (i & 1) ? b.wall : dark, 3.0f);
        // A merlon on every other side.
        if (i & 1) {
            Vec2 a2 = lerp(a, e, 0.15f), e2 = lerp(a, e, 0.85f);
            Vec2 in = -o * 0.7f;
            Vec2 fp[4] = {a2, e2, e2 + in, a2 + in};
            prism(p, fp, b.eave - 0.05f, b.eave + 1.3f, b.wall, 2.0f);
        } else {
            Vec2 in = -o * 0.7f;
            Vec2 fp[4] = {a, e, e + in, a + in};
            prism(p, fp, b.eave - 0.05f, b.eave + 0.45f, dark, 2.0f);
        }
    }
    flat_roof(p, ring, SIDES, b.eave + 0.2f, scale_rgb(b.wall, 0.7f));
    // The curtain wall around the courtyard, following the ground, with a gate gap.
    const int WALL = 18;
    f32 wr = scenery_keep_wall_radius(b);
    const TrackTerrain& t = s.world->terrain;
    for (int i = 0; i < WALL; i++) {
        if (i == 0) continue;  // the gate
        f32 a0 = (f32)i * (6.2831853f / (f32)WALL), a1 = (f32)(i + 1) * (6.2831853f / (f32)WALL);
        Vec2 q0 = c + Vec2(cosf(a0), sinf(a0)) * wr, q1 = c + Vec2(cosf(a1), sinf(a1)) * wr;
        f32 y0 = terrain_height(t, q0), y1 = terrain_height(t, q1);
        beam(p, q0, q1, y0, y1, 0.8f, -0.8f, 3.6f + 0.8f * (f32)((i * 7) % 3), (i & 1) ? b.wall : dark, true, 3.0f);
    }
}

// The church tower: a square shaft at one end of the nave, belfry openings and a slate spire.
void build_church_tower(MeshData* md, const Scenery& s, const SceneryBuilding& b) {
    Vec2 u = b.ridge_dir, v = perp(u);
    f32 h = b.tower * 0.5f;
    Vec2 c = b.tower_c;
    Vec2 fp[4] = {c - u * h - v * h, c + u * h - v * h, c + u * h + v * h, c - u * h + v * h};
    f32 top = b.eave + b.ridge + Max(4.0f, b.tower * 1.1f);
    MeshPart* w = md->part(MeshMaterial::Concrete);
    prism(w, fp, b.base, top, b.wall, 4.0f, false);
    // Dark belfry openings on each side, just under the spire.
    MeshPart* pd = md->part(MeshMaterial::Plain);
    for (int i = 0; i < 4; i++) {
        Vec2 a = fp[i], e = fp[(i + 1) % 4];
        Vec2 o = right_of(normalize(e - a)) * 0.05f;
        Vec2 a2 = lerp(a, e, 0.35f) + o, e2 = lerp(a, e, 0.65f) + o;
        quad(pd, at(a2, top - 3.2f), at(e2, top - 3.2f), at(e2, top - 1.2f), at(a2, top - 1.2f), at(o, 0), rgba(36, 34, 32));
    }
    // The spire: a pyramid (signed as a steep roof).
    MeshPart* r = md->part(MeshMaterial::Roof);
    f32 spire = b.tower * 2.4f;
    Vec3 apex = at(c, top + spire);
    for (int i = 0; i < 4; i++) {
        Vec2 a = fp[i] + (fp[i] - c) * 0.08f, e = fp[(i + 1) % 4] + (fp[(i + 1) % 4] - c) * 0.08f;
        Vec2 o = right_of(normalize(e - a));
        Vec3 out = normalize(at(o, 0) + UP * 0.35f);
        u32 i0 = vert(r, at(a, top), out, 0, 2.5f, b.roof);
        u32 i1 = vert(r, at(e, top), out, b.tower / 3.0f, 2.5f, b.roof);
        u32 i2 = vert(r, apex, out, b.tower / 6.0f, 0, b.roof);
        tri_facing(r, i0, i1, i2, out);
    }
    (void)s;
}

void build_building(MeshData* md, const Scenery& s, const SceneryBuilding& b, u32 index) {
    const Vec2* fp = &s.pts[b.first];
    u32 n = b.count;
    MeshMaterial wm = MeshMaterial::Facade;
    if (b.style == BuildingStyle::Industrial || b.style == BuildingStyle::Garage) wm = MeshMaterial::Cladding;
    else if (b.style == BuildingStyle::Shed || b.style == BuildingStyle::Canopy) wm = MeshMaterial::Concrete;
    if (b.style == BuildingStyle::Canopy) {
        // A roof on posts.
        MeshPart* c = md->part(MeshMaterial::Concrete);
        flat_roof(c, fp, n, b.eave, b.roof, true);
        for (u32 i = 0; i < n; i++) post(c, fp[i], 0.15f, b.base, b.eave - 0.1f, rgba(160, 160, 158));
        return;
    }
    if (b.style == BuildingStyle::Tower) {
        build_keep(md, s, b);
        return;
    }
    if (b.style == BuildingStyle::Church) wm = MeshMaterial::Concrete;
    MeshPart* wp = md->part(wm);
    f32 perim = 0;
    f32 tex_u = wm == MeshMaterial::Facade ? b.bay : wm == MeshMaterial::Cladding ? 2.0f : 4.0f;
    f32 tex_v = wm == MeshMaterial::Facade ? b.floor_h : wm == MeshMaterial::Cladding ? 4.0f : 4.0f;
    for (u32 i = 0; i < n; i++) {
        Vec2 a = fp[i], c = fp[(i + 1) % n];
        f32 l = distance(a, c);
        if (l < 0.05f) continue;
        Vec2 o = right_of((c - a) / l);  // outwards (counter-clockwise footprint)
        // Facades: whole bays per wall so the windows do not run into the corners.
        f32 u0 = perim / tex_u, u1 = (perim + l) / tex_u;
        if (wm == MeshMaterial::Facade) {
            f32 bays = Max(1.0f, roundf(l / tex_u));
            u0 = 0;
            u1 = bays;
        }
        Vec3 cs[4] = {at(a, b.base), at(c, b.base), at(c, b.eave), at(a, b.eave)};
        f32 vb = (b.eave - b.base) / tex_v;
        Vec2 uv[4] = {Vec2(u0, vb), Vec2(u1, vb), Vec2(u1, 0), Vec2(u0, 0)};
        quad_uv(wp, cs, uv, at(o, 0), with_ao(b.wall, 200), with_ao(b.wall, 255));
        perim += l;
    }
    if (b.ridge > 0.0f) {
        pitched_roof(md, b, fp, hash3(index, n, 0x9u));
    } else {
        MeshPart* r = md->part(MeshMaterial::Concrete);
        flat_roof(r, fp, n, b.eave, b.roof);
        // A low parapet around big flat roofs.
        if (n <= 64 && b.eave - b.base > 6.0f) {
            for (u32 i = 0; i < n; i++) {
                Vec2 a = fp[i], c = fp[(i + 1) % n];
                Vec2 o = right_of(normalize(c - a));
                Vec3 q[4] = {at(a, b.eave), at(c, b.eave), at(c, b.eave + 0.6f), at(a, b.eave + 0.6f)};
                quad(r, q[0], q[1], q[2], q[3], at(o, 0), b.wall);
                quad(r, q[0], q[1], q[2], q[3], -at(o, 0), b.roof);
            }
        }
    }
    if (b.style == BuildingStyle::Church && b.tower > 0.0f) build_church_tower(md, s, b);
    // Garages: roller doors and a team board above them.
    if (b.style == BuildingStyle::Garage && b.door_edge >= 0 && (u32)b.door_edge < n) {
        Vec2 a = fp[b.door_edge], c = fp[(b.door_edge + 1) % n];
        f32 l = distance(a, c);
        Vec2 d = (c - a) / Max(l, 1e-3f), o = right_of(d) * 0.06f;
        MeshPart* pd = md->part(MeshMaterial::Plain);
        u32 doors = (u32)Max(0.0f, floorf((l - 1.0f) / 5.0f));
        f32 start = (l - (f32)doors * 5.0f) * 0.5f;
        f32 top = Min(b.eave - 1.6f, b.base + 0.3f + 4.6f);
        for (u32 k = 0; k < doors; k++) {
            f32 s0 = start + (f32)k * 5.0f + 0.6f, s1 = s0 + 3.8f;
            Vec2 qa = a + d * s0 + o, qb = a + d * s1 + o;
            f32 g = Max(b.base + 0.3f, Min(terrain_height(s.world->terrain, qa), terrain_height(s.world->terrain, qb)));
            u32 h = hash3(index, k, 0xd0u);
            u32 col = (h & 3u) == 0u ? rgba(28, 28, 32) : rgba(120, 124, 130);
            quad(pd, at(qa, g - 0.3f), at(qb, g - 0.3f), at(qb, top), at(qa, top), at(o, 0), col);
        }
        static const u32 TEAM[] = {rgba(200, 30, 30), rgba(30, 70, 170), rgba(20, 20, 24), rgba(230, 120, 20), rgba(30, 130, 90), rgba(230, 230, 230)};
        Vec2 qa = a + d * 0.4f + o * 1.2f, qb = c - d * 0.4f + o * 1.2f;
        quad(pd, at(qa, b.eave - 1.3f), at(qb, b.eave - 1.3f), at(qb, b.eave - 0.3f), at(qa, b.eave - 0.3f), at(o, 0),
             TEAM[hash3(index, 1u, 0xe1u) % 6u]);
    }
}

// ---------------------------------------------------------------------------------------------
// Stands

void build_stand(MeshData* md, const SceneryStand& st) {
    MeshPart* con = md->part(MeshMaterial::Concrete);
    MeshPart* seats = md->part(MeshMaterial::Plain);
    Vec2 along = st.f1 - st.f0;
    f32 len = length(along);
    if (len < 1.0f) return;
    const f32 front_h = 1.6f;
    f32 top = Max(st.top, front_h + 1.0f);
    i32 rows = Clamp((i32)(st.depth / 0.85f), 3, 48);
    f32 rd = st.depth / (f32)rows, rise = (top - front_h) / (f32)rows;
    f32 y0 = st.base;
    auto P = [&](f32 t, f32 dd, f32 y) { return at(st.f0 + along * t + st.back * dd, y0 + y); };
    Vec3 fwd = at(-st.back, 0);
    // Front podium.
    quad(con, P(0, 0, -0.5f), P(1, 0, -0.5f), P(1, 0, front_h), P(0, 0, front_h), fwd, CONCRETE);
    for (i32 k = 0; k < rows; k++) {
        f32 d0 = (f32)k * rd, d1 = d0 + rd;
        f32 ya = front_h + (f32)k * rise, yb = ya + rise;
        // Riser (concrete) and tread (seats).
        quad(con, P(0, d0, ya), P(1, d0, ya), P(1, d0, yb), P(0, d0, yb), fwd, rgba(170, 168, 162));
        u32 col = (k % 2) ? st.seat[0] : st.seat[1];
        if ((k / 2) % 3 == 1) col = st.seat[0];
        quad(seats, P(0, d0, yb), P(1, d0, yb), P(1, d1, yb), P(0, d1, yb), UP, col);
    }
    // Sides, back wall.
    for (int e = 0; e < 2; e++) {
        f32 t = (f32)e;
        Vec3 out = at(along * (e ? 1.0f : -1.0f), 0);
        Vec3 c[4] = {P(t, 0, -0.5f), P(t, st.depth, -0.5f), P(t, st.depth, top + 1.0f), P(t, 0, front_h + rise + 1.0f)};
        Vec2 uv[4] = {Vec2(0, 0), Vec2(st.depth / 4.0f, 0), Vec2(st.depth / 4.0f, (top + 1.5f) / 4.0f), Vec2(0, (front_h + 1.5f) / 4.0f)};
        quad_uv(con, c, uv, out, CONCRETE);
    }
    f32 back_top = top + (st.roof ? 3.4f : 1.0f);
    quad(con, P(0, st.depth, -0.5f), P(1, st.depth, -0.5f), P(1, st.depth, back_top), P(0, st.depth, back_top), at(st.back, 0), CONCRETE);
    quad(con, P(0, st.depth, -0.5f), P(1, st.depth, -0.5f), P(1, st.depth, back_top), P(0, st.depth, back_top), -at(st.back, 0), rgba(150, 148, 142));
    if (st.roof) {
        // A cantilever roof from the back wall, falling a little towards the track.
        MeshPart* r = md->part(MeshMaterial::Cladding);
        f32 reach = -0.6f;
        Vec3 a0 = P(-0.01f, st.depth + 0.3f, back_top), a1 = P(1.01f, st.depth + 0.3f, back_top);
        Vec3 b0 = P(-0.01f, reach, back_top - 0.9f), b1 = P(1.01f, reach, back_top - 0.9f);
        u32 rc = rgba(226, 228, 230);
        quad(r, a0, a1, b1, b0, UP, rc, 2.0f);
        Vec3 dn(0, -0.3f, 0);
        quad(r, a0 + dn, a1 + dn, b1 + dn, b0 + dn, -UP, rgba(170, 172, 176), 2.0f);
        quad(r, b0, b1, b1 + dn, b0 + dn, fwd, rc, 2.0f);
    }
}

// ---------------------------------------------------------------------------------------------
// Lines

f32 surface_offset(const SceneryLine& ln) {
    switch (ln.kind) {
        case SceneryLineKind::Road: return ln.major ? 0.13f : 0.11f;
        case SceneryLineKind::Path: return 0.08f;
        case SceneryLineKind::Dirt: return 0.06f;
        case SceneryLineKind::Rail: return 0.15f;
        case SceneryLineKind::PitLane: return 0.12f;
        default: return 0.0f;
    }
}

MeshMaterial surface_material(SceneryLineKind k) {
    switch (k) {
        case SceneryLineKind::Dirt: return MeshMaterial::Dirt;
        case SceneryLineKind::Rail: return MeshMaterial::Railbed;
        default: return MeshMaterial::Asphalt;
    }
}

// Left / right edge offsets (miter, limited) of the line's points.
void line_normals(const Vec2* p, u32 n, Array<Vec2>* out) {
    out->resize(n);
    for (u32 k = 0; k < n; k++) {
        Vec2 d0 = k > 0 ? normalize(p[k] - p[k - 1]) : normalize(p[1] - p[0]);
        Vec2 d1 = k + 1 < n ? normalize(p[k + 1] - p[k]) : d0;
        Vec2 m = normalize(d0 + d1);
        if (length_sq(m) < 0.5f) m = d1;
        Vec2 nn = right_of(m);
        f32 c = dot(nn, right_of(d1));
        (*out)[k] = nn / Max(c, 0.5f);
    }
}

void build_surface(MeshData* major, MeshData* draped, const Scenery& s, const SceneryLine& ln) {
    const Vec2* p = &s.line_pts[ln.first];
    const f32* y = &s.line_y[ln.first];
    const f32* lift = &s.line_lift[ln.first];
    u32 n = ln.count;
    Array<Vec2> nrm;
    line_normals(p, n, &nrm);
    const TrackTerrain& t = s.world->terrain;
    f32 off = surface_offset(ln);
    MeshMaterial m = surface_material(ln.kind);
    f32 rep = proctex::metres_per_repeat(m);
    bool rail = ln.kind == SceneryLineKind::Rail;
    f32 along = 0;
    for (u32 k = 0; k + 1 < n; k++) {
        f32 seg = distance(p[k], p[k + 1]);
        bool lifted = lift[k] > 0.25f || lift[k + 1] > 0.25f;
        MeshPart* part = (lifted ? major : draped)->part(m);
        Vec2 L[2] = {p[k] - nrm[k] * ln.half_w, p[k + 1] - nrm[k + 1] * ln.half_w};
        Vec2 R[2] = {p[k] + nrm[k] * ln.half_w, p[k + 1] + nrm[k + 1] * ln.half_w};
        f32 yl[2], yr[2];
        for (int e = 0; e < 2; e++) {
            u32 i = k + (u32)e;
            if (lifted) {
                yl[e] = yr[e] = y[i];
            } else {
                yl[e] = terrain_height(t, L[e]) + off;
                yr[e] = terrain_height(t, R[e]) + off;
            }
        }
        Vec3 c[4] = {at(L[0], yl[0]), at(R[0], yr[0]), at(R[1], yr[1]), at(L[1], yl[1])};
        Vec2 uv[4];
        if (rail) {
            uv[0] = Vec2(0, along / rep);
            uv[1] = Vec2(1, along / rep);
            uv[2] = Vec2(1, (along + seg) / rep);
            uv[3] = Vec2(0, (along + seg) / rep);
        } else {
            for (int q = 0; q < 4; q++) uv[q] = Vec2(c[q].x / rep, c[q].z / rep);
        }
        quad_uv(part, c, uv, UP, ln.color);
        if (lifted) {
            MeshPart* con = major->part(MeshMaterial::Concrete);
            for (int sd = 0; sd < 2; sd++) {
                Vec2* E = sd ? R : L;
                f32* ye = sd ? yr : yl;
                Vec2 o = (sd ? nrm[k] : -nrm[k]);
                Vec3 out = at(o, 0);
                if (ln.bridge) {
                    // Deck edge, parapet.
                    quad(con, at(E[0], ye[0] - 0.9f), at(E[1], ye[1] - 0.9f), at(E[1], ye[1]), at(E[0], ye[0]), out, CONCRETE);
                    beam(con, E[0] + o * 0.15f, E[1] + o * 0.15f, ye[0], ye[1], 0.15f, 0.0f, 1.0f, CONCRETE, false);
                } else {
                    // A retaining wall down to the land.
                    f32 g0 = terrain_height(t, E[0]) - 0.3f, g1 = terrain_height(t, E[1]) - 0.3f;
                    quad(con, at(E[0], Min(g0, ye[0])), at(E[1], Min(g1, ye[1])), at(E[1], ye[1]), at(E[0], ye[0]), out, CONCRETE);
                }
            }
            if (ln.bridge) {
                Vec3 dn(0, -0.9f, 0);
                quad(con, c[0] + dn, c[1] + dn, c[2] + dn, c[3] + dn, -UP, rgba(150, 148, 144));
                // A pier every ~20 m where the deck is high.
                if (lift[k] > 2.0f && (u32)(along / 20.0f) != (u32)((along + seg) / 20.0f)) {
                    Vec2 q = p[k];
                    Vec2 a = right_of(nrm[k]);
                    f32 hw = ln.half_w * 0.7f;
                    Vec2 fp[4] = {q - nrm[k] * hw - a * 0.6f, q + nrm[k] * hw - a * 0.6f, q + nrm[k] * hw + a * 0.6f, q - nrm[k] * hw + a * 0.6f};
                    prism(con, fp, terrain_height(t, q) - 1.0f, y[k] - 0.9f, CONCRETE, 4.0f, false);
                }
            }
        }
        if (rail) {
            // Rails on the bed.
            MeshPart* st = major->part(MeshMaterial::CarMetal);
            for (int r = -1; r <= 1; r += 2) {
                Vec2 a = p[k] + nrm[k] * (0.72f * (f32)r), b = p[k + 1] + nrm[k + 1] * (0.72f * (f32)r);
                f32 ya = lifted ? y[k] : terrain_height(t, a) + off, yb = lifted ? y[k + 1] : terrain_height(t, b) + off;
                beam(st, a, b, ya, yb, 0.04f, 0.0f, 0.16f, rgba(126, 120, 114), false, 1.0f);
            }
        }
        if (ln.kind == SceneryLineKind::PitLane) {
            // White lines along both edges.
            MeshPart* lp = draped->part(MeshMaterial::Line);
            for (int sd = 0; sd < 2; sd++) {
                f32 o0 = ln.half_w - 0.5f, o1 = ln.half_w - 0.3f;
                f32 sg = sd ? 1.0f : -1.0f;
                Vec2 a0 = p[k] + nrm[k] * (o0 * sg), a1 = p[k] + nrm[k] * (o1 * sg);
                Vec2 b0 = p[k + 1] + nrm[k + 1] * (o0 * sg), b1 = p[k + 1] + nrm[k + 1] * (o1 * sg);
                auto hy = [&](Vec2 q, u32 i) { return (lifted ? y[i] : terrain_height(t, q) + off) + 0.02f; };
                Vec3 c2[4] = {at(a0, hy(a0, k)), at(a1, hy(a1, k)), at(b1, hy(b1, k + 1)), at(b0, hy(b0, k + 1))};
                Vec2 uv2[4] = {Vec2(0, 0), Vec2(1, 0), Vec2(1, seg / 4.0f), Vec2(0, seg / 4.0f)};
                quad_uv(lp, c2, uv2, UP, rgba(240, 240, 236));
            }
        }
        along += seg;
    }
}

void build_barrier(MeshData* minor, const Scenery& s, const SceneryLine& ln) {
    const Vec2* p = &s.line_pts[ln.first];
    const f32* y = &s.line_y[ln.first];
    u32 n = ln.count;
    f32 along = 0;
    for (u32 k = 0; k + 1 < n; k++) {
        Vec2 a = p[k], b = p[k + 1];
        f32 seg = distance(a, b);
        if (seg < 0.05f) continue;
        bool first = k == 0, last = k + 2 == n;
        switch (ln.kind) {
            case SceneryLineKind::Wall:
                beam(minor->part(MeshMaterial::Concrete), a, b, y[k], y[k + 1], ln.half_w, -0.4f, ln.height, ln.color, first || last);
                break;
            case SceneryLineKind::PitWall: {
                MeshPart* c = minor->part(MeshMaterial::Concrete);
                beam(c, a, b, y[k], y[k + 1], ln.half_w, -0.4f, ln.height, ln.color, first || last);
                // A fence on top.
                MeshPart* f = minor->part(MeshMaterial::Plain);
                beam(f, a, b, y[k] + ln.height, y[k + 1] + ln.height, 0.03f, 2.3f, 2.38f, STEEL, false, 1.0f);
                beam(f, a, b, y[k] + ln.height, y[k + 1] + ln.height, 0.015f, 1.2f, 1.23f, STEEL, false, 1.0f);
                if (first || (u32)(along / 4.0f) != (u32)((along + seg) / 4.0f)) post(f, a, 0.04f, y[k] + ln.height, y[k] + ln.height + 2.4f, STEEL);
                break;
            }
            case SceneryLineKind::Hedge: {
                MeshPart* h = minor->part(MeshMaterial::Foliage);
                beam(h, a, b, y[k], y[k + 1], ln.half_w, -0.3f, ln.height, ln.color, first || last, 2.5f);
                break;
            }
            case SceneryLineKind::Fence:
            case SceneryLineKind::WoodFence:
            case SceneryLineKind::GuardRail:
            case SceneryLineKind::CatchFence: {
                MeshPart* f = minor->part(MeshMaterial::Plain);
                f32 every = ln.kind == SceneryLineKind::GuardRail ? 2.0f : ln.kind == SceneryLineKind::WoodFence ? 2.5f : ln.kind == SceneryLineKind::CatchFence ? 4.0f : 3.0f;
                u32 pc = ln.kind == SceneryLineKind::WoodFence ? rgba(120, 90, 62) : rgba(110, 114, 118);
                f32 ps = ln.kind == SceneryLineKind::WoodFence ? 0.06f : 0.04f;
                if (first || (u32)(along / every) != (u32)((along + seg) / every)) post(f, a, ps, y[k] - 0.3f, y[k] + ln.height, pc);
                if (last) post(f, b, ps, y[k + 1] - 0.3f, y[k + 1] + ln.height, pc);
                if (ln.kind == SceneryLineKind::GuardRail) {
                    beam(f, a, b, y[k], y[k + 1], 0.06f, ln.height - 0.33f, ln.height, ln.color, first || last, 1.0f);
                } else if (ln.kind == SceneryLineKind::WoodFence) {
                    beam(f, a, b, y[k], y[k + 1], 0.025f, ln.height * 0.35f, ln.height * 0.35f + 0.12f, ln.color, false, 1.0f);
                    beam(f, a, b, y[k], y[k + 1], 0.025f, ln.height * 0.8f, ln.height * 0.8f + 0.12f, ln.color, false, 1.0f);
                } else {
                    // Wires and a top tube.
                    i32 wires = ln.kind == SceneryLineKind::CatchFence ? 5 : 3;
                    for (i32 wv = 1; wv <= wires; wv++) {
                        f32 hh = ln.height * (f32)wv / (f32)(wires + 1) * (ln.kind == SceneryLineKind::CatchFence ? 1.0f : 0.95f);
                        beam(f, a, b, y[k], y[k + 1], 0.012f, hh, hh + 0.025f, ln.color, false, 1.0f);
                    }
                    beam(f, a, b, y[k], y[k + 1], 0.03f, ln.height - 0.06f, ln.height, ln.color, false, 1.0f);
                }
                break;
            }
            default: break;
        }
        along += seg;
    }
}

// ---------------------------------------------------------------------------------------------
// Props

void build_gantry(MeshData* md, const SceneryProp& pr) {
    MeshPart* pl = md->part(MeshMaterial::Plain);
    Vec3 r = pr.right;
    Vec3 f(r.z, 0, -r.x);  // the racing direction: right = cross(forward, up)
    Vec2 rr(r.x, -r.z), ff(f.x, -f.z);
    Vec2 c = world_to_track(pr.pos);
    f32 y = pr.pos.y;
    const f32 beam_y0 = 6.6f, beam_y1 = 7.5f;
    u32 grey = rgba(72, 76, 84);
    for (int sd = 0; sd < 2; sd++) {
        Vec2 q = c + rr * (sd ? pr.span_r : -pr.span_l);
        post(pl, q, 0.3f, y - 3.0f, y + beam_y1, grey);
    }
    Vec2 a = c - rr * (pr.span_l + 0.3f), b = c + rr * (pr.span_r + 0.3f);
    beam(pl, a, b, y, y, 0.45f, beam_y0, beam_y1, grey, true, 1.0f);
    // Chequered band on the face towards the grid, and the light panel.
    MeshPart* line = md->part(MeshMaterial::Plain);
    f32 len = pr.span_l + pr.span_r + 0.6f;
    i32 squares = (i32)(len / 0.9f);
    Vec2 face = -ff * 0.47f;
    for (i32 k = 0; k < squares; k++) {
        f32 t0 = (f32)k / (f32)squares, t1 = (f32)(k + 1) / (f32)squares;
        for (int row = 0; row < 2; row++) {
            u32 col = ((k + row) & 1) ? rgba(20, 20, 22) : rgba(240, 240, 240);
            f32 h0 = beam_y0 + 0.05f + 0.4f * (f32)row, h1 = h0 + 0.4f;
            Vec2 qa = lerp(a, b, t0) + face, qb = lerp(a, b, t1) + face;
            quad(line, at(qa, y + h0), at(qb, y + h0), at(qb, y + h1), at(qa, y + h1), at(-ff, 0), col);
        }
    }
    Vec2 pa = c - rr * 2.2f - ff * 0.1f, pb = c + rr * 2.2f - ff * 0.1f;
    beam(pl, pa, pb, y, y, 0.25f, beam_y0 - 1.1f, beam_y0, rgba(24, 24, 26), true, 1.0f);
    for (i32 k = 0; k < 5; k++) {
        Vec2 q = c + rr * (-1.6f + 0.8f * (f32)k) - ff * 0.37f;
        for (int row = 0; row < 2; row++) {
            f32 hy = y + beam_y0 - 0.8f + 0.42f * (f32)row;
            Vec2 qa = q - rr * 0.15f, qb = q + rr * 0.15f;
            quad(line, at(qa, hy), at(qb, hy), at(qb, hy + 0.3f), at(qa, hy + 0.3f), at(-ff, 0), rgba(110, 16, 14));
        }
    }
}

void build_marshal(MeshData* md, const SceneryProp& pr) {
    MeshPart* pl = md->part(MeshMaterial::Plain);
    Vec2 n(pr.right.x, -pr.right.z), a = perp(n);
    Vec2 q = world_to_track(pr.pos);
    f32 y = pr.pos.y;
    Vec2 fp[4] = {q - a * 1.1f - n * 1.1f, q + a * 1.1f - n * 1.1f, q + a * 1.1f + n * 1.1f, q - a * 1.1f + n * 1.1f};
    prism(pl, fp, y - 0.3f, y + 2.5f, rgba(236, 236, 232), 2.0f, false);
    Vec2 rf[4] = {q - a * 1.4f - n * 1.4f, q + a * 1.4f - n * 1.4f, q + a * 1.4f + n * 1.4f, q - a * 1.4f + n * 1.4f};
    prism(pl, rf, y + 2.5f, y + 2.7f, rgba(232, 112, 26), 2.0f);
    // A window band towards the track, a flag pole with a yellow flag.
    Vec2 w0 = q - a * 0.9f - n * 1.12f, w1 = q + a * 0.9f - n * 1.12f;
    quad(pl, at(w0, y + 1.3f), at(w1, y + 1.3f), at(w1, y + 2.1f), at(w0, y + 2.1f), at(-n, 0), rgba(40, 44, 52));
    Vec2 pole = q + a * 1.3f - n * 1.3f;
    post(pl, pole, 0.03f, y + 2.7f, y + 5.2f, rgba(200, 200, 200));
    Vec3 f0 = at(pole, y + 4.4f), f1 = at(pole + a * 0.9f, y + 4.5f), f2 = at(pole + a * 0.9f, y + 5.1f), f3 = at(pole, y + 5.15f);
    quad(pl, f0, f1, f2, f3, at(-n, 0), rgba(240, 210, 30));
    quad(pl, f0, f1, f2, f3, at(n, 0), rgba(240, 210, 30));
}

// ---------------------------------------------------------------------------------------------
// Trees (unit size: height 1, crown width 1)

constexpr u32 LEAF = 0xFFu;  // blend.r = 255: the instance colour applies

void icosphere(Array<Vec3>* v, Array<u32>* f, int sub) {
    const f32 t = 1.618034f;
    Vec3 base[12] = {Vec3(-1, t, 0), Vec3(1, t, 0), Vec3(-1, -t, 0), Vec3(1, -t, 0), Vec3(0, -1, t), Vec3(0, 1, t),
                     Vec3(0, -1, -t), Vec3(0, 1, -t), Vec3(t, 0, -1), Vec3(t, 0, 1), Vec3(-t, 0, -1), Vec3(-t, 0, 1)};
    const u32 faces[60] = {0, 11, 5, 0, 5, 1, 0, 1, 7, 0, 7, 10, 0, 10, 11, 1, 5, 9, 5, 11, 4, 11, 10, 2, 10, 7, 6, 7, 1, 8,
                           3, 9, 4, 3, 4, 2, 3, 2, 6, 3, 6, 8, 3, 8, 9, 4, 9, 5, 2, 4, 11, 6, 2, 10, 8, 6, 7, 9, 8, 1};
    v->clear();
    f->clear();
    for (Vec3 p : base) v->push(normalize(p));
    f->push_many(faces, 60);
    for (int s = 0; s < sub; s++) {
        Array<u32> nf;
        for (u32 k = 0; k + 2 < f->count; k += 3) {
            u32 a = (*f)[k], b = (*f)[k + 1], c = (*f)[k + 2];
            auto mid = [&](u32 i, u32 j) {
                Vec3 m = normalize(((*v)[i] + (*v)[j]) * 0.5f);
                for (u32 q = 12; q < v->count; q++)
                    if (length_sq((*v)[q] - m) < 1e-8f) return q;
                v->push(m);
                return v->count - 1;
            };
            u32 ab = mid(a, b), bc = mid(b, c), ca = mid(c, a);
            u32 add[12] = {a, ab, ca, b, bc, ab, c, ca, bc, ab, bc, ca};
            nf.push_many(add, 12);
        }
        f->copy_from(nf);
    }
}

// A lumpy crown blob: centre c, radii r, colour; normals point out of the blob (soft light).
void blob(MeshPart* p, Vec3 c, Vec3 r, int sub, u32 color, u32 seed) {
    Array<Vec3> v;
    Array<u32> f;
    icosphere(&v, &f, sub);
    u32 base = p->verts.count;
    for (u32 i = 0; i < v.count; i++) {
        Vec3 d = v[i];
        f32 bump = 0.86f + 0.28f * unit(hash3(i, seed, 0xb10bu));
        Vec3 pos = c + Vec3(d.x * r.x, d.y * r.y, d.z * r.z) * bump;
        Vec3 n = normalize(Vec3(d.x / r.x, d.y / r.y, d.z / r.z) + Vec3(0, 0.25f, 0));
        // Darker inside and underneath (ambient occlusion in alpha).
        u32 ao = (u32)Clamp(150.0f + 105.0f * (d.y * 0.5f + 0.5f), 0.0f, 255.0f);
        vert(p, pos, n, (pos.x + pos.z) * 3.0f, pos.y * 3.0f, with_ao(color, ao), LEAF);
    }
    for (u32 k = 0; k + 2 < f.count; k += 3) {
        Vec3 a = p->verts[base + f[k]].pos, b = p->verts[base + f[k + 1]].pos, cc = p->verts[base + f[k + 2]].pos;
        Vec3 out = (a + b + cc) * (1.0f / 3.0f) - c;
        tri_facing(p, base + f[k], base + f[k + 1], base + f[k + 2], out);
    }
}

// A tapered prism (trunk) of `sides` sides from y0 to y1, radii r0 / r1, bent sideways by `bend` at the top.
void trunk(MeshPart* p, int sides, f32 y0, f32 y1, f32 r0, f32 r1, u32 color, f32 bend = 0.0f, int segs = 1) {
    for (int sgm = 0; sgm < segs; sgm++) {
        f32 ta = (f32)sgm / (f32)segs, tb = (f32)(sgm + 1) / (f32)segs;
        f32 ya = lerpf(y0, y1, ta), yb = lerpf(y0, y1, tb), ra = lerpf(r0, r1, ta), rb = lerpf(r0, r1, tb);
        f32 xa = bend * ta * ta, xb = bend * tb * tb;
        for (int i = 0; i < sides; i++) {
            f32 a0 = 6.2831853f * (f32)i / (f32)sides, a1 = 6.2831853f * (f32)(i + 1) / (f32)sides;
            Vec3 n0(cosf(a0), 0, sinf(a0)), n1(cosf(a1), 0, sinf(a1));
            u32 i0 = vert(p, Vec3(xa + n0.x * ra, ya, n0.z * ra), n0, (f32)i / (f32)sides, ya * 4.0f, with_ao(color, 170));
            u32 i1 = vert(p, Vec3(xa + n1.x * ra, ya, n1.z * ra), n1, (f32)(i + 1) / (f32)sides, ya * 4.0f, with_ao(color, 170));
            u32 i2 = vert(p, Vec3(xb + n1.x * rb, yb, n1.z * rb), n1, (f32)(i + 1) / (f32)sides, yb * 4.0f, with_ao(color, 230));
            u32 i3 = vert(p, Vec3(xb + n0.x * rb, yb, n0.z * rb), n0, (f32)i / (f32)sides, yb * 4.0f, with_ao(color, 230));
            Vec3 out = (n0 + n1) * 0.5f;
            tri_facing(p, i0, i1, i2, out);
            tri_facing(p, i0, i2, i3, out);
        }
    }
}

// A cone (conifer tier): base radius r at y0, apex at y1, with a flat underside.
void cone(MeshPart* p, int sides, f32 y0, f32 y1, f32 r, u32 color, u32 seed) {
    Vec3 apex(0, y1, 0);
    f32 slope = r / Max(y1 - y0, 1e-3f);
    for (int i = 0; i < sides; i++) {
        f32 a0 = 6.2831853f * ((f32)i + 0.3f * unit(hash3((u32)i, seed, 1u))) / (f32)sides;
        f32 a1 = 6.2831853f * ((f32)(i + 1) + 0.3f * unit(hash3((u32)((i + 1) % sides), seed, 1u))) / (f32)sides;
        Vec3 b0(cosf(a0) * r, y0, sinf(a0) * r), b1(cosf(a1) * r, y0, sinf(a1) * r);
        Vec3 n0 = normalize(Vec3(cosf(a0), slope, sinf(a0))), n1 = normalize(Vec3(cosf(a1), slope, sinf(a1)));
        Vec3 na = normalize(n0 + n1);
        u32 i0 = vert(p, b0, n0, (f32)i / (f32)sides, 0, with_ao(color, 175), LEAF);
        u32 i1 = vert(p, b1, n1, (f32)(i + 1) / (f32)sides, 0, with_ao(color, 175), LEAF);
        u32 i2 = vert(p, apex, na, ((f32)i + 0.5f) / (f32)sides, (y1 - y0) * 4.0f, with_ao(color, 255), LEAF);
        tri_facing(p, i0, i1, i2, na);
        u32 j0 = vert(p, b0, -UP, b0.x, b0.z, with_ao(color, 120), LEAF);
        u32 j1 = vert(p, b1, -UP, b1.x, b1.z, with_ao(color, 120), LEAF);
        u32 j2 = vert(p, Vec3(0, y0 + (y1 - y0) * 0.15f, 0), -UP, 0, 0, with_ao(color, 120), LEAF);
        tri_facing(p, j0, j1, j2, -UP);
    }
}

// A palm frond: from the crown outwards along direction a (unit, horizontal), drooping; both sides.
void frond(MeshPart* p, f32 top, Vec3 a, int segs, u32 color) {
    Vec3 side = cross(UP, a);
    const f32 rs[5] = {0.0f, 0.16f, 0.32f, 0.44f, 0.52f};
    const f32 ys[5] = {0.0f, 0.05f, 0.03f, -0.06f, -0.18f};
    const f32 ws[5] = {0.02f, 0.09f, 0.10f, 0.07f, 0.0f};
    int step = segs >= 4 ? 1 : 2;
    for (int k = 0; k + step <= 4; k += step) {
        int k1 = k + step;
        Vec3 c0 = a * rs[k] + Vec3(0, top + ys[k], 0), c1 = a * rs[k1] + Vec3(0, top + ys[k1], 0);
        Vec3 q[4] = {c0 - side * ws[k], c0 + side * ws[k], c1 + side * ws[k1], c1 - side * ws[k1]};
        Vec3 n = normalize(cross(q[1] - q[0], q[3] - q[0]));
        if (n.y < 0.0f) n = -n;
        for (int face = 0; face < 2; face++) {
            Vec3 fn = face ? -n : n;
            u32 i[4];
            for (int m = 0; m < 4; m++) i[m] = vert(p, q[m], fn, (f32)(m & 1), (f32)k * 0.25f, with_ao(color, face ? 170 : 240), LEAF);
            tri_facing(p, i[0], i[1], i[2], fn);
            tri_facing(p, i[0], i[2], i[3], fn);
        }
    }
}

}  // namespace

void scenery_tree_mesh(TreeKind kind, int lod, MeshData* out) {
    out->parts.clear();
    MeshPart* p = out->part(MeshMaterial::Foliage);
    switch (kind) {
        case TreeKind::Broadleaf: {
            u32 green = rgba(82, 118, 50);
            trunk(p, lod ? 3 : 6, -0.05f, 0.5f, 0.045f, 0.03f, TRUNK);
            if (lod) {
                blob(p, Vec3(0, 0.62f, 0), Vec3(0.5f, 0.38f, 0.5f), 0, green, 1u);
            } else {
                blob(p, Vec3(0, 0.64f, 0), Vec3(0.44f, 0.34f, 0.44f), 1, green, 1u);
                blob(p, Vec3(0.18f, 0.52f, 0.12f), Vec3(0.30f, 0.24f, 0.30f), 0, green, 2u);
                blob(p, Vec3(-0.16f, 0.56f, -0.14f), Vec3(0.30f, 0.24f, 0.30f), 0, green, 3u);
                blob(p, Vec3(0.02f, 0.80f, -0.04f), Vec3(0.26f, 0.18f, 0.26f), 0, green, 4u);
            }
            break;
        }
        case TreeKind::Conifer: {
            u32 green = rgba(52, 92, 56);
            trunk(p, lod ? 3 : 5, -0.05f, 0.3f, 0.06f, 0.045f, TRUNK);
            if (lod) {
                cone(p, 6, 0.10f, 1.0f, 0.5f, green, 1u);
            } else {
                for (int k = 0; k < 4; k++) {
                    f32 y0 = 0.12f + 0.19f * (f32)k, y1 = y0 + 0.42f - 0.04f * (f32)k;
                    cone(p, 8, y0, Min(y1, 1.0f), 0.5f * (1.0f - 0.2f * (f32)k), green, 10u + (u32)k);
                }
            }
            break;
        }
        case TreeKind::Palm: {
            u32 green = rgba(96, 128, 58);
            trunk(p, lod ? 3 : 6, -0.05f, 0.86f, 0.035f, 0.024f, rgba(138, 118, 92), 0.06f, lod ? 1 : 4);
            int n = lod ? 6 : 9;
            for (int k = 0; k < n; k++) {
                f32 ang = 6.2831853f * ((f32)k + 0.3f * unit(hash3((u32)k, 7u, 0x9u))) / (f32)n;
                Vec3 a(cosf(ang), 0, sinf(ang));
                frond(p, 0.86f, a + Vec3(0.06f, 0, 0) * 0.0f, lod ? 2 : 4, green);
            }
            if (!lod) blob(p, Vec3(0.06f, 0.86f, 0), Vec3(0.05f, 0.05f, 0.05f), 0, rgba(110, 96, 60), 9u);
            break;
        }
        case TreeKind::Pine: {
            // A bare, slightly leaning trunk and a broad, flattish crown of a few lumps on top.
            u32 green = rgba(58, 90, 48);
            trunk(p, lod ? 3 : 6, -0.05f, 0.78f, 0.05f, 0.03f, rgba(118, 84, 62), 0.05f, lod ? 1 : 3);
            if (lod) {
                blob(p, Vec3(0.04f, 0.83f, 0), Vec3(0.5f, 0.14f, 0.5f), 0, green, 31u);
            } else {
                blob(p, Vec3(0.04f, 0.84f, 0), Vec3(0.42f, 0.12f, 0.42f), 1, green, 31u);
                blob(p, Vec3(0.24f, 0.79f, 0.10f), Vec3(0.24f, 0.09f, 0.24f), 0, green, 32u);
                blob(p, Vec3(-0.16f, 0.80f, -0.16f), Vec3(0.24f, 0.10f, 0.24f), 0, green, 33u);
                blob(p, Vec3(0.06f, 0.92f, 0.04f), Vec3(0.24f, 0.07f, 0.24f), 0, green, 34u);
            }
            break;
        }
        case TreeKind::Bush:
        default: {
            u32 green = rgba(86, 114, 52);
            blob(p, Vec3(0, 0.45f, 0), Vec3(0.5f, 0.5f, 0.5f), lod ? 0 : 1, green, 21u);
            break;
        }
    }
}

bool scenery_chunk_has_skyline(const Scenery& s, i32 cx, i32 cy) {
    if (cx < 0 || cy < 0 || cx >= s.cw || cy >= s.ch) return false;
    for (u32 i : s.chunks[(u32)(cy * s.cw + cx)].buildings)
        if (s.buildings[i].eave - s.buildings[i].base >= SCENERY_SKYLINE_H) return true;
    return false;
}

void scenery_chunk_skyline(const Scenery& s, i32 cx, i32 cy, MeshData* out) {
    out->parts.clear();
    if (cx < 0 || cy < 0 || cx >= s.cw || cy >= s.ch) return;
    for (u32 i : s.chunks[(u32)(cy * s.cw + cx)].buildings)
        if (s.buildings[i].eave - s.buildings[i].base >= SCENERY_SKYLINE_H) build_building(out, s, s.buildings[i], i);
}

void scenery_chunk_mesh(const Scenery& s, i32 cx, i32 cy, MeshData* major, MeshData* minor, MeshData* draped) {
    major->parts.clear();
    minor->parts.clear();
    draped->parts.clear();
    if (cx < 0 || cy < 0 || cx >= s.cw || cy >= s.ch) return;
    const SceneryChunk& c = s.chunks[(u32)(cy * s.cw + cx)];
    for (u32 i : c.buildings) build_building(major, s, s.buildings[i], i);
    for (u32 i : c.stands) build_stand(major, s.stands[i]);
    for (u32 i : c.lines) {
        const SceneryLine& ln = s.lines[i];
        if (ln.kind <= SceneryLineKind::PitLane) build_surface(major, draped, s, ln);
        else build_barrier(minor, s, ln);
    }
    for (u32 i : c.props) {
        const SceneryProp& pr = s.props[i];
        if (pr.kind == PropKind::Gantry) build_gantry(major, pr);
        else build_marshal(major, pr);
    }
}
