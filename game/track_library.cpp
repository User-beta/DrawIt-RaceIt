#include "track_library.h"

#include "../engine/base/log.h"
#include "../engine/io/json.h"
#include "../engine/platform.h"
#include "track/track_banking.h"
#include "track/track_structures.h"

namespace {

struct Library {
    bool loaded = false;
    Array<TrackInfo> tracks;
    Array<TrackGroup> groups;
    StrBuf attribution;
};

Library g;

void read_points(const json::Value* arr, Array<Vec2>* out) {
    out->clear();
    if (!arr) return;
    for (const json::Value* p = arr->first; p; p = p->next) {
        const json::Value* x = json::at(p, 0);
        const json::Value* y = json::at(p, 1);
        if (x && y && x->type == json::Type::Number && y->type == json::Type::Number) out->push(Vec2((f32)x->number, (f32)y->number));
    }
}

// Longest stretch where the direction changes by less than ~0.6 degrees per 5 m (radius above ~500 m).
f32 longest_straight(const TrackInfo& t) {
    if (t.points.count < 3 || t.length_m <= 0) return 0;
    const f32 step = 5.0f;
    u32 n = (u32)(t.length_m / step);
    if (n < 8) return 0;
    f32 best = 0, run = 0;
    Vec2 p, d_prev, d;
    track_sample(t, 0, &p, &d_prev);
    for (u32 i = 1; i <= n * 2; i++) {  // twice around so a straight across the start line counts
        track_sample(t, (f32)i * step, &p, &d);
        f32 turn = fabsf(atan2f(cross(d_prev, d), dot(d_prev, d)));
        if (turn < 0.0105f) {
            run += step;
            best = Max(best, Min(run, t.length_m));
        } else {
            run = 0;
        }
        d_prev = d;
    }
    return best;
}

bool load_track(Str path, TrackInfo* t) {
    StrBuf text;
    if (!plat::file_read_text(path, &text)) return false;
    json::Doc doc;
    if (!json::parse(&doc, text.str())) {
        LOG_WARN("Track %s: %s", StrBuf(path).c_str(), doc.error.c_str());
        return false;
    }
    const json::Value* r = doc.root;
    if (!str_eq(json::get_str(r, "format", ""), "drawit-track")) return false;
    t->id.set(json::get_str(r, "id", ""));
    t->name.set(json::get_str(r, "name", ""));
    t->country.set(json::get_str(r, "country", ""));
    t->group.set(json::get_str(r, "group", ""));
    t->round = json::get_int(r, "round", 0);
    t->official_length_m = json::get_f32(r, "official_length_m", 0);
    t->width_m = json::get_f32(r, "width_m", 13);
    Str dir = json::get_str(r, "direction", "cw");
    t->anticlockwise = str_eq(dir, "ccw");
    t->figure8 = str_eq(dir, "figure8");
    read_points(json::get_array(r, "points"), &t->points);
    read_points(json::get_array(r, "pit"), &t->pit);
    if (t->points.count < 3) return false;

    t->min = Vec2(1e30f, 1e30f);
    t->max = Vec2(-1e30f, -1e30f);
    for (Vec2 p : t->points) {
        t->min = Vec2(Min(t->min.x, p.x), Min(t->min.y, p.y));
        t->max = Vec2(Max(t->max.x, p.x), Max(t->max.y, p.y));
    }
    t->cum.resize(t->points.count + 1);
    t->cum[0] = 0;
    for (u32 i = 0; i < t->points.count; i++)
        t->cum[i + 1] = t->cum[i] + distance(t->points[i], t->points[(i + 1) % t->points.count]);
    t->length_m = t->cum[t->points.count];
    t->longest_straight_m = longest_straight(*t);
    return true;
}

}  // namespace

void track_library_load() {
    if (g.loaded) return;
    g.loaded = true;
    StrBuf dir = str_copy(plat::game_data_dir());
    dir.append("/tracks/world/");
    StrBuf index_path = str_copy(dir.str());
    index_path.append("index.json");
    StrBuf text;
    if (!plat::file_read_text(index_path.str(), &text)) {
        LOG_WARN("No built-in circuits (%s missing)", index_path.c_str());
        return;
    }
    json::Doc doc;
    if (!json::parse(&doc, text.str())) {
        LOG_WARN("Circuit index: %s", doc.error.c_str());
        return;
    }
    g.attribution.set(json::get_str(doc.root, "attribution", ""));
    for (const json::Value* gv = json::get_array(doc.root, "groups") ? json::get_array(doc.root, "groups")->first : nullptr; gv;
         gv = gv->next) {
        TrackGroup& grp = g.groups.push();
        grp.id.set(json::get_str(gv, "id", ""));
        grp.name.set(json::get_str(gv, "name", ""));
    }
    const json::Value* ids = json::get_array(doc.root, "tracks");
    for (const json::Value* iv = ids ? ids->first : nullptr; iv; iv = iv->next) {
        if (iv->type != json::Type::String) continue;
        StrBuf path = str_copy(dir.str());
        path.append(iv->string);
        path.append(".json");
        TrackInfo& t = g.tracks.push();
        if (!load_track(path.str(), &t)) {
            LOG_WARN("Could not load circuit %s", path.c_str());
            g.tracks.pop();
            continue;
        }
        u32 index = g.tracks.count - 1;
        for (TrackGroup& grp : g.groups)
            if (str_eq(grp.id.str(), t.group.str())) grp.tracks.push(index);
    }
    LOG_INFO("Loaded %u built-in circuits", g.tracks.count);
}

u32 track_count() { return g.tracks.count; }
const TrackInfo& track_get(u32 index) { return g.tracks[index]; }

i32 track_find(Str id) {
    for (u32 i = 0; i < g.tracks.count; i++)
        if (str_eq(g.tracks[i].id.str(), id)) return (i32)i;
    return -1;
}

u32 track_group_count() { return g.groups.count; }
const TrackGroup& track_group_get(u32 index) { return g.groups[index]; }
Str track_attribution() { return g.attribution.str(); }

bool track_detail_load(const TrackInfo& t, CircuitDetail* out) {
    *out = CircuitDetail();
    StrBuf path = str_format("%s/tracks/world/detail/%s.json", StrBuf(plat::game_data_dir()).c_str(), t.id.c_str());
    StrBuf text;
    if (!plat::file_read_text(path.str(), &text)) {
        LOG_WARN("No detail file for circuit %s", t.id.c_str());
        return false;
    }
    StrBuf err;
    if (!circuit_detail_parse(text.str(), out, &err)) {
        LOG_WARN("Detail file of %s: %s", t.id.c_str(), err.c_str());
        *out = CircuitDetail();
        return false;
    }
    if (out->track_h.count && out->track_h.count != t.points.count)
        LOG_WARN("Detail file of %s: %u heights for %u points", t.id.c_str(), out->track_h.count, t.points.count);
    // The regional look (optional; without it the circuit keeps the built-in look of its region).
    StrBuf lpath = str_format("%s/tracks/world/landscape/%s.json", StrBuf(plat::game_data_dir()).c_str(), t.id.c_str());
    StrBuf ltext;
    if (plat::file_exists(lpath.str()) && plat::file_read_text(lpath.str(), &ltext)) {
        StrBuf lerr;
        if (landscape_parse(ltext.str(), &out->landscape, &lerr))
            LOG_INFO("Landscape of %s: %s", t.id.c_str(), out->landscape.region.len() ? out->landscape.region.c_str() : "(no region name)");
        else
            LOG_WARN("Landscape file of %s: %s", t.id.c_str(), lerr.c_str());
    }
    return true;
}

u32 track_banking_apply(const TrackInfo& t, TrackDoc* doc) {
    // The table is small: read once, keep the text.
    static bool read = false;
    static StrBuf text;
    if (!read) {
        read = true;
        StrBuf path = str_format("%s/tracks/world/banking.json", StrBuf(plat::game_data_dir()).c_str());
        if (!plat::file_read_text(path.str(), &text)) LOG_WARN("No circuit banking table (%s)", path.c_str());
    }
    return text.len() ? track_banking_from_json(text.str(), t.id.str(), doc->length_m, doc) : 0;
}

u32 track_tunnels_apply(const TrackInfo& t, Array<Vec2>* out) {
    static bool read = false;
    static StrBuf text;
    if (!read) {
        read = true;
        StrBuf path = str_format("%s/tracks/world/tunnels.json", StrBuf(plat::game_data_dir()).c_str());
        if (!plat::file_read_text(path.str(), &text)) LOG_WARN("No circuit tunnel table (%s)", path.c_str());
    }
    out->clear();
    return text.len() ? track_tunnels_from_json(text.str(), t.id.str(), out) : 0;
}

void track_sample(const TrackInfo& t, f32 s, Vec2* pos, Vec2* dir) {
    u32 n = t.points.count;
    s = fmodf(s, t.length_m);
    if (s < 0) s += t.length_m;
    u32 lo = 0, hi = n;
    while (hi - lo > 1) {
        u32 mid = (lo + hi) / 2;
        if (t.cum[mid] <= s) lo = mid;
        else hi = mid;
    }
    Vec2 a = t.points[lo], b = t.points[(lo + 1) % n];
    f32 seg = t.cum[lo + 1] - t.cum[lo];
    f32 f = seg > 0 ? (s - t.cum[lo]) / seg : 0;
    *pos = lerp(a, b, f);
    *dir = normalize(b - a);
}
