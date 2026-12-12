#include "car_geom.h"

namespace cargeom {

// ---------------------------------------------------------------------------------------------
// Colours

u32 scale_rgb(u32 c, f32 k) {
    auto ch = [&](u32 v) { return (u32)Clamp((f32)v * k + 0.5f, 0.0f, 255.0f); };
    return ch(c & 0xFF) | (ch((c >> 8) & 0xFF) << 8) | (ch((c >> 16) & 0xFF) << 16) | (c & 0xFF000000u);
}

u32 mix_rgb(u32 a, u32 b, f32 t) {
    auto ch = [&](int s) {
        f32 x = (f32)((a >> s) & 0xFF), y = (f32)((b >> s) & 0xFF);
        return (u32)Clamp(x + (y - x) * t + 0.5f, 0.0f, 255.0f) << s;
    };
    return ch(0) | ch(8) | ch(16) | 0xFF000000u;
}

f32 luma(u32 c) {
    return (0.299f * (f32)(c & 0xFF) + 0.587f * (f32)((c >> 8) & 0xFF) + 0.114f * (f32)((c >> 16) & 0xFF)) / 255.0f;
}

// ---------------------------------------------------------------------------------------------
// Curves

f32 curve(const Key* k, u32 n, f32 t) {
    if (n == 0) return 0;
    if (n == 1 || t <= k[0].t) return k[0].v;
    if (t >= k[n - 1].t) return k[n - 1].v;
    u32 i = 0;
    while (i + 2 < n && t >= k[i + 1].t) i++;
    auto secant = [&](u32 j) {
        f32 h = k[j + 1].t - k[j].t;
        return h > 1e-9f ? (k[j + 1].v - k[j].v) / h : 0.0f;
    };
    // Fritsch-Carlson tangents: no overshoot between keys.
    auto tangent = [&](u32 j) {
        if (j == 0) return secant(0);
        if (j == n - 1) return secant(n - 2);
        f32 d0 = secant(j - 1), d1 = secant(j);
        if (d0 * d1 <= 0.0f) return 0.0f;
        f32 h0 = k[j].t - k[j - 1].t, h1 = k[j + 1].t - k[j].t;
        f32 w0 = 2.0f * h1 + h0, w1 = h1 + 2.0f * h0;
        return (w0 + w1) / (w0 / d0 + w1 / d1);
    };
    f32 h = k[i + 1].t - k[i].t;
    if (h < 1e-9f) return k[i + 1].v;
    f32 s = (t - k[i].t) / h;
    f32 m0 = tangent(i) * h, m1 = tangent(i + 1) * h;
    f32 s2 = s * s, s3 = s2 * s;
    return (2 * s3 - 3 * s2 + 1) * k[i].v + (s3 - 2 * s2 + s) * m0 + (-2 * s3 + 3 * s2) * k[i + 1].v + (s3 - s2) * m1;
}

static Vec3 catmull(Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, f32 t) {
    f32 t2 = t * t, t3 = t2 * t;
    return (p1 * 2.0f + (p2 - p0) * t + (p0 * 2.0f - p1 * 5.0f + p2 * 4.0f - p3) * t2 + (p1 * 3.0f - p0 - p2 * 3.0f + p3) * t3) *
           0.5f;
}

void spline(const Vec3* pts, u32 n, u32 samples, Array<Vec3>* out) {
    out->clear();
    if (n == 0) return;
    if (n == 1 || samples < 2) {
        out->push(pts[0]);
        return;
    }
    Array<Vec3> dense;
    const u32 sub = 24;
    for (u32 i = 0; i + 1 < n; i++) {
        Vec3 p0 = pts[i == 0 ? 0 : i - 1], p1 = pts[i], p2 = pts[i + 1], p3 = pts[i + 2 < n ? i + 2 : n - 1];
        if (i == 0) p0 = p1 * 2.0f - p2;
        if (i + 2 >= n) p3 = p2 * 2.0f - p1;
        for (u32 k = 0; k < sub; k++) dense.push(catmull(p0, p1, p2, p3, (f32)k / (f32)sub));
    }
    dense.push(pts[n - 1]);
    Array<f32> len;
    len.push(0);
    for (u32 i = 1; i < dense.count; i++) len.push(len[i - 1] + distance(dense[i], dense[i - 1]));
    f32 total = len[dense.count - 1];
    u32 j = 0;
    for (u32 s = 0; s < samples; s++) {
        f32 want = total * (f32)s / (f32)(samples - 1);
        while (j + 2 < dense.count && len[j + 1] < want) j++;
        f32 seg = len[j + 1] - len[j];
        f32 t = seg > 1e-9f ? Clamp((want - len[j]) / seg, 0.0f, 1.0f) : 0.0f;
        out->push(lerp(dense[j], dense[j + 1], t));
    }
}

// ---------------------------------------------------------------------------------------------
// Surfaces

void Surface::init(u32 r, u32 c, bool wrap_cols) {
    rows = r;
    cols = c;
    wrap = wrap_cols;
    p.resize(r * c);
    n.resize(r * c);
    uv.resize(r * c);
    ao.resize(r * c);
    for (u32 i = 0; i < r * c; i++) ao[i] = 1.0f;
    seam_u.resize(r);
    u32 q = r > 1 ? (r - 1) * quad_cols() : 0;
    qpart.resize(q);
    qcol.resize(q);
    keep.resize(q);
    fill_quads(0, 0xFFFFFFFFu);
    for (u32 i = 0; i < q; i++) keep[i] = 1;
}

void Surface::fill_quads(u8 part, u32 color) {
    for (u32 i = 0; i < qpart.count; i++) {
        qpart[i] = part;
        qcol[i] = color;
    }
}

void surface_normals(Surface& s, int orient) {
    u32 qc = s.quad_cols();
    for (u32 i = 0; i < s.n.count; i++) s.n[i] = Vec3(0, 0, 0);
    f32 outward = 0;
    for (u32 r = 0; r + 1 < s.rows; r++) {
        Vec3 rc(0, 0, 0);
        for (u32 c = 0; c < s.cols; c++) rc += s.at(r, c) + s.at(r + 1, c);
        rc = rc / (f32)(2 * s.cols);
        for (u32 c = 0; c < qc; c++) {
            u32 c2 = (c + 1) % s.cols;
            Vec3 p00 = s.at(r, c), p01 = s.at(r, c2), p10 = s.at(r + 1, c), p11 = s.at(r + 1, c2);
            Vec3 fn = cross(p11 - p00, p10 - p01);
            s.n[r * s.cols + c] += fn;
            s.n[r * s.cols + c2] += fn;
            s.n[(r + 1) * s.cols + c] += fn;
            s.n[(r + 1) * s.cols + c2] += fn;
            outward += dot(fn, (p00 + p01 + p10 + p11) * 0.25f - rc);
        }
    }
    bool flip = orient < 0 || (orient == 0 && outward < 0);
    s.flip = flip;
    // Weld coincident seams and collapsed rows (poles, tips).
    for (u32 r = 0; r < s.rows; r++) {
        Vec3* rowp = &s.p[r * s.cols];
        Vec3* rown = &s.n[r * s.cols];
        bool collapsed = true;
        for (u32 c = 1; c < s.cols && collapsed; c++) collapsed = length_sq(rowp[c] - rowp[0]) < 1e-10f;
        if (collapsed && s.cols > 1) {
            Vec3 sum(0, 0, 0);
            for (u32 c = 0; c < s.cols; c++) sum += rown[c];
            for (u32 c = 0; c < s.cols; c++) rown[c] = sum;
        } else if (!s.wrap && s.cols > 2 && length_sq(rowp[0] - rowp[s.cols - 1]) < 1e-10f) {
            Vec3 sum = rown[0] + rown[s.cols - 1];
            rown[0] = rown[s.cols - 1] = sum;
        }
    }
    for (u32 i = 0; i < s.n.count; i++) {
        Vec3 v = s.n[i];
        f32 l = length(v);
        v = l > 1e-12f ? v / l : Vec3(0, 1, 0);
        s.n[i] = flip ? -v : v;
    }
}

void surface_uv(Surface& s, f32 k) {
    for (u32 r = 0; r < s.rows; r++) {
        f32 u = 0;
        for (u32 c = 0; c < s.cols; c++) {
            if (c > 0) u += distance(s.at(r, c), s.at(r, c - 1));
            s.uv[r * s.cols + c].x = u * k;
        }
        s.seam_u[r] = (u + distance(s.at(r, s.cols - 1), s.at(r, 0))) * k;
    }
    for (u32 c = 0; c < s.cols; c++) {
        f32 v = 0;
        for (u32 r = 0; r < s.rows; r++) {
            if (r > 0) v += distance(s.at(r, c), s.at(r - 1, c));
            s.uv[r * s.cols + c].y = v * k;
        }
    }
}

void finish(Surface& s, f32 k) {
    surface_normals(s, s.orient);
    surface_uv(s, k);
}

void surface_offset(Surface& s, f32 d) {
    for (u32 i = 0; i < s.p.count; i++) s.p[i] += s.n[i] * d;
}

u32 Builder::tri_count() const {
    u32 t = 0;
    for (const MeshPart& p : md->parts) t += p.indices.count / 3;
    return t;
}

u32 Builder::vert(MeshPart* p, Vec3 pos, Vec3 n, Vec2 uv, u32 col, f32 ao) {
    MeshVertex& v = p->verts.push();
    v.pos = pos;
    v.normal = n;
    v.u = uv.x;
    v.v = uv.y;
    u32 a = (u32)Clamp(ao * 255.0f + 0.5f, 0.0f, 255.0f);
    v.color = (col & 0x00FFFFFFu) | (a << 24);
    return p->verts.count - 1;
}

void Builder::tri(MeshMaterial m, Vec3 a, Vec3 b, Vec3 c, Vec3 inside, u32 col) {
    Vec3 n = cross(b - a, c - a);
    f32 l = length(n);
    if (l < 1e-12f) return;
    n = n / l;
    if (dot(n, (a + b + c) * (1.0f / 3.0f) - inside) < 0.0f) {
        Swap(b, c);
        n = -n;
    }
    MeshPart* p = part(m);
    Vec3 q[3] = {a, b, c};
    f32 ax = fabsf(n.x), ay = fabsf(n.y), az = fabsf(n.z);
    u32 idx[3];
    for (int i = 0; i < 3; i++) {
        Vec2 uv = ax >= ay && ax >= az ? Vec2(q[i].z, q[i].y) : ay >= az ? Vec2(q[i].x, q[i].z) : Vec2(q[i].x, q[i].y);
        idx[i] = vert(p, q[i], n, uv * 2.0f, col);
    }
    p->indices.push_many(idx, 3);
}

void Builder::quad(MeshMaterial m, Vec3 a, Vec3 b, Vec3 c, Vec3 d, Vec3 inside, u32 col) {
    tri(m, a, b, c, inside, col);
    tri(m, a, c, d, inside, col);
}

void Builder::cap(MeshMaterial m, const Surface& s, u32 row, u32 col, f32 uv_scale, bool target) {
    u32 k = s.cols;
    if (!s.wrap && k > 2 && length_sq(s.at(row, 0) - s.at(row, k - 1)) < 1e-10f) k--;
    if (k < 3) return;
    Vec3 c(0, 0, 0), nrm(0, 0, 0);
    for (u32 j = 0; j < k; j++) {
        Vec3 a = s.at(row, j), b = s.at(row, (j + 1) % k);
        c += a;
        nrm += cross(a, b);  // Newell
    }
    c = c / (f32)k;
    f32 l = length(nrm);
    if (l < 1e-12f) return;
    nrm = nrm / l;
    u32 other = row == 0 ? Min(1u, s.rows - 1) : row - 1;
    Vec3 oc(0, 0, 0);
    for (u32 j = 0; j < k; j++) oc += s.at(other, j);
    oc = oc / (f32)k;
    bool reverse = dot(nrm, c - oc) < 0;
    if (reverse) nrm = -nrm;
    Vec3 t1 = normalize(cross(fabsf(nrm.y) < 0.9f ? Vec3(0, 1, 0) : Vec3(1, 0, 0), nrm));
    Vec3 t2 = cross(nrm, t1);
    MeshPart* p = part(m);
    auto uvof = [&](Vec3 q) { return Vec2(dot(q, t1), dot(q, t2)) * uv_scale; };
    u32 ci = vert(p, c, nrm, uvof(c), col);
    u32 first = p->verts.count;
    for (u32 j = 0; j < k; j++) vert(p, s.at(row, j), nrm, uvof(s.at(row, j)), col);
    for (u32 j = 0; j < k; j++) {
        u32 a = first + j, b = first + (j + 1) % k;
        Vec3 pa = p->verts[a].pos, pb = p->verts[b].pos;
        bool ccw = dot(cross(pa - c, pb - c), nrm) > 0;
        u32 idx[3] = {ci, ccw ? a : b, ccw ? b : a};
        if (length_sq(cross(pa - c, pb - c)) < 1e-14f) continue;
        p->indices.push_many(idx, 3);
        if (target) {
            TargetTri& t = targets.push();
            for (int i = 0; i < 3; i++) {
                t.p[i] = p->verts[idx[i]].pos;
                t.n[i] = nrm;
            }
        }
    }
}

void emit(Builder& b, const Surface& s, const PartSpec* parts, u32 part_count) {
    if (s.rows < 2 || s.cols < 2) return;
    MeshPart* mp[16];
    part_count = Min(part_count, 16u);
    for (u32 i = 0; i < part_count; i++) mp[i] = b.md->part(parts[i].material);
    struct Slot {
        u32 key = 0xFFFFFFFFu, col = 0, idx = 0;
    };
    Array<Slot> cache;
    cache.resize(s.p.count * 2);
    u32 qc = s.quad_cols();
    for (u32 r = 0; r + 1 < s.rows; r++) {
        for (u32 c = 0; c < qc; c++) {
            u32 q = s.qi(r, c);
            if (!s.keep[q]) continue;
            u32 pi = Min((u32)s.qpart[q], part_count - 1);
            MeshPart* p = mp[pi];
            u32 col = s.qcol[q];
            u32 c2 = (c + 1) % s.cols;
            bool seam = s.wrap && c2 == 0;
            u32 pts[4] = {r * s.cols + c, r * s.cols + c2, (r + 1) * s.cols + c2, (r + 1) * s.cols + c};
            bool seam_corner[4] = {false, seam, seam, false};
            u32 vi[4];
            for (int k = 0; k < 4; k++) {
                u32 key = pi * 2 + (seam_corner[k] ? 1 : 0);
                Slot* sl = &cache[pts[k] * 2];
                u32 found = 0xFFFFFFFFu;
                for (int z = 0; z < 2; z++)
                    if (sl[z].key == key && sl[z].col == col) found = sl[z].idx;
                if (found == 0xFFFFFFFFu) {
                    Vec2 uv = s.uv[pts[k]];
                    if (seam_corner[k]) uv.x = s.seam_u[pts[k] / s.cols];
                    found = b.vert(p, s.p[pts[k]], s.n[pts[k]], uv, col, s.ao[pts[k]]);
                    for (int z = 0; z < 2; z++)
                        if (sl[z].key == 0xFFFFFFFFu) {
                            sl[z].key = key;
                            sl[z].col = col;
                            sl[z].idx = found;
                            break;
                        }
                }
                vi[k] = found;
            }
            const int tris[2][3] = {{0, 1, 2}, {0, 2, 3}};
            for (const auto& t : tris) {
                u32 a = vi[t[0]], bb = vi[t[1]], cc = vi[t[2]];
                if (s.flip) Swap(bb, cc);
                Vec3 pa = p->verts[a].pos, pb = p->verts[bb].pos, pc = p->verts[cc].pos;
                if (length_sq(cross(pb - pa, pc - pa)) < 1e-16f) continue;
                u32 idx[3] = {a, bb, cc};
                p->indices.push_many(idx, 3);
                if (parts[pi].decal_target) {
                    TargetTri& tt = b.targets.push();
                    for (int i = 0; i < 3; i++) {
                        tt.p[i] = p->verts[idx[i]].pos;
                        tt.n[i] = p->verts[idx[i]].normal;
                    }
                }
            }
        }
    }
}

// ---------------------------------------------------------------------------------------------
// Sections and lofts

static f32 spow(f32 x, f32 e) { return x < 0 ? -powf(-x, e) : powf(x, e); }

Vec3 section_point(const Section& s, f32 a) {
    f32 c = cosf(a), sn = sinf(a);
    f32 blend = smoothstep(-1.0f, 1.0f, sn);
    f32 hw = lerpf(s.hw_bot, s.hw_top, blend);
    bool up = sn >= 0;
    f32 ex = up ? s.ex_top : s.ex_bot;
    f32 e = 2.0f / Max(ex, 0.5f);
    f32 x = s.xc + hw * spow(c, e);
    f32 y = s.yc + (up ? s.top : s.bot) * spow(sn, e);
    return Vec3(x, y, s.z);
}

Section section_at(const Section* keys, u32 n, f32 z) {
    Section out;
    if (n == 0) return out;
    bool desc = n > 1 && keys[0].z > keys[n - 1].z;
    Key k[32];
    n = Min(n, 32u);
    auto field = [&](f32 Section::*f) {
        for (u32 i = 0; i < n; i++) {
            const Section& s = keys[desc ? n - 1 - i : i];
            k[i] = Key{s.z, s.*f};
        }
        return curve(k, n, z);
    };
    out.z = z;
    out.xc = field(&Section::xc);
    out.yc = field(&Section::yc);
    out.hw_top = Max(field(&Section::hw_top), 0.0f);
    out.hw_bot = Max(field(&Section::hw_bot), 0.0f);
    out.top = Max(field(&Section::top), 0.0f);
    out.bot = Max(field(&Section::bot), 0.0f);
    out.ex_top = field(&Section::ex_top);
    out.ex_bot = field(&Section::ex_bot);
    return out;
}

f32 section_solve(const Section& s, int axis, f32 value, f32 a0, f32 a1) {
    auto coord = [&](f32 a) {
        Vec3 p = section_point(s, a);
        return axis == 0 ? p.x : p.y;
    };
    f32 f0 = coord(a0) - value, f1 = coord(a1) - value;
    if (f0 * f1 > 0) return fabsf(f0) < fabsf(f1) ? a0 : a1;
    for (int i = 0; i < 40; i++) {
        f32 m = (a0 + a1) * 0.5f;
        f32 fm = coord(m) - value;
        if (f0 * fm <= 0) {
            a1 = m;
        } else {
            a0 = m;
            f0 = fm;
        }
    }
    return (a0 + a1) * 0.5f;
}

u32 RingPlan::columns() const {
    u32 c = 1;
    for (u32 i = 0; i + 1 < count; i++) c += steps[i];
    return c;
}

void loft(Surface& out, const Section* keys, u32 nkeys, const f32* zs, u32 nrows, u32 cols, RingFn ring, void* user) {
    u32 ncols = cols;
    RingPlan plan;
    if (ring) {
        Section s0 = section_at(keys, nkeys, zs[0]);
        ring(s0, zs[0], user, &plan);
        ncols = plan.columns();
    }
    out.init(nrows, ncols, ring == nullptr);
    out.orient = 0;
    for (u32 r = 0; r < nrows; r++) {
        Section s = section_at(keys, nkeys, zs[r]);
        if (!ring) {
            for (u32 c = 0; c < ncols; c++) out.at(r, c) = section_point(s, TAU * (f32)c / (f32)ncols);
            continue;
        }
        plan.count = 0;
        ring(s, zs[r], user, &plan);
        u32 c = 0;
        for (u32 i = 0; i + 1 < plan.count; i++) {
            for (u32 k = 0; k < plan.steps[i]; k++) {
                f32 a = lerpf(plan.angle[i], plan.angle[i + 1], (f32)k / (f32)plan.steps[i]);
                if (c < ncols) out.at(r, c++) = section_point(s, a);
            }
        }
        if (c < ncols && plan.count) out.at(r, c++) = section_point(s, plan.angle[plan.count - 1]);
        while (c < ncols) {
            out.at(r, c) = out.at(r, c - 1);
            c++;
        }
    }
}

void rows_between(Array<f32>* out, f32 z0, f32 z1, u32 n, const f32* extra, u32 nextra) {
    out->clear();
    n = Max(n, 2u);
    for (u32 i = 0; i < n; i++) out->push(lerpf(z0, z1, (f32)i / (f32)(n - 1)));
    const f32 eps = 0.004f;
    f32 lo = Min(z0, z1), hi = Max(z0, z1);
    auto is_extra = [&](f32 v) {
        for (u32 k = 0; k < nextra; k++)
            if (extra[k] == v) return true;
        return false;
    };
    for (u32 i = 0; i < nextra; i++)
        if (extra[i] > lo + eps && extra[i] < hi - eps) out->push(extra[i]);
    // Insertion sort in the direction z0 -> z1, then drop near duplicates (exact extras win).
    f32 dir = z1 >= z0 ? 1.0f : -1.0f;
    for (u32 i = 1; i < out->count; i++) {
        f32 v = (*out)[i];
        u32 j = i;
        while (j > 0 && ((*out)[j - 1] - v) * dir > 0) {
            (*out)[j] = (*out)[j - 1];
            j--;
        }
        (*out)[j] = v;
    }
    Array<f32> tmp;
    for (u32 i = 0; i < out->count; i++) {
        f32 v = (*out)[i];
        if (tmp.count && fabsf(tmp.last() - v) < eps) {
            if (is_extra(v) && tmp.count > 1) tmp.last() = v;
            else if (i == out->count - 1) tmp.last() = v;
            continue;
        }
        tmp.push(v);
    }
    *out = static_cast<Array<f32>&&>(tmp);
}

void lathe(Surface& out, const Vec2* profile, u32 n, Vec3 origin, Vec3 axis, Vec3 ref, u32 segs) {
    axis = normalize(axis);
    ref = normalize(ref - axis * dot(ref, axis));
    Vec3 third = cross(axis, ref);
    out.init(n, segs + 1, false);
    out.orient = 1;
    for (u32 r = 0; r < n; r++) {
        for (u32 c = 0; c <= segs; c++) {
            f32 a = TAU * (f32)c / (f32)segs;
            Vec3 radial = ref * cosf(a) + third * sinf(a);
            out.at(r, c) = origin + axis * profile[r].y + radial * profile[r].x;
        }
    }
}

void sweep(Surface& out, const Vec3* path, u32 n, const Vec2* radii, u32 sides, f32 ex, Vec3 up) {
    out.init(n, sides + 1, false);
    out.orient = 0;
    Vec3 prev_side;
    f32 e = 2.0f / Max(ex, 0.5f);
    for (u32 i = 0; i < n; i++) {
        Vec3 t = path[Min(i + 1, n - 1)] - path[i == 0 ? 0 : i - 1];
        t = length_sq(t) > 1e-14f ? normalize(t) : Vec3(0, 0, 1);
        Vec3 side;
        if (i == 0) {
            Vec3 u = up - t * dot(up, t);
            if (length_sq(u) < 1e-8f) u = fabsf(t.x) < 0.9f ? Vec3(1, 0, 0) : Vec3(0, 0, 1);
            side = normalize(cross(t, normalize(u)));
        } else {
            side = prev_side - t * dot(prev_side, t);  // parallel transport
            side = length_sq(side) < 1e-10f ? prev_side : normalize(side);
        }
        prev_side = side;
        Vec3 nup = cross(side, t);
        for (u32 c = 0; c <= sides; c++) {
            f32 a = TAU * (f32)c / (f32)sides;
            out.at(i, c) = path[i] + side * (spow(cosf(a), e) * radii[i].x) + nup * (spow(sinf(a), e) * radii[i].y);
        }
    }
}

void tube(Surface& out, const Vec3* path, u32 n, const f32* radii, f32 r0, u32 sides, f32 flat, Vec3 up) {
    Array<Vec2> rr;
    for (u32 i = 0; i < n; i++) {
        f32 r = radii ? radii[i] : r0;
        rr.push(Vec2(r, r * flat));
    }
    sweep(out, path, n, rr.data, sides, 2.0f, up);
}

void wing(Surface& out, const WingStation* st, u32 n, u32 half) {
    u32 cols = 2 * half + 1;
    out.init(n, cols, false);
    out.orient = 0;
    for (u32 r = 0; r < n; r++) {
        const WingStation& w = st[r];
        f32 chord = length(w.chord);
        Vec3 cd = w.chord / Max(chord, 1e-6f);
        Vec3 up = normalize(w.up - cd * dot(w.up, cd));
        for (u32 c = 0; c < cols; c++) {
            // c = 0: trailing edge, suction side ... c = half: leading edge ... c = 2 half: trailing edge.
            bool upper = c < half;
            f32 k = upper ? (f32)(half - c) / (f32)half : (f32)(c - half) / (f32)half;
            f32 x = 0.5f * (1.0f - cosf(PI * k));
            f32 yt = 5.0f * w.thick *
                     (0.2969f * sqrtf(x) - 0.1260f * x - 0.3516f * x * x + 0.2843f * x * x * x - 0.1015f * x * x * x * x);
            f32 camber = 0.06f * 4.0f * x * (1.0f - x) * (1.0f - 0.3f * x);
            f32 y = camber + (upper ? yt : -yt);
            out.at(r, c) = w.le + cd * (x * chord) + up * (y * chord);
        }
    }
}

// Ear clipping for a simple polygon (counter-clockwise).
static void triangulate(const Vec2* pts, u32 n, Array<u32>* out) {
    Array<u32> idx;
    for (u32 i = 0; i < n; i++) idx.push(i);
    f32 area = 0;
    for (u32 i = 0; i < n; i++) area += cross(pts[i], pts[(i + 1) % n]);
    if (area < 0) {
        for (u32 i = 0; i < n / 2; i++) Swap(idx[i], idx[n - 1 - i]);
    }
    u32 guard = 0;
    while (idx.count > 3 && guard++ < 10000) {
        bool clipped = false;
        for (u32 i = 0; i < idx.count; i++) {
            u32 ia = idx[(i + idx.count - 1) % idx.count], ib = idx[i], ic = idx[(i + 1) % idx.count];
            Vec2 a = pts[ia], b = pts[ib], c = pts[ic];
            if (cross(b - a, c - b) <= 1e-12f) continue;
            bool inside = false;
            for (u32 k = 0; k < idx.count && !inside; k++) {
                u32 ip = idx[k];
                if (ip == ia || ip == ib || ip == ic) continue;
                Vec2 p = pts[ip];
                inside = cross(b - a, p - a) >= 0 && cross(c - b, p - b) >= 0 && cross(a - c, p - c) >= 0;
            }
            if (inside) continue;
            u32 t[3] = {ia, ib, ic};
            out->push_many(t, 3);
            idx.remove_ordered(i);
            clipped = true;
            break;
        }
        if (!clipped) break;
    }
    if (idx.count == 3) {
        u32 t[3] = {idx[0], idx[1], idx[2]};
        out->push_many(t, 3);
    }
}

void plate(Builder& b, MeshMaterial m, u32 col, const Vec2* o, u32 n, Vec3 origin, Vec3 u, Vec3 v, f32 thickness,
           f32 uv_scale, bool target) {
    Vec3 nrm = normalize(cross(u, v));
    Array<u32> tris;
    triangulate(o, n, &tris);
    f32 area = 0;
    for (u32 i = 0; i < n; i++) area += cross(o[i], o[(i + 1) % n]);
    bool ccw = area > 0;
    MeshPart* p = b.part(m);
    for (int side = 0; side < 2; side++) {
        f32 off = side == 0 ? thickness * 0.5f : -thickness * 0.5f;
        Vec3 fn = side == 0 ? nrm : -nrm;
        u32 base = p->verts.count;
        for (u32 i = 0; i < n; i++)
            b.vert(p, origin + u * o[i].x + v * o[i].y + nrm * off, fn, o[i] * uv_scale, col);
        for (u32 t = 0; t + 2 < tris.count; t += 3) {
            u32 i0 = base + tris[t], i1 = base + tris[t + 1], i2 = base + tris[t + 2];
            if (side == 1) Swap(i1, i2);
            u32 idx[3] = {i0, i1, i2};
            p->indices.push_many(idx, 3);
            if (target) {
                TargetTri& tt = b.targets.push();
                for (int k = 0; k < 3; k++) {
                    tt.p[k] = p->verts[idx[k]].pos;
                    tt.n[k] = fn;
                }
            }
        }
    }
    f32 run = 0;
    for (u32 i = 0; i < n; i++) {
        Vec2 a2 = o[i], b2 = o[(i + 1) % n];
        Vec3 a = origin + u * a2.x + v * a2.y, bb = origin + u * b2.x + v * b2.y;
        Vec3 e = bb - a;
        f32 el = length(e);
        if (el < 1e-7f) continue;
        Vec3 out_n = normalize(cross(e, nrm));
        if (!ccw) out_n = -out_n;
        Vec3 h = nrm * (thickness * 0.5f);
        u32 i0 = b.vert(p, a + h, out_n, Vec2(run, 0) * uv_scale, col);
        u32 i1 = b.vert(p, bb + h, out_n, Vec2(run + el, 0) * uv_scale, col);
        u32 i2 = b.vert(p, bb - h, out_n, Vec2(run + el, thickness) * uv_scale, col);
        u32 i3 = b.vert(p, a - h, out_n, Vec2(run, thickness) * uv_scale, col);
        run += el;
        // Front face must be counter-clockwise seen from out_n.
        bool good = dot(cross(bb - a, -h * 2.0f), out_n) > 0;  // (i0 -> i1 -> i2) orientation
        u32 q[6] = {i0, i1, i2, i0, i2, i3};
        if (!good) {
            Swap(q[1], q[2]);
            Swap(q[4], q[5]);
        }
        p->indices.push_many(q, 6);
    }
}

void rounded_box(Builder& b, MeshMaterial m, u32 col, Vec3 lo, Vec3 hi, f32 ex, u32 cols) {
    Vec3 l = vmin(lo, hi), h = vmax(lo, hi);
    Section s;
    s.xc = (l.x + h.x) * 0.5f;
    s.yc = (l.y + h.y) * 0.5f;
    s.hw_top = s.hw_bot = (h.x - l.x) * 0.5f;
    s.top = s.bot = (h.y - l.y) * 0.5f;
    s.ex_top = s.ex_bot = ex;
    Section keys[2] = {s, s};
    keys[0].z = l.z;
    keys[1].z = h.z;
    f32 zs[2] = {l.z, h.z};
    Surface sf;
    loft(sf, keys, 2, zs, 2, cols);
    finish(sf, 2.0f);
    sf.fill_quads(0, col);
    emit(b, sf, m);
    b.cap(m, sf, 0, col);
    b.cap(m, sf, 1, col);
}

void ellipsoid(Surface& out, Vec3 c, Vec3 r, u32 rings, u32 segs) {
    Array<Vec2> prof;
    for (u32 i = 0; i <= rings; i++) {
        f32 t = PI * (f32)i / (f32)rings;
        prof.push(Vec2(sinf(t), -cosf(t)));
    }
    lathe(out, prof.data, prof.count, Vec3(0, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1), segs);
    for (u32 i = 0; i < out.p.count; i++) out.p[i] = c + out.p[i] * r;
}

// ---------------------------------------------------------------------------------------------
// Decals

bool raycast_targets(const Builder& b, Vec3 o, Vec3 dir, f32 max_t, f32* t_out, Vec3* n_out) {
    f32 best = max_t;
    bool hit = false;
    for (const TargetTri& tr : b.targets) {
        Vec3 e1 = tr.p[1] - tr.p[0], e2 = tr.p[2] - tr.p[0];
        Vec3 fn = cross(e1, e2);
        if (dot(fn, dir) >= 0) continue;  // back face
        Vec3 pv = cross(dir, e2);
        f32 det = dot(e1, pv);
        if (fabsf(det) < 1e-12f) continue;
        f32 inv = 1.0f / det;
        Vec3 tv = o - tr.p[0];
        f32 u = dot(tv, pv) * inv;
        if (u < 0 || u > 1) continue;
        Vec3 qv = cross(tv, e1);
        f32 v = dot(dir, qv) * inv;
        if (v < 0 || u + v > 1) continue;
        f32 t = dot(e2, qv) * inv;
        if (t <= 0 || t >= best) continue;
        best = t;
        hit = true;
        *n_out = normalize(tr.n[0] * (1 - u - v) + tr.n[1] * u + tr.n[2] * v);
    }
    if (hit) *t_out = best;
    return hit;
}

u32 decal(Builder& b, MeshMaterial m, u32 col, const DecalSpec& d) {
    Surface s;
    u32 rows = d.nv + 1, cols = d.nu + 1;
    s.init(rows, cols, false);
    Array<u8> ok;
    Array<f32> depth;
    ok.resize(rows * cols);
    depth.resize(rows * cols);
    Vec3 dir = normalize(d.dir);
    for (u32 r = 0; r < rows; r++) {
        for (u32 c = 0; c < cols; c++) {
            f32 x, y;
            if (d.disc) {
                f32 rad = (f32)r / (f32)d.nv;
                f32 a = TAU * (f32)c / (f32)d.nu;
                x = cosf(a) * rad * 0.5f;
                y = sinf(a) * rad * 0.5f;
            } else {
                x = (f32)c / (f32)d.nu - 0.5f;
                y = (f32)r / (f32)d.nv - 0.5f;
            }
            Vec3 o = d.center + d.axis_u * (x * d.w) + d.axis_v * (y * d.h) - dir * 0.4f;
            f32 t;
            Vec3 n;
            u32 i = r * cols + c;
            ok[i] = raycast_targets(b, o, dir, 1.0f, &t, &n) ? 1 : 0;
            depth[i] = ok[i] ? t : 0;
            s.p[i] = ok[i] ? o + dir * t + n * d.offset : o;
            s.n[i] = ok[i] ? n : -dir;
            s.uv[i] = Vec2(lerpf(d.uv0.x, d.uv1.x, x + 0.5f), lerpf(d.uv0.y, d.uv1.y, 0.5f - y));
        }
    }
    u32 kept = 0;
    f32 orient = 0;
    for (u32 r = 0; r + 1 < rows; r++) {
        for (u32 c = 0; c + 1 < cols; c++) {
            u32 q = s.qi(r, c);
            u32 pts[4] = {r * cols + c, r * cols + c + 1, (r + 1) * cols + c + 1, (r + 1) * cols + c};
            bool good = true;
            f32 dmin = 1e9f, dmax = -1e9f;
            for (u32 k : pts) {
                good = good && ok[k];
                dmin = Min(dmin, depth[k]);
                dmax = Max(dmax, depth[k]);
            }
            good = good && dmax - dmin < d.max_jump;
            s.keep[q] = good ? 1 : 0;
            s.qcol[q] = col;
            if (good) {
                kept++;
                Vec3 fn = cross(s.p[pts[2]] - s.p[pts[0]], s.p[pts[3]] - s.p[pts[1]]);
                orient += dot(fn, s.n[pts[0]] + s.n[pts[2]]);
            }
        }
    }
    s.flip = orient < 0;
    if (kept) emit(b, s, m);
    return kept;
}

// ---------------------------------------------------------------------------------------------
// Ambient occlusion

void bake_ao(MeshData* md, f32 cell, f32 max_dist, f32 strength, bool ground) {
    Vec3 lo(1e30f, 1e30f, 1e30f), hi(-1e30f, -1e30f, -1e30f);
    u32 nverts = 0;
    for (const MeshPart& p : md->parts)
        for (const MeshVertex& v : p.verts) {
            lo = vmin(lo, v.pos);
            hi = vmax(hi, v.pos);
            nverts++;
        }
    if (!nverts) return;
    lo = lo - Vec3(cell, cell, cell) * 2.0f;
    hi = hi + Vec3(cell, cell, cell) * 2.0f;
    i32 nx = (i32)ceilf((hi.x - lo.x) / cell) + 1, ny = (i32)ceilf((hi.y - lo.y) / cell) + 1,
        nz = (i32)ceilf((hi.z - lo.z) / cell) + 1;
    if ((i64)nx * ny * nz > 8000000) return;
    Array<u8> vox;
    vox.resize((u32)(nx * ny * nz));
    memset(vox.data, 0, vox.count);
    auto cell_of = [&](Vec3 p, i32* ix, i32* iy, i32* iz) {
        *ix = (i32)((p.x - lo.x) / cell);
        *iy = (i32)((p.y - lo.y) / cell);
        *iz = (i32)((p.z - lo.z) / cell);
        return *ix >= 0 && *iy >= 0 && *iz >= 0 && *ix < nx && *iy < ny && *iz < nz;
    };
    for (const MeshPart& p : md->parts) {
        for (u32 t = 0; t + 2 < p.indices.count; t += 3) {
            Vec3 a = p.verts[p.indices[t]].pos, b = p.verts[p.indices[t + 1]].pos, c = p.verts[p.indices[t + 2]].pos;
            f32 e = Max(distance(a, b), Max(distance(b, c), distance(c, a)));
            u32 k = (u32)ceilf(e / (cell * 0.5f)) + 1;
            k = Min(k, 400u);
            for (u32 i = 0; i <= k; i++)
                for (u32 j = 0; j <= k - i; j++) {
                    Vec3 q = a + (b - a) * ((f32)i / (f32)k) + (c - a) * ((f32)j / (f32)k);
                    i32 ix, iy, iz;
                    if (cell_of(q, &ix, &iy, &iz)) vox[(u32)((iz * ny + iy) * nx + ix)] = 1;
                }
        }
    }
    const u32 NDIR = 16;
    Vec3 dirs[NDIR];
    for (u32 i = 0; i < NDIR; i++) {
        f32 u = ((f32)i + 0.5f) / (f32)NDIR;
        f32 r = sqrtf(u), a = (f32)i * 2.39996323f;
        dirs[i] = Vec3(r * cosf(a), r * sinf(a), sqrtf(1.0f - u));  // cosine weighted around +Z
    }
    u32 steps = (u32)(max_dist / cell) + 1;
    for (MeshPart& p : md->parts) {
        for (MeshVertex& v : p.verts) {
            Vec3 n = v.normal;
            Vec3 t1 = normalize(cross(fabsf(n.y) < 0.9f ? Vec3(0, 1, 0) : Vec3(1, 0, 0), n));
            Vec3 t2 = cross(n, t1);
            Vec3 start = v.pos + n * (cell * 1.6f);
            f32 occ = 0;
            for (u32 d = 0; d < NDIR; d++) {
                Vec3 dir = t1 * dirs[d].x + t2 * dirs[d].y + n * dirs[d].z;
                for (u32 s = 0; s < steps; s++) {
                    f32 dist = (f32)s * cell;
                    Vec3 q = start + dir * dist;
                    f32 w = 1.0f - dist / max_dist;
                    if (ground && q.y < 0.0f) {
                        occ += 0.55f * w;
                        break;
                    }
                    i32 ix, iy, iz;
                    if (!cell_of(q, &ix, &iy, &iz)) break;
                    if (vox[(u32)((iz * ny + iy) * nx + ix)]) {
                        occ += w;
                        break;
                    }
                }
            }
            f32 ao = Clamp(1.0f - strength * occ / (f32)NDIR, 0.18f, 1.0f);
            f32 prev = (f32)(v.color >> 24) / 255.0f;
            u32 a = (u32)Clamp(prev * ao * 255.0f + 0.5f, 0.0f, 255.0f);
            v.color = (v.color & 0x00FFFFFFu) | (a << 24);
        }
    }
}

}  // namespace cargeom
