// Car models: dimensions, liveries, wheels, brake hubs, shared parts and the public API. The bodies
// are in car_formula.cpp, car_kart.cpp and car_rally.cpp; the surface toolkit is car_geom.*.
#include "car_mesh.h"

#include "../../engine/gfx/proctex.h"
#include "car_parts.h"

using namespace cargeom;
using namespace carparts;

namespace {

const CarMeshDims DIMS[CAR_CLASS_COUNT] = {
    {5.60f, 2.00f, 1.00f, 3.60f, 1.60f, 1.60f, 0.36f, 0.36f, 0.30f, 0.40f},  // Formula
    {1.90f, 1.39f, 0.86f, 1.05f, 1.05f, 1.20f, 0.14f, 0.14f, 0.13f, 0.19f},  // Kart
    {4.10f, 1.85f, 1.49f, 2.50f, 1.56f, 1.56f, 0.32f, 0.32f, 0.22f, 0.22f},  // Rally
};

// ---------------------------------------------------------------------------------------------
// Liveries

struct Scheme {
    const char* name;
    u32 base, accent, trim, number_bg, rim, helmet, helmet2, suit;
    u8 pattern;
};

const Scheme SCHEMES[CAR_LIVERY_SCHEMES] = {
    {"Ember", rgb(200, 34, 28), rgb(250, 250, 248), rgb(24, 24, 26), rgb(250, 250, 248), rgb(40, 42, 46),
     rgb(250, 206, 30), rgb(200, 34, 28), rgb(200, 34, 28), LIVERY_STRIPES},
    {"Glacier", rgb(238, 240, 243), rgb(40, 140, 230), rgb(18, 30, 72), rgb(18, 30, 72), rgb(210, 212, 216),
     rgb(40, 140, 230), rgb(250, 250, 250), rgb(18, 30, 72), LIVERY_FLASH},
    {"Midnight", rgb(18, 28, 70), rgb(232, 182, 48), rgb(240, 240, 240), rgb(250, 250, 248), rgb(196, 160, 60),
     rgb(240, 240, 240), rgb(232, 182, 48), rgb(18, 28, 70), LIVERY_SPLIT},
    {"Volt", rgb(26, 27, 30), rgb(160, 226, 40), rgb(240, 240, 240), rgb(160, 226, 40), rgb(26, 27, 30),
     rgb(160, 226, 40), rgb(26, 27, 30), rgb(26, 27, 30), LIVERY_BANDS},
    {"Sunset", rgb(246, 118, 18), rgb(22, 48, 140), rgb(250, 250, 250), rgb(250, 250, 250), rgb(30, 32, 36),
     rgb(22, 48, 140), rgb(246, 118, 18), rgb(22, 48, 140), LIVERY_STRIPES},
    {"Lagoon", rgb(16, 150, 142), rgb(250, 250, 250), rgb(236, 72, 120), rgb(250, 250, 250), rgb(225, 228, 230),
     rgb(250, 250, 250), rgb(236, 72, 120), rgb(16, 150, 142), LIVERY_FLASH},
    {"Quicksilver", rgb(168, 174, 182), rgb(206, 26, 38), rgb(20, 20, 22), rgb(250, 250, 248), rgb(28, 28, 30),
     rgb(206, 26, 38), rgb(250, 250, 250), rgb(40, 40, 44), LIVERY_PLAIN},
    {"Violet", rgb(92, 38, 150), rgb(250, 210, 30), rgb(20, 20, 22), rgb(250, 210, 30), rgb(200, 200, 205),
     rgb(250, 210, 30), rgb(92, 38, 150), rgb(92, 38, 150), LIVERY_SPLIT},
};

const u8 SCHEME_NUMBERS[CAR_LIVERY_SCHEMES] = {7, 21, 4, 88, 16, 33, 1, 55};

// ---------------------------------------------------------------------------------------------
// Wheels (unit space: radius 1, width 1, axle along X)

struct WheelStyle {
    f32 rim_r;      // rim radius / tyre radius
    u32 spokes;
    f32 spoke_w;    // spoke width at the hub / rim
    f32 spoke_w2;
    bool treaded;
    u32 stripe;     // sidewall ring colour (0 = none)
    bool centre_lock;
    bool disc;
    u32 disc_col;
    MeshMaterial disc_mat;
};

WheelStyle wheel_style(int cls, const CarLivery&) {
    switch (cls) {
        case CAR_KART: return {0.54f, 6, 0.16f, 0.11f, false, 0, false, false, 0, MeshMaterial::CarMetal};
        case CAR_RALLY: return {0.60f, 6, 0.15f, 0.10f, true, 0, false, true, rgb(150, 150, 154), MeshMaterial::CarMetal};
        default: return {0.64f, 10, 0.075f, 0.055f, false, rgb(250, 204, 30), true, true, rgb(70, 70, 74),
                         MeshMaterial::CarCarbon};
    }
}

// Lathe around the wheel axle for the +X half; mirror = the -X half (orientation flipped).
void wheel_lathe(Builder& b, MeshMaterial m, u32 col, const Vec2* prof_xr, u32 n, u32 segs, bool mirror,
                 f32 uv_k = 4.0f, const f32* vmap = nullptr, const u8* part_of_band = nullptr,
                 const PartSpec* parts = nullptr, const u32* band_col = nullptr, u32 nparts = 1) {
    Array<Vec2> prof;
    for (u32 i = 0; i < n; i++) prof.push(Vec2(prof_xr[i].y, mirror ? -prof_xr[i].x : prof_xr[i].x));
    Surface s;
    lathe(s, prof.data, n, Vec3(0, 0, 0), Vec3(1, 0, 0), Vec3(0, 1, 0), segs);
    s.orient = mirror ? -1 : 1;
    surface_normals(s, s.orient);
    surface_uv(s, uv_k);
    if (vmap) {
        for (u32 r = 0; r < s.rows; r++)
            for (u32 c = 0; c < s.cols; c++) s.uv[r * s.cols + c] = Vec2((f32)c / (f32)segs * 8.0f, vmap[mirror ? r : r]);
    }
    s.fill_quads(0, col);
    if (part_of_band) {
        for (u32 r = 0; r + 1 < s.rows; r++)
            for (u32 c = 0; c < s.quad_cols(); c++) {
                s.qpart[s.qi(r, c)] = part_of_band[r];
                if (band_col) s.qcol[s.qi(r, c)] = band_col[r];
            }
        emit(b, s, parts, nparts);
    } else {
        emit(b, s, m);
    }
}

void build_wheel(MeshData* md, int cls, const CarLivery& L, bool lod) {
    md->parts.clear();
    Builder b;
    b.md = md;
    WheelStyle ws = wheel_style(cls, L);
    const f32 rr = ws.rim_r;
    const f32 H = 1.0f - rr;
    u32 segs = lod ? 14 : 36;  // the tyre outline is what shows its facets first
    u32 rim_segs = lod ? 12 : 20;

    // ---- Tyre: bead -> sidewall bulge -> shoulder -> tread -> other side.
    {
        struct TP {
            f32 x, f, lv;  // x, height fraction on the sidewall (or r for the tread when f < 0), layout v
        };
        Array<TP> side;  // +X sidewall from the bead (f 0) to the shoulder (f 1)
        if (lod) {
            const TP t[] = {{0.445f, 0.02f, 0}, {0.50f, 0.45f, 0}, {0.43f, 0.95f, 0}};
            side.push_many(t, ARRAY_COUNT(t));
        } else if (ws.stripe) {
            const TP t[] = {{0.445f, 0.02f, 0}, {0.470f, 0.12f, 0}, {0.494f, 0.30f, 0}, {0.500f, 0.48f, 0},
                            {0.498f, 0.56f, 0}, {0.494f, 0.66f, 0}, {0.482f, 0.80f, 0}, {0.455f, 0.92f, 0},
                            {0.420f, 0.975f, 0}};
            side.push_many(t, ARRAY_COUNT(t));
        } else {
            const TP t[] = {{0.445f, 0.02f, 0}, {0.470f, 0.12f, 0}, {0.494f, 0.30f, 0}, {0.500f, 0.50f, 0},
                            {0.490f, 0.72f, 0}, {0.462f, 0.88f, 0}, {0.420f, 0.975f, 0}};
            side.push_many(t, ARRAY_COUNT(t));
        }
        Array<Vec2> prof;  // (x, r)
        Array<f32> vmap;
        f32 voff = ws.treaded ? 0.5f : 0.0f;
        // -X side from the bead to the shoulder, then the tread, then +X back to the bead.
        for (u32 i = 0; i < side.count; i++) {
            prof.push(Vec2(-side[i].x, rr + H * side[i].f));
            vmap.push(voff + 0.5f * 0.22f * side[i].f);
        }
        const f32 tread_x = 0.36f;
        prof.push(Vec2(-tread_x, 0.997f));
        vmap.push(voff + 0.5f * 0.24f);
        if (!lod) {
            prof.push(Vec2(0.0f, 1.0f));
            vmap.push(voff + 0.25f);
        }
        prof.push(Vec2(tread_x, 0.997f));
        vmap.push(voff + 0.5f * 0.76f);
        for (u32 i = side.count; i-- > 0;) {
            prof.push(Vec2(side[i].x, rr + H * side[i].f));
            vmap.push(voff + 0.5f * (1.0f - 0.22f * side[i].f));
        }
        Array<u8> band_part;
        Array<u32> band_col;
        for (u32 i = 0; i + 1 < prof.count; i++) {
            bool stripe = false;
            if (ws.stripe && !lod) {
                // The ring between f 0.56 and 0.66 on both sides.
                f32 f0 = (prof[i].y - rr) / H, f1 = (prof[i + 1].y - rr) / H;
                f32 fm = (f0 + f1) * 0.5f;
                stripe = fabsf(prof[i].x) > 0.45f && fm > 0.56f && fm < 0.66f;
            }
            band_part.push(stripe ? 1 : 0);
            band_col.push(stripe ? ws.stripe : WHITE);
        }
        // Lathe orientation: the profile runs towards +X, so normals point away from the axle.
        Array<Vec2> pr;
        for (u32 i = 0; i < prof.count; i++) pr.push(Vec2(prof[i].y, prof[i].x));
        Surface s;
        lathe(s, pr.data, pr.count, Vec3(0, 0, 0), Vec3(1, 0, 0), Vec3(0, 1, 0), segs);
        surface_normals(s, 1);
        for (u32 r = 0; r < s.rows; r++)
            for (u32 c = 0; c < s.cols; c++) s.uv[r * s.cols + c] = Vec2((f32)c / (f32)segs * 8.0f, vmap[r]);
        for (u32 r = 0; r + 1 < s.rows; r++)
            for (u32 c = 0; c < s.quad_cols(); c++) {
                s.qpart[s.qi(r, c)] = band_part[r];
                s.qcol[s.qi(r, c)] = band_col[r];
            }
        // A little less ambient light deep in the tread and near the rim.
        PartSpec parts[2] = {{MeshMaterial::CarRubber, false}, {MeshMaterial::Plain, false}};
        emit(b, s, parts, 2);
    }

    u32 rim = L.rim | 0xFF000000u;
    u32 rim_dark = scale_rgb(rim, 0.55f);
    if (lod) {
        // Flat rim face with a darker centre.
        for (int m = 0; m < 2; m++) {
            const Vec2 face[] = {Vec2(0.445f, rr + 0.02f), Vec2(0.43f, rr - 0.04f), Vec2(0.40f, 0.18f), Vec2(0.42f, 0.0f)};
            wheel_lathe(b, MeshMaterial::CarMetal, rim, face, 4, rim_segs, m == 1);
        }
        return;
    }

    for (int m = 0; m < 2; m++) {
        bool mir = m == 1;
        // Rim lip and the inside of the barrel.
        const Vec2 lip[] = {Vec2(0.445f, rr + 0.015f), Vec2(0.462f, rr - 0.005f), Vec2(0.452f, rr - 0.03f)};
        wheel_lathe(b, MeshMaterial::CarMetal, rim, lip, 3, rim_segs, mir);
        const Vec2 barrel[] = {Vec2(0.452f, rr - 0.03f), Vec2(0.34f, rr - 0.045f), Vec2(0.0f, rr - 0.06f)};
        wheel_lathe(b, MeshMaterial::CarMetal, rim_dark, barrel, 3, rim_segs, mir);
        // Hub: from behind the spoke roots out to the centre.
        const Vec2 hub[] = {Vec2(0.30f, 0.27f), Vec2(0.385f, 0.235f), Vec2(0.415f, 0.17f), Vec2(0.425f, 0.10f)};
        wheel_lathe(b, MeshMaterial::CarMetal, rim, hub, 4, rim_segs, mir);
        u32 nut_col = ws.centre_lock ? (L.accent | 0xFF000000u) : rgb(200, 200, 205);
        if (ws.centre_lock) {
            // Centre-lock nut: a hexagon with a domed face.
            const Vec2 nut_side[] = {Vec2(0.42f, 0.10f), Vec2(0.47f, 0.10f)};
            wheel_lathe(b, MeshMaterial::CarMetal, nut_col, nut_side, 2, 6, mir);
            const Vec2 nut_face[] = {Vec2(0.47f, 0.10f), Vec2(0.478f, 0.05f), Vec2(0.48f, 0.0f)};
            wheel_lathe(b, MeshMaterial::CarChrome, scale_rgb(nut_col, 0.9f), nut_face, 3, 12, mir);
        } else {
            const Vec2 cap[] = {Vec2(0.425f, 0.10f), Vec2(0.44f, 0.06f), Vec2(0.445f, 0.0f)};
            wheel_lathe(b, MeshMaterial::CarChrome, rgb(190, 192, 196), cap, 3, 12, mir);
            // Wheel nuts around the centre.
            u32 nuts = cls == CAR_KART ? 3 : 5;
            for (u32 k = 0; k < nuts; k++) {
                f32 a = TAU * ((f32)k + 0.5f) / (f32)nuts;
                Vec3 o(0, cosf(a) * 0.15f, sinf(a) * 0.15f);
                const Vec2 np[] = {Vec2(0.032f, mir ? -0.405f : 0.405f), Vec2(0.032f, mir ? -0.45f : 0.45f),
                                   Vec2(0.018f, mir ? -0.458f : 0.458f), Vec2(0.0f, mir ? -0.46f : 0.46f)};
                Surface s;
                lathe(s, np, 4, o, Vec3(1, 0, 0), Vec3(0, 1, 0), 6);
                s.orient = mir ? -1 : 1;
                finish(s, 4.0f);
                s.fill_quads(0, nut_col);
                emit(b, s, MeshMaterial::CarChrome);
            }
        }
        // Spokes from the hub to the barrel, dished outwards at the hub.
        for (u32 k = 0; k < ws.spokes; k++) {
            f32 a = TAU * (f32)k / (f32)ws.spokes + (mir ? 0.0f : 0.0f);
            Vec3 radial(0, cosf(a), sinf(a));
            f32 sx = mir ? -1.0f : 1.0f;
            Vec3 path[3] = {Vec3(sx * 0.395f, 0, 0) + radial * 0.22f, Vec3(sx * 0.375f, 0, 0) + radial * ((0.22f + rr - 0.05f) * 0.5f),
                            Vec3(sx * 0.34f, 0, 0) + radial * (rr - 0.04f)};
            Vec2 radii[3] = {Vec2(ws.spoke_w * 0.5f, 0.03f), Vec2((ws.spoke_w + ws.spoke_w2) * 0.25f, 0.028f),
                             Vec2(ws.spoke_w2 * 0.5f, 0.025f)};
            Surface s;
            sweep(s, path, 3, radii, 6, 3.0f, Vec3(1, 0, 0));
            finish(s, 4.0f);
            s.fill_quads(0, rim);
            emit(b, s, MeshMaterial::CarMetal);
        }
        // Brake disc in the middle (turns with the wheel; the caliper is in the hub mesh).
        if (ws.disc) {
            f32 dr = rr - 0.13f;
            const Vec2 edge[] = {Vec2(0.0f, dr), Vec2(0.05f, dr)};
            wheel_lathe(b, ws.disc_mat, ws.disc_col, edge, 2, rim_segs, mir);
            const Vec2 face[] = {Vec2(0.05f, dr), Vec2(0.05f, dr * 0.58f)};
            wheel_lathe(b, ws.disc_mat, ws.disc_col, face, 2, rim_segs, mir);
            const Vec2 hat[] = {Vec2(0.05f, dr * 0.58f), Vec2(0.14f, dr * 0.52f), Vec2(0.16f, 0.20f)};
            wheel_lathe(b, MeshMaterial::CarMetal, rgb(120, 122, 126), hat, 3, rim_segs / 2, mir);
        }
    }
}

// ---------------------------------------------------------------------------------------------
// Hubs: caliper, upright and brake duct, in metres around the wheel centre.

void build_hub(MeshData* md, int cls, int wheel, const CarLivery& L) {
    md->parts.clear();
    Builder b;
    b.md = md;
    const CarMeshDims& d = DIMS[cls];
    bool front = wheel < 2;
    f32 sx = (wheel & 1) == 0 ? 1.0f : -1.0f;  // left wheels are at +X
    f32 R = front ? d.wheel_radius_front : d.wheel_radius_rear;
    f32 W = front ? d.wheel_width_front : d.wheel_width_rear;
    WheelStyle ws = wheel_style(cls, L);
    if (cls == CAR_KART) {
        // Stub axle and hub carrier only (karts brake on the rear axle).
        Vec3 p[2] = {Vec3(-sx * W * 0.5f, 0, 0), Vec3(sx * W * 0.25f, 0, 0)};
        emit_tube(b, MeshMaterial::CarMetal, rgb(180, 182, 188), p, 2, 0.022f, 10, true);
        return;
    }
    f32 disc_r = (ws.rim_r - 0.13f) * R;
    f32 barrel_r = (ws.rim_r - 0.06f) * R;
    f32 r_out = Min(barrel_r - 0.012f, disc_r + 0.03f);
    f32 r_in = disc_r - 0.065f;
    f32 half_ax = Min(0.035f, W * 0.30f);
    u32 cal = (cls == CAR_FORMULA ? L.trim : L.accent) | 0xFF000000u;
    if (luma(cal) < 0.12f) cal = rgb(200, 30, 30);
    // Caliper: a curved block over the disc's edge, at the back and above the axle.
    {
        const u32 n = 7;
        Vec3 path[n];
        Vec2 radii[n];
        f32 rc = (r_out + r_in) * 0.5f;
        for (u32 i = 0; i < n; i++) {
            f32 a = (125.0f + 46.0f * ((f32)i / (f32)(n - 1) - 0.5f)) * DEG_TO_RAD;
            path[i] = Vec3(0, sinf(a) * rc, cosf(a) * rc);
            f32 t = (f32)i / (f32)(n - 1);
            f32 taper = 0.75f + 0.25f * sinf(t * PI);
            radii[i] = Vec2(half_ax * taper, (r_out - r_in) * 0.5f * taper);
        }
        Surface s;
        Vec3 up0 = normalize(path[0]);
        sweep(s, path, n, radii, 12, 4.0f, up0);
        finish(s, 6.0f);
        s.fill_quads(0, cal);
        emit(b, s, MeshMaterial::CarBody);
        b.cap(MeshMaterial::CarBody, s, 0, cal);
        b.cap(MeshMaterial::CarBody, s, s.rows - 1, cal);
    }
    // Upright behind the disc (inboard side).
    {
        f32 x0 = -sx * W * 0.08f, x1 = -sx * W * 0.42f;
        rounded_box(b, MeshMaterial::CarMetal, rgb(70, 72, 76), Vec3(Min(x0, x1), -0.07f * R / 0.36f, -0.05f),
                    Vec3(Max(x0, x1), 0.09f * R / 0.36f, 0.05f), 4.0f, 12);
    }
    if (cls == CAR_FORMULA) {
        // Brake duct drum on the inboard side with a scoop facing forward.
        f32 xa = -sx * (W * 0.5f - 0.015f), xb = -sx * (W * 0.5f + 0.075f);
        Vec2 prof[4] = {Vec2(0.17f, xa), Vec2(0.175f, (xa + xb) * 0.5f), Vec2(0.165f, xb), Vec2(0.0f, xb)};
        if (sx > 0) {
            // Keep the profile running towards +X so the normals point outwards.
            Vec2 t[4] = {Vec2(0.0f, xb), Vec2(0.165f, xb), Vec2(0.175f, (xa + xb) * 0.5f), Vec2(0.17f, xa)};
            for (int i = 0; i < 4; i++) prof[i] = t[i];
        }
        Surface s;
        lathe(s, prof, 4, Vec3(0, 0, 0), Vec3(1, 0, 0), Vec3(0, 1, 0), 20);
        s.orient = 1;
        finish(s, 6.0f);
        s.fill_quads(0, WHITE);
        emit(b, s, MeshMaterial::CarCarbon);
        // Scoop
        f32 xm = (xa + xb) * 0.5f;
        Section k[3];
        for (int i = 0; i < 3; i++) {
            k[i].xc = xm;
            k[i].yc = -0.03f;
            k[i].ex_top = k[i].ex_bot = 3.0f;
        }
        k[0].z = 0.24f; k[0].hw_top = k[0].hw_bot = 0.035f; k[0].top = 0.06f; k[0].bot = 0.07f;
        k[1].z = 0.18f; k[1].hw_top = k[1].hw_bot = 0.038f; k[1].top = 0.065f; k[1].bot = 0.075f;
        k[2].z = 0.05f; k[2].hw_top = k[2].hw_bot = 0.03f; k[2].top = 0.05f; k[2].bot = 0.05f;
        f32 zs[3] = {0.24f, 0.18f, 0.05f};
        Surface sc;
        loft(sc, k, 3, zs, 3, 14);
        finish(sc, 6.0f);
        sc.fill_quads(0, WHITE);
        emit(b, sc, MeshMaterial::CarCarbon);
        build_inlet(b, CarCtx(), sc, 0, 0.06f, 0.18f, MeshMaterial::CarCarbon, WHITE);
    }
    for (MeshPart& p : md->parts)
        for (MeshVertex& v : p.verts) v.color = (v.color & 0x00FFFFFFu) | (0xB0u << 24);  // inside the wheel
}

void append_mesh(MeshData* dst, const MeshData& src, Vec3 offset) {
    for (const MeshPart& sp : src.parts) {
        MeshPart* dp = dst->part(sp.material);
        u32 base = dp->verts.count;
        for (const MeshVertex& v : sp.verts) {
            MeshVertex nv = v;
            nv.pos = v.pos + offset;
            dp->verts.push(nv);
        }
        for (u32 i : sp.indices) dp->indices.push(i + base);
    }
}

u32 tris(const MeshData& md) {
    u32 t = 0;
    for (const MeshPart& p : md.parts) t += p.indices.count / 3;
    return t;
}

void build_body(int cls, const CarLivery& L, bool lod, bool calipers, MeshData* out) {
    out->parts.clear();
    Builder b;
    b.md = out;
    CarCtx c;
    c.liv = &L;
    c.cls = cls;
    c.lod = lod;
    switch (cls) {
        case CAR_KART: build_kart(b, c); break;
        case CAR_RALLY: build_rally(b, c); break;
        default: build_formula(b, c); break;
    }
    if (calipers) {
        for (int w = 0; w < 4; w++) {
            MeshData hub;
            build_hub(&hub, cls, w, L);
            append_mesh(out, hub, car_mesh_wheel_pos(cls, w));
        }
    }
    f32 cell = cls == CAR_KART ? 0.02f : 0.03f;
    f32 dist = cls == CAR_KART ? 0.22f : cls == CAR_RALLY ? 0.45f : 0.36f;
    if (lod) cell *= 1.6f;
    bake_ao(out, cell, dist, 1.25f, true);
}

void build_wheel_baked(int cls, const CarLivery& L, bool lod, MeshData* out) {
    build_wheel(out, cls, L, lod);
    // Bake the occlusion at the real size of a front wheel.
    const CarMeshDims& d = DIMS[cls];
    Vec3 k(d.wheel_width_front, d.wheel_radius_front, d.wheel_radius_front);
    for (MeshPart& p : out->parts)
        for (MeshVertex& v : p.verts) v.pos = v.pos * k;
    bake_ao(out, 0.012f, 0.12f, 1.1f, false);
    for (MeshPart& p : out->parts)
        for (MeshVertex& v : p.verts) v.pos = Vec3(v.pos.x / k.x, v.pos.y / k.y, v.pos.z / k.z);
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// Shared parts (carparts)

namespace carparts {

u32 Painter::paint(Vec3 p, Vec3 n) const {
    u32 c = base;
    for (u32 i = 0; i < nbands; i++)
        if (p.z >= bands[i].z0 && p.z <= bands[i].z1) c = bands[i].col;
    if (stripes && n.y > 0.35f && p.z >= stripe_z0 && p.z <= stripe_z1) {
        f32 ax = fabsf(p.x);
        if (ax >= sx0 && ax <= sx1) c = accent;
    }
    if (flash && fabsf(n.y) < 0.8f && p.z >= flash_z0 && p.z <= flash_z1) {
        if (p.y >= fy0 && p.y <= fy1) c = accent;
        else if (pin > 0 && ((p.y >= fy0 - pin && p.y < fy0) || (p.y > fy1 && p.y <= fy1 + pin))) c = trim;
    }
    return c | 0xFF000000u;
}

u32 Painter::z_breaks(f32* out, u32 max) const {
    u32 n = 0;
    auto add = [&](f32 z) {
        if (n < max && fabsf(z) < 50.0f) out[n++] = z;
    };
    for (u32 i = 0; i < nbands; i++) {
        add(bands[i].z0);
        add(bands[i].z1);
    }
    if (stripes) {
        add(stripe_z0);
        add(stripe_z1);
    }
    if (flash) {
        add(flash_z0);
        add(flash_z1);
    }
    return n;
}

u32 Painter::x_features(f32* out, u32 max) const {
    if (!stripes || max < 2) return 0;
    out[0] = sx0;
    out[1] = sx1;
    return 2;
}

u32 Painter::y_features(f32* out, u32 max) const {
    if (!flash || max < 4) return 0;
    u32 n = 0;
    if (pin > 0) out[n++] = fy0 - pin;
    out[n++] = fy0;
    out[n++] = fy1;
    if (pin > 0) out[n++] = fy1 + pin;
    return n;
}

Painter make_painter(const CarCtx& c) {
    const CarLivery& L = *c.liv;
    Painter p;
    p.base = L.base | 0xFF000000u;
    p.accent = L.accent | 0xFF000000u;
    p.trim = L.trim | 0xFF000000u;
    return p;
}

void paint_surface(Surface& s, const Painter& pt) {
    u32 qc = s.quad_cols();
    for (u32 r = 0; r + 1 < s.rows; r++)
        for (u32 c = 0; c < qc; c++) {
            u32 c2 = (c + 1) % s.cols;
            u32 i[4] = {r * s.cols + c, r * s.cols + c2, (r + 1) * s.cols + c, (r + 1) * s.cols + c2};
            Vec3 p(0, 0, 0), n(0, 0, 0);
            for (u32 k : i) {
                p += s.p[k];
                n += s.n[k];
            }
            s.qcol[s.qi(r, c)] = pt.paint(p * 0.25f, normalize(n));
        }
}

static u32 featring_angles(const FeatRing& r, const Section& s, f32 z, f32* out) {
    f32 a0 = PI * 0.5f;
    f32 g = r.gap ? r.gap(z, r.gap_user) : 0.0f;
    if (g > 1e-4f) a0 = section_solve(s, 0, s.xc - g, PI * 0.5f, PI);
    f32 right[RingPlan::MAX];
    u32 n = 0;
    for (u32 i = 0; i < r.nx && n < 16; i++) right[n++] = section_solve(s, 0, s.xc - r.xs[i], PI * 0.5f, PI);
    for (u32 i = 0; i < r.ny && n < 16; i++) right[n++] = section_solve(s, 1, r.ys[i], PI * 0.5f, PI * 1.5f);
    if (r.row_ys) {
        f32 ys[8];
        u32 k = r.row_ys(s, z, r.row_user, ys, 8);
        for (u32 i = 0; i < k && n < 17; i++) right[n++] = section_solve(s, 1, ys[i], PI * 0.5f, PI * 1.5f);
    }
    right[n++] = PI;
    for (u32 i = 0; i < n; i++) right[i] = Clamp(right[i], a0, PI * 1.5f);
    for (u32 i = 1; i < n; i++)
        for (u32 j = i; j > 0 && right[j - 1] > right[j]; j--) Swap(right[j - 1], right[j]);
    u32 m = 0;
    out[m++] = a0;
    for (u32 i = 0; i < n; i++) out[m++] = right[i];
    out[m++] = PI * 1.5f;
    for (u32 i = n; i-- > 0;) out[m++] = PI * 3.0f - right[i];
    out[m++] = PI * 3.0f - a0;
    return m;
}

void featring_setup(FeatRing& r, const Section& rep, f32 z) {
    f32 a[RingPlan::MAX];
    u32 m = featring_angles(r, rep, z, a);
    for (u32 i = 0; i + 1 < m; i++) {
        f32 span = a[i + 1] - a[i];
        r.steps[i] = Max(1u, (u32)(span / PI * (f32)r.half_cols + 0.5f));
    }
    r.ready = true;
}

void featring_fn(const Section& s, f32 z, void* user, RingPlan* plan) {
    FeatRing& r = *(FeatRing*)user;
    f32 a[RingPlan::MAX];
    u32 m = featring_angles(r, s, z, a);
    if (!r.ready) featring_setup(r, s, z);
    plan->count = 0;
    for (u32 i = 0; i < m; i++) plan->add(a[i], i + 1 < m ? r.steps[i] : 0);
}

static void orient_towards(Surface& s, Vec3 dir) {
    surface_normals(s, 1);
    Vec3 sum(0, 0, 0);
    for (u32 i = 0; i < s.n.count; i++) sum += s.n[i];
    if (dot(sum, dir) < 0) surface_normals(s, -1);
}

void cap_toward(Builder& b, MeshMaterial m, const Surface& s, u32 row, Vec3 toward, u32 col) {
    Surface t;
    t.init(2, s.cols, s.wrap);
    Vec3 d = normalize(toward) * 0.01f;
    for (u32 c = 0; c < s.cols; c++) {
        t.at(0, c) = s.at(row, c) - d;
        t.at(1, c) = s.at(row, c);
    }
    b.cap(m, t, 1, col);
}

void emit_tube(Builder& b, MeshMaterial m, u32 col, const Vec3* pts, u32 n, f32 r, u32 sides, bool caps, u32 samples,
               f32 flat, Vec3 up) {
    Array<Vec3> path;
    if (samples > 1) spline(pts, n, samples, &path);
    else path.push_many(pts, n);
    Surface s;
    tube(s, path.data, path.count, nullptr, r, sides, flat, up);
    finish(s, 4.0f);
    s.fill_quads(0, col);
    emit(b, s, m);
    if (caps) {
        b.cap(m, s, 0, col);
        b.cap(m, s, s.rows - 1, col);
    }
}

void emit_surface(Builder& b, Surface& s, MeshMaterial m, u32 col, f32 uv_per_m, bool target) {
    finish(s, uv_per_m);
    s.fill_quads(0, col);
    emit(b, s, m, target);
}

void build_helmet(Builder& b, const CarCtx& c, Vec3 centre, f32 size, f32 yaw) {
    const CarLivery& L = *c.liv;
    u32 rings = c.lod ? 6 : 14, segs = c.lod ? 10 : 22;
    Vec3 rad(size * 0.86f, size, size * 1.04f);
    Surface s;
    ellipsoid(s, Vec3(0, 0, 0), rad, rings, segs);
    // Squash the lower back (the neck opening) and pull the chin forward.
    for (u32 i = 0; i < s.p.count; i++) {
        Vec3& p = s.p[i];
        if (p.y < -0.4f * size) p.y = -0.4f * size + (p.y + 0.4f * size) * 0.55f;
        if (p.z > 0 && p.y < 0) p.z *= 1.0f + 0.10f * (-p.y / size);
    }
    Mat4 m = mat4_translate(centre) * mat4_rotate_y(yaw);
    for (u32 i = 0; i < s.p.count; i++) s.p[i] = transform_point(m, s.p[i]);
    finish(s, 6.0f);
    for (u32 r = 0; r + 1 < s.rows; r++)
        for (u32 q = 0; q < s.quad_cols(); q++) {
            Vec3 pc = (s.at(r, q) + s.at(r + 1, q) + s.at(r, (q + 1) % s.cols) + s.at(r + 1, (q + 1) % s.cols)) * 0.25f;
            Vec3 lp = transform_point(mat4_rotate_y(-yaw), pc - centre);
            u32 col = L.helmet;
            if (lp.y > 0.30f * size && fabsf(lp.x) < 0.24f * size) col = L.helmet2;  // stripe over the top
            if (lp.y < -0.22f * size) col = L.helmet2;                             // lower rim
            s.qcol[s.qi(r, q)] = col | 0xFF000000u;
        }
    emit(b, s, MeshMaterial::CarBody);

    // Visor: a patch of a slightly larger shell across the front.
    u32 vr = c.lod ? 2 : 4, vc = c.lod ? 5 : 12;
    Surface v;
    v.init(vr + 1, vc + 1, false);
    for (u32 r = 0; r <= vr; r++) {
        f32 lat = lerpf(-0.10f, 0.42f, (f32)r / (f32)vr);  // sin of the latitude
        f32 cl = sqrtf(1.0f - lat * lat);
        for (u32 q = 0; q <= vc; q++) {
            f32 lon = lerpf(-1.25f, 1.25f, (f32)q / (f32)vc);
            Vec3 p(sinf(lon) * cl * rad.x * 1.035f, lat * rad.y * 1.035f, cosf(lon) * cl * rad.z * 1.035f);
            v.at(r, q) = transform_point(m, p);
        }
    }
    v.orient = 0;
    finish(v, 6.0f);
    // The patch is open, so orient it away from the helmet's centre explicitly.
    Vec3 sum(0, 0, 0);
    for (u32 i = 0; i < v.n.count; i++) sum += v.n[i];
    if (dot(sum, transform_point(m, Vec3(0, 0, 1)) - centre) < 0) surface_normals(v, v.flip ? 1 : -1);
    v.fill_quads(0, rgb(52, 60, 78));
    emit(b, v, MeshMaterial::CarChrome);
}

void build_number(Builder& b, const CarCtx& c, int number, Vec3 centre, Vec3 u, Vec3 v, Vec3 dir, f32 height,
                  bool roundel, u32 bg) {
    number = Clamp(number, 0, 99);
    bg |= 0xFF000000u;
    bool dark = luma(bg) < 0.35f;
    if (dark) bg = rgb(22, 22, 24);
    int digits = number >= 10 ? 2 : 1;
    f32 rect[4];
    proctex::decal_digit_rect(0, dark, rect);
    f32 dw = height * (rect[2] - rect[0]) / (rect[3] - rect[1]);
    f32 spacing = dw * 0.86f;
    f32 total = dw + spacing * (f32)(digits - 1);
    DecalSpec d;
    d.center = centre;
    d.axis_u = normalize(u);
    d.axis_v = normalize(v);
    d.dir = dir;
    if (roundel) {
        f32 D = sqrtf(total * total + height * height) * 1.10f;
        d.disc = true;
        d.w = d.h = D * 1.10f;
        d.nu = c.lod ? 10 : 24;
        d.nv = c.lod ? 1 : 3;
        d.offset = 0.0025f;
        decal(b, MeshMaterial::CarBody, c.liv->trim | 0xFF000000u, d);
        d.w = d.h = D;
        d.offset = 0.0040f;
        decal(b, MeshMaterial::CarBody, bg, d);
    } else {
        d.w = total + height * 0.55f;
        d.h = height * 1.40f;
        d.nu = c.lod ? 2 : 6;
        d.nv = c.lod ? 1 : 4;
        d.offset = 0.0035f;
        decal(b, MeshMaterial::CarBody, bg, d);
    }
    d.disc = false;
    d.nu = c.lod ? 1 : 3;
    d.nv = c.lod ? 1 : 4;
    d.w = dw;
    d.h = height;
    d.offset = 0.0058f;
    for (int i = 0; i < digits; i++) {
        int digit = digits == 2 ? (i == 0 ? number / 10 : number % 10) : number;
        proctex::decal_digit_rect(digit, dark, rect);
        d.uv0 = Vec2(rect[0], rect[1]);
        d.uv1 = Vec2(rect[2], rect[3]);
        f32 off = (f32)i * spacing - (total - dw) * 0.5f;
        d.center = centre + d.axis_u * off;
        decal(b, MeshMaterial::CarDecal, dark ? WHITE : bg, d);
    }
}

void build_mirror(Builder& b, const CarCtx& c, Vec3 root, Vec3 centre, Vec3 half, u32 col) {
    Vec3 stalk[3] = {root, lerp(root, centre, 0.5f) + Vec3(0, half.y * 0.6f, 0), centre - Vec3(0, half.y * 0.4f, 0)};
    emit_tube(b, MeshMaterial::CarCarbon, WHITE, stalk, 3, Max(0.008f, half.y * 0.22f), c.lod ? 4 : 8, false,
              c.lod ? 0 : 6);
    Section k[3];
    for (int i = 0; i < 3; i++) {
        k[i].xc = centre.x;
        k[i].yc = centre.y;
        k[i].ex_top = k[i].ex_bot = 3.2f;
    }
    k[0].z = centre.z + half.z;
    k[0].hw_top = k[0].hw_bot = half.x * 0.55f;
    k[0].top = k[0].bot = half.y * 0.55f;
    k[1].z = centre.z + half.z * 0.2f;
    k[1].hw_top = k[1].hw_bot = half.x;
    k[1].top = k[1].bot = half.y;
    k[2].z = centre.z - half.z;
    k[2].hw_top = k[2].hw_bot = half.x;
    k[2].top = k[2].bot = half.y;
    f32 zs[4] = {k[0].z, centre.z + half.z * 0.6f, k[1].z, k[2].z};
    Surface s;
    loft(s, k, 3, zs, c.lod ? 3 : 4, c.lod ? 8 : 16);
    finish(s, 4.0f);
    s.fill_quads(0, col | 0xFF000000u);
    emit(b, s, MeshMaterial::CarBody);
    b.cap(MeshMaterial::CarBody, s, 0, col);
    // The glass, a little inset in the back.
    Surface g;
    g.init(2, s.cols, false);
    for (u32 q = 0; q < s.cols; q++) {
        Vec3 p = s.at(s.rows - 1, q);
        Vec3 inner = Vec3(centre.x, centre.y, p.z) + (p - Vec3(centre.x, centre.y, p.z)) * 0.86f;
        g.at(0, q) = p;
        g.at(1, q) = inner + Vec3(0, 0, 0.004f);
    }
    finish(g, 4.0f);
    g.fill_quads(0, scale_rgb(col, 0.6f));
    emit(b, g, MeshMaterial::CarBody);
    b.cap(MeshMaterial::CarChrome, g, 1, rgb(200, 206, 214));
}

void build_inlet(Builder& b, const CarCtx& c, const Surface& s, u32 row, f32 depth, f32 lip, MeshMaterial lip_mat,
                 u32 lip_col) {
    UNUSED(c);
    u32 k = s.cols;
    if (!s.wrap && k > 2 && length_sq(s.at(row, 0) - s.at(row, k - 1)) < 1e-10f) k--;
    u32 other = row == 0 ? 1 : row - 1;
    Vec3 cen(0, 0, 0), oc(0, 0, 0);
    for (u32 j = 0; j < k; j++) {
        cen += s.at(row, j);
        oc += s.at(other, j);
    }
    cen = cen / (f32)k;
    oc = oc / (f32)k;
    Vec3 d = normalize(cen - oc);  // out of the part
    Surface lipS, duct, bottom;
    lipS.init(2, k + 1, false);
    duct.init(2, k + 1, false);
    bottom.init(2, k + 1, false);
    for (u32 j = 0; j <= k; j++) {
        Vec3 p0 = s.at(row, j % k);
        Vec3 p1 = cen + (p0 - cen) * (1.0f - lip) - d * (depth * 0.12f);
        Vec3 p2 = cen + (p0 - cen) * (1.0f - lip * 1.25f) - d * depth;
        lipS.at(0, j) = p0;
        lipS.at(1, j) = p1;
        duct.at(0, j) = p1;
        duct.at(1, j) = p2;
        bottom.at(0, j) = p2 - d * 0.01f;
        bottom.at(1, j) = p2;
    }
    orient_towards(lipS, d);
    surface_uv(lipS, 4.0f);
    lipS.fill_quads(0, lip_col | 0xFF000000u);
    emit(b, lipS, lip_mat);
    // The duct walls face its axis.
    surface_normals(duct, 0);
    surface_normals(duct, duct.flip ? 1 : -1);
    surface_uv(duct, 4.0f);
    duct.fill_quads(0, rgb(40, 40, 42));
    for (u32 i = 0; i < duct.ao.count; i++) duct.ao[i] = 0.45f;
    emit(b, duct, MeshMaterial::CarDark);
    b.cap(MeshMaterial::CarDark, bottom, 1, rgb(14, 14, 15));
}

}  // namespace carparts

// ---------------------------------------------------------------------------------------------
// Public API

const CarMeshDims& car_mesh_dims(int car_class) {
    if (car_class < 0 || car_class >= CAR_CLASS_COUNT) car_class = CAR_FORMULA;
    return DIMS[car_class];
}

Vec3 car_mesh_wheel_pos(int car_class, int wheel) {
    const CarMeshDims& d = car_mesh_dims(car_class);
    bool front = wheel < 2;
    bool left = (wheel & 1) == 0;
    f32 track = front ? d.track_front : d.track_rear;
    f32 r = front ? d.wheel_radius_front : d.wheel_radius_rear;
    return Vec3((left ? 0.5f : -0.5f) * track, r, (front ? 0.5f : -0.5f) * d.wheelbase);
}

CarLivery car_livery_scheme(int scheme) {
    scheme = ((scheme % CAR_LIVERY_SCHEMES) + CAR_LIVERY_SCHEMES) % CAR_LIVERY_SCHEMES;
    const Scheme& s = SCHEMES[scheme];
    CarLivery l;
    l.base = s.base;
    l.accent = s.accent;
    l.trim = s.trim;
    l.number_bg = s.number_bg;
    l.rim = s.rim;
    l.helmet = s.helmet;
    l.helmet2 = s.helmet2;
    l.suit = s.suit;
    l.pattern = s.pattern;
    l.number = SCHEME_NUMBERS[scheme];
    return l;
}

const char* car_livery_name(int scheme) {
    scheme = ((scheme % CAR_LIVERY_SCHEMES) + CAR_LIVERY_SCHEMES) % CAR_LIVERY_SCHEMES;
    return SCHEMES[scheme].name;
}

CarLivery car_livery_from_paint(u32 paint, int car_class) {
    paint |= 0xFF000000u;
    CarLivery l;
    l.base = paint;
    f32 y = luma(paint);
    bool light = y > 0.62f;
    l.accent = light ? rgb(22, 34, 80) : rgb(248, 248, 246);
    l.trim = light ? rgb(200, 30, 36) : rgb(22, 22, 24);
    l.number_bg = light ? rgb(22, 34, 80) : rgb(250, 250, 248);
    l.rim = car_class == CAR_RALLY ? rgb(228, 228, 226) : rgb(48, 50, 54);
    l.helmet = light ? rgb(22, 34, 80) : rgb(250, 206, 30);
    l.helmet2 = paint;
    l.suit = paint;
    l.pattern = car_class == CAR_KART ? LIVERY_BANDS : car_class == CAR_RALLY ? LIVERY_FLASH : LIVERY_STRIPES;
    l.number = car_class == CAR_KART ? 23 : car_class == CAR_RALLY ? 41 : 7;
    return l;
}

void car_mesh_build(int car_class, u32 paint_rgba, MeshData* body, MeshData* wheel) {
    if (car_class < 0 || car_class >= CAR_CLASS_COUNT) car_class = CAR_FORMULA;
    CarLivery l = car_livery_from_paint(paint_rgba, car_class);
    build_body(car_class, l, false, true, body);
    build_wheel_baked(car_class, l, false, wheel);
}

void car_mesh_build_set(int car_class, const CarLivery& livery, CarMeshSet* out) {
    if (car_class < 0 || car_class >= CAR_CLASS_COUNT) car_class = CAR_FORMULA;
    build_body(car_class, livery, false, false, &out->body);
    build_wheel_baked(car_class, livery, false, &out->wheel);
    for (int w = 0; w < 4; w++) build_hub(&out->hub[w], car_class, w, livery);
    build_body(car_class, livery, true, true, &out->body_lod);
    build_wheel_baked(car_class, livery, true, &out->wheel_lod);
}

CarMeshStats car_mesh_stats(const CarMeshSet& set) {
    CarMeshStats s;
    s.body = tris(set.body);
    s.wheel = tris(set.wheel);
    for (int w = 0; w < 4; w++) s.hubs += tris(set.hub[w]);
    s.body_lod = tris(set.body_lod);
    s.wheel_lod = tris(set.wheel_lod);
    return s;
}
