// Open-wheel single-seater in a modern ground-effect style (our own design): sculpted nose on a
// four-element front wing, sidepods with an undercut, engine cover with a fin, halo, driver, floor
// with a diffuser, two-element rear wing on swan-neck pylons.
#include "car_parts.h"

namespace carparts {

namespace {

const f32 COCKPIT_Z0 = -0.30f, COCKPIT_Z1 = 0.58f;

f32 cockpit_gap(f32 z, void*) {
    if (z <= COCKPIT_Z0 || z >= COCKPIT_Z1) return 0.0f;
    f32 zc = (COCKPIT_Z0 + COCKPIT_Z1) * 0.5f, hl = (COCKPIT_Z1 - COCKPIT_Z0) * 0.5f;
    f32 t = Min(fabsf(z - zc) / hl, 1.0f);
    return 0.205f * powf(Max(1.0f - t * t * t, 0.0f), 1.0f / 3.0f);
}

// Monocoque, nose and engine cover in one smooth loft (z, xc, yc, hw_top, hw_bot, top, bot, ex_top, ex_bot).
const Section TUB[] = {
    {2.78f, 0, 0.205f, 0.020f, 0.022f, 0.012f, 0.014f, 2.0f, 2.0f},
    {2.72f, 0, 0.208f, 0.062f, 0.068f, 0.042f, 0.048f, 2.2f, 3.0f},
    {2.45f, 0, 0.232f, 0.085f, 0.095f, 0.074f, 0.066f, 2.4f, 3.5f},
    {2.10f, 0, 0.275f, 0.112f, 0.128f, 0.114f, 0.090f, 2.4f, 4.0f},
    {1.60f, 0, 0.335f, 0.168f, 0.190f, 0.188f, 0.170f, 2.5f, 5.0f},
    {1.10f, 0, 0.370f, 0.240f, 0.275f, 0.252f, 0.270f, 2.6f, 6.0f},
    {0.60f, 0, 0.385f, 0.288f, 0.330f, 0.278f, 0.305f, 2.6f, 6.0f},
    {0.00f, 0, 0.380f, 0.300f, 0.350f, 0.262f, 0.305f, 2.6f, 6.0f},
    {-0.40f, 0, 0.380f, 0.282f, 0.332f, 0.282f, 0.300f, 2.6f, 6.0f},
    {-1.00f, 0, 0.350f, 0.205f, 0.252f, 0.232f, 0.255f, 2.4f, 6.0f},
    {-1.60f, 0, 0.320f, 0.132f, 0.170f, 0.150f, 0.185f, 2.3f, 5.0f},
    {-2.05f, 0, 0.295f, 0.090f, 0.110f, 0.105f, 0.125f, 2.2f, 4.0f},
    {-2.30f, 0, 0.280f, 0.062f, 0.072f, 0.072f, 0.090f, 2.2f, 3.0f},
    {-2.35f, 0, 0.280f, 0.025f, 0.030f, 0.030f, 0.040f, 2.0f, 2.0f},
};

// Roll-hoop air intake and the spine of the engine cover.
const Section AIRBOX[] = {
    {-0.22f, 0, 0.830f, 0.095f, 0.125f, 0.125f, 0.200f, 2.2f, 3.0f},
    {-0.45f, 0, 0.815f, 0.118f, 0.160f, 0.150f, 0.240f, 2.3f, 3.0f},
    {-0.90f, 0, 0.735f, 0.118f, 0.170f, 0.130f, 0.220f, 2.3f, 3.0f},
    {-1.40f, 0, 0.600f, 0.100f, 0.140f, 0.090f, 0.150f, 2.2f, 3.0f},
    {-1.90f, 0, 0.455f, 0.070f, 0.090f, 0.040f, 0.080f, 2.0f, 2.5f},
    {-2.05f, 0, 0.420f, 0.040f, 0.050f, 0.020f, 0.050f, 2.0f, 2.0f},
};

// Left sidepod (mirrored for the right): undercut (narrow bottom), coke-bottle taper to the back.
const Section POD[] = {
    {0.82f, 0.520f, 0.380f, 0.190f, 0.120f, 0.110f, 0.140f, 3.0f, 2.5f},
    {0.55f, 0.520f, 0.370f, 0.240f, 0.150f, 0.140f, 0.200f, 3.0f, 2.5f},
    {0.00f, 0.500f, 0.360f, 0.250f, 0.140f, 0.150f, 0.240f, 3.0f, 2.4f},
    {-0.60f, 0.460f, 0.330f, 0.210f, 0.130f, 0.120f, 0.210f, 2.8f, 2.4f},
    {-1.20f, 0.360f, 0.260f, 0.130f, 0.090f, 0.070f, 0.130f, 2.4f, 2.2f},
    {-1.65f, 0.280f, 0.200f, 0.050f, 0.045f, 0.030f, 0.055f, 2.2f, 2.2f},
};

struct WingElem {
    f32 le_z, y, chord, aoa;  // aoa in degrees, trailing edge up
    f32 x_in, x_out;          // span (one side; x_in < 0 = across the middle)
    f32 rise, sweep;          // the outer end climbs by rise and moves back by sweep
    f32 thick;
};

void wing_element(Builder& b, const CarCtx& c, const WingElem& e, MeshMaterial m, u32 col, f32 side, u32 stations) {
    Array<WingStation> st;
    stations = c.n(stations, 3);
    for (u32 i = 0; i < stations; i++) {
        f32 x = lerpf(e.x_in, e.x_out, (f32)i / (f32)(stations - 1));
        f32 ax = fabsf(x);
        f32 s = saturate((ax - 0.2f) / Max(e.x_out - 0.2f, 0.05f));
        f32 rise = e.rise * smoothstep(0.45f, 1.0f, s);
        f32 aoa = (e.aoa + 10.0f * smoothstep(0.5f, 1.0f, s)) * DEG_TO_RAD;
        f32 chord = e.chord * (1.0f - 0.12f * s);
        WingStation w;
        w.le = Vec3(x * side, e.y + rise, e.le_z - e.sweep * s);
        w.chord = Vec3(0, sinf(aoa), -cosf(aoa)) * chord;
        w.up = Vec3(0, -1, 0);
        w.thick = e.thick;
        st.push(w);
    }
    Surface s;
    wing(s, st.data, st.count, c.lod ? 4 : 6);
    finish(s, 6.0f);
    s.fill_quads(0, col | 0xFF000000u);
    emit(b, s, m);
    b.cap(m, s, 0, col);
    b.cap(m, s, s.rows - 1, col);
}

void outline_plate(Builder& b, MeshMaterial m, u32 col, const Vec2* zy, u32 n, f32 x, f32 thick, bool target = false) {
    plate(b, m, col | 0xFF000000u, zy, n, Vec3(x, 0, 0), Vec3(0, 0, 1), Vec3(0, 1, 0), thick, 4.0f, target);
}

}  // namespace

void build_formula(Builder& b, const CarCtx& c) {
    const CarLivery& L = *c.liv;
    Painter pt = make_painter(c);
    switch (L.pattern) {
        case LIVERY_STRIPES:
            pt.stripes = true;
            pt.sx0 = 0.035f;
            pt.sx1 = 0.085f;
            pt.band(2.60f, 3.0f, pt.accent);
            break;
        case LIVERY_SPLIT:
            pt.band(1.35f, 3.0f, pt.accent);
            pt.band(-3.0f, -1.45f, pt.accent);
            break;
        case LIVERY_FLASH:
            pt.flash = true;
            pt.fy0 = 0.33f;
            pt.fy1 = 0.42f;
            pt.pin = 0.014f;
            pt.flash_z0 = -1.55f;
            pt.flash_z1 = 2.30f;
            break;
        case LIVERY_BANDS:
            pt.band(0.62f, 0.95f, pt.accent);
            pt.band(2.50f, 3.0f, pt.accent);
            pt.band(-3.0f, -1.90f, pt.accent);
            break;
        default: pt.band(2.62f, 3.0f, pt.trim); break;
    }
    f32 zb[16];
    u32 nzb = pt.z_breaks(zb, 12);

    // ---- Monocoque, nose and engine cover
    {
        FeatRing ring;
        ring.nx = pt.x_features(ring.xs, 8);
        ring.ny = pt.y_features(ring.ys, 12);
        ring.gap = cockpit_gap;
        ring.half_cols = c.lod ? 6 : 15;
        featring_setup(ring, section_at(TUB, ARRAY_COUNT(TUB), 0.6f), 0.6f);
        f32 extra[20];
        u32 ne = 0;
        for (u32 i = 0; i < nzb; i++) extra[ne++] = zb[i];
        extra[ne++] = COCKPIT_Z0;
        extra[ne++] = COCKPIT_Z1;
        Array<f32> zs;
        rows_between(&zs, -2.35f, 2.78f, c.n(44, 12), extra, ne);
        Surface s;
        loft(s, TUB, ARRAY_COUNT(TUB), zs.data, zs.count, 0, featring_fn, &ring);
        finish(s, 2.0f);
        paint_surface(s, pt);
        emit(b, s, MeshMaterial::CarBody, true);
        b.cap(MeshMaterial::CarBody, s, 0, pt.paint(s.at(0, 0), Vec3(0, 0, -1)));
        b.cap(MeshMaterial::CarBody, s, s.rows - 1, pt.paint(s.at(s.rows - 1, 0), Vec3(0, 0, 1)));

        // Cockpit rim around the opening, a dark tub inside it.
        Array<Vec3> rim;
        u32 nr = c.n(14, 6);
        for (int side = 0; side < 2; side++) {
            for (u32 i = 0; i <= nr; i++) {
                f32 t = (f32)i / (f32)nr;
                f32 z = side == 0 ? lerpf(COCKPIT_Z1, COCKPIT_Z0, t) : lerpf(COCKPIT_Z0, COCKPIT_Z1, t);
                f32 g = cockpit_gap(z, nullptr);
                Section sec = section_at(TUB, ARRAY_COUNT(TUB), z);
                f32 a = g > 1e-4f ? section_solve(sec, 0, side == 0 ? -g : g, side == 0 ? PI * 0.5f : 0.0f,
                                                  side == 0 ? PI : PI * 0.5f)
                                  : PI * 0.5f;
                Vec3 p = section_point(sec, a);
                if (rim.count && distance(rim.last(), p) < 1e-3f) continue;
                rim.push(p + Vec3(0, 0.006f, 0));
            }
        }
        rim.push(rim[0]);
        Surface rs;
        tube(rs, rim.data, rim.count, nullptr, 0.022f, c.lod ? 4 : 8, 0.9f, Vec3(0, 1, 0));
        emit_surface(b, rs, MeshMaterial::CarCarbon, WHITE, 6.0f);

        if (!c.lod || true) {
            const Section inner[] = {{0.62f, 0, 0.42f, 0.195f, 0.195f, 0.26f, 0.27f, 4.0f, 4.0f},
                                     {0.15f, 0, 0.42f, 0.205f, 0.205f, 0.26f, 0.27f, 4.0f, 4.0f},
                                     {-0.32f, 0, 0.42f, 0.195f, 0.195f, 0.26f, 0.27f, 4.0f, 4.0f}};
            f32 iz[3] = {0.62f, 0.15f, -0.32f};
            Surface in;
            loft(in, inner, 3, iz, 3, c.lod ? 8 : 16);
            surface_normals(in, 0);
            surface_normals(in, in.flip ? 1 : -1);  // facing inwards
            surface_uv(in, 2.0f);
            in.fill_quads(0, rgb(34, 34, 36));
            for (u32 i = 0; i < in.ao.count; i++) in.ao[i] = 0.5f;
            emit(b, in, MeshMaterial::CarDark);
            cap_toward(b, MeshMaterial::CarDark, in, 0, Vec3(0, 0, -1), rgb(28, 28, 30));
        }
    }

    // ---- Airbox / engine cover spine, with the intake above the driver's head
    {
        FeatRing ring;
        ring.nx = pt.x_features(ring.xs, 8);
        ring.half_cols = c.lod ? 5 : 11;
        featring_setup(ring, AIRBOX[1], AIRBOX[1].z);
        Array<f32> zs;
        rows_between(&zs, -2.05f, -0.22f, c.n(16, 5), zb, nzb);
        Surface s;
        loft(s, AIRBOX, ARRAY_COUNT(AIRBOX), zs.data, zs.count, 0, featring_fn, &ring);
        finish(s, 2.0f);
        paint_surface(s, pt);
        emit(b, s, MeshMaterial::CarBody, true);
        build_inlet(b, c, s, s.rows - 1, 0.22f, 0.22f, MeshMaterial::CarBody, pt.paint(s.at(s.rows - 1, 0), Vec3(0, 1, 0)));
        // Engine fin (carries the race number).
        const Vec2 fin[] = {Vec2(-0.62f, 0.90f), Vec2(-0.86f, 0.975f), Vec2(-1.95f, 0.80f), Vec2(-2.10f, 0.62f),
                            Vec2(-1.60f, 0.60f), Vec2(-0.95f, 0.80f)};
        outline_plate(b, MeshMaterial::CarBody, L.base, fin, ARRAY_COUNT(fin), 0.0f, 0.008f, true);
        // Camera on top of the intake.
        if (!c.lod) {
            WingElem cam = {-0.30f, 0.985f, 0.07f, 0.0f, -0.10f, 0.10f, 0.0f, 0.0f, 0.18f};
            wing_element(b, c, cam, MeshMaterial::CarBody, L.accent, 1.0f, 3);
        }
    }

    // ---- Sidepods with inlets, mirrors
    for (int side = 0; side < 2; side++) {
        f32 sx = side == 0 ? 1.0f : -1.0f;
        Section keys[ARRAY_COUNT(POD)];
        for (u32 i = 0; i < ARRAY_COUNT(POD); i++) {
            keys[i] = POD[i];
            keys[i].xc *= sx;
        }
        FeatRing ring;
        ring.ny = pt.y_features(ring.ys, 12);
        ring.half_cols = c.lod ? 5 : 11;
        featring_setup(ring, keys[2], keys[2].z);
        Array<f32> zs;
        rows_between(&zs, -1.65f, 0.82f, c.n(16, 5), zb, nzb);
        Surface s;
        loft(s, keys, ARRAY_COUNT(POD), zs.data, zs.count, 0, featring_fn, &ring);
        finish(s, 2.0f);
        paint_surface(s, pt);
        emit(b, s, MeshMaterial::CarBody, true);
        b.cap(MeshMaterial::CarBody, s, 0, pt.paint(s.at(0, 0), Vec3(0, 0, -1)));
        build_inlet(b, c, s, s.rows - 1, 0.20f, 0.13f, MeshMaterial::CarBody, pt.paint(s.at(s.rows - 1, 0), Vec3(sx, 0, 0)));
        build_mirror(b, c, Vec3(sx * 0.27f, 0.60f, 0.50f), Vec3(sx * 0.47f, 0.70f, 0.46f), Vec3(0.075f, 0.030f, 0.040f),
                     L.base);
    }

    // ---- Halo
    {
        const Vec3 hoop[] = {Vec3(0.265f, 0.62f, -0.24f), Vec3(0.29f, 0.76f, -0.10f), Vec3(0.27f, 0.855f, 0.10f),
                             Vec3(0.17f, 0.895f, 0.30f),  Vec3(0.0f, 0.905f, 0.40f),  Vec3(-0.17f, 0.895f, 0.30f),
                             Vec3(-0.27f, 0.855f, 0.10f), Vec3(-0.29f, 0.76f, -0.10f), Vec3(-0.265f, 0.62f, -0.24f)};
        emit_tube(b, MeshMaterial::CarBody, L.base, hoop, ARRAY_COUNT(hoop), 0.024f, c.lod ? 5 : 10, false,
                  c.n(30, 10), 0.85f);
        const Vec3 pillar[] = {Vec3(0, 0.905f, 0.40f), Vec3(0, 0.83f, 0.50f), Vec3(0, 0.66f, 0.62f)};
        emit_tube(b, MeshMaterial::CarBody, L.base, pillar, 3, 0.03f, c.lod ? 4 : 10, false, c.n(8, 3), 0.45f,
                  Vec3(1, 0, 0));
    }

    // ---- Driver: helmet, collar, arms, steering wheel
    {
        build_helmet(b, c, Vec3(0, 0.765f, 0.04f), 0.135f);
        rounded_box(b, MeshMaterial::CarSuit, rgb(30, 30, 32), Vec3(-0.11f, 0.58f, -0.14f), Vec3(0.11f, 0.66f, 0.06f),
                    3.0f, c.lod ? 8 : 14);
        if (!c.lod) {
            for (int side = 0; side < 2; side++) {
                f32 sx = side == 0 ? 1.0f : -1.0f;
                const Vec3 arm[] = {Vec3(sx * 0.17f, 0.57f, -0.02f), Vec3(sx * 0.19f, 0.58f, 0.20f),
                                    Vec3(sx * 0.13f, 0.625f, 0.38f)};
                emit_tube(b, MeshMaterial::CarSuit, L.suit, arm, 3, 0.042f, 8, false, 8);
                Surface g;
                ellipsoid(g, Vec3(sx * 0.125f, 0.63f, 0.40f), Vec3(0.035f, 0.04f, 0.045f), 5, 8);
                emit_surface(b, g, MeshMaterial::CarSuit, rgb(24, 24, 26), 8.0f);
            }
            // Steering wheel: a flat carbon plate with grips, tilted towards the driver.
            const Vec2 sw[] = {Vec2(-0.14f, -0.05f), Vec2(-0.10f, -0.075f), Vec2(0.10f, -0.075f), Vec2(0.14f, -0.05f),
                               Vec2(0.15f, 0.04f),   Vec2(0.11f, 0.075f),   Vec2(-0.11f, 0.075f), Vec2(-0.15f, 0.04f)};
            Vec3 v = normalize(Vec3(0, 0.92f, -0.38f));
            plate(b, MeshMaterial::CarCarbon, WHITE, sw, ARRAY_COUNT(sw), Vec3(0, 0.645f, 0.43f), Vec3(1, 0, 0), v,
                  0.025f, 8.0f);
            for (int side = 0; side < 2; side++) {
                f32 sx = side == 0 ? 1.0f : -1.0f;
                const Vec3 grip[] = {Vec3(sx * 0.13f, 0.60f, 0.425f), Vec3(sx * 0.13f, 0.69f, 0.395f)};
                emit_tube(b, MeshMaterial::CarSuit, rgb(20, 20, 22), grip, 2, 0.022f, 8, true);
            }
            rounded_box(b, MeshMaterial::CarLight, rgb(60, 140, 255), Vec3(-0.045f, 0.635f, 0.405f),
                        Vec3(0.045f, 0.665f, 0.415f), 6.0f, 8);
        }
    }

    // ---- Front wing: main plane across the car, three flaps each side, endplates
    {
        WingElem mainp = {2.86f, 0.075f, 0.30f, 4.0f, -0.98f, 0.98f, 0.03f, 0.02f, 0.10f};
        wing_element(b, c, mainp, MeshMaterial::CarCarbon, WHITE, 1.0f, 22);
        const WingElem flaps[3] = {{2.62f, 0.125f, 0.22f, 14.0f, 0.06f, 0.98f, 0.06f, 0.05f, 0.09f},
                                   {2.47f, 0.185f, 0.17f, 26.0f, 0.06f, 0.98f, 0.08f, 0.07f, 0.09f},
                                   {2.36f, 0.245f, 0.13f, 40.0f, 0.10f, 0.98f, 0.09f, 0.08f, 0.09f}};
        for (int side = 0; side < 2; side++) {
            f32 sx = side == 0 ? 1.0f : -1.0f;
            for (int k = 0; k < 3; k++) {
                bool top = k == 2;
                wing_element(b, c, flaps[k], top ? MeshMaterial::CarBody : MeshMaterial::CarCarbon,
                             top ? L.accent : WHITE, sx, 12);
            }
            const Vec2 ep[] = {Vec2(2.91f, 0.03f), Vec2(2.93f, 0.10f), Vec2(2.70f, 0.21f), Vec2(2.46f, 0.30f),
                               Vec2(2.27f, 0.31f), Vec2(2.21f, 0.22f), Vec2(2.23f, 0.03f)};
            outline_plate(b, MeshMaterial::CarBody, L.base, ep, ARRAY_COUNT(ep), sx * 0.988f, 0.012f);
        }
    }

    // ---- Rear wing: main plane and flap between endplates, beam wing, swan-neck pylons, rain lights
    {
        WingElem mainp = {-2.40f, 0.80f, 0.30f, 8.0f, -0.505f, 0.505f, 0.0f, 0.0f, 0.12f};
        wing_element(b, c, mainp, MeshMaterial::CarCarbon, WHITE, 1.0f, 10);
        WingElem flap = {-2.60f, 0.905f, 0.20f, 30.0f, -0.505f, 0.505f, 0.0f, 0.0f, 0.10f};
        wing_element(b, c, flap, MeshMaterial::CarBody, L.accent, 1.0f, 10);
        WingElem beam = {-2.36f, 0.38f, 0.16f, 12.0f, -0.40f, 0.40f, 0.0f, 0.0f, 0.12f};
        wing_element(b, c, beam, MeshMaterial::CarCarbon, WHITE, 1.0f, 8);
        for (int side = 0; side < 2; side++) {
            f32 sx = side == 0 ? 1.0f : -1.0f;
            const Vec2 ep[] = {Vec2(-2.33f, 0.58f), Vec2(-2.35f, 0.88f), Vec2(-2.43f, 1.0f), Vec2(-2.84f, 1.01f),
                               Vec2(-2.89f, 0.94f), Vec2(-2.84f, 0.70f), Vec2(-2.66f, 0.58f)};
            outline_plate(b, MeshMaterial::CarCarbon, WHITE, ep, ARRAY_COUNT(ep), sx * 0.515f, 0.012f);
            rounded_box(b, MeshMaterial::CarLight, rgb(255, 40, 30), Vec3(sx * 0.507f, 0.72f, -2.885f),
                        Vec3(sx * 0.523f, 0.92f, -2.865f), 6.0f, 8);
            const Vec3 neck[] = {Vec3(sx * 0.07f, 0.36f, -2.12f), Vec3(sx * 0.07f, 0.72f, -2.22f),
                                 Vec3(sx * 0.08f, 0.93f, -2.36f), Vec3(sx * 0.08f, 0.885f, -2.50f)};
            emit_tube(b, MeshMaterial::CarCarbon, WHITE, neck, 4, 0.03f, c.lod ? 4 : 8, false, c.n(12, 4), 0.32f,
                      Vec3(1, 0, 0));
        }
        rounded_box(b, MeshMaterial::CarLight, rgb(255, 36, 28), Vec3(-0.055f, 0.28f, -2.385f), Vec3(0.055f, 0.345f, -2.345f),
                    5.0f, 10);
        const Vec3 exhaust[] = {Vec3(0, 0.435f, -2.10f), Vec3(0, 0.445f, -2.42f)};
        Surface ex;
        tube(ex, exhaust, 2, nullptr, 0.042f, c.lod ? 6 : 14, 1.0f, Vec3(0, 1, 0));
        emit_surface(b, ex, MeshMaterial::CarMetal, rgb(150, 120, 96), 6.0f);
        cap_toward(b, MeshMaterial::CarDark, ex, ex.rows - 1, Vec3(0, 0, -1), rgb(10, 10, 10));
    }

    // ---- Floor, edge wings and diffuser
    {
        const Vec2 floor[] = {Vec2(1.18f, -0.25f), Vec2(1.18f, 0.25f), Vec2(1.00f, 0.70f),  Vec2(0.85f, 0.80f),
                              Vec2(-1.25f, 0.80f), Vec2(-1.42f, 0.62f), Vec2(-1.48f, 0.50f), Vec2(-1.48f, -0.50f),
                              Vec2(-1.42f, -0.62f), Vec2(-1.25f, -0.80f), Vec2(0.85f, -0.80f), Vec2(1.00f, -0.70f)};
        plate(b, MeshMaterial::CarCarbon, WHITE, floor, ARRAY_COUNT(floor), Vec3(0, 0.055f, 0), Vec3(0, 0, 1), Vec3(1, 0, 0),
              0.022f, 6.0f);
        for (int side = 0; side < 2; side++) {
            f32 sx = side == 0 ? 1.0f : -1.0f;
            const Vec2 edge[] = {Vec2(0.86f, 0.066f), Vec2(0.55f, 0.125f), Vec2(-0.95f, 0.105f), Vec2(-1.22f, 0.066f)};
            outline_plate(b, MeshMaterial::CarCarbon, WHITE, edge, 4, sx * 0.79f, 0.008f);
        }
        Vec3 ramp_u = normalize(Vec3(0, 0.27f, -0.80f));
        const Vec2 ramp[] = {Vec2(0, -0.50f), Vec2(0, 0.50f), Vec2(0.85f, 0.50f), Vec2(0.85f, -0.50f)};
        plate(b, MeshMaterial::CarCarbon, WHITE, ramp, 4, Vec3(0, 0.07f, -1.45f), ramp_u, Vec3(1, 0, 0), 0.015f, 6.0f);
        const f32 strakes[] = {-0.50f, -0.33f, -0.16f, 0.16f, 0.33f, 0.50f};
        for (f32 x : strakes) {
            const Vec2 st[] = {Vec2(-1.50f, 0.075f), Vec2(-2.26f, 0.33f), Vec2(-2.26f, 0.10f), Vec2(-1.85f, 0.05f)};
            outline_plate(b, MeshMaterial::CarCarbon, WHITE, st, 4, x, 0.008f);
        }
    }

    // ---- Suspension
    {
        u32 sides = c.lod ? 4 : 8;
        for (int side = 0; side < 2; side++) {
            f32 sx = side == 0 ? 1.0f : -1.0f;
            struct Arm {
                Vec3 a, b;
                f32 r, flat;
            };
            const Arm arms[] = {
                {Vec3(0.17f, 0.50f, 1.58f), Vec3(0.69f, 0.52f, 1.80f), 0.026f, 0.32f},
                {Vec3(0.15f, 0.50f, 2.02f), Vec3(0.69f, 0.52f, 1.80f), 0.026f, 0.32f},
                {Vec3(0.15f, 0.22f, 1.52f), Vec3(0.70f, 0.22f, 1.80f), 0.026f, 0.32f},
                {Vec3(0.12f, 0.24f, 2.08f), Vec3(0.70f, 0.22f, 1.80f), 0.026f, 0.32f},
                {Vec3(0.68f, 0.25f, 1.80f), Vec3(0.15f, 0.56f, 1.66f), 0.015f, 1.0f},
                {Vec3(0.69f, 0.36f, 1.66f), Vec3(0.14f, 0.40f, 1.62f), 0.016f, 0.6f},
                {Vec3(0.18f, 0.48f, -1.55f), Vec3(0.66f, 0.50f, -1.80f), 0.026f, 0.32f},
                {Vec3(0.12f, 0.44f, -2.05f), Vec3(0.66f, 0.50f, -1.80f), 0.026f, 0.32f},
                {Vec3(0.20f, 0.18f, -1.50f), Vec3(0.66f, 0.18f, -1.80f), 0.026f, 0.32f},
                {Vec3(0.12f, 0.20f, -2.08f), Vec3(0.66f, 0.18f, -1.80f), 0.026f, 0.32f},
                {Vec3(0.64f, 0.48f, -1.82f), Vec3(0.12f, 0.22f, -1.95f), 0.015f, 1.0f},
            };
            for (const Arm& a : arms) {
                Vec3 p[2] = {Vec3(a.a.x * sx, a.a.y, a.a.z), Vec3(a.b.x * sx, a.b.y, a.b.z)};
                emit_tube(b, MeshMaterial::CarCarbon, WHITE, p, 2, a.r, sides, false, 0, a.flat);
            }
            Vec3 shaft[2] = {Vec3(sx * 0.62f, 0.35f, -1.80f), Vec3(sx * 0.10f, 0.34f, -1.80f)};
            emit_tube(b, MeshMaterial::CarMetal, rgb(90, 92, 96), shaft, 2, 0.026f, sides, false);
        }
    }

    // ---- Small parts: nose cameras
    if (!c.lod) {
        for (int side = 0; side < 2; side++) {
            f32 sx = side == 0 ? 1.0f : -1.0f;
            const Vec2 prof[] = {Vec2(0.0f, -0.06f), Vec2(0.017f, -0.05f), Vec2(0.020f, 0.0f), Vec2(0.012f, 0.05f),
                                 Vec2(0.0f, 0.065f)};
            Surface s;
            lathe(s, prof, 5, Vec3(sx * 0.115f, 0.34f, 2.18f), Vec3(0, 0, 1), Vec3(0, 1, 0), 10);
            emit_surface(b, s, MeshMaterial::CarBody, L.trim, 6.0f);
        }
    }

    // ---- Race numbers: nose top and both sides of the fin
    build_number(b, c, L.number, Vec3(0, 0.50f, 2.12f), Vec3(-1, 0, 0), Vec3(0, 0, 1), Vec3(0, -1, 0), 0.085f, false,
                 L.number_bg);
    for (int side = 0; side < 2; side++) {
        f32 sx = side == 0 ? 1.0f : -1.0f;
        build_number(b, c, L.number, Vec3(sx * 0.10f, 0.80f, -1.30f), Vec3(0, 0, -sx), Vec3(0, 1, 0), Vec3(-sx, 0, 0),
                     0.13f, true, L.number_bg);
    }
}

}  // namespace carparts
