// Landscape file decoder. See landscape.h and docs/CIRCUIT-DETAIL-FORMAT.md.
#include "landscape.h"

#include "../../engine/io/json.h"

namespace {

const char* const SPECIES[(int)TreeSpecies::Count] = {"spruce", "fir",   "pine",  "beech",      "oak",   "birch", "poplar", "plane",
                                                      "palm",   "cypress", "olive", "eucalyptus", "maple", "scrub", "cactus"};
const char* const GROUND[(int)LandscapeGround::Count] = {"grass", "meadow", "field", "forest_floor", "scrub", "sand", "rock", "urban"};

// [r, g, b] in 0..255 -> sRGB 0..1. False when it is not three numbers.
bool read_color(const json::Value* v, Vec3* out) {
    if (!v || v->type != json::Type::Array || v->count < 3) return false;
    f32 c[3];
    for (u32 i = 0; i < 3; i++) {
        const json::Value* e = json::at(v, i);
        if (!e || e->type != json::Type::Number) return false;
        c[i] = Clamp((f32)e->number, 0.0f, 255.0f) / 255.0f;
    }
    *out = Vec3(c[0], c[1], c[2]);
    return true;
}

// A positive number of the object, clamped; def when missing or not a number.
f32 read_num(const json::Value* obj, Str key, f32 def, f32 lo, f32 hi) {
    const json::Value* v = json::find(obj, key);
    if (!v || v->type != json::Type::Number) return def;
    return Clamp((f32)v->number, lo, hi);
}

u32 read_colors(const json::Value* arr, Vec3* out) {
    u32 n = 0;
    if (!arr || arr->type != json::Type::Array) return 0;
    for (const json::Value* c = arr->first; c && n < LANDSCAPE_MAX_COLORS; c = c->next)
        if (read_color(c, &out[n])) n++;
    return n;
}

LandscapeVerge read_verge(Str v) {
    if (str_eq_nocase(v, "grass")) return LandscapeVerge::Grass;
    if (str_eq_nocase(v, "sand")) return LandscapeVerge::Sand;
    if (str_eq_nocase(v, "paved") || str_eq_nocase(v, "concrete") || str_eq_nocase(v, "asphalt")) return LandscapeVerge::Paved;
    if (str_eq_nocase(v, "gravel")) return LandscapeVerge::Gravel;
    return LandscapeVerge::Default;
}

}  // namespace

TreeSpecies landscape_species_from_name(Str name) {
    for (int i = 0; i < (int)TreeSpecies::Count; i++)
        if (str_eq_nocase(name, SPECIES[i])) return (TreeSpecies)i;
    // A few common other names.
    if (str_eq_nocase(name, "larch") || str_eq_nocase(name, "conifer")) return TreeSpecies::Spruce;
    if (str_eq_nocase(name, "chestnut") || str_eq_nocase(name, "lime") || str_eq_nocase(name, "linden") ||
        str_eq_nocase(name, "ash") || str_eq_nocase(name, "broadleaf"))
        return TreeSpecies::Oak;
    if (str_eq_nocase(name, "acacia")) return TreeSpecies::Olive;
    if (str_eq_nocase(name, "bush") || str_eq_nocase(name, "shrub")) return TreeSpecies::Scrub;
    return TreeSpecies::Count;
}

Vec3 landscape_to_linear(Vec3 c) { return Vec3(powf(c.x, 2.2f), powf(c.y, 2.2f), powf(c.z, 2.2f)); }
Vec3 landscape_to_srgb(Vec3 c) {
    const f32 k = 1.0f / 2.2f;
    return Vec3(powf(Max(c.x, 0.0f), k), powf(Max(c.y, 0.0f), k), powf(Max(c.z, 0.0f), k));
}

bool landscape_parse(Str text, Landscape* out, StrBuf* error) {
    *out = Landscape();
    json::Doc doc;
    if (!json::parse(&doc, text)) {
        if (error) error->set(doc.error.str());
        return false;
    }
    const json::Value* r = doc.root;
    if (!r || !r->is_object()) {
        if (error) error->set("not a JSON object");
        return false;
    }
    Landscape& l = *out;
    l.valid = true;
    l.region.set(json::get_str(r, "region", ""));

    if (const json::Value* g = json::get_object(r, "ground")) {
        for (int i = 0; i < (int)LandscapeGround::Count; i++)
            if (read_color(json::find(g, GROUND[i]), &l.ground[i])) l.ground_set |= 1u << i;
        Str u = json::get_str(g, "untagged", "");
        if (str_eq_nocase(u, "grass")) l.untagged = LandscapeUntagged::Grass;
        else if (str_eq_nocase(u, "meadow")) l.untagged = LandscapeUntagged::Meadow;
        else if (str_eq_nocase(u, "forest")) l.untagged = LandscapeUntagged::Forest;
        else if (str_eq_nocase(u, "scrub")) l.untagged = LandscapeUntagged::Scrub;
        else if (str_eq_nocase(u, "sand")) l.untagged = LandscapeUntagged::Sand;
        else if (str_eq_nocase(u, "urban")) l.untagged = LandscapeUntagged::Urban;
    }
    // The verges: "ground.verge" (or a top-level "verge").
    const json::Value* gv = json::get_object(r, "ground");
    l.verge = read_verge(json::get_str(gv, "verge", json::get_str(r, "verge", "")));

    if (const json::Value* t = json::get_object(r, "trees")) {
        const json::Value* sp = json::get_array(t, "species");
        f32 sum = 0;
        for (const json::Value* e = sp ? sp->first : nullptr; e; e = e->next) {
            TreeSpecies k = landscape_species_from_name(json::get_str(e, "kind", ""));
            f32 share = read_num(e, "share", 0.0f, 0.0f, 1000.0f);
            if (k == TreeSpecies::Count || share <= 0.0f) continue;
            // The same species twice: add up.
            bool merged = false;
            for (LandscapeSpecies& s : l.species)
                if (s.kind == k) s.share += share, merged = true;
            if (!merged) {
                LandscapeSpecies& s = l.species.push();
                s.kind = k;
                s.share = share;
            }
            sum += share;
        }
        for (LandscapeSpecies& s : l.species) s.share /= sum;
        l.tree_density = read_num(t, "density", 1.0f, 0.0f, 3.0f);
        l.tree_height = read_num(t, "height", 1.0f, 0.3f, 2.5f);
        const json::Value* c = json::find(t, "clumped");
        if (c && c->type == json::Type::Bool) l.clumped = c->boolean ? 1 : 0;
    }

    if (const json::Value* c = json::get_object(r, "canopy")) {
        l.has_canopy_near = read_color(json::find(c, "near"), &l.canopy_near);
        l.has_canopy_far = read_color(json::find(c, "far"), &l.canopy_far);
    }

    if (const json::Value* b = json::get_object(r, "buildings")) {
        l.wall_count = read_colors(json::get_array(b, "walls"), l.walls);
        l.roof_count = read_colors(json::get_array(b, "roofs"), l.roofs);
        l.office_count = read_colors(json::get_array(b, "offices"), l.offices);
        l.flat_roof_count = read_colors(json::get_array(b, "flat_roofs"), l.flat_roofs);
        Str rs = json::get_str(b, "roof_style", "");
        if (str_eq_nocase(rs, "pitched")) l.roof_style = 0;
        else if (str_eq_nocase(rs, "flat")) l.roof_style = 1;
        else if (str_eq_nocase(rs, "mixed")) l.roof_style = 2;
        l.pitched_share = read_num(b, "pitched_share", -1.0f, 0.0f, 1.0f);
        l.height_scale = read_num(b, "height_scale", 1.0f, 0.3f, 4.0f);
    }

    if (const json::Value* h = json::get_object(r, "haze")) {
        l.haze_density = read_num(h, "density", 0.0f, 0.0f, 0.01f);
        l.has_haze_color = read_color(json::find(h, "color"), &l.haze_color);
    }
    l.has_water = read_color(json::find(r, "water"), &l.water);
    l.has_sky_tint = read_color(json::find(r, "sky_tint"), &l.sky_tint);
    return true;
}
