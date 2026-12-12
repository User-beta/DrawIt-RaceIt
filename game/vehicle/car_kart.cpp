// Kart (our own design): tubular chassis, nose fairing, front panel, side pods and rear bumper in
// plastic, bucket seat, steering column and wheel, engine with a finned cylinder and expansion
// exhaust, chain drive and rear brake, and a seated driver in a race suit.
#include "car_parts.h"

namespace carparts {

namespace {

const Section NOSE[] = {
    {0.99f, 0, 0.120f, 0.27f, 0.30f, 0.045f, 0.060f, 2.4f, 3.0f},
    {0.94f, 0, 0.130f, 0.40f, 0.42f, 0.075f, 0.080f, 3.0f, 4.0f},
    {0.80f, 0, 0.140f, 0.44f, 0.45f, 0.085f, 0.090f, 3.5f, 5.0f},
    {0.67f, 0, 0.130f, 0.40f, 0.42f, 0.065f, 0.080f, 3.5f, 5.0f},
    {0.62f, 0, 0.120f, 0.30f, 0.34f, 0.030f, 0.060f, 3.0f, 4.0f},
};

const Section PODK[] = {
    {0.35f, 0.455f, 0.130f, 0.060f, 0.070f, 0.030f, 0.060f, 2.5f, 3.0f},
    {0.27f, 0.455f, 0.140f, 0.120f, 0.130f, 0.075f, 0.080f, 3.0f, 4.0f},
    {-0.20f, 0.460f, 0.140f, 0.130f, 0.140f, 0.080f, 0.080f, 3.0f, 4.0f},
    {-0.32f, 0.460f, 0.130f, 0.080f, 0.090f, 0.040f, 0.060f, 2.5f, 3.0f},
};

const Section BUMPER[] = {
    {-0.74f, 0, 0.150f, 0.60f, 0.62f, 0.050f, 0.060f, 4.0f, 4.0f},
    {-0.80f, 0, 0.155f, 0.72f, 0.74f, 0.070f, 0.080f, 5.0f, 5.0f},
    {-0.90f, 0, 0.150f, 0.72f, 0.74f, 0.070f, 0.080f, 5.0f, 5.0f},
    {-0.95f, 0, 0.145f, 0.66f, 0.68f, 0.045f, 0.060f, 4.0f, 4.0f},
};

// A tapered limb along a spline; rows near the far end (t > band_t) take band_col (suit cuffs).
void limb(Builder& b, const CarCtx& c, const Vec3* pts, u32 n, f32 r0, f32 r1, u32 col, f32 band_t = 2.0f,
          u32 band_col = 0) {
    Array<Vec3> path;
    spline(pts, n, c.n(9, 4), &path);
    Array<Vec2> radii;
    for (u32 i = 0; i < path.count; i++) {
        f32 t = (f32)i / (f32)(path.count - 1);
        f32 r = lerpf(r0, r1, t);
        radii.push(Vec2(r, r));
    }
    Surface s;
    sweep(s, path.data, path.count, radii.data, c.lod ? 5 : 10, 2.0f, Vec3(0, 1, 0));
    finish(s, 4.0f);
    s.fill_quads(0, col | 0xFF000000u);
    for (u32 r = 0; r + 1 < s.rows; r++) {
        f32 t = ((f32)r + 0.5f) / (f32)(s.rows - 1);
        if (t > band_t)
            for (u32 q = 0; q < s.quad_cols(); q++) s.qcol[s.qi(r, q)] = band_col | 0xFF000000u;
    }
    emit(b, s, MeshMaterial::CarSuit);
}

void frame_tube(Builder& b, const CarCtx& c, const Vec3* pts, u32 n, f32 r = 0.015f, u32 col = cargeom::rgb(186, 190, 196)) {
    emit_tube(b, MeshMaterial::CarMetal, col, pts, n, r, c.lod ? 4 : 8, false, n > 2 ? c.n(4 * n, n) : 0);
}

}  // namespace

void build_kart(Builder& b, const CarCtx& c) {
    const CarLivery& L = *c.liv;
    Painter pt = make_painter(c);
    switch (L.pattern) {
        case LIVERY_STRIPES:
            pt.stripes = true;
            pt.sx0 = 0.05f;
            pt.sx1 = 0.11f;
            break;
        case LIVERY_SPLIT: pt.band(-0.40f, 0.40f, pt.accent); break;
        case LIVERY_FLASH:
            pt.flash = true;
            pt.fy0 = 0.11f;
            pt.fy1 = 0.16f;
            pt.pin = 0.01f;
            break;
        case LIVERY_BANDS:
            pt.band(0.90f, 1.2f, pt.accent);
            pt.band(-1.2f, -0.85f, pt.accent);
            break;
        default: break;
    }
    f32 zb[16];
    u32 nzb = pt.z_breaks(zb, 12);
    const f32 fz = 0.525f, rz = -0.525f;

    // ---- Chassis
    for (int side = 0; side < 2; side++) {
        f32 s = side == 0 ? 1.0f : -1.0f;
        const Vec3 rail[] = {Vec3(s * 0.17f, 0.06f, 0.80f), Vec3(s * 0.20f, 0.055f, 0.55f), Vec3(s * 0.25f, 0.05f, 0.15f),
                             Vec3(s * 0.26f, 0.05f, -0.35f), Vec3(s * 0.24f, 0.075f, -0.64f)};
        frame_tube(b, c, rail, 5, 0.016f);
        const Vec3 sp1[] = {Vec3(s * 0.20f, 0.06f, 0.63f), Vec3(s * 0.43f, 0.09f, fz)};
        const Vec3 sp2[] = {Vec3(s * 0.22f, 0.055f, 0.43f), Vec3(s * 0.43f, 0.09f, fz)};
        frame_tube(b, c, sp1, 2);
        frame_tube(b, c, sp2, 2);
        const Vec3 king[] = {Vec3(s * 0.44f, 0.07f, fz), Vec3(s * 0.42f, 0.20f, fz + 0.01f)};
        frame_tube(b, c, king, 2, 0.019f, cargeom::rgb(70, 72, 76));
        const Vec3 nerf[] = {Vec3(s * 0.25f, 0.07f, 0.32f), Vec3(s * 0.58f, 0.09f, 0.24f), Vec3(s * 0.585f, 0.09f, -0.24f),
                             Vec3(s * 0.26f, 0.07f, -0.32f)};
        frame_tube(b, c, nerf, 4, 0.013f);
        const Vec3 rear[] = {Vec3(s * 0.24f, 0.075f, -0.62f), Vec3(s * 0.32f, 0.15f, -0.86f)};
        frame_tube(b, c, rear, 2, 0.013f);
        const Vec3 nose[] = {Vec3(s * 0.17f, 0.06f, 0.80f), Vec3(s * 0.30f, 0.10f, 0.90f)};
        frame_tube(b, c, nose, 2, 0.013f);
        const Vec3 stay[] = {Vec3(s * 0.15f, 0.36f, -0.42f), Vec3(s * 0.25f, 0.08f, -0.56f)};
        frame_tube(b, c, stay, 2, 0.011f);
        // Rear axle bearing carriers
        rounded_box(b, MeshMaterial::CarMetal, cargeom::rgb(60, 62, 66), Vec3(s * 0.225f, 0.07f, rz - 0.05f),
                    Vec3(s * 0.255f, 0.20f, rz + 0.05f), 4.0f, c.lod ? 8 : 12);
    }
    {
        const Vec3 x1[] = {Vec3(-0.17f, 0.06f, 0.80f), Vec3(0.17f, 0.06f, 0.80f)};
        const Vec3 x2[] = {Vec3(-0.40f, 0.09f, 0.56f), Vec3(0.40f, 0.09f, 0.56f)};
        const Vec3 x3[] = {Vec3(-0.25f, 0.05f, 0.15f), Vec3(0.25f, 0.05f, 0.15f)};
        const Vec3 x4[] = {Vec3(-0.26f, 0.05f, -0.25f), Vec3(0.26f, 0.05f, -0.25f)};
        frame_tube(b, c, x1, 2);
        frame_tube(b, c, x2, 2);
        frame_tube(b, c, x3, 2);
        frame_tube(b, c, x4, 2);
        const Vec3 axle[] = {Vec3(-0.66f, 0.14f, rz), Vec3(0.66f, 0.14f, rz)};
        emit_tube(b, MeshMaterial::CarChrome, cargeom::rgb(200, 202, 206), axle, 2, 0.02f, c.lod ? 6 : 12, true);
        // Floor tray
        const Vec2 tray[] = {Vec2(0.80f, -0.16f), Vec2(0.80f, 0.16f), Vec2(0.10f, 0.22f), Vec2(-0.15f, 0.22f),
                             Vec2(-0.15f, -0.22f), Vec2(0.10f, -0.22f)};
        plate(b, MeshMaterial::CarDark, cargeom::rgb(60, 60, 62), tray, 6, Vec3(0, 0.042f, 0), Vec3(0, 0, 1), Vec3(1, 0, 0),
              0.006f, 4.0f);
    }

    // ---- Bodywork: nose, front panel, side pods, rear bumper
    {
        FeatRing ring;
        ring.nx = pt.x_features(ring.xs, 8);
        ring.half_cols = c.lod ? 6 : 14;
        featring_setup(ring, NOSE[2], NOSE[2].z);
        Array<f32> zs;
        rows_between(&zs, 0.62f, 0.99f, c.n(10, 4), zb, nzb);
        Surface s;
        loft(s, NOSE, ARRAY_COUNT(NOSE), zs.data, zs.count, 0, featring_fn, &ring);
        finish(s, 2.0f);
        paint_surface(s, pt);
        emit(b, s, MeshMaterial::CarBody, true);
        b.cap(MeshMaterial::CarBody, s, 0, pt.paint(s.at(0, 0), Vec3(0, 0, -1)));
        b.cap(MeshMaterial::CarBody, s, s.rows - 1, pt.paint(s.at(s.rows - 1, 0), Vec3(0, 0, 1)));
    }
    {
        // Front panel: a curved plate leaning back towards the steering wheel.
        const Vec3 path[] = {Vec3(0, 0.10f, 0.67f), Vec3(0, 0.26f, 0.58f), Vec3(0, 0.40f, 0.47f)};
        Array<Vec3> pp;
        spline(path, 3, c.n(8, 3), &pp);
        Array<Vec2> radii;
        for (u32 i = 0; i < pp.count; i++) {
            f32 t = (f32)i / (f32)(pp.count - 1);
            radii.push(Vec2(lerpf(0.17f, 0.135f, t), 0.012f));
        }
        Surface s;
        sweep(s, pp.data, pp.count, radii.data, c.lod ? 8 : 16, 5.0f, Vec3(0, 0, 1));
        finish(s, 2.0f);
        paint_surface(s, pt);
        emit(b, s, MeshMaterial::CarBody, true);
        b.cap(MeshMaterial::CarBody, s, s.rows - 1, pt.base);
    }
    for (int side = 0; side < 2; side++) {
        f32 sx = side == 0 ? 1.0f : -1.0f;
        Section keys[ARRAY_COUNT(PODK)];
        for (u32 i = 0; i < ARRAY_COUNT(PODK); i++) {
            keys[i] = PODK[i];
            keys[i].xc *= sx;
        }
        FeatRing ring;
        ring.ny = pt.y_features(ring.ys, 12);
        ring.half_cols = c.lod ? 5 : 11;
        featring_setup(ring, keys[1], keys[1].z);
        Array<f32> zs;
        rows_between(&zs, -0.32f, 0.35f, c.n(9, 4), zb, nzb);
        Surface s;
        loft(s, keys, ARRAY_COUNT(PODK), zs.data, zs.count, 0, featring_fn, &ring);
        finish(s, 2.0f);
        paint_surface(s, pt);
        emit(b, s, MeshMaterial::CarBody, true);
        b.cap(MeshMaterial::CarBody, s, 0, pt.base);
        b.cap(MeshMaterial::CarBody, s, s.rows - 1, pt.base);
    }
    {
        Array<f32> zs;
        rows_between(&zs, -0.95f, -0.74f, c.n(6, 3), zb, nzb);
        Surface s;
        loft(s, BUMPER, ARRAY_COUNT(BUMPER), zs.data, zs.count, c.lod ? 12 : 28);
        finish(s, 2.0f);
        paint_surface(s, pt);
        emit(b, s, MeshMaterial::CarBody, true);
        b.cap(MeshMaterial::CarBody, s, 0, pt.base);
        b.cap(MeshMaterial::CarBody, s, s.rows - 1, pt.base);
    }

    // ---- Seat
    {
        const Vec3 path[] = {Vec3(0, 0.10f, 0.04f), Vec3(0, 0.065f, -0.12f), Vec3(0, 0.10f, -0.30f), Vec3(0, 0.30f, -0.41f),
                             Vec3(0, 0.50f, -0.46f)};
        Array<Vec3> pp;
        spline(path, 5, c.n(12, 5), &pp);
        Array<Vec2> radii;
        for (u32 i = 0; i < pp.count; i++) radii.push(Vec2(0.175f, 0.03f));
        Surface s;
        sweep(s, pp.data, pp.count, radii.data, c.lod ? 8 : 16, 4.0f, Vec3(0, 1, 0));
        emit_surface(b, s, MeshMaterial::CarBody, cargeom::rgb(36, 36, 40), 2.0f);
        b.cap(MeshMaterial::CarBody, s, 0, cargeom::rgb(36, 36, 40));
        b.cap(MeshMaterial::CarBody, s, s.rows - 1, cargeom::rgb(36, 36, 40));
        if (!c.lod) {
            for (int side = 0; side < 2; side++) {
                f32 sx = side == 0 ? 1.0f : -1.0f;
                const Vec3 bol[] = {Vec3(sx * 0.17f, 0.13f, 0.02f), Vec3(sx * 0.18f, 0.12f, -0.22f),
                                    Vec3(sx * 0.18f, 0.30f, -0.39f), Vec3(sx * 0.17f, 0.46f, -0.44f)};
                emit_tube(b, MeshMaterial::CarBody, cargeom::rgb(36, 36, 40), bol, 4, 0.03f, 8, true, 10);
            }
        }
    }

    // ---- Fuel tank, steering column and wheel, pedals
    rounded_box(b, MeshMaterial::CarBody, cargeom::rgb(226, 226, 214), Vec3(-0.075f, 0.05f, 0.20f), Vec3(0.075f, 0.16f, 0.40f),
                4.0f, c.lod ? 8 : 14);
    {
        const Vec3 col[] = {Vec3(0, 0.08f, 0.56f), Vec3(0, 0.40f, 0.195f)};
        emit_tube(b, MeshMaterial::CarMetal, cargeom::rgb(170, 172, 178), col, 2, 0.014f, c.lod ? 4 : 8, false);
        Vec3 C(0, 0.42f, 0.18f);
        Vec3 n = normalize(Vec3(0, 0.6f, -0.8f));
        Vec3 right(1, 0, 0);
        Vec3 up = normalize(cross(right, n)) * -1.0f;
        Array<Vec3> ring;
        u32 rs = c.n(24, 10);
        for (u32 i = 0; i <= rs; i++) {
            f32 a = TAU * (f32)i / (f32)rs;
            ring.push(C + (right * cosf(a) + up * sinf(a)) * 0.14f);
        }
        Surface s;
        tube(s, ring.data, ring.count, nullptr, 0.016f, c.lod ? 4 : 8, 1.0f, n);
        emit_surface(b, s, MeshMaterial::CarSuit, cargeom::rgb(26, 26, 28), 6.0f);
        const f32 spokes[] = {-0.35f, PI + 0.35f, -PI * 0.5f};
        for (f32 a : spokes) {
            const Vec3 sp[] = {C, C + (right * cosf(a) + up * sinf(a)) * 0.13f};
            emit_tube(b, MeshMaterial::CarMetal, cargeom::rgb(150, 152, 158), sp, 2, 0.011f, c.lod ? 4 : 6, false, 0, 0.5f, n);
        }
        Surface hub;
        ellipsoid(hub, C, Vec3(0.035f, 0.035f, 0.035f), 5, 10);
        emit_surface(b, hub, MeshMaterial::CarBody, L.accent, 6.0f);
        if (!c.lod) {
            rounded_box(b, MeshMaterial::CarMetal, cargeom::rgb(160, 160, 166), Vec3(0.05f, 0.06f, 0.64f), Vec3(0.14f, 0.16f, 0.66f), 4.0f, 8);
            rounded_box(b, MeshMaterial::CarMetal, cargeom::rgb(160, 160, 166), Vec3(-0.14f, 0.06f, 0.64f), Vec3(-0.05f, 0.16f, 0.66f), 4.0f, 8);
        }
    }

    // ---- Engine on the left behind the seat, chain drive, exhaust, rear brake
    {
        // Crankcase
        rounded_box(b, MeshMaterial::CarMetal, cargeom::rgb(150, 152, 156), Vec3(0.22f, 0.06f, -0.58f), Vec3(0.40f, 0.17f, -0.34f),
                    4.0f, c.lod ? 8 : 14);
        // Finned cylinder, standing up and leaning back a little.
        Array<Vec2> prof;
        prof.push(Vec2(0.0f, 0.0f));
        prof.push(Vec2(0.062f, 0.0f));
        u32 fins = c.lod ? 3 : 8;
        for (u32 i = 0; i < fins; i++) {
            f32 h = 0.012f + 0.17f * (f32)i / (f32)fins;
            f32 step = 0.17f / (f32)fins;
            prof.push(Vec2(0.062f, h));
            prof.push(Vec2(0.088f, h + step * 0.15f));
            prof.push(Vec2(0.088f, h + step * 0.55f));
            prof.push(Vec2(0.062f, h + step * 0.70f));
        }
        prof.push(Vec2(0.07f, 0.20f));
        prof.push(Vec2(0.05f, 0.225f));
        prof.push(Vec2(0.0f, 0.23f));
        Surface s;
        lathe(s, prof.data, prof.count, Vec3(0.31f, 0.15f, -0.46f), normalize(Vec3(0.0f, 1.0f, -0.25f)), Vec3(1, 0, 0),
              c.lod ? 8 : 16);
        emit_surface(b, s, MeshMaterial::CarMetal, cargeom::rgb(196, 198, 202), 6.0f);
        // Spark plug cap and the intake silencer
        if (!c.lod) {
            Surface plug;
            ellipsoid(plug, Vec3(0.31f, 0.39f, -0.52f), Vec3(0.018f, 0.03f, 0.018f), 4, 8);
            emit_surface(b, plug, MeshMaterial::CarBody, cargeom::rgb(30, 30, 32), 6.0f);
        }
        const Vec2 boxp[] = {Vec2(0.0f, -0.12f), Vec2(0.055f, -0.115f), Vec2(0.065f, -0.06f), Vec2(0.065f, 0.06f),
                             Vec2(0.055f, 0.115f), Vec2(0.0f, 0.12f)};
        Surface ab;
        lathe(ab, boxp, 6, Vec3(0.18f, 0.30f, -0.24f), Vec3(1, 0, 0.0f), Vec3(0, 1, 0), c.lod ? 8 : 16);
        emit_surface(b, ab, MeshMaterial::CarDark, cargeom::rgb(40, 40, 44), 4.0f);
        // Chain guard and the rear sprocket, the brake disc and caliper on the axle
        const Vec2 guard[] = {Vec2(-0.40f, 0.07f), Vec2(-0.40f, 0.21f), Vec2(-0.47f, 0.25f), Vec2(-0.58f, 0.24f),
                              Vec2(-0.63f, 0.14f), Vec2(-0.58f, 0.04f), Vec2(-0.47f, 0.04f)};
        plate(b, MeshMaterial::CarDark, cargeom::rgb(40, 40, 44), guard, ARRAY_COUNT(guard), Vec3(0.165f, 0, 0),
              Vec3(0, 0, 1), Vec3(0, 1, 0), 0.008f, 4.0f);
        const Vec2 disc[] = {Vec2(0.0f, -0.006f), Vec2(0.085f, -0.006f), Vec2(0.085f, 0.006f), Vec2(0.0f, 0.006f)};
        Surface bd;
        lathe(bd, disc, 4, Vec3(-0.13f, 0.14f, rz), Vec3(1, 0, 0), Vec3(0, 1, 0), c.lod ? 10 : 20);
        emit_surface(b, bd, MeshMaterial::CarMetal, cargeom::rgb(150, 150, 154), 6.0f);
        rounded_box(b, MeshMaterial::CarBody, cargeom::rgb(200, 30, 30), Vec3(-0.15f, 0.19f, rz - 0.05f),
                    Vec3(-0.11f, 0.24f, rz + 0.03f), 4.0f, 8);
        // Exhaust: header, expansion chamber across the back, silencer on the right
        const Vec3 ex[] = {Vec3(0.38f, 0.33f, -0.47f), Vec3(0.42f, 0.40f, -0.62f), Vec3(0.26f, 0.40f, -0.76f),
                           Vec3(0.0f, 0.36f, -0.80f), Vec3(-0.22f, 0.32f, -0.78f)};
        Array<Vec3> path;
        spline(ex, 5, c.n(16, 6), &path);
        Array<Vec2> radii;
        for (u32 i = 0; i < path.count; i++) {
            f32 t = (f32)i / (f32)(path.count - 1);
            f32 r = 0.024f + 0.034f * sinf(Clamp((t - 0.1f) / 0.85f, 0.0f, 1.0f) * PI);
            radii.push(Vec2(r, r));
        }
        Surface es;
        sweep(es, path.data, path.count, radii.data, c.lod ? 6 : 12, 2.0f, Vec3(0, 1, 0));
        emit_surface(b, es, MeshMaterial::CarMetal, cargeom::rgb(120, 104, 96), 6.0f);
        const Vec2 sil[] = {Vec2(0.0f, -0.48f), Vec2(0.05f, -0.475f), Vec2(0.058f, -0.44f), Vec2(0.058f, -0.26f),
                            Vec2(0.05f, -0.22f), Vec2(0.02f, -0.215f)};
        Surface ss;
        lathe(ss, sil, 6, Vec3(0.0f, 0.32f, -0.78f), Vec3(1, 0, 0), Vec3(0, 1, 0), c.lod ? 8 : 16);
        emit_surface(b, ss, MeshMaterial::CarMetal, cargeom::rgb(70, 72, 76), 4.0f);
    }

    // ---- Driver
    {
        u32 suit = L.suit | 0xFF000000u;
        u32 band = L.accent | 0xFF000000u;
        const Vec3 spine[] = {Vec3(0, 0.12f, -0.22f), Vec3(0, 0.30f, -0.29f), Vec3(0, 0.46f, -0.345f), Vec3(0, 0.56f, -0.37f)};
        const Vec2 tr[] = {Vec2(0.15f, 0.10f), Vec2(0.145f, 0.09f), Vec2(0.185f, 0.105f), Vec2(0.16f, 0.08f)};
        Array<Vec3> path;
        u32 rows = c.n(9, 4);
        spline(spine, 4, rows, &path);
        Array<Vec2> radii;
        for (u32 i = 0; i < path.count; i++) {
            f32 t = (f32)i / (f32)(path.count - 1) * 3.0f;
            u32 k = Min((u32)t, 2u);
            f32 f = t - (f32)k;
            radii.push(lerp(tr[k], tr[k + 1], f * f * (3 - 2 * f)));
        }
        Surface s;
        sweep(s, path.data, path.count, radii.data, c.lod ? 6 : 14, 2.6f, Vec3(0, 0, 1));
        finish(s, 4.0f);
        s.fill_quads(0, suit);
        for (u32 r = 0; r + 1 < s.rows; r++) {
            f32 t = ((f32)r + 0.5f) / (f32)(s.rows - 1);
            if (t > 0.55f && t < 0.70f)
                for (u32 q = 0; q < s.quad_cols(); q++) s.qcol[s.qi(r, q)] = band;
        }
        emit(b, s, MeshMaterial::CarSuit);
        b.cap(MeshMaterial::CarSuit, s, s.rows - 1, suit);
        const Vec3 neck[] = {Vec3(0, 0.54f, -0.365f), Vec3(0, 0.61f, -0.36f)};
        emit_tube(b, MeshMaterial::CarSuit, cargeom::rgb(28, 28, 30), neck, 2, 0.05f, c.lod ? 5 : 10, false);
        build_helmet(b, c, Vec3(0, 0.665f, -0.345f), 0.135f);
        for (int side = 0; side < 2; side++) {
            f32 sx = side == 0 ? 1.0f : -1.0f;
            const Vec3 arm[] = {Vec3(sx * 0.165f, 0.52f, -0.34f), Vec3(sx * 0.235f, 0.38f, -0.10f),
                                Vec3(sx * 0.13f, 0.455f, 0.165f)};
            limb(b, c, arm, 3, 0.048f, 0.036f, suit, 0.80f, band);
            Surface g;
            ellipsoid(g, Vec3(sx * 0.13f, 0.465f, 0.20f), Vec3(0.036f, 0.04f, 0.05f), c.lod ? 3 : 5, c.lod ? 6 : 10);
            emit_surface(b, g, MeshMaterial::CarSuit, cargeom::rgb(24, 24, 26), 8.0f);
            const Vec3 leg[] = {Vec3(sx * 0.08f, 0.12f, -0.16f), Vec3(sx * 0.12f, 0.27f, 0.18f), Vec3(sx * 0.10f, 0.13f, 0.56f)};
            limb(b, c, leg, 3, 0.078f, 0.047f, suit);
            Surface shoe;
            ellipsoid(shoe, Vec3(sx * 0.10f, 0.115f, 0.62f), Vec3(0.045f, 0.05f, 0.085f), c.lod ? 3 : 5, c.lod ? 6 : 10);
            emit_surface(b, shoe, MeshMaterial::CarSuit, cargeom::rgb(30, 30, 34), 8.0f);
        }
    }

    // ---- Race numbers: front panel, nose and both side pods
    build_number(b, c, L.number, Vec3(0, 0.33f, 0.66f), Vec3(1, 0, 0), normalize(Vec3(0, 0.836f, -0.548f)),
                 normalize(Vec3(0, -0.548f, -0.836f)), 0.11f, false, L.number_bg);
    build_number(b, c, L.number, Vec3(0, 0.30f, 0.84f), Vec3(1, 0, 0), Vec3(0, 0, -1), Vec3(0, -1, 0), 0.075f, false,
                 L.number_bg);
    for (int side = 0; side < 2; side++) {
        f32 sx = side == 0 ? 1.0f : -1.0f;
        build_number(b, c, L.number, Vec3(sx * 0.70f, 0.14f, -0.02f), Vec3(0, 0, -sx), Vec3(0, 1, 0), Vec3(-sx, 0, 0),
                     0.08f, false, L.number_bg);
    }
}

}  // namespace carparts
