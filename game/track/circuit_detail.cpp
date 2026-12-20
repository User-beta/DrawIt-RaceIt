// Circuit detail decoder. See circuit_detail.h and docs/CIRCUIT-DETAIL-FORMAT.md.
#include "circuit_detail.h"

#include "../../engine/io/json.h"

#include <string.h>

namespace {

u16 intern(CircuitDetail* d, Str s) {
    if (s.empty()) return 0;
    for (u32 i = 1; i < d->types.count; i++)
        if (str_eq(d->types[i].str(), s)) return (u16)i;
    if (d->types.count >= 65535) return 0;
    d->types.push().set(s);
    return (u16)(d->types.count - 1);
}

// dm-delta: [x0, y0, dx1, dy1, ...] in decimetres. Appends the points; returns how many.
u32 decode_points(const json::Value* arr, Array<Vec2>* out) {
    if (!arr || !arr->is_array()) return 0;
    f64 x = 0, y = 0;
    u32 n = 0;
    const json::Value* v = arr->first;
    while (v && v->next) {
        const json::Value* w = v->next;
        if (v->type != json::Type::Number || w->type != json::Type::Number) break;
        x += v->number;
        y += w->number;
        out->push(Vec2((f32)(x * 0.1), (f32)(y * 0.1)));
        n++;
        v = w->next;
    }
    return n;
}

bool truthy(const json::Value* o, Str key) {
    const json::Value* v = json::find(o, key);
    if (!v) return false;
    if (v->type == json::Type::Bool) return v->boolean;
    if (v->type == json::Type::Number) return v->number != 0.0;
    if (v->type == json::Type::String) return !v->string.empty() && !str_eq(v->string, "no");
    return false;
}

void add_shape(CircuitDetail* d, const json::Value* o, DetailLayer layer, bool area) {
    if (!o || !o->is_object()) return;
    DetailShape s;
    s.layer = layer;
    s.area = area;
    s.first = d->pts.count;
    s.count = decode_points(json::get_array(o, "p"), &d->pts);
    if (s.count < (area ? 3u : 2u)) {
        d->pts.count = s.first;
        return;
    }
    s.type = intern(d, json::get_str(o, "t", ""));
    Str sub = json::get_str(o, "surface", "");
    if (sub.empty()) sub = json::get_str(o, "leaf", "");
    if (sub.empty()) sub = json::get_str(o, "roof", "");
    s.sub = intern(d, sub);
    s.h = Max(0.0f, json::get_f32(o, "h", 0));
    s.w = Max(0.0f, json::get_f32(o, "w", 0));
    s.lanes = (u16)Clamp(json::get_int(o, "lanes", 0), 0, 64);
    s.bridge = truthy(o, "bridge") ? 1 : 0;
    s.tunnel = truthy(o, "tunnel") ? 1 : 0;
    s.level = (i8)Clamp(json::get_int(o, "layer", 0), -8, 8);
    if (area) {
        const json::Value* holes = json::get_array(o, "holes");
        s.hole_first = d->rings.count;
        for (const json::Value* h = holes ? holes->first : nullptr; h; h = h->next) {
            DetailRing r;
            r.first = d->pts.count;
            r.count = decode_points(h, &d->pts);
            if (r.count < 3) {
                d->pts.count = r.first;
                continue;
            }
            d->rings.push(r);
            s.hole_count++;
        }
    }
    d->shapes.push(s);
}

void add_list(CircuitDetail* d, const json::Value* arr, DetailLayer layer, bool area) {
    if (!arr || !arr->is_array()) return;
    for (const json::Value* o = arr->first; o; o = o->next) add_shape(d, o, layer, area);
}

bool read_grid(CircuitDetail* d, const json::Value* g) {
    if (!g) return false;
    i32 cols = json::get_int(g, "cols", 0), rows = json::get_int(g, "rows", 0);
    f32 step = json::get_f32(g, "step", 0);
    const json::Value* h = json::get_array(g, "h");
    if (cols < 2 || rows < 2 || cols > 4096 || rows > 4096 || !(step > 0.0f) || !h) return false;
    if (h->count != (u32)(cols * rows)) return false;
    if (!str_eq(json::get_str(g, "encoding", "dm-row-delta"), "dm-row-delta")) return false;
    d->cols = cols;
    d->rows = rows;
    d->grid_step = step;
    d->grid_origin = Vec2(json::get_f32(g, "x0", 0), json::get_f32(g, "y0", 0));
    d->grid_h.resize((u32)(cols * rows));
    const json::Value* v = h->first;
    f32 mn = 1e30f, mx = -1e30f;
    for (i32 r = 0; r < rows; r++) {
        f64 acc = 0;
        for (i32 c = 0; c < cols; c++, v = v->next) {
            f64 x = v && v->type == json::Type::Number ? v->number : 0.0;
            acc = c == 0 ? x : acc + x;
            f32 m = (f32)(acc * 0.1);
            d->grid_h[(u32)(r * cols + c)] = m;
            mn = Min(mn, m);
            mx = Max(mx, m);
        }
    }
    d->grid_min = mn;
    d->grid_max = mx;
    d->has_grid = true;
    return true;
}

void read_numbers(const json::Value* arr, Array<f32>* out) {
    out->clear();
    for (const json::Value* v = arr ? arr->first : nullptr; v; v = v->next)
        out->push(v->type == json::Type::Number ? (f32)v->number : 0.0f);
}

DetailLand land_of_char(char c) {
    switch (c) {
        case 'g': return DetailLand::Grass;
        case 'm': return DetailLand::Meadow;
        case 'f': return DetailLand::Farmland;
        case 'r': return DetailLand::Residential;
        case 'i': return DetailLand::Industrial;
        case 'p': return DetailLand::Paved;
        case 's': return DetailLand::Scrub;
        case 'w': return DetailLand::Water;
        case 'k': return DetailLand::Rock;
        case 'd': return DetailLand::Sand;
        case 'N': return DetailLand::ForestNeedle;
        case 'B': return DetailLand::ForestBroad;
        case 'M': return DetailLand::ForestMixed;
        case 'F': return DetailLand::ForestUnknown;
        default: return DetailLand::Unknown;
    }
}

// The wide surroundings: coarse grid, land raster (run-length rows), buildings as rectangles, roads.
void read_wide(CircuitDetail* d, const json::Value* w) {
    if (!w || !w->is_object()) return;
    const json::Value* area = json::get_array(w, "area");
    if (!area || area->count != 4) return;
    d->wide_min = Vec2((f32)json::at(area, 0)->number, (f32)json::at(area, 1)->number);
    d->wide_max = Vec2((f32)json::at(area, 2)->number, (f32)json::at(area, 3)->number);
    const json::Value* el = json::get_object(w, "elevation");
    if (el) {
        // The same encoding as the main grid: borrow its reader on a scratch detail.
        CircuitDetail tmp;
        if (read_grid(&tmp, el)) {
            d->wide_grid_origin = tmp.grid_origin;
            d->wide_grid_step = tmp.grid_step;
            d->wide_cols = tmp.cols;
            d->wide_rows = tmp.rows;
            d->wide_h = static_cast<Array<f32>&&>(tmp.grid_h);
        }
    }
    const json::Value* land = json::get_object(w, "land");
    if (land) {
        i32 cols = json::get_int(land, "cols", 0), rows = json::get_int(land, "rows", 0);
        const json::Value* rr = json::get_array(land, "rows_rle");
        if (cols > 0 && rows > 0 && cols <= 8192 && rows <= 8192 && rr && rr->count == (u32)rows) {
            d->wide_land_w = cols;
            d->wide_land_h = rows;
            d->wide_land_cell = json::get_f32(land, "cell", 25);
            d->wide_land_origin = Vec2(json::get_f32(land, "x0", 0), json::get_f32(land, "y0", 0));
            d->wide_land.resize((u32)(cols * rows));
            memset(d->wide_land.data, 0, d->wide_land.count);
            i32 y = 0;
            for (const json::Value* row = rr->first; row; row = row->next, y++) {
                if (row->type != json::Type::String) continue;
                Str t = row->string;
                i32 x = 0;
                u32 n = 0;
                for (u32 i = 0; i < t.len && x < cols; i++) {
                    char c = t.ptr[i];
                    if (c >= '0' && c <= '9') {
                        n = Min(n * 10u + (u32)(c - '0'), 100000u);
                        continue;
                    }
                    u32 run = n ? n : 1u;
                    n = 0;
                    u8 v = (u8)land_of_char(c);
                    for (u32 k = 0; k < run && x < cols; k++) d->wide_land[(u32)(y * cols + x++)] = v;
                }
            }
        }
    }
    // Buildings: [dx, dy, length, width, angle, height] in decimetres / degrees, centres delta-coded.
    const json::Value* b = json::get_object(w, "buildings");
    if (b) {
        const json::Value* arr = json::get_array(b, "b");
        Str kinds = json::get_str(b, "kinds", "");
        u32 k = 0;
        f64 cx = 0, cy = 0;
        const json::Value* v = arr ? arr->first : nullptr;
        while (v) {
            f64 f[6];
            u32 got = 0;
            for (; got < 6 && v; got++, v = v->next) f[got] = v->type == json::Type::Number ? v->number : 0.0;
            if (got < 6) break;
            cx += f[0];
            cy += f[1];
            f32 len = (f32)(f[2] * 0.1), wid = (f32)(f[3] * 0.1), ang = (f32)f[4] * DEG_TO_RAD, h = (f32)(f[5] * 0.1);
            char kc = k < kinds.len ? kinds.ptr[k] : 'h';
            k++;
            if (len < 1.0f || wid < 1.0f) continue;
            Vec2 c((f32)(cx * 0.1), (f32)(cy * 0.1)), u(cosf(ang), sinf(ang)), n(-u.y, u.x);
            DetailShape s;
            s.layer = DetailLayer::Building;
            s.area = true;
            s.first = d->pts.count;
            s.count = 4;
            d->pts.push(c - u * (len * 0.5f) - n * (wid * 0.5f));
            d->pts.push(c + u * (len * 0.5f) - n * (wid * 0.5f));
            d->pts.push(c + u * (len * 0.5f) + n * (wid * 0.5f));
            d->pts.push(c - u * (len * 0.5f) + n * (wid * 0.5f));
            const char* kind = kc == 'a' ? "apartments" : kc == 'i' ? "industrial" : kc == 'f' ? "farm" : kc == 'c' ? "church"
                             : kc == 'g' ? "shed" : kc == 'k' ? "castle" : "house";
            s.type = intern(d, kind);
            s.h = Max(h, 2.5f);
            d->shapes.push(s);
            d->wide_buildings++;
        }
    }
    u32 before = d->shapes.count;
    add_list(d, json::get_array(w, "roads"), DetailLayer::Road, false);
    add_list(d, json::get_array(w, "railways"), DetailLayer::Railway, false);
    d->wide_roads = d->shapes.count - before;
    d->has_wide = d->wide_h.count > 0 || d->wide_land.count > 0;
}

}  // namespace

bool circuit_detail_parse(Str text, CircuitDetail* out, StrBuf* error) {
    *out = CircuitDetail();
    out->types.push();
    json::Doc doc;
    if (!json::parse(&doc, text)) {
        if (error) error->set(doc.error.str());
        return false;
    }
    const json::Value* r = doc.root;
    if (!str_eq(json::get_str(r, "format", ""), "drawit-circuit-detail") || json::get_int(r, "version", 0) != 1) {
        if (error) error->set("not a circuit detail file (version 1)");
        return false;
    }
    if (!str_eq(json::get_str(r, "geometry_encoding", "dm-delta"), "dm-delta")) {
        if (error) error->set("unknown geometry encoding");
        return false;
    }
    out->id.set(json::get_str(r, "id", ""));
    out->name.set(json::get_str(r, "name", ""));
    out->attribution.set(json::get_str(r, "attribution", ""));
    const json::Value* fr = json::get_object(r, "frame");
    if (fr) {
        const json::Value* la = json::find(fr, "origin_lat");
        const json::Value* lo = json::find(fr, "origin_lon");
        if (la && la->type == json::Type::Number) out->lat = la->number;
        if (lo && lo->type == json::Type::Number) out->lon = lo->number;
    }
    const json::Value* area = json::get_array(r, "area");
    if (area && area->count == 4) {
        out->area_min = Vec2((f32)json::at(area, 0)->number, (f32)json::at(area, 1)->number);
        out->area_max = Vec2((f32)json::at(area, 2)->number, (f32)json::at(area, 3)->number);
    }

    const json::Value* el = json::get_object(r, "elevation");
    if (el) {
        out->start_line_m = json::get_f32(el, "start_line_m", 0);
        out->sea_level_m = json::get_f32(el, "sea_level_m", 0);
        read_grid(out, json::get_object(el, "grid"));
        read_numbers(json::get_array(el, "track_h"), &out->track_h);
        read_numbers(json::get_array(el, "pit_h"), &out->pit_h);
    }

    const json::Value* tr = json::get_object(r, "track");
    if (tr) {
        const json::Value* br = json::get_array(tr, "track_bridges");
        for (const json::Value* b = br ? br->first : nullptr; b; b = b->next) {
            DetailSpan sp;
            sp.s0 = json::get_f32(b, "s0", 0);
            sp.s1 = json::get_f32(b, "s1", 0);
            sp.type = intern(out, json::get_str(b, "t", ""));
            if (sp.s1 > sp.s0) out->track_bridges.push(sp);
        }
        const json::Value* cr = json::get_array(tr, "crossings");
        for (const json::Value* c = cr ? cr->first : nullptr; c; c = c->next) {
            DetailCrossing x;
            x.s = json::get_f32(c, "s", 0);
            x.pos = Vec2(json::get_f32(c, "x", 0), json::get_f32(c, "y", 0));
            x.over = str_eq(json::get_str(c, "kind", ""), "over");
            x.what = intern(out, json::get_str(c, "what", ""));
            x.type = intern(out, json::get_str(c, "t", ""));
            out->crossings.push(x);
        }
        add_list(out, json::get_array(tr, "pit_lanes"), DetailLayer::PitLane, false);
        add_list(out, json::get_array(tr, "pit_buildings"), DetailLayer::PitBuilding, true);
        add_list(out, json::get_array(tr, "kerbs"), DetailLayer::Kerb, false);
        add_list(out, json::get_array(tr, "runoff"), DetailLayer::Runoff, true);
        add_list(out, json::get_array(tr, "barriers"), DetailLayer::Barrier, false);
    }
    add_list(out, json::get_array(r, "buildings"), DetailLayer::Building, true);
    add_list(out, json::get_array(r, "grandstands"), DetailLayer::Grandstand, true);
    add_list(out, json::get_array(r, "parking"), DetailLayer::Parking, true);
    add_list(out, json::get_array(r, "roads"), DetailLayer::Road, false);
    add_list(out, json::get_array(r, "railways"), DetailLayer::Railway, false);
    const json::Value* water = json::get_object(r, "water");
    if (water) {
        add_list(out, json::get_array(water, "areas"), DetailLayer::WaterArea, true);
        add_list(out, json::get_array(water, "lines"), DetailLayer::WaterLine, false);
        add_list(out, json::get_array(water, "coast"), DetailLayer::Coast, false);
    }
    const json::Value* trees = json::get_object(r, "trees");
    if (trees) {
        add_list(out, json::get_array(trees, "areas"), DetailLayer::TreeArea, true);
        add_list(out, json::get_array(trees, "rows"), DetailLayer::TreeRow, false);
        decode_points(json::get_array(trees, "points"), &out->tree_points);
    }
    // Land use: mostly polygons, a few lines (piers).
    const json::Value* lu = json::get_array(r, "landuse");
    for (const json::Value* o = lu ? lu->first : nullptr; o; o = o->next) {
        // The file does not mark them: lines are the man_made values (piers, breakwaters, groynes).
        const json::Value* p = json::get_array(o, "p");
        Str t = json::get_str(o, "t", "");
        bool line = str_eq(t, "pier") || str_eq(t, "breakwater") || str_eq(t, "groyne") || (p && p->count < 6);
        add_shape(out, o, DetailLayer::Landuse, !line);
    }
    read_wide(out, json::get_object(r, "wide"));
    out->valid = true;
    return true;
}

Str circuit_detail_type(const CircuitDetail& d, u16 type) { return type < d.types.count ? d.types[type].str() : Str(); }

u16 circuit_detail_find_type(const CircuitDetail& d, Str type) {
    for (u32 i = 1; i < d.types.count; i++)
        if (str_eq(d.types[i].str(), type)) return (u16)i;
    return 0;
}

f32 circuit_detail_grid_height(const CircuitDetail& d, Vec2 p) {
    if (!d.has_grid) return 0;
    f32 fx = Clamp((p.x - d.grid_origin.x) / d.grid_step, 0.0f, (f32)(d.cols - 1));
    f32 fy = Clamp((p.y - d.grid_origin.y) / d.grid_step, 0.0f, (f32)(d.rows - 1));
    i32 x0 = Min((i32)fx, d.cols - 2), y0 = Min((i32)fy, d.rows - 2);
    f32 tx = fx - (f32)x0, ty = fy - (f32)y0;
    const f32* h = d.grid_h.data;
    f32 a = lerpf(h[y0 * d.cols + x0], h[y0 * d.cols + x0 + 1], tx);
    f32 b = lerpf(h[(y0 + 1) * d.cols + x0], h[(y0 + 1) * d.cols + x0 + 1], tx);
    return lerpf(a, b, ty);
}

DetailLand circuit_detail_wide_land(const CircuitDetail& d, Vec2 p) {
    if (!d.wide_land.count) return DetailLand::Unknown;
    i32 x = (i32)floorf((p.x - d.wide_land_origin.x) / d.wide_land_cell);
    i32 y = (i32)floorf((p.y - d.wide_land_origin.y) / d.wide_land_cell);
    if (x < 0 || y < 0 || x >= d.wide_land_w || y >= d.wide_land_h) return DetailLand::Unknown;
    return (DetailLand)d.wide_land[(u32)(y * d.wide_land_w + x)];
}
