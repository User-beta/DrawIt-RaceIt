// Developer 3D test scene (--screen scene3d, not reachable from the menus): grass, a strip of road
// with kerbs and lines, gravel and dirt patches, a barrier, a few boxes and one car of each class on
// its wheels, seen from a slowly orbiting camera. Used to check the renderer, shadows, sky, fog,
// textures and car models in render tests.
//
// Car showcase (render tests of the car models): --scene-car formula|kart|rally [--scene-view
// front34|rear34|side|top|wheel|front|rear|cockpit|chase|far] [--scene-livery 0..7 | --scene-paint] [--scene-lod]
// (chase: a game-style camera behind the car; far: about 35 m away, to judge the look at a distance)
// shows one car standing still on the road from a fixed camera, with its steering hubs and turned
// front wheels, and logs the triangle counts of all three classes.
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "../../engine/gfx/proctex.h"
#include "../../engine/gfx/render3d.h"
#include "../../engine/base/log.h"
#include "../../engine/platform.h"
#include "../game.h"
#include "../settings.h"
#include "../vehicle/car_mesh.h"

namespace {

struct Scene {
    bool ready = false;
    render3d::Mesh ground_set;
    render3d::Mesh bodies[CAR_CLASS_COUNT];
    render3d::Mesh wheels[CAR_CLASS_COUNT];
    f32 time = 0;
    // Showcase
    int show_car = -1;      // car class, -1 = the normal test scene
    int show_view = 0;
    int show_livery = 0;    // scheme, -1 = the drive screen's paint livery
    bool show_lod = false;
    render3d::Mesh sc_body, sc_wheel, sc_hub[4];
    CarMeshStats stats[CAR_CLASS_COUNT];
};

Scene s;

// A flat rectangle at height y: u runs across z, v along x, in texture repeats of the material.
void flat(MeshData* md, MeshMaterial m, f32 x0, f32 x1, f32 z0, f32 z1, f32 y, f32 u_across = -1) {
    MeshPart* p = md->part(m);
    f32 rep = proctex::metres_per_repeat(m);
    u32 base = p->verts.count;
    const f32 xs[4] = {x0, x1, x1, x0};
    const f32 zs[4] = {z0, z0, z1, z1};
    for (int i = 0; i < 4; i++) {
        MeshVertex& v = p->verts.push();
        v.pos = Vec3(xs[i], y, zs[i]);
        v.normal = Vec3(0, 1, 0);
        v.u = u_across >= 0 ? (zs[i] == z0 ? 0.0f : u_across) : zs[i] / rep;
        v.v = xs[i] / rep;
    }
    // Counter-clockwise seen from above: (x0,z0) -> (x0,z1) -> (x1,z1).
    u32 idx[6] = {base, base + 3, base + 2, base, base + 2, base + 1};
    p->indices.push_many(idx, 6);
}

// An axis-aligned box with outward faces; texture coordinates in metres / repeat.
void box(MeshData* md, MeshMaterial m, Vec3 lo, Vec3 hi, u32 color) {
    MeshPart* p = md->part(m);
    f32 rep = 1.0f / proctex::metres_per_repeat(m);
    Vec3 c[8] = {Vec3(lo.x, lo.y, lo.z), Vec3(hi.x, lo.y, lo.z), Vec3(hi.x, lo.y, hi.z), Vec3(lo.x, lo.y, hi.z),
                 Vec3(lo.x, hi.y, lo.z), Vec3(hi.x, hi.y, lo.z), Vec3(hi.x, hi.y, hi.z), Vec3(lo.x, hi.y, hi.z)};
    // Each face lists its corners counter-clockwise seen from outside.
    const int faces[6][4] = {{4, 7, 6, 5}, {0, 1, 2, 3}, {3, 2, 6, 7}, {1, 0, 4, 5}, {2, 1, 5, 6}, {0, 3, 7, 4}};
    const Vec3 normals[6] = {Vec3(0, 1, 0), Vec3(0, -1, 0), Vec3(0, 0, 1), Vec3(0, 0, -1), Vec3(1, 0, 0), Vec3(-1, 0, 0)};
    for (int f = 0; f < 6; f++) {
        u32 base = p->verts.count;
        for (int k = 0; k < 4; k++) {
            Vec3 q = c[faces[f][k]];
            MeshVertex& v = p->verts.push();
            v.pos = q;
            v.normal = normals[f];
            Vec3 n = normals[f];
            if (n.y != 0) {
                v.u = q.x * rep;
                v.v = q.z * rep;
            } else if (n.z != 0) {
                v.u = q.y * rep;
                v.v = q.x * rep;
            } else {
                v.u = q.y * rep;
                v.v = q.z * rep;
            }
            if (m == MeshMaterial::Barrier) v.u = (q.y - lo.y) / Max(hi.y - lo.y, 0.01f);  // u up the barrier
            v.color = color;
        }
        u32 idx[6] = {base, base + 1, base + 2, base, base + 2, base + 3};
        p->indices.push_many(idx, 6);
    }
}

void build_scene() {
    MeshData md;
    // Road along X with kerbs, edge lines and run-off
    flat(&md, MeshMaterial::Asphalt, -60, 60, -4.5f, 4.5f, 0.02f);
    flat(&md, MeshMaterial::Line, -60, 60, 3.95f, 4.15f, 0.025f, 1.0f);
    flat(&md, MeshMaterial::Line, -60, 60, -4.15f, -3.95f, 0.025f, 1.0f);
    flat(&md, MeshMaterial::Kerb, -60, 60, 4.5f, 5.5f, 0.03f, 1.0f);
    flat(&md, MeshMaterial::Kerb, -60, 60, -5.5f, -4.5f, 0.03f, 1.0f);
    flat(&md, MeshMaterial::Gravel, -26, -6, 5.5f, 14.0f, 0.012f);
    flat(&md, MeshMaterial::Dirt, 8, 26, 5.5f, 12.0f, 0.012f);
    // Barrier behind the road, boxes and a tall post for long shadows
    box(&md, MeshMaterial::Barrier, Vec3(-40, 0, -10.4f), Vec3(40, 1.0f, -10.0f), 0xFFFFFFFFu);
    box(&md, MeshMaterial::Plain, Vec3(-12.0f, 0, 7.0f), Vec3(-10.8f, 1.2f, 8.2f), 0xFF3C8CE6u);
    box(&md, MeshMaterial::Plain, Vec3(-9.0f, 0, 9.0f), Vec3(-8.2f, 0.8f, 9.8f), 0xFFE6DCD2u);
    box(&md, MeshMaterial::Plain, Vec3(10.5f, 0, 7.5f), Vec3(12.5f, 1.5f, 8.5f), 0xFF46B4F0u);
    box(&md, MeshMaterial::Plain, Vec3(-1.2f, 0, -7.6f), Vec3(-0.8f, 5.0f, -7.2f), 0xFFD2D2D2u);
    box(&md, MeshMaterial::CarDark, Vec3(-16.0f, 0, -8.0f), Vec3(-14.0f, 0.6f, -7.0f), 0xFFFFFFFFu);
    s.ground_set = render3d::mesh_create(md);

    const u32 paints[CAR_CLASS_COUNT] = {0xFFC8501Eu, 0xFF1478F0u, 0xFF5AA028u};
    for (int c = 0; c < CAR_CLASS_COUNT; c++) {
        MeshData body, wheel;
        car_mesh_build(c, paints[c], &body, &wheel);
        s.bodies[c] = render3d::mesh_create(body);
        s.wheels[c] = render3d::mesh_create(wheel);
    }
}

const char* VIEWS[] = {"front34", "rear34", "side", "top", "wheel", "front", "rear", "cockpit", "chase", "far"};

void build_showcase() {
    for (int c = 0; c < CAR_CLASS_COUNT; c++) {
        CarMeshSet set;
        car_mesh_build_set(c, car_livery_scheme(c), &set);
        s.stats[c] = car_mesh_stats(set);
        const CarMeshStats& st = s.stats[c];
        LOG_INFO("car %d triangles: body %u, wheel %u x4, hubs %u -> full %u; lod body %u, wheel %u x4 -> %u", c,
                 st.body, st.wheel, st.hubs, st.full(), st.body_lod, st.wheel_lod, st.lod());
        printf("car %d triangles: full %u (body %u, wheel %u x4, hubs %u), lod %u\n", c, st.full(), st.body, st.wheel,
               st.hubs, st.lod());
    }
    int c = s.show_car;
    CarMeshSet set;
    static const u32 PAINT[CAR_CLASS_COUNT] = {0xFF1E50C8u, 0xFFF07814u, 0xFF28A05Au};
    CarLivery liv = s.show_livery < 0 ? car_livery_from_paint(PAINT[c], c) : car_livery_scheme(s.show_livery);
    car_mesh_build_set(c, liv, &set);
    s.sc_body = render3d::mesh_create(s.show_lod ? set.body_lod : set.body);
    s.sc_wheel = render3d::mesh_create(s.show_lod ? set.wheel_lod : set.wheel);
    if (!s.show_lod)
        for (int w = 0; w < 4; w++) s.sc_hub[w] = render3d::mesh_create(set.hub[w]);
}

void draw_showcase(f32 steer) {
    int c = s.show_car;
    Mat4 m = Mat4::identity();
    render3d::draw_mesh(s.sc_body, m);
    const CarMeshDims& d = car_mesh_dims(c);
    for (int w = 0; w < 4; w++) {
        bool front = w < 2;
        f32 r = front ? d.wheel_radius_front : d.wheel_radius_rear;
        f32 width = front ? d.wheel_width_front : d.wheel_width_rear;
        Mat4 hm = m * mat4_translate(car_mesh_wheel_pos(c, w)) * mat4_rotate_y(front ? -steer : 0.0f);
        if (!s.show_lod) render3d::draw_mesh(s.sc_hub[w], hm);
        render3d::draw_mesh(s.sc_wheel, hm * mat4_rotate_x(0.4f) * mat4_scale(Vec3(width, r, r)));
    }
}

void draw_car(int c, Vec3 pos, f32 heading, f32 steer, f32 spin, u32 tint = 0xFFFFFFFFu) {
    Mat4 m = mat4_translate(pos) * mat4_rotate_y(heading);
    render3d::draw_mesh(s.bodies[c], m, tint);
    const CarMeshDims& d = car_mesh_dims(c);
    for (int w = 0; w < 4; w++) {
        bool front = w < 2;
        f32 r = front ? d.wheel_radius_front : d.wheel_radius_rear;
        f32 width = front ? d.wheel_width_front : d.wheel_width_rear;
        Mat4 wm = m * mat4_translate(car_mesh_wheel_pos(c, w)) * mat4_rotate_y(front ? steer : 0.0f) *
                  mat4_rotate_x(spin) * mat4_scale(Vec3(width, r, r));
        render3d::draw_mesh(s.wheels[c], wm, tint);
    }
}

}  // namespace

void screen_scene3d(Rect area) {
    if (ui::back_pressed()) {
        go_back();
        return;
    }
    render3d::Quality q = (render3d::Quality)Clamp(settings().graphics, 0, 2);
    render3d::init(q);
    render3d::set_quality(q);
    if (!s.ready) {
        build_scene();
        if (s.show_car >= 0) build_showcase();
        s.ready = true;
    }
    s.time += ui::dt();
    if (s.show_car >= 0) {
        // Fixed cameras around the car (car faces +Z, length from the dims).
        const CarMeshDims& d = car_mesh_dims(s.show_car);
        f32 L = d.length;
        Vec3 target(0, d.height * 0.45f, 0);
        Vec3 eye;
        f32 fov = 34.0f;
        switch (s.show_view) {
            case 0: eye = Vec3(L * 0.95f, L * 0.42f, L * 1.05f); break;
            case 1: eye = Vec3(-L * 0.95f, L * 0.45f, -L * 1.0f); break;
            case 2: eye = Vec3(L * 1.75f, d.height * 0.6f, 0); fov = 32.0f; break;
            case 3: eye = Vec3(0.01f, L * 2.1f, -0.2f); target = Vec3(0, 0, 0); break;
            case 4: {
                Vec3 wp = car_mesh_wheel_pos(s.show_car, 0);
                target = wp + Vec3(0, 0, 0);
                eye = wp + Vec3(d.wheel_radius_front * 3.2f, d.wheel_radius_front * 0.9f, d.wheel_radius_front * 2.2f);
                fov = 40.0f;
                break;
            }
            case 5: eye = Vec3(0.3f, L * 0.3f, L * 1.6f); break;
            case 6: eye = Vec3(-0.3f, L * 0.35f, -L * 1.6f); break;
            case 7: eye = Vec3(L * 0.25f, d.height * 2.6f, -L * 0.15f); target = Vec3(0, d.height * 0.6f, L * 0.08f); fov = 50.0f; break;
            case 8: eye = Vec3(0.0f, 1.2f + d.height, -(L * 0.5f + 4.5f)); target = Vec3(0, d.height * 0.5f, L * 0.9f); fov = 55.0f; break;
            default: eye = Vec3(16.0f, 5.0f, 31.0f); target = Vec3(0, d.height * 0.4f, 0); fov = 50.0f; break;
        }
        render3d::Camera cam;
        cam.position = eye;
        cam.forward = target - eye;
        cam.fov_y = fov * DEG_TO_RAD;
        render3d::Environment env;
        render3d::begin_frame(cam, env, area);
        render3d::draw_mesh(s.ground_set, mat4_translate(Vec3(0, -0.02f, -2.0f)));
        draw_showcase(0.28f);
        render3d::end_frame();
        const ui::Theme& t = ui::theme();
        const CarMeshStats& st = s.stats[s.show_car];
        char buf[160];
        snprintf(buf, sizeof(buf), "%s  -  %s  -  %u triangles (%s)", car_livery_name(s.show_livery < 0 ? 0 : s.show_livery),
                 VIEWS[s.show_view], s.show_lod ? st.lod() : st.full(), s.show_lod ? "LOD" : "full");
        f32 w = ui::text_width(font::UI, ui::SIZE_SMALL, buf) + ui::pt(24);
        Rect r(area.x + ui::pt(12), area.y + ui::pt(12), w, ui::pt(28));
        ui::canvas()->round_rect(r, r.h * 0.5f, color_alpha(t.panel, 0.85f));
        ui::text(r, buf, font::UI, ui::SIZE_SMALL, t.ink, ui::Align::Center);
        return;
    }

    render3d::Camera cam;
    // Orbits the cars, coming closer and going higher now and then.
    f32 a = 0.6f + s.time * 0.10f;
    f32 dist = 10.0f + 3.0f * sinf(s.time * 0.23f);
    f32 h = 2.4f + 1.2f * sinf(s.time * 0.17f + 1.0f);
    Vec3 target(0, 0.5f, 0.5f);
    cam.position = target + Vec3(sinf(a) * dist, h, cosf(a) * dist);
    cam.forward = target - cam.position;
    cam.fov_y = 55.0f * DEG_TO_RAD;
    render3d::Environment env;
    render3d::begin_frame(cam, env, area);
    render3d::draw_mesh(s.ground_set, Mat4::identity());
    draw_car(CAR_FORMULA, Vec3(-4.6f, 0, 0.6f), 0.35f, 0.20f, s.time * 2.0f);
    draw_car(CAR_KART, Vec3(0.2f, 0, 1.2f), -0.25f, -0.25f, s.time * 3.0f);
    draw_car(CAR_RALLY, Vec3(4.4f, 0, -0.2f), 0.15f, 0.10f, s.time * 2.0f);
    draw_car(CAR_FORMULA, Vec3(-1.0f, 0, -3.0f), 0.0f, 0.0f, 0.0f, 0x78FFFFFFu);  // a see-through ghost
    render3d::end_frame();

    // 2D on top: proves the interface still draws over the 3D view.
    const ui::Theme& t = ui::theme();
    char buf[128];
    snprintf(buf, sizeof(buf), "3D test scene  -  MSAA %dx, quality %d", render3d::msaa_samples(), (int)q);
    f32 w = ui::text_width(font::UI, ui::SIZE_SMALL, buf) + ui::pt(24);
    Rect r(area.x + ui::pt(12), area.y + ui::pt(12), w, ui::pt(28));
    ui::canvas()->round_rect(r, r.h * 0.5f, color_alpha(t.panel, 0.85f));
    ui::text(r, buf, font::UI, ui::SIZE_SMALL, t.ink, ui::Align::Center);
}

void scene3d_apply_args(const AppArgs& args) {
    if (!args.has("--scene-car")) return;
    StrBuf car(args.value("--scene-car"));
    const char* names[CAR_CLASS_COUNT] = {"formula", "kart", "rally"};
    s.show_car = 0;
    for (int c = 0; c < CAR_CLASS_COUNT; c++)
        if (strcmp(car.c_str(), names[c]) == 0) s.show_car = c;
    if (args.has("--scene-view")) {
        StrBuf v(args.value("--scene-view"));
        for (int i = 0; i < (int)(sizeof(VIEWS) / sizeof(VIEWS[0])); i++)
            if (strcmp(v.c_str(), VIEWS[i]) == 0) s.show_view = i;
    }
    if (args.has("--scene-livery")) s.show_livery = atoi(StrBuf(args.value("--scene-livery")).c_str());
    if (args.has("--scene-paint")) s.show_livery = -1;
    s.show_lod = args.has("--scene-lod");
}
