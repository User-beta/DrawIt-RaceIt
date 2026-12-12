// Rally hatchback (our own design): rounded body with cut-out wheel openings under flared arches,
// a glasshouse with see-through windows in black frames, cabin with a roll cage, seats, driver and
// co-driver, bonnet vents, roof scoop, big rear wing, light pod, mud flaps, tow hooks and door
// number boards.
#include "car_parts.h"

namespace carparts {

namespace {

const f32 FZ = 1.25f, RZ = -1.25f;   // axles
const f32 ARCH_Y = 0.32f, ARCH_R = 0.375f;

// Lower body: bumpers, bonnet, doors, tailgate (z, xc, yc, hw_top, hw_bot, top, bot, ex_top, ex_bot).
const Section LOWER[] = {
    {2.07f, 0, 0.510f, 0.740f, 0.740f, 0.230f, 0.270f, 4.0f, 4.0f},
    {2.02f, 0, 0.530f, 0.800f, 0.790f, 0.280f, 0.300f, 4.0f, 4.5f},
    {1.75f, 0, 0.560f, 0.840f, 0.830f, 0.270f, 0.330f, 4.0f, 5.0f},
    {1.20f, 0, 0.600f, 0.855f, 0.845f, 0.320f, 0.380f, 4.5f, 6.0f},
    {0.60f, 0, 0.610f, 0.860f, 0.850f, 0.375f, 0.390f, 4.5f, 6.0f},
    {-0.60f, 0, 0.610f, 0.860f, 0.850f, 0.390f, 0.390f, 4.5f, 6.0f},
    {-1.50f, 0, 0.610f, 0.855f, 0.845f, 0.390f, 0.390f, 4.5f, 6.0f},
    {-1.90f, 0, 0.600f, 0.820f, 0.810f, 0.360f, 0.370f, 4.0f, 5.0f},
    {-2.03f, 0, 0.585f, 0.790f, 0.780f, 0.330f, 0.340f, 4.0f, 4.5f},
    {-2.07f, 0, 0.585f, 0.750f, 0.740f, 0.290f, 0.310f, 4.0f, 4.0f},
};

// Glasshouse: windscreen, roof, rear window; the part below yc is the top of the doors.
const Section GH[] = {
    {0.96f, 0, 0.975f, 0.800f, 0.800f, 0.010f, 0.120f, 3.0f, 3.0f},
    {0.86f, 0, 0.980f, 0.800f, 0.800f, 0.070f, 0.120f, 3.0f, 3.0f},
    {0.55f, 0, 0.985f, 0.800f, 0.800f, 0.245f, 0.120f, 3.0f, 3.0f},
    {0.25f, 0, 0.990f, 0.795f, 0.790f, 0.385f, 0.120f, 3.2f, 3.0f},
    {0.02f, 0, 0.990f, 0.790f, 0.790f, 0.455f, 0.120f, 3.4f, 3.0f},
    {-0.40f, 0, 0.995f, 0.785f, 0.790f, 0.480f, 0.120f, 3.4f, 3.0f},
    {-1.20f, 0, 1.000f, 0.780f, 0.785f, 0.465f, 0.120f, 3.4f, 3.0f},
    {-1.45f, 0, 1.000f, 0.770f, 0.780f, 0.430f, 0.120f, 3.2f, 3.0f},
    {-1.72f, 0, 0.990f, 0.740f, 0.760f, 0.270f, 0.120f, 3.0f, 3.0f},
    {-1.94f, 0, 0.970f, 0.620f, 0.640f, 0.080f, 0.120f, 3.0f, 3.0f},
    {-2.00f, 0, 0.955f, 0.540f, 0.560f, 0.010f, 0.100f, 3.0f, 3.0f},
};

const f32 Z_COWL = 0.90f, Z_WS = 0.06f, Z_RW = -1.42f, Z_RWB = -1.93f;  // windscreen / rear window rows
const f32 Z_SW0 = -1.66f, Z_SW1 = 0.86f;                               // side windows
const f32 Z_B0 = -0.50f, Z_B1 = -0.41f;                                // B-pillar

f32 roof_edge(const Section& s) { return s.yc + 0.86f * s.top; }

// The glasshouse feature lines of a row: belt, glass bottom, glass top, pillar, roof edge, screen edge.
void gh_lines(const Section& s, f32 z, f32 out[6]) {
    f32 belt = s.yc;
    f32 top = s.yc + s.top * 0.995f;
    f32 yre = roof_edge(s);
    f32 w = 0.035f + 0.050f * smoothstep(Z_WS - 0.35f, Z_WS + 0.10f, z) + 0.12f * smoothstep(Z_RW + 0.30f, Z_RW - 0.10f, z);
    f32 F = yre - w;
    f32 v[6] = {belt, belt + 0.03f, F - 0.022f, F, yre, yre + 0.022f};
    f32 prev = belt;
    for (int i = 0; i < 6; i++) {
        v[i] = Clamp(v[i], prev, top);
        prev = v[i];
        out[i] = v[i];
    }
}

u32 gh_row_ys(const Section& s, f32 z, void*, f32* out, u32 max) {
    if (max < 6) return 0;
    gh_lines(s, z, out);
    return 6;
}

enum GhPart : u8 { GH_PAINT = 0, GH_FRAME = 1, GH_GLASS = 2 };

GhPart gh_classify(f32 z, f32 y) {
    Section s = section_at(GH, ARRAY_COUNT(GH), z);
    f32 l[6];
    gh_lines(s, z, l);
    if (y < l[0]) return GH_PAINT;
    if (z > Z_COWL) return GH_FRAME;
    // Below the rear window: the painted tailgate, with a black frame strip along the glass.
    if (z < Z_RWB) return z > Z_RWB - 0.03f && y > l[0] + 0.02f ? GH_FRAME : GH_PAINT;
    bool side = z > Z_SW0 && z < Z_SW1;
    bool bpillar = z > Z_B0 && z < Z_B1;
    bool screen = z > Z_WS || z < Z_RW;
    if (y < l[1]) return side ? GH_FRAME : GH_PAINT;
    if (y < l[2]) return side ? (bpillar ? GH_FRAME : GH_GLASS) : GH_PAINT;
    if (y < l[3]) return side ? GH_FRAME : GH_PAINT;
    if (y < l[4]) return GH_PAINT;
    if (y < l[5]) return screen ? GH_FRAME : GH_PAINT;
    return screen ? GH_GLASS : GH_PAINT;
}

f32 open_top(f32, void*) { return 0.70f; }

bool in_arch(Vec3 p, f32 zc) {
    if (fabsf(p.x) < 0.55f) return false;
    f32 dz = p.z - zc, dy = p.y - ARCH_Y;
    return dz * dz + dy * dy < ARCH_R * ARCH_R || (fabsf(dz) < ARCH_R && p.y < ARCH_Y);
}

Vec3 snap_arch(Vec3 p, f32 zc) {
    f32 dz = p.z - zc, dy = p.y - ARCH_Y;
    if (p.y >= ARCH_Y) {
        f32 d = sqrtf(dz * dz + dy * dy);
        if (d < 1e-5f) return p;
        return Vec3(p.x, ARCH_Y + dy * ARCH_R / d, zc + dz * ARCH_R / d);
    }
    return Vec3(p.x, p.y, zc + (dz >= 0 ? ARCH_R : -ARCH_R));
}

f32 body_x(f32 z, f32 y, f32 side) {
    Section s = section_at(LOWER, ARRAY_COUNT(LOWER), z);
    f32 a = section_solve(s, 1, y, -PI * 0.5f, PI * 0.5f);
    return section_point(s, a).x * side;
}

void face_towards(Surface& s, Vec3 dir) {
    surface_normals(s, 1);
    Vec3 sum(0, 0, 0);
    for (u32 i = 0; i < s.n.count; i++) sum += s.n[i];
    if (dot(sum, dir) < 0) surface_normals(s, -1);
}

void arch_parts(Builder& b, const CarCtx& c, f32 zc, f32 side, u32 paint) {
    // Path along the opening: up the front edge, over the top, down the back edge.
    Array<Vec3> path;  // (unused x, y, z) and the outward direction in the zy plane
    Array<Vec2> outd;
    const f32 ybot = 0.235f;
    u32 arc = c.n(18, 7);
    for (int i = 0; i < 2; i++) {
        f32 y = lerpf(ybot, ARCH_Y, (f32)i / 2.0f);
        path.push(Vec3(0, y, zc + ARCH_R));
        outd.push(Vec2(1, 0));
    }
    for (u32 i = 0; i <= arc; i++) {
        f32 a = PI * (f32)i / (f32)arc;
        path.push(Vec3(0, ARCH_Y + sinf(a) * ARCH_R, zc + cosf(a) * ARCH_R));
        outd.push(Vec2(cosf(a), sinf(a)));
    }
    for (int i = 1; i <= 2; i++) {
        f32 y = lerpf(ARCH_Y, ybot, (f32)i / 2.0f);
        path.push(Vec3(0, y, zc - ARCH_R));
        outd.push(Vec2(-1, 0));
    }
    // Flare: a lip that curls out over the opening and fades back into the body side.
    const Vec2 prof[] = {Vec2(-0.012f, -0.025f), Vec2(-0.034f, 0.030f), Vec2(-0.028f, 0.066f), Vec2(-0.008f, 0.086f),
                         Vec2(0.035f, 0.086f),   Vec2(0.100f, 0.052f),  Vec2(0.175f, 0.0f)};
    const u32 np = ARRAY_COUNT(prof);
    Surface f;
    f.init(path.count, np, false);
    for (u32 r = 0; r < path.count; r++) {
        for (u32 k = 0; k < np; k++) {
            f32 z = path[r].z + outd[r].x * prof[k].x;
            f32 y = path[r].y + outd[r].y * prof[k].x;
            f32 x = (fabsf(body_x(z, Max(y, 0.24f), 1.0f)) + prof[k].y) * side;
            f.at(r, k) = Vec3(x, y, z);
        }
    }
    face_towards(f, Vec3(side, 0.3f, 0));
    // Where the flare fades into the body side, use the body's own normal (finite differences of the
    // side surface) so the shading runs on without a crease.
    for (u32 r = 0; r < path.count; r++) {
        for (u32 k = np - 2; k < np; k++) {
            Vec3 p = f.at(r, k);
            f32 y = Max(p.y, 0.24f), e = 0.01f;
            f32 fy = (fabsf(body_x(p.z, y + e, 1.0f)) - fabsf(body_x(p.z, y - e, 1.0f))) / (2.0f * e);
            f32 fz = (fabsf(body_x(p.z + e, y, 1.0f)) - fabsf(body_x(p.z - e, y, 1.0f))) / (2.0f * e);
            Vec3 bn = normalize(Vec3(side, -fy, -fz));
            f32 t = k == np - 1 ? 1.0f : 0.5f;
            f.n[r * f.cols + k] = normalize(lerp(f.n[r * f.cols + k], bn, t));
        }
    }
    surface_uv(f, 2.0f);
    f.fill_quads(0, paint | 0xFF000000u);
    emit(b, f, MeshMaterial::CarBody);

    // Wheel well: a dark liner facing the wheel and an inner wall.
    u32 cols = c.n(16, 6);
    Surface w;
    w.init(2, cols + 3, false);
    for (u32 r = 0; r < 2; r++) {
        f32 x = side * (r == 0 ? 0.50f : 0.83f);
        u32 k = 0;
        w.at(r, k++) = Vec3(x, 0.20f, zc + ARCH_R + 0.01f);
        for (u32 i = 0; i <= cols; i++) {
            f32 a = PI * (f32)i / (f32)cols;
            w.at(r, k++) = Vec3(x, ARCH_Y + sinf(a) * (ARCH_R + 0.01f), zc + cosf(a) * (ARCH_R + 0.01f));
        }
        w.at(r, k++) = Vec3(x, 0.20f, zc - ARCH_R - 0.01f);
    }
    surface_normals(w, 0);
    surface_normals(w, w.flip ? 1 : -1);
    surface_uv(w, 2.0f);
    w.fill_quads(0, cargeom::rgb(30, 30, 32));
    for (u32 i = 0; i < w.ao.count; i++) w.ao[i] = 0.55f;
    emit(b, w, MeshMaterial::CarDark);
    Array<Vec2> wall;
    wall.push(Vec2(zc + ARCH_R + 0.01f, 0.20f));
    for (u32 i = 0; i <= cols; i++) {
        f32 a = PI * (f32)i / (f32)cols;
        wall.push(Vec2(zc + cosf(a) * (ARCH_R + 0.01f), ARCH_Y + sinf(a) * (ARCH_R + 0.01f)));
    }
    wall.push(Vec2(zc - ARCH_R - 0.01f, 0.20f));
    plate(b, MeshMaterial::CarDark, cargeom::rgb(26, 26, 28), wall.data, wall.count, Vec3(side * 0.50f, 0, 0),
          Vec3(0, 0, 1), Vec3(0, 1, 0), 0.01f, 2.0f);
}

// Keeps a roll-cage point inside the cabin: at least `m` under the glasshouse skin (which has the
// headliner and the sunk glass under it) and inside the door trims, so no tube shows through.
Vec3 cage_inside(Vec3 p, f32 m) {
    Section s = section_at(GH, ARRAY_COUNT(GH), Clamp(p.z, -1.99f, 0.95f));
    f32 sx = p.x < 0 ? -1.0f : 1.0f;
    if (p.y >= s.yc) {
        f32 ex = s.ex_top;
        f32 u = fabsf(p.x) / Max(0.05f, s.hw_top - m), v = (p.y - s.yc) / Max(0.05f, s.top - m);
        f32 f = powf(powf(u, ex) + powf(v, ex), 1.0f / ex);
        if (f > 1.0f) p = Vec3(p.x / f, s.yc + (p.y - s.yc) / f, p.z);
    } else {
        f32 xmax = Min(fabsf(body_x(p.z, Clamp(p.y, 0.25f, 0.98f), 1.0f)) - m, 0.775f);
        if (fabsf(p.x) > xmax) p.x = sx * xmax;
    }
    return p;
}

void cage_tube(Builder& b, const CarCtx& c, const Vec3* p, u32 n, u32 col) {
    Array<Vec3> path;
    if (n > 2) {
        spline(p, n, c.n(4 * n, n), &path);
    } else {
        u32 k = c.lod ? 2 : 6;
        for (u32 i = 0; i <= k; i++) path.push(lerp(p[0], p[1], (f32)i / (f32)k));
    }
    for (u32 i = 0; i < path.count; i++) path[i] = cage_inside(path[i], 0.068f);
    emit_tube(b, MeshMaterial::CarMetal, col, path.data, path.count, 0.021f, c.lod ? 4 : 5, false, 0);
}

void occupant(Builder& b, const CarCtx& c, f32 cx, bool driver) {
    const CarLivery& L = *c.liv;
    u32 suit = L.suit | 0xFF000000u;
    // Seat: pan and back.
    const Vec3 seat[] = {Vec3(cx, 0.36f, -0.30f), Vec3(cx, 0.36f, -0.62f), Vec3(cx, 0.50f, -0.84f), Vec3(cx, 1.00f, -0.94f)};
    Array<Vec3> sp;
    spline(seat, 4, c.n(10, 4), &sp);
    Array<Vec2> sr;
    for (u32 i = 0; i < sp.count; i++) sr.push(Vec2(0.25f, 0.06f));
    Surface s;
    sweep(s, sp.data, sp.count, sr.data, c.lod ? 6 : 14, 4.0f, Vec3(0, 1, 0));
    emit_surface(b, s, MeshMaterial::CarSuit, cargeom::rgb(38, 38, 42), 4.0f);
    // Torso
    const Vec3 spine[] = {Vec3(cx, 0.46f, -0.66f), Vec3(cx, 0.70f, -0.74f), Vec3(cx, 0.94f, -0.79f)};
    Array<Vec3> tp;
    spline(spine, 3, c.n(6, 3), &tp);
    Array<Vec2> tr;
    for (u32 i = 0; i < tp.count; i++) {
        f32 t = (f32)i / (f32)(tp.count - 1);
        tr.push(Vec2(lerpf(0.16f, 0.19f, t), lerpf(0.10f, 0.09f, t)));
    }
    Surface ts;
    sweep(ts, tp.data, tp.count, tr.data, c.lod ? 6 : 12, 2.6f, Vec3(0, 0, 1));
    emit_surface(b, ts, MeshMaterial::CarSuit, suit, 4.0f);
    b.cap(MeshMaterial::CarSuit, ts, ts.rows - 1, suit);
    build_helmet(b, c, Vec3(cx, 1.15f, -0.77f), 0.132f, driver ? 0.0f : 0.25f);
    if (c.lod) return;
    for (int side = 0; side < 2; side++) {
        f32 sx = side == 0 ? 1.0f : -1.0f;
        Vec3 sh(cx + sx * 0.17f, 0.90f, -0.76f);
        Vec3 hand = driver ? Vec3(cx + sx * 0.16f, 0.98f, -0.13f) : Vec3(cx + sx * 0.08f, 0.66f, -0.38f);
        Vec3 elbow = driver ? Vec3(cx + sx * 0.24f, 0.80f, -0.45f) : Vec3(cx + sx * 0.22f, 0.66f, -0.62f);
        const Vec3 arm[] = {sh, elbow, hand};
        emit_tube(b, MeshMaterial::CarSuit, suit, arm, 3, 0.042f, 8, false, 8);
    }
    if (driver) {
        Vec3 C(cx, 0.99f, -0.10f);
        Vec3 n = normalize(Vec3(0, 0.35f, -0.94f));
        Vec3 right(1, 0, 0);
        Vec3 up = normalize(cross(n, right));
        Array<Vec3> ring;
        for (u32 i = 0; i <= 20; i++) {
            f32 a = TAU * (f32)i / 20.0f;
            ring.push(C + (right * cosf(a) + up * sinf(a)) * 0.17f);
        }
        Surface sw;
        tube(sw, ring.data, ring.count, nullptr, 0.016f, 8, 1.0f, n);
        emit_surface(b, sw, MeshMaterial::CarSuit, cargeom::rgb(26, 26, 28), 6.0f);
        const Vec3 colm[] = {C, C + Vec3(0, -0.10f, 0.30f)};
        emit_tube(b, MeshMaterial::CarMetal, cargeom::rgb(60, 60, 64), colm, 2, 0.025f, 8, false);
    } else {
        rounded_box(b, MeshMaterial::CarSuit, cargeom::rgb(236, 236, 230), Vec3(cx - 0.10f, 0.64f, -0.44f),
                    Vec3(cx + 0.10f, 0.67f, -0.30f), 5.0f, 10);
    }
}

}  // namespace

void build_rally(Builder& b, const CarCtx& c) {
    const CarLivery& L = *c.liv;
    Painter pt = make_painter(c);
    switch (L.pattern) {
        case LIVERY_STRIPES:
            pt.stripes = true;
            pt.sx0 = 0.07f;
            pt.sx1 = 0.18f;
            break;
        case LIVERY_SPLIT:
            pt.band(1.55f, 3.0f, pt.accent);
            pt.band(-3.0f, -1.78f, pt.accent);
            break;
        case LIVERY_FLASH:
            pt.flash = true;
            pt.fy0 = 0.46f;
            pt.fy1 = 0.58f;
            pt.pin = 0.018f;
            break;
        case LIVERY_BANDS:
            pt.band(0.88f, 1.22f, pt.accent);
            pt.band(-1.32f, -0.95f, pt.accent);
            break;
        default: break;
    }
    u32 paint = pt.base;
    f32 zb[16];
    u32 nzb = pt.z_breaks(zb, 12);

    // ---- Lower body with the wheel openings cut out
    {
        FeatRing ring;
        ring.nx = pt.x_features(ring.xs, 8);
        ring.ny = pt.y_features(ring.ys, 12);
        ring.half_cols = c.lod ? 7 : 16;
        featring_setup(ring, section_at(LOWER, ARRAY_COUNT(LOWER), 0.0f), 0.0f);
        f32 extra[24];
        u32 ne = 0;
        for (u32 i = 0; i < nzb; i++) extra[ne++] = zb[i];
        const f32 more[] = {FZ, RZ, FZ + ARCH_R, FZ - ARCH_R, RZ + ARCH_R, RZ - ARCH_R};
        for (f32 z : more) extra[ne++] = z;
        Array<f32> zs;
        rows_between(&zs, -2.07f, 2.07f, c.n(34, 16), extra, ne);
        Surface s;
        loft(s, LOWER, ARRAY_COUNT(LOWER), zs.data, zs.count, 0, featring_fn, &ring);
        finish(s, 2.0f);
        paint_surface(s, pt);
        // Cut the openings: drop quads whose centre is inside, pull the remaining inside corners onto
        // the opening's edge.
        u32 qc = s.quad_cols();
        Array<u8> used;
        used.resize(s.p.count);
        memset(used.data, 0, used.count);
        for (u32 r = 0; r + 1 < s.rows; r++)
            for (u32 q = 0; q < qc; q++) {
                u32 q2 = (q + 1) % s.cols;
                Vec3 cen = (s.at(r, q) + s.at(r, q2) + s.at(r + 1, q) + s.at(r + 1, q2)) * 0.25f;
                bool inside = in_arch(cen, FZ) || in_arch(cen, RZ);
                s.keep[s.qi(r, q)] = inside ? 0 : 1;
                if (!inside) used[r * s.cols + q] = used[r * s.cols + q2] = used[(r + 1) * s.cols + q] = used[(r + 1) * s.cols + q2] = 1;
            }
        for (u32 i = 0; i < s.p.count; i++) {
            if (!used[i]) continue;
            if (in_arch(s.p[i], FZ)) s.p[i] = snap_arch(s.p[i], FZ);
            else if (in_arch(s.p[i], RZ)) s.p[i] = snap_arch(s.p[i], RZ);
        }
        emit(b, s, MeshMaterial::CarBody, true);
        b.cap(MeshMaterial::CarBody, s, 0, pt.paint(s.at(0, 0), Vec3(0, 0, -1)), 2.0f, true);
        b.cap(MeshMaterial::CarBody, s, s.rows - 1, pt.paint(s.at(s.rows - 1, 0), Vec3(0, 0, 1)), 2.0f, true);
        for (int side = 0; side < 2; side++) {
            f32 sx = side == 0 ? 1.0f : -1.0f;
            arch_parts(b, c, FZ, sx, paint);
            arch_parts(b, c, RZ, sx, paint);
        }
    }

    // ---- Glasshouse: paint, black frames and see-through glass on one grid
    Surface gh;
    {
        FeatRing ring;
        ring.nx = pt.x_features(ring.xs, 8);
        ring.row_ys = gh_row_ys;
        ring.half_cols = c.lod ? 8 : 13;
        featring_setup(ring, section_at(GH, ARRAY_COUNT(GH), -0.4f), -0.4f);
        f32 extra[24];
        u32 ne = 0;
        for (u32 i = 0; i < nzb; i++) extra[ne++] = zb[i];
        const f32 more[] = {Z_COWL, Z_WS, Z_RW, Z_RWB, Z_RWB - 0.03f, Z_SW0, Z_SW1, Z_B0, Z_B1};
        for (f32 z : more) extra[ne++] = z;
        Array<f32> zs;
        rows_between(&zs, -2.0f, 0.96f, c.n(30, 12), extra, ne);
        loft(gh, GH, ARRAY_COUNT(GH), zs.data, zs.count, 0, featring_fn, &ring);
        // The glasshouse's lower edge runs down inside the doors; at the tapering tail it would poke
        // out of the body side, so keep it inside the lower body there.
        for (u32 i = 0; i < gh.p.count; i++) {
            Vec3& p = gh.p[i];
            Section ls = section_at(LOWER, ARRAY_COUNT(LOWER), p.z);
            f32 ytop = ls.yc + ls.top;
            f32 y = p.y;
            if (y > ytop - 0.03f) {
                // Above the body: only behind the doors, where the body narrows under the C-pillars.
                if (p.z > -1.20f) continue;
                y = ytop - 0.03f;
            }
            f32 xm = fabsf(body_x(p.z, y, 1.0f)) - 0.006f;
            if (fabsf(p.x) > xm) p.x = p.x < 0 ? -xm : xm;
        }
        finish(gh, 2.0f);
        paint_surface(gh, pt);
        u32 qc = gh.quad_cols();
        Array<u8> glass_v;
        glass_v.resize(gh.p.count);
        memset(glass_v.data, 0, glass_v.count);
        for (u32 r = 0; r + 1 < gh.rows; r++) {
            f32 zm = (gh.at(r, 0).z + gh.at(r + 1, 0).z) * 0.5f;
            for (u32 q = 0; q < qc; q++) {
                u32 q2 = (q + 1) % gh.cols;
                Vec3 cen = (gh.at(r, q) + gh.at(r, q2) + gh.at(r + 1, q) + gh.at(r + 1, q2)) * 0.25f;
                GhPart part = gh_classify(zm, cen.y);
                u32 qi = gh.qi(r, q);
                gh.qpart[qi] = (u8)part;
                if (part == GH_FRAME) gh.qcol[qi] = cargeom::rgb(22, 22, 24);
                if (part == GH_GLASS) {
                    gh.qcol[qi] = WHITE;
                    glass_v[r * gh.cols + q] = glass_v[r * gh.cols + q2] = glass_v[(r + 1) * gh.cols + q] =
                        glass_v[(r + 1) * gh.cols + q2] = 1;
                }
            }
        }
        // Sink the glass a little into the frames.
        for (u32 i = 0; i < gh.p.count; i++)
            if (glass_v[i]) gh.p[i] -= gh.n[i] * 0.012f;
        PartSpec parts[3] = {{MeshMaterial::CarBody, true}, {MeshMaterial::CarDark, false}, {MeshMaterial::CarGlass, true}};
        emit(b, gh, parts, 3);

        // Headliner and pillar trim inside (facing in), with holes where the glass is.
        Surface in;
        in.init(gh.rows, gh.cols, false);
        for (u32 i = 0; i < gh.p.count; i++) in.p[i] = gh.p[i] - gh.n[i] * (glass_v[i] ? 0.02f : 0.032f);
        in.orient = gh.flip ? 1 : -1;
        surface_normals(in, in.orient);
        surface_uv(in, 4.0f);
        in.fill_quads(0, cargeom::rgb(74, 74, 78));
        for (u32 r = 0; r + 1 < gh.rows; r++)
            for (u32 q = 0; q < qc; q++) {
                // No lining where the glass is, nor below the belt (the door trims cover it there).
                u32 q2 = (q + 1) % gh.cols;
                f32 yc = (gh.at(r, q).y + gh.at(r, q2).y + gh.at(r + 1, q).y + gh.at(r + 1, q2).y) * 0.25f;
                Section sec = section_at(GH, ARRAY_COUNT(GH), gh.at(r, 0).z);
                bool below = yc < sec.yc - 0.01f;
                in.keep[in.qi(r, q)] = gh.qpart[gh.qi(r, q)] == GH_GLASS || below ? 0 : 1;
            }
        emit(b, in, MeshMaterial::CarSuit);
    }

    // ---- Cabin: floor and door trims (open at the top), dash, rear bulkhead and parcel shelf
    {
        const Section cab[] = {{0.84f, 0, 0.62f, 0.80f, 0.80f, 0.36f, 0.36f, 6.0f, 6.0f},
                               {-1.64f, 0, 0.62f, 0.74f, 0.74f, 0.34f, 0.36f, 6.0f, 6.0f}};
        FeatRing ring;
        ring.gap = open_top;
        ring.half_cols = c.lod ? 4 : 9;
        featring_setup(ring, cab[0], cab[0].z);
        Array<f32> zs;
        rows_between(&zs, -1.64f, 0.84f, c.n(6, 2), nullptr, 0);
        Surface s;
        loft(s, cab, 2, zs.data, zs.count, 0, featring_fn, &ring);
        surface_normals(s, 0);
        surface_normals(s, s.flip ? 1 : -1);
        surface_uv(s, 2.0f);
        s.fill_quads(0, cargeom::rgb(52, 52, 56));
        emit(b, s, MeshMaterial::CarDark);
        rounded_box(b, MeshMaterial::CarDark, cargeom::rgb(30, 30, 32), Vec3(-0.80f, 0.78f, 0.55f), Vec3(0.80f, 1.0f, 0.90f),
                    5.0f, c.lod ? 8 : 16);
        // Rear bulkhead, its top corners cut to stay inside the body where it narrows at the belt.
        const Vec2 wall[] = {Vec2(-0.78f, 0.26f), Vec2(0.78f, 0.26f), Vec2(0.78f, 0.82f), Vec2(0.72f, 0.92f),
                             Vec2(0.60f, 1.0f),   Vec2(-0.60f, 1.0f), Vec2(-0.72f, 0.92f), Vec2(-0.78f, 0.82f)};
        plate(b, MeshMaterial::CarDark, cargeom::rgb(40, 40, 42), wall, ARRAY_COUNT(wall), Vec3(0, 0, -1.64f), Vec3(1, 0, 0), Vec3(0, 1, 0),
              0.01f, 2.0f);
        const Vec2 shelf[] = {Vec2(-1.64f, -0.64f), Vec2(-1.64f, 0.64f), Vec2(-1.90f, 0.50f), Vec2(-1.90f, -0.50f)};
        plate(b, MeshMaterial::CarDark, cargeom::rgb(40, 40, 42), shelf, 4, Vec3(0, 1.0f, 0), Vec3(0, 0, 1), Vec3(1, 0, 0),
              0.01f, 2.0f);
        occupant(b, c, 0.37f, true);
        occupant(b, c, -0.37f, false);
    }

    // ---- Roll cage
    {
        u32 cage = cargeom::rgb(206, 208, 212);
        const Vec3 hoop[] = {Vec3(0.78f, 0.30f, -0.98f), Vec3(0.76f, 1.00f, -0.98f), Vec3(0.66f, 1.37f, -0.98f),
                             Vec3(0.40f, 1.42f, -0.98f), Vec3(-0.40f, 1.42f, -0.98f), Vec3(-0.66f, 1.37f, -0.98f),
                             Vec3(-0.76f, 1.00f, -0.98f), Vec3(-0.78f, 0.30f, -0.98f)};
        cage_tube(b, c, hoop, ARRAY_COUNT(hoop), cage);
        if (!c.lod) {
            for (int side = 0; side < 2; side++) {
                f32 s = side == 0 ? 1.0f : -1.0f;
                const Vec3 apil[] = {Vec3(s * 0.78f, 0.32f, 0.70f), Vec3(s * 0.77f, 0.93f, 0.72f), Vec3(s * 0.68f, 1.29f, 0.22f),
                                     Vec3(s * 0.62f, 1.39f, 0.02f), Vec3(s * 0.62f, 1.40f, -0.50f), Vec3(s * 0.64f, 1.38f, -0.98f)};
                cage_tube(b, c, apil, ARRAY_COUNT(apil), cage);
                const Vec3 d1[] = {Vec3(s * 0.79f, 0.42f, 0.64f), Vec3(s * 0.79f, 0.86f, -0.94f)};
                const Vec3 d2[] = {Vec3(s * 0.79f, 0.86f, 0.64f), Vec3(s * 0.79f, 0.42f, -0.94f)};
                cage_tube(b, c, d1, 2, cage);
                cage_tube(b, c, d2, 2, cage);
                const Vec3 stay[] = {Vec3(s * 0.64f, 1.37f, -0.98f), Vec3(s * 0.70f, 1.00f, -1.62f)};
                cage_tube(b, c, stay, 2, cage);
            }
            const Vec3 front[] = {Vec3(-0.62f, 1.39f, 0.04f), Vec3(0.62f, 1.39f, 0.04f)};
            const Vec3 diag[] = {Vec3(0.74f, 0.40f, -0.98f), Vec3(-0.58f, 1.40f, -0.98f)};
            const Vec3 roof1[] = {Vec3(0.62f, 1.40f, 0.02f), Vec3(-0.62f, 1.40f, -0.96f)};
            const Vec3 roof2[] = {Vec3(-0.62f, 1.40f, 0.02f), Vec3(0.62f, 1.40f, -0.96f)};
            cage_tube(b, c, front, 2, cage);
            cage_tube(b, c, diag, 2, cage);
            cage_tube(b, c, roof1, 2, cage);
            cage_tube(b, c, roof2, 2, cage);
        }
    }

    // ---- Front: light pod, headlights, grille, splitter, tow hook
    {
        rounded_box(b, MeshMaterial::CarDark, cargeom::rgb(22, 22, 24), Vec3(-0.64f, 0.80f, 1.86f), Vec3(0.64f, 0.96f, 2.02f),
                    5.0f, c.lod ? 8 : 18);
        const f32 lx[] = {-0.46f, -0.155f, 0.155f, 0.46f};
        for (f32 x : lx) {
            const Vec2 rimp[] = {Vec2(0.074f, 1.995f), Vec2(0.078f, 2.03f), Vec2(0.066f, 2.036f)};
            Surface r;
            lathe(r, rimp, 3, Vec3(x, 0.88f, 0), Vec3(0, 0, 1), Vec3(0, 1, 0), c.lod ? 8 : 18);
            emit_surface(b, r, MeshMaterial::CarChrome, cargeom::rgb(210, 212, 216), 4.0f);
            const Vec2 lens[] = {Vec2(0.066f, 2.03f), Vec2(0.045f, 2.042f), Vec2(0.0f, 2.046f)};
            Surface l;
            lathe(l, lens, 3, Vec3(x, 0.88f, 0), Vec3(0, 0, 1), Vec3(0, 1, 0), c.lod ? 8 : 18);
            emit_surface(b, l, MeshMaterial::CarLight, cargeom::rgb(255, 250, 236), 30.0f);
        }
        const Vec2 split[] = {Vec2(1.92f, -0.80f), Vec2(1.92f, 0.80f), Vec2(2.10f, 0.70f), Vec2(2.10f, -0.70f)};
        plate(b, MeshMaterial::CarDark, cargeom::rgb(24, 24, 26), split, 4, Vec3(0, 0.215f, 0), Vec3(0, 0, 1), Vec3(1, 0, 0),
              0.016f, 2.0f);
        // The front and back faces are flat (the loft's end caps at z = +-2.07), so the lamps, grille
        // and intakes are real parts standing a little proud of them.
        const f32 ZF = 2.07f, ZR = -2.07f;
        auto lamp = [&](f32 x, f32 y, f32 r, f32 z, f32 dz, u32 lens_col, u32 segs) {
            // Chrome bezel ring and a domed lens facing along dz (+1 front, -1 back).
            const Vec2 rimp[] = {Vec2(r * 1.05f, z), Vec2(r * 1.10f, z + dz * 0.012f), Vec2(r * 0.92f, z + dz * 0.016f)};
            Vec2 rp[3];
            for (int i = 0; i < 3; i++) rp[i] = rimp[dz > 0 ? i : 2 - i];
            Surface rs;
            lathe(rs, rp, 3, Vec3(x, y, 0), Vec3(0, 0, 1), Vec3(0, 1, 0), segs);
            emit_surface(b, rs, MeshMaterial::CarChrome, cargeom::rgb(210, 212, 216), 4.0f);
            const Vec2 lensp[] = {Vec2(r * 0.92f, z + dz * 0.014f), Vec2(r * 0.62f, z + dz * 0.022f), Vec2(0.0f, z + dz * 0.026f)};
            Vec2 lp[3];
            for (int i = 0; i < 3; i++) lp[i] = lensp[dz > 0 ? i : 2 - i];
            Surface ls;
            lathe(ls, lp, 3, Vec3(x, y, 0), Vec3(0, 0, 1), Vec3(0, 1, 0), segs);
            emit_surface(b, ls, MeshMaterial::CarLight, lens_col, 30.0f);
        };
        u32 seg = c.lod ? 8 : 16;
        const u32 black = cargeom::rgb(16, 16, 18);
        for (int side = 0; side < 2; side++) {
            f32 s = side == 0 ? 1.0f : -1.0f;
            f32 xa = s * 0.34f, xb = s * 0.66f;
            // Headlamp: black housing, clear lens over it, two projector lamps inside and a light strip.
            rounded_box(b, MeshMaterial::CarDark, black, Vec3(Min(xa, xb), 0.545f, ZF - 0.01f),
                        Vec3(Max(xa, xb), 0.665f, ZF + 0.014f), 3.0f, c.lod ? 8 : 16);
            if (!c.lod) {
                lamp(s * 0.43f, 0.612f, 0.036f, ZF + 0.012f, 1.0f, cargeom::rgb(255, 250, 236), seg);
                lamp(s * 0.55f, 0.612f, 0.036f, ZF + 0.012f, 1.0f, cargeom::rgb(255, 250, 236), seg);
                rounded_box(b, MeshMaterial::CarLight, cargeom::rgb(236, 244, 255), Vec3(Min(s * 0.37f, s * 0.63f), 0.557f, ZF + 0.012f),
                            Vec3(Max(s * 0.37f, s * 0.63f), 0.567f, ZF + 0.02f), 3.0f, 8);
            } else {
                rounded_box(b, MeshMaterial::CarLight, cargeom::rgb(255, 250, 236), Vec3(Min(s * 0.37f, s * 0.63f), 0.57f, ZF + 0.01f),
                            Vec3(Max(s * 0.37f, s * 0.63f), 0.64f, ZF + 0.018f), 3.0f, 6);
            }
            // Fog lamps in the corners of the lower intake.
            lamp(s * 0.40f, 0.37f, 0.042f, ZF + 0.006f, 1.0f, cargeom::rgb(255, 236, 170), seg);
            // Tail lamp: black housing, red lens, a white reversing segment at the inner end.
            f32 ta = s * 0.44f, tb = s * 0.70f;
            rounded_box(b, MeshMaterial::CarDark, black, Vec3(Min(ta, tb), 0.635f, ZR - 0.014f), Vec3(Max(ta, tb), 0.765f, ZR + 0.01f),
                        3.0f, c.lod ? 8 : 16);
            rounded_box(b, MeshMaterial::CarLight, cargeom::rgb(255, 34, 26), Vec3(Min(s * 0.50f, s * 0.685f), 0.65f, ZR - 0.022f),
                        Vec3(Max(s * 0.50f, s * 0.685f), 0.75f, ZR - 0.008f), 3.0f, c.lod ? 6 : 12);
            if (!c.lod)
                rounded_box(b, MeshMaterial::CarLight, cargeom::rgb(236, 236, 240), Vec3(Min(s * 0.455f, s * 0.49f), 0.65f, ZR - 0.02f),
                            Vec3(Max(s * 0.455f, s * 0.49f), 0.75f, ZR - 0.008f), 3.0f, 8);
        }
        // Grille: a black opening with three bright slats, and a lower intake with a painted divider.
        rounded_box(b, MeshMaterial::CarDark, black, Vec3(-0.30f, 0.52f, ZF - 0.01f), Vec3(0.30f, 0.665f, ZF + 0.012f), 4.0f,
                    c.lod ? 8 : 16);
        if (!c.lod) {
            for (int k = 0; k < 3; k++) {
                f32 y = 0.55f + 0.04f * (f32)k;
                rounded_box(b, MeshMaterial::CarMetal, cargeom::rgb(150, 152, 158), Vec3(-0.28f, y - 0.006f, ZF + 0.008f),
                            Vec3(0.28f, y + 0.006f, ZF + 0.02f), 3.0f, 8);
            }
        }
        rounded_box(b, MeshMaterial::CarDark, black, Vec3(-0.50f, 0.30f, ZF - 0.01f), Vec3(0.50f, 0.44f, ZF + 0.008f), 4.0f,
                    c.lod ? 8 : 18);
        rounded_box(b, MeshMaterial::CarBody, paint, Vec3(-0.025f, 0.30f, ZF - 0.005f), Vec3(0.025f, 0.44f, ZF + 0.016f), 3.0f, 8);
        // Rear: a thin light bar joining the tail lamps and the diffuser opening under the bumper.
        rounded_box(b, MeshMaterial::CarLight, cargeom::rgb(255, 36, 28), Vec3(-0.44f, 0.684f, ZR - 0.016f), Vec3(0.44f, 0.704f, ZR + 0.004f),
                    3.0f, 8);
        rounded_box(b, MeshMaterial::CarDark, black, Vec3(-0.56f, 0.30f, ZR - 0.012f), Vec3(0.56f, 0.42f, ZR + 0.01f), 4.0f,
                    c.lod ? 8 : 18);
        DecalSpec d;
        d.max_jump = 0.12f;
        // Bonnet vents: dark openings with painted slats.
        if (!c.lod) {
            d.dir = Vec3(0, -1, 0);
            d.axis_u = Vec3(-1, 0, 0);
            d.axis_v = Vec3(0, 0, 1);
            for (int side = 0; side < 2; side++) {
                f32 s = side == 0 ? 1.0f : -1.0f;
                d.center = Vec3(s * 0.34f, 1.4f, 1.42f);
                d.w = 0.26f;
                d.h = 0.24f;
                d.nu = 4;
                d.nv = 4;
                d.offset = 0.003f;
                decal(b, MeshMaterial::CarDark, cargeom::rgb(14, 14, 16), d);
                for (int k = 0; k < 4; k++) {
                    d.center = Vec3(s * 0.34f, 1.4f, 1.42f - 0.09f + 0.06f * (f32)k);
                    d.w = 0.24f;
                    d.h = 0.018f;
                    d.nv = 1;
                    d.offset = 0.007f;
                    decal(b, MeshMaterial::CarBody, paint, d);
                }
            }
        }
        // Tow hooks
        for (int k = 0; k < 2; k++) {
            f32 z = k == 0 ? 2.10f : -2.11f;
            f32 x = k == 0 ? 0.55f : -0.55f;
            Array<Vec3> loop;
            for (u32 i = 0; i <= 12; i++) {
                f32 a = TAU * (f32)i / 12.0f;
                loop.push(Vec3(x, 0.31f + sinf(a) * 0.035f, z + cosf(a) * 0.035f));
            }
            Surface t;
            tube(t, loop.data, loop.count, nullptr, 0.009f, 6, 1.0f, Vec3(1, 0, 0));
            emit_surface(b, t, MeshMaterial::CarBody, cargeom::rgb(242, 96, 20), 6.0f);
        }
    }

    // ---- Roof scoop, rear wing, mirrors, mud flaps, exhaust
    {
        const Section scoop[] = {{0.03f, 0, 1.452f, 0.150f, 0.160f, 0.050f, 0.030f, 2.6f, 4.0f},
                                 {-0.10f, 0, 1.460f, 0.180f, 0.190f, 0.055f, 0.035f, 2.6f, 4.0f},
                                 {-0.42f, 0, 1.462f, 0.120f, 0.130f, 0.012f, 0.030f, 2.4f, 4.0f}};
        f32 sz[] = {-0.42f, -0.25f, -0.10f, 0.03f};
        Surface s;
        loft(s, scoop, 3, sz, 4, c.lod ? 8 : 18);
        finish(s, 2.0f);
        paint_surface(s, pt);
        emit(b, s, MeshMaterial::CarBody);
        build_inlet(b, c, s, s.rows - 1, 0.10f, 0.15f, MeshMaterial::CarBody, paint);

        Array<WingStation> st;
        u32 ns = c.n(10, 3);
        for (u32 i = 0; i < ns; i++) {
            f32 x = lerpf(-0.70f, 0.70f, (f32)i / (f32)(ns - 1));
            f32 aoa = 10.0f * DEG_TO_RAD;
            WingStation w;
            w.le = Vec3(x, 1.47f, -1.50f);
            w.chord = Vec3(0, sinf(aoa), -cosf(aoa)) * 0.34f;
            w.up = Vec3(0, -1, 0);
            w.thick = 0.12f;
            st.push(w);
        }
        Surface ws;
        wing(ws, st.data, st.count, c.lod ? 4 : 7);
        finish(ws, 4.0f);
        ws.fill_quads(0, L.accent | 0xFF000000u);
        emit(b, ws, MeshMaterial::CarBody);
        b.cap(MeshMaterial::CarBody, ws, 0, L.accent);
        b.cap(MeshMaterial::CarBody, ws, ws.rows - 1, L.accent);
        for (int side = 0; side < 2; side++) {
            f32 s = side == 0 ? 1.0f : -1.0f;
            const Vec2 ep[] = {Vec2(-1.46f, 1.44f), Vec2(-1.48f, 1.555f), Vec2(-1.86f, 1.575f), Vec2(-1.89f, 1.47f), Vec2(-1.78f, 1.42f)};
            plate(b, MeshMaterial::CarBody, paint, ep, 5, Vec3(s * 0.712f, 0, 0), Vec3(0, 0, 1), Vec3(0, 1, 0), 0.012f, 4.0f);
            const Vec2 up[] = {Vec2(-1.36f, 1.43f), Vec2(-1.52f, 1.485f), Vec2(-1.62f, 1.49f), Vec2(-1.58f, 1.40f)};
            plate(b, MeshMaterial::CarDark, cargeom::rgb(26, 26, 28), up, 4, Vec3(s * 0.42f, 0, 0), Vec3(0, 0, 1),
                  Vec3(0, 1, 0), 0.014f, 4.0f);
            build_mirror(b, c, Vec3(s * 0.83f, 1.00f, 0.72f), Vec3(s * 0.97f, 1.07f, 0.66f), Vec3(0.075f, 0.052f, 0.055f), paint);
            for (int k = 0; k < 2; k++) {
                f32 zc = k == 0 ? FZ : RZ;
                const Vec2 flap[] = {Vec2(0.66f, 0.03f), Vec2(0.90f, 0.03f), Vec2(0.90f, 0.30f), Vec2(0.66f, 0.30f)};
                Vec2 fl[4];
                for (int i = 0; i < 4; i++) fl[i] = Vec2(flap[i].x * s, flap[i].y);
                plate(b, MeshMaterial::CarRubber, cargeom::rgb(40, 40, 44), fl, 4, Vec3(0, 0, zc - ARCH_R - 0.03f), Vec3(1, 0, 0),
                      Vec3(0, 1, 0), 0.008f, 4.0f);
            }
        }
        const Vec3 ex[] = {Vec3(-0.55f, 0.25f, -1.86f), Vec3(-0.55f, 0.26f, -2.13f)};
        Surface es;
        tube(es, ex, 2, nullptr, 0.05f, c.lod ? 6 : 14, 1.0f, Vec3(0, 1, 0));
        emit_surface(b, es, MeshMaterial::CarChrome, cargeom::rgb(180, 176, 170), 4.0f);
        cap_toward(b, MeshMaterial::CarDark, es, es.rows - 1, Vec3(0, 0, -1), cargeom::rgb(8, 8, 8));
    }

    // ---- Windscreen sun strip, numbers on the doors and the roof
    {
        DecalSpec d;
        d.center = Vec3(0, 1.75f, 0.17f);
        d.axis_u = Vec3(-1, 0, 0);
        d.axis_v = Vec3(0, 0, 1);
        d.dir = normalize(Vec3(0, -1.0f, 0.0f));
        d.w = 1.2f;
        d.h = 0.12f;
        d.nu = c.lod ? 3 : 12;
        d.nv = c.lod ? 1 : 2;
        d.offset = 0.004f;
        d.max_jump = 0.10f;
        decal(b, MeshMaterial::CarBody, L.trim | 0xFF000000u, d);
    }
    for (int side = 0; side < 2; side++) {
        f32 s = side == 0 ? 1.0f : -1.0f;
        build_number(b, c, L.number, Vec3(s * 0.86f, 0.70f, 0.12f), Vec3(0, 0, -s), Vec3(0, 1, 0), Vec3(-s, 0, 0), 0.19f,
                     false, L.number_bg);
    }
    // Rear plate with the number, between the light bar and the diffuser.
    build_number(b, c, L.number, Vec3(0, 0.545f, -2.12f), Vec3(-1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1), 0.13f, false,
                 L.number_bg);
    build_number(b, c, L.number, Vec3(0, 1.62f, -0.75f), Vec3(-1, 0, 0), Vec3(0, 0, 1), Vec3(0, -1, 0), 0.24f, false,
                 L.number_bg);
}

}  // namespace carparts
