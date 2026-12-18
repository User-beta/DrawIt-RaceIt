// Overpasses and underpasses where real roads, paths, railways and pit lanes cross a circuit, and the
// abutments of the track's own crossings. See track_structures.h.
#include "track_structures.h"

#include "terrain_mesh.h"

#include "../../engine/io/json.h"

namespace {

// ---------------------------------------------------------------------------------------------
// Tuning

constexpr f32 STEP_M = TRACK_STRUCT_STEP;
constexpr f32 MIN_SIN = 0.4226f;        // crossings at less than 25 degrees are merges, not crossings
constexpr f32 CORRIDOR_MARGIN = 1.5f;   // the level part reaches this far past the corridor's edge
constexpr f32 MAX_LEVEL_M = 220.0f;     // a longer level part runs along the track (street circuits)
constexpr f32 MERGE_GAP_M = 50.0f;      // level parts closer than this along the line become one
constexpr f32 CONTINUE_M = 12.0f;       // untagged lines must go on this far past the corridor both ways
constexpr f32 DEEP_M = 60.0f;           // tunnels reaching this far past the corridor both ways: deep
constexpr f32 RAMP_MAX_M = 160.0f;
constexpr f32 EXT_M = RAMP_MAX_M + 20.0f;  // lines are extended straight past their ends for ramps
constexpr f32 WALL_GAP = 0.5f;          // walls and parapets stand this far outside the surface edge
constexpr f32 WALL_T = 0.4f;
constexpr f32 PARAPET_H = 1.1f;
constexpr f32 LID_M = 10.5f;            // trench lids reach this far out from the wall
constexpr f32 CUT_EXTRA = 6.0f;         // the trench is cut this much wider than its walls (4 m samples)
constexpr f32 PIER_EVERY_M = 16.0f;
constexpr f32 SEARCH_EXTRA = 6.0f;
constexpr u32 MAX_STRUCTURES = 96;

struct WhatSpec {
    f32 grade_over, grade_under, deck, headroom_over, cover, headroom_under;
};
const WhatSpec SPEC[4] = {
    {0.10f, 0.10f, 1.1f, 5.4f, 1.0f, 4.8f},  // Road
    {0.55f, 0.12f, 0.7f, 5.4f, 0.8f, 3.3f},  // Path (footbridges have stairs)
    {0.06f, 0.06f, 1.4f, 5.4f, 1.2f, 5.8f},  // Railway
    {0.10f, 0.10f, 1.1f, 5.4f, 1.0f, 4.2f},  // Pit lane
};

inline Vec2 right_of(Vec2 d) { return Vec2(d.y, -d.x); }
u32 next_pt(const TrackWorld& w, u32 i) { return i + 1 < w.pts.count ? i + 1 : 0; }

// ---------------------------------------------------------------------------------------------
// The track's corridor

f32 lap_gap(const TrackWorld& w, u32 i, u32 j) {
    f32 d = fabsf(w.cum[i] - w.cum[j]);
    return w.closed ? Min(d, w.length - d) : d;
}

// Up to three legs of the track near q: per leg its nearest centre-line point. Inside a leg's corridor
// when within its side's outer edge plus margin. low / high: the track surfaces there. Legs whose
// surface there is above `below` do not count (the piers of a bridge look for the roads under it).
bool corridor_at(const TrackWorld& w, Vec2 q, f32 margin, f32* low, f32* high, f32 below = 1e30f) {
    const TrackGrid& g = w.vgrid;
    if (!g.w || !g.h) return false;
    f32 r = w.reach + margin + SEARCH_EXTRA;
    i32 x0 = Max(0, (i32)floorf((q.x - r - g.origin.x) / g.cell)), x1 = Min(g.w - 1, (i32)floorf((q.x + r - g.origin.x) / g.cell));
    i32 y0 = Max(0, (i32)floorf((q.y - r - g.origin.y) / g.cell)), y1 = Min(g.h - 1, (i32)floorf((q.y + r - g.origin.y) / g.cell));
    if (x0 > x1 || y0 > y1) return false;
    u32 legs[3];
    f32 leg_d2[3];
    u32 nl = 0;
    // Nearest vertex per leg: legs are vertices more than 30 m apart along the lap.
    for (i32 y = y0; y <= y1; y++)
        for (i32 x = x0; x <= x1; x++) {
            u32 c = (u32)(y * g.w + x);
            for (u32 k = g.start[c]; k < g.start[c + 1]; k++) {
                u32 i = g.items[k];
                f32 d2 = length_sq(w.pts[i] - q);
                if (d2 > r * r) continue;
                u32 m = 0;
                for (; m < nl; m++)
                    if (lap_gap(w, legs[m], i) < 30.0f) break;
                if (m < nl) {
                    if (d2 < leg_d2[m] || (d2 == leg_d2[m] && i < legs[m])) {
                        legs[m] = i;
                        leg_d2[m] = d2;
                    }
                } else if (nl < 3) {
                    legs[nl] = i;
                    leg_d2[nl] = d2;
                    nl++;
                }
            }
        }
    bool inside = false;
    f32 lo = 1e30f, hi = -1e30f;
    for (u32 m = 0; m < nl; m++) {
        u32 i = legs[m];
        Vec2 v = q - w.pts[i];
        f32 lat = dot(v, right_of(w.dir[i]));
        int sd = lat >= 0.0f ? 1 : 0;
        f32 d = sqrtf(leg_d2[m]);
        const TrackSide& t = w.side[sd][i];
        f32 edge = Max(t.outer, t.wall > 0.0f ? t.wall + TRACK_WALL_T : 0.0f);
        if (d > edge + margin) continue;
        f32 h = track_side_height(w, i, sd, Min(d, t.outer));
        if (h > below) continue;
        inside = true;
        // Barriers stand above the run-off: count their tops.
        f32 top = h + (t.wall > 0.0f && d >= t.wall - 0.5f ? TRACK_WALL_H : 0.0f);
        lo = Min(lo, h);
        hi = Max(hi, top);
    }
    if (!inside) return false;
    if (low) *low = lo;
    if (high) *high = hi;
    return true;
}

// Nearest centre-line point to lap distance s.
u32 point_at(const TrackWorld& w, f32 s) {
    u32 n = w.pts.count;
    if (!n) return 0;
    f32 x = s + w.s0;
    if (w.closed) {
        x = fmodf(x, w.length);
        if (x < 0.0f) x += w.length;
    }
    u32 lo = 0, hi = n - 1;
    while (lo < hi) {
        u32 mid = (lo + hi + 1) / 2;
        if (w.cum[mid] <= x) lo = mid;
        else hi = mid - 1;
    }
    u32 nx = lo + 1 < n ? lo + 1 : (w.closed ? 0 : lo);
    f32 xn = lo + 1 < n ? w.cum[lo + 1] : (w.closed ? w.length : w.cum[lo]);
    return (xn - x < x - w.cum[lo]) ? nx : lo;
}

// ---------------------------------------------------------------------------------------------
// Candidate lines

bool type_in(Str t, const char* const* list, u32 n) {
    for (u32 i = 0; i < n; i++)
        if (str_eq(t, list[i])) return true;
    return false;
}

// Which lines can cross the track on another level, and as what.
bool classify(const CircuitDetail& d, const DetailShape& s, TrackStructWhat* what, f32* half_w) {
    if (s.area || s.count < 2) return false;
    Str t = circuit_detail_type(d, s.type);
    if (s.layer == DetailLayer::PitLane) {
        *what = TrackStructWhat::PitLane;
        *half_w = Max(s.w > 0.0f ? s.w * 0.5f : 0.0f, 6.0f);
        return true;
    }
    if (s.layer == DetailLayer::Railway) {
        static const char* const skip[] = {"subway", "abandoned", "disused", "razed", "construction", "proposed", "platform", "miniature"};
        if (type_in(t, skip, sizeof(skip) / sizeof(skip[0]))) return false;
        *what = TrackStructWhat::Railway;
        *half_w = str_eq(t, "monorail") ? 1.6f : str_eq(t, "tram") || str_eq(t, "light_rail") ? 3.2f : 2.8f;
        return true;
    }
    if (s.layer != DetailLayer::Road) return false;
    static const char* const skip[] = {"raceway", "construction", "proposed", "platform", "corridor", "elevator", "bus_stop",
                                       "escape", "abandoned", "razed", "rest_area", "services", "via_ferrata", "emergency_bay"};
    if (type_in(t, skip, sizeof(skip) / sizeof(skip[0]))) return false;
    static const char* const paths[] = {"footway", "path", "cycleway", "pedestrian", "steps", "bridleway"};
    if (type_in(t, paths, sizeof(paths) / sizeof(paths[0]))) {
        *what = TrackStructWhat::Path;
        *half_w = str_eq(t, "pedestrian") ? 2.5f : 1.5f;
        return true;
    }
    struct W {
        const char* t;
        f32 w;
    };
    static const W widths[] = {
        {"motorway", 14}, {"motorway_link", 7}, {"trunk", 12}, {"trunk_link", 7}, {"primary", 10}, {"primary_link", 6},
        {"secondary", 8}, {"secondary_link", 6}, {"tertiary", 7}, {"tertiary_link", 5}, {"unclassified", 6},
        {"residential", 6}, {"living_street", 5}, {"service", 4.5f}, {"track", 3.5f},
    };
    f32 wd = 5.0f;
    for (const W& m : widths)
        if (str_eq(t, m.t)) wd = m.w;
    if (s.w > 0.0f) wd = Clamp(s.w, 3.0f, 24.0f);
    *what = TrackStructWhat::Road;
    *half_w = wd * 0.5f;
    return true;
}

// Lines joined end to end where their ends meet outside the track's corridor (a road split into
// several ways; never across the track: a road split at the track is a junction).
struct Chain {
    Array<Vec2> pts;     // track space
    Array<u32> seg_shape;  // shape index of each segment
    TrackStructWhat what = TrackStructWhat::Road;
    f32 half_w = 3;
};

struct EndKey {
    i64 key;
    u32 shape;
    u8 last;  // 0 = first point, 1 = last point
};

i64 point_key(Vec2 p) { return ((i64)llroundf(p.x * 10.0f) << 32) ^ (i64)(u32)(i32)llroundf(p.y * 10.0f); }

void sort_keys(Array<EndKey>* a) {
    // Insertion sort is too slow for thousands; a simple bottom-up merge sort (stable).
    u32 n = a->count;
    Array<EndKey> tmp;
    tmp.resize(n);
    for (u32 width = 1; width < n; width *= 2) {
        for (u32 lo = 0; lo < n; lo += 2 * width) {
            u32 mid = Min(lo + width, n), hi = Min(lo + 2 * width, n);
            u32 i = lo, j = mid, k = lo;
            while (i < mid && j < hi) tmp[k++] = (*a)[j].key < (*a)[i].key ? (*a)[j++] : (*a)[i++];
            while (i < mid) tmp[k++] = (*a)[i++];
            while (j < hi) tmp[k++] = (*a)[j++];
        }
        for (u32 k = 0; k < n; k++) (*a)[k] = tmp[k];
    }
}

// ---------------------------------------------------------------------------------------------
// Intersections of a chain with the centre line

struct Hit {
    f32 u = 0;        // along the chain
    f32 s = 0;        // lap distance
    Vec2 pos;
    f32 sin_a = 0;    // sine of the crossing angle
    u32 shape = 0;
};

void find_hits(const TrackWorld& w, const Chain& c, const Array<f32>& cu, Array<Hit>* out) {
    out->clear();
    const TrackGrid& g = w.vgrid;
    u32 segs = w.segment_count();
    for (u32 k = 0; k + 1 < c.pts.count; k++) {
        Vec2 a = c.pts[k], b = c.pts[k + 1];
        Vec2 lo(Min(a.x, b.x) - 3.0f, Min(a.y, b.y) - 3.0f), hi(Max(a.x, b.x) + 3.0f, Max(a.y, b.y) + 3.0f);
        if (hi.x < w.min.x || hi.y < w.min.y || lo.x > w.max.x || lo.y > w.max.y) continue;
        i32 x0 = Max(0, (i32)floorf((lo.x - g.origin.x) / g.cell)), x1 = Min(g.w - 1, (i32)floorf((hi.x - g.origin.x) / g.cell));
        i32 y0 = Max(0, (i32)floorf((lo.y - g.origin.y) / g.cell)), y1 = Min(g.h - 1, (i32)floorf((hi.y - g.origin.y) / g.cell));
        Vec2 r = b - a;
        for (i32 y = y0; y <= y1; y++)
            for (i32 x = x0; x <= x1; x++) {
                u32 cell = (u32)(y * g.w + x);
                for (u32 it = g.start[cell]; it < g.start[cell + 1]; it++) {
                    u32 j = g.items[it];
                    if (j >= segs) continue;  // open line: the last point starts no segment
                    Vec2 p = w.pts[j], q = w.pts[next_pt(w, j)];
                    Vec2 sv = q - p;
                    f32 den = cross(r, sv);
                    if (fabsf(den) < 1e-9f) continue;
                    f32 t = cross(p - a, sv) / den, u = cross(p - a, r) / den;
                    if (t < 0.0f || t >= 1.0f || u < 0.0f || u >= 1.0f) continue;
                    Hit h;
                    h.u = cu[k] + t * (cu[k + 1] - cu[k]);
                    h.s = w.cum[j] + u * (w.cum[j + 1] - w.cum[j]) - w.s0;
                    if (w.closed && h.s >= w.length) h.s -= w.length;
                    h.pos = a + r * t;
                    h.sin_a = fabsf(den) / Max(length(r) * length(sv), 1e-9f);
                    h.shape = c.seg_shape[k];
                    bool dup = false;
                    for (const Hit& o : *out) dup = dup || fabsf(o.u - h.u) < 0.5f;
                    if (!dup) out->push(h);
                }
            }
    }
    // By position along the chain (few hits: insertion sort).
    for (u32 i = 1; i < out->count; i++) {
        Hit v = (*out)[i];
        u32 j = i;
        while (j > 0 && (*out)[j - 1].u > v.u) {
            (*out)[j] = (*out)[j - 1];
            j--;
        }
        (*out)[j] = v;
    }
}

// Point of the chain at u (straight on past its ends).
Vec2 chain_at(const Chain& c, const Array<f32>& cu, f32 u, Vec2* dir) {
    u32 n = c.pts.count;
    if (u <= 0.0f) {
        Vec2 d = normalize(c.pts[1] - c.pts[0]);
        if (dir) *dir = d;
        return c.pts[0] + d * u;
    }
    if (u >= cu[n - 1]) {
        Vec2 d = normalize(c.pts[n - 1] - c.pts[n - 2]);
        if (dir) *dir = d;
        return c.pts[n - 1] + d * (u - cu[n - 1]);
    }
    u32 lo = 0, hi = n - 2;
    while (lo < hi) {
        u32 mid = (lo + hi + 1) / 2;
        if (cu[mid] <= u) lo = mid;
        else hi = mid - 1;
    }
    f32 len = cu[lo + 1] - cu[lo];
    f32 t = len > 0.0f ? (u - cu[lo]) / len : 0.0f;
    if (dir) *dir = normalize(c.pts[lo + 1] - c.pts[lo]);
    return lerp(c.pts[lo], c.pts[lo + 1], t);
}

// Lap distance on the layout's line (detail file) for lap distance s of the built line.
bool track_layer_span(const TrackWorld& w, const TrackLand& land, f32 s, Str type, f32 max_len) {
    const CircuitDetail& d = *land.detail;
    if (!land.layout_cum || land.layout_count < 3) return false;
    u16 t = circuit_detail_find_type(d, type);
    if (!t) return false;
    f32 L = land.layout_cum[land.layout_count];
    f32 ls = w.length > 0.0f ? s / w.length * L : s;
    for (const DetailSpan& sp : d.track_bridges) {
        if (sp.type != t || sp.s1 - sp.s0 > max_len) continue;
        for (int k = -1; k <= 1; k++) {
            f32 x = ls + (f32)k * L;
            if (x >= sp.s0 - 5.0f && x <= sp.s1 + 5.0f) return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------------------------
// One structure along a chain

struct Profile {
    Array<Vec2> p;
    Array<Vec2> dir;
    Array<u8> inside;    // 0 = not checked yet, 1 = outside, 2 = inside the corridor
    Array<f32> low, high;
    f32 u0 = 0;          // u of point 0
};

bool profile_inside(const TrackWorld& w, Profile* pr, u32 k) {
    if (!pr->inside[k]) {
        f32 lo = 0, hi = 0;
        bool in = corridor_at(w, pr->p[k], CORRIDOR_MARGIN, &lo, &hi);
        pr->inside[k] = in ? 2 : 1;
        pr->low[k] = lo;
        pr->high[k] = hi;
    }
    return pr->inside[k] == 2;
}

}  // namespace

bool track_corridor_heights(const TrackWorld& w, Vec2 q, f32* lowest, f32* highest) {
    return corridor_at(w, q, 0.0f, lowest, highest);
}

bool track_in_corridor(const TrackWorld& w, Vec2 q, f32 margin) { return corridor_at(w, q, margin, nullptr, nullptr); }

namespace {

// Bridge decks of the track span open ground: the land under each deck (and 4 m into its abutments) is
// cut down to the lower road's level (crossings) or to the land / 2.5 m under the deck (the circuit's own
// bridges). The corridors of the roads under it keep their own ground.
struct DeckKeep {
    const TrackWorld* w;
    f32 below;
};
bool keep_lower_corridor(void* user, Vec2 q) {
    const DeckKeep* k = (const DeckKeep*)user;
    return corridor_at(*k->w, q, 0.0f, nullptr, nullptr, k->below);
}

void cut_under_decks(TrackWorld& w) {
    u32 n = w.pts.count;
    Array<TerrainCut> cuts;
    for (const TrackSpan& sp : w.spans) {
        if (sp.part != TrackPart::Deck || sp.count < 2) continue;
        cuts.clear();
        f32 top = 1e30f;
        auto pt = [&](i32 m, u32* out) {
            i64 j = (i64)sp.first + m;
            if (w.closed) j = ((j % (i64)n) + (i64)n) % (i64)n;
            else if (j < 0 || j >= (i64)n) return false;
            *out = (u32)j;
            return true;
        };
        auto floor_at = [&](u32 i) {
            if (!sp.own) return sp.floor;
            return Min(terrain_base_height(w.terrain, w.pts[i]), w.height[i] - TRACK_DECK_T - 2.5f);
        };
        for (u32 m = 0; m < sp.count; m++) {
            u32 i;
            if (pt((i32)m, &i)) top = Min(top, w.height[i]);
        }
        for (i32 m = -2; m + 1 < (i32)sp.count + 2; m++) {
            u32 a, b;
            if (!pt(m, &a) || !pt(m + 1, &b)) continue;
            TerrainCut c;
            c.a = w.pts[a];
            c.b = w.pts[b];
            c.ha = floor_at(a);
            c.hb = floor_at(b);
            c.half = Max(Max(w.side[0][a].outer, w.side[1][a].outer), Max(w.side[0][b].outer, w.side[1][b].outer)) + 0.6f;
            c.square = true;
            cuts.push(c);
        }
        DeckKeep keep{&w, top - 3.0f};
        if (cuts.count) terrain_apply_cuts(&w.terrain, cuts.data, cuts.count, keep_lower_corridor, &keep);
    }
}

}  // namespace

void track_structures_open_decks(const TrackWorld& w, Array<Vec2>* out) {
    out->clear();
    f32 dh = w.half_width + TRACK_KERB_W + TRACK_DECK_RAIL + TRACK_WALL_T + 0.5f;
    for (const TrackStructure& s : w.structures) {
        if (s.kind != TrackStructKind::Underpass || !s.open || s.count < 2) continue;
        u32 tp = point_at(w, s.s);
        u32 best = 0;
        for (u32 k = 1; k < s.count; k++)
            if (distance(w.struct_pts[s.first + k].p, s.pos) < distance(w.struct_pts[s.first + best].p, s.pos)) best = k;
        u32 a = best > 0 ? best - 1 : best, b = best + 1 < s.count ? best + 1 : best;
        Vec2 ld = normalize(w.struct_pts[s.first + b].p - w.struct_pts[s.first + a].p);
        Vec2 td = w.dir[tp];
        f32 sn = Max(fabsf(td.x * ld.y - td.y * ld.x), MIN_SIN), cs = fabsf(dot(td, ld));
        // The span reaches past the road's walls by about its depth (the land falls from the abutments to
        // the road as under a real valley bridge), so it is more than a slot over the road.
        f32 depth = Clamp(w.height[tp] - w.struct_pts[s.first + best].h, 0.0f, 30.0f);
        f32 half = Min((s.half_w + WALL_GAP + WALL_T + 1.5f + depth) / sn + dh * cs / sn, 120.0f);
        f32 x = s.s + w.s0;
        out->push(Vec2(x - half, x + half));
    }
}

u32 track_tunnels_from_json(Str text, Str id, Array<Vec2>* out) {
    json::Doc jd;
    if (!json::parse(&jd, text) || !jd.root || !jd.root->is_object()) return 0;
    if (!str_eq(json::get_str(jd.root, "format", ""), "drawit-tunnels")) return 0;
    const json::Value* circuits = json::get_array(jd.root, "circuits");
    for (const json::Value* c = circuits ? circuits->first : nullptr; c; c = c->next) {
        if (!str_eq(json::get_str(c, "id", ""), id)) continue;
        u32 added = 0;
        const json::Value* list = json::get_array(c, "tunnels");
        for (const json::Value* k = list ? list->first : nullptr; k; k = k->next) {
            f32 from = json::get_f32(k, "from_m", -1.0f), to = json::get_f32(k, "to_m", -1.0f);
            if (!(from >= 0.0f) || !(to > from) || !(to - from < 5000.0f)) continue;
            out->push(Vec2(from, to));
            added++;
        }
        return added;
    }
    return 0;
}

void track_structures_build(TrackWorld* wp, const TrackLand* land) {
    TrackWorld& w = *wp;
    w.structures.clear();
    w.struct_pts.clear();
    TrackStructStats st;
    w.struct_stats = st;
    if (w.pts.count >= 3 && w.vgrid.w) cut_under_decks(w);
    if (!land || !land->detail || w.pts.count < 3 || !w.vgrid.w) return;
    const CircuitDetail& d = *land->detail;
    auto to_track = [&](Vec2 p) { return circuit_detail_to_track(p, land->pivot, land->scale); };

    // Candidates and their ends.
    Array<u8> cand;
    Array<TrackStructWhat> cwhat;
    Array<f32> chalf;
    cand.resize(d.shapes.count);
    cwhat.resize(d.shapes.count);
    chalf.resize(d.shapes.count);
    Array<EndKey> ends;
    for (u32 i = 0; i < d.shapes.count; i++) {
        TrackStructWhat wt = TrackStructWhat::Road;
        f32 hw = 0;
        cand[i] = classify(d, d.shapes[i], &wt, &hw) ? 1 : 0;
        cwhat[i] = wt;
        chalf[i] = hw;
        if (!cand[i]) continue;
        const DetailShape& s = d.shapes[i];
        for (u8 e = 0; e < 2; e++) {
            Vec2 p = to_track(d.pts[s.first + (e ? s.count - 1 : 0)]);
            if (corridor_at(w, p, 0.0f, nullptr, nullptr)) continue;  // never join across the track
            ends.push(EndKey{point_key(d.pts[s.first + (e ? s.count - 1 : 0)]), i, e});
        }
    }
    sort_keys(&ends);
    // Links: an end shared by exactly two candidates of the same kind.
    Array<i32> link[2];  // per shape and end: the other shape * 2 + its end, or -1
    link[0].resize(d.shapes.count);
    link[1].resize(d.shapes.count);
    for (u32 i = 0; i < d.shapes.count; i++) link[0][i] = link[1][i] = -1;
    for (u32 a = 0; a < ends.count;) {
        u32 b = a + 1;
        while (b < ends.count && ends[b].key == ends[a].key) b++;
        if (b - a == 2) {
            const EndKey &x = ends[a], &y = ends[a + 1];
            if (x.shape != y.shape && cwhat[x.shape] == cwhat[y.shape]) {
                link[x.last][x.shape] = (i32)(y.shape * 2 + y.last);
                link[y.last][y.shape] = (i32)(x.shape * 2 + x.last);
            }
        }
        a = b;
    }

    Array<u8> used;
    used.resize(d.shapes.count);
    for (u8& u : used) u = 0;
    Array<TerrainCut> cuts;
    Array<Hit> hits;
    Array<f32> cu;
    Chain c;
    Profile pr;
    for (u32 start = 0; start < d.shapes.count; start++) {
        if (!cand[start] || used[start]) continue;
        // Walk back to the chain's first shape (stop on loops).
        u32 first = start;
        u8 first_rev = 0;  // 1 = the shape runs backwards in the chain
        for (u32 guard = 0; guard < d.shapes.count; guard++) {
            i32 l = link[first_rev ? 1 : 0][first];
            if (l < 0) break;
            u32 o = (u32)l / 2;
            if (o == start || used[o]) break;
            first = o;
            first_rev = (u8)((u32)l % 2 == 0 ? 1 : 0);  // joined at its first point: it runs backwards
        }
        // Collect forwards.
        c.pts.clear();
        c.seg_shape.clear();
        c.what = cwhat[start];
        c.half_w = 0;
        u32 cur = first;
        u8 rev = first_rev;
        for (u32 guard = 0; guard < d.shapes.count; guard++) {
            used[cur] = 1;
            const DetailShape& s = d.shapes[cur];
            c.half_w = Max(c.half_w, chalf[cur]);
            for (u32 k = 0; k < s.count; k++) {
                Vec2 p = to_track(d.pts[s.first + (rev ? s.count - 1 - k : k)]);
                if (c.pts.count && k == 0) continue;  // the shared point
                if (c.pts.count) c.seg_shape.push(cur);
                c.pts.push(p);
            }
            i32 l = link[rev ? 0 : 1][cur];
            if (l < 0) break;
            u32 o = (u32)l / 2;
            if (used[o]) break;
            rev = (u8)((u32)l % 2 == 1 ? 1 : 0);  // joined at its last point: it runs backwards
            cur = o;
        }
        if (c.pts.count < 2) continue;
        cu.resize(c.pts.count);
        cu[0] = 0;
        for (u32 k = 1; k < c.pts.count; k++) cu[k] = cu[k - 1] + distance(c.pts[k - 1], c.pts[k]);
        f32 L = cu[c.pts.count - 1];
        if (L < 1.0f) continue;
        find_hits(w, c, cu, &hits);
        if (!hits.count) continue;
        st.intersections += hits.count;

        // Points every STEP_M from EXT_M before the start to EXT_M past the end.
        u32 np = (u32)((L + 2.0f * EXT_M) / STEP_M) + 1;
        pr.p.resize(np);
        pr.dir.resize(np);
        pr.inside.resize(np);
        pr.low.resize(np);
        pr.high.resize(np);
        pr.u0 = -EXT_M;
        for (u32 k = 0; k < np; k++) {
            Vec2 dir;
            pr.p[k] = chain_at(c, cu, pr.u0 + (f32)k * STEP_M, &dir);
            pr.dir[k] = dir;
            pr.inside[k] = 0;
        }
        auto idx_of = [&](f32 u) { return (u32)Clamp((i32)lroundf((u - pr.u0) / STEP_M), 0, (i32)np - 1); };
        const u32 max_level = (u32)(MAX_LEVEL_M / STEP_M);

        // Level runs around each hit.
        struct Run {
            u32 a, b, h0, h1;  // point range; hits h0 .. h1
            u32 n;             // hits in it (shallow ones between are counted as along)
        };
        Array<Run> runs;
        for (u32 hi = 0; hi < hits.count; hi++) {
            const Hit& h = hits[hi];
            if (h.sin_a < MIN_SIN) {
                st.along++;
                continue;
            }
            u32 k = idx_of(h.u);
            u32 a = k, b = k;
            while (a > 0 && k - a <= max_level && profile_inside(w, &pr, a - 1)) a--;
            while (b + 1 < np && b - k <= max_level && profile_inside(w, &pr, b + 1)) b++;
            if (b - a > max_level) {
                st.along++;
                continue;
            }
            if (runs.count && a <= runs[runs.count - 1].b + (u32)(MERGE_GAP_M / STEP_M)) {
                Run& r = runs[runs.count - 1];
                r.b = Max(r.b, b);
                r.h1 = hi;
                r.n++;
            } else {
                runs.push(Run{a, b, hi, hi, 1});
            }
        }

        for (Run& run : runs) {
            u32 nh = run.n;
            const Hit& h0 = hits[run.h0];
            const DetailShape& sh = d.shapes[h0.shape];
            bool over = false, under = false;
            for (u32 hi = run.h0; hi <= run.h1; hi++) {
                const DetailShape& s = d.shapes[hits[hi].shape];
                over = over || s.bridge || s.level > 0;
                under = under || s.tunnel || s.level < 0;
            }
            bool tagged = over || under;
            bool tag_under = under;
            f32 before = pr.u0 + (f32)run.a * STEP_M, after = L - (pr.u0 + (f32)run.b * STEP_M);
            if (!tagged && (before < CONTINUE_M || after < CONTINUE_M)) {
                st.met += nh;
                continue;
            }
            if (!tagged) {
                // The track's own bridge or tunnel decides; else footpaths go over.
                if (track_layer_span(w, *land, h0.s, "bridge", 400.0f)) under = true;
                else if (track_layer_span(w, *land, h0.s, "tunnel", 600.0f)) over = true;
                else if (c.what == TrackStructWhat::Path) over = true;
                else under = true;
            }
            TrackStructKind kind = over && !under ? TrackStructKind::Overpass
                                   : under && !over ? TrackStructKind::Underpass
                                   : (sh.bridge || sh.level > 0) ? TrackStructKind::Overpass
                                                                 : TrackStructKind::Underpass;
            if (kind == TrackStructKind::Underpass && sh.tunnel) {
                // Where does this tunnel way reach along the chain?
                f32 t0 = 1e30f, t1 = -1e30f;
                for (u32 k = 0; k + 1 < c.pts.count; k++)
                    if (c.seg_shape[k] == h0.shape) {
                        t0 = Min(t0, cu[k]);
                        t1 = Max(t1, cu[k + 1]);
                    }
                if (before - t0 > DEEP_M && t1 - (L - after) > DEEP_M) {
                    st.deep += nh;
                    continue;
                }
            }
            const WhatSpec& sp = SPEC[(int)c.what];
            f32 grade = kind == TrackStructKind::Overpass ? sp.grade_over : sp.grade_under;
            u32 ramp_pts = (u32)(RAMP_MAX_M / STEP_M);

            // Level heights and ramps; a ramp that runs into the corridor again widens the level part.
            u32 a = run.a, b = run.b;
            f32 ha = 0, hb = 0;
            u32 ra = a, rb = b;
            bool ok = false;
            for (int iter = 0; iter < 4; iter++) {
                f32 lo = 1e30f, hi = -1e30f;
                for (u32 k = a; k <= b; k++)
                    if (profile_inside(w, &pr, k)) {
                        lo = Min(lo, pr.low[k]);
                        hi = Max(hi, pr.high[k]);
                    }
                if (lo > hi) break;
                f32 ga = terrain_height(w.terrain, pr.p[a]), gb = terrain_height(w.terrain, pr.p[b]);
                if (kind == TrackStructKind::Overpass) {
                    f32 need = hi + sp.headroom_over + sp.deck;
                    ha = Max(need, ga);
                    hb = Max(need, gb);
                } else {
                    f32 need = lo - sp.cover - sp.headroom_under;
                    ha = Min(need, ga);
                    hb = Min(need, gb);
                }
                // Ramps outwards until they meet the land.
                bool widened = false;
                ra = a;
                for (u32 k = 1; k <= ramp_pts && a >= k; k++) {
                    u32 j = a - k;
                    if (profile_inside(w, &pr, j)) {
                        a = j;
                        widened = true;
                        break;
                    }
                    ra = j;
                    f32 h = kind == TrackStructKind::Overpass ? ha - grade * (f32)k * STEP_M : ha + grade * (f32)k * STEP_M;
                    f32 g = terrain_height(w.terrain, pr.p[j]);
                    if (kind == TrackStructKind::Overpass ? h <= g : h >= g) break;
                }
                rb = b;
                for (u32 k = 1; k <= ramp_pts && b + k < np; k++) {
                    u32 j = b + k;
                    if (profile_inside(w, &pr, j)) {
                        b = j;
                        widened = true;
                        break;
                    }
                    rb = j;
                    f32 h = kind == TrackStructKind::Overpass ? hb - grade * (f32)k * STEP_M : hb + grade * (f32)k * STEP_M;
                    f32 g = terrain_height(w.terrain, pr.p[j]);
                    if (kind == TrackStructKind::Overpass ? h <= g : h >= g) break;
                }
                if (b - a > max_level) break;
                if (!widened) {
                    ok = true;
                    break;
                }
            }
            if (!ok) {
                st.along += nh;
                continue;
            }
            // Already made by another line (two ways of one road, a path beside a road)?
            bool dup = false;
            for (const TrackStructure& o : w.structures)
                dup = dup || (o.kind == kind && distance(o.pos, h0.pos) < o.half_w + c.half_w + 2.0f);
            if (dup) {
                st.covered += nh;
                continue;
            }
            if (w.structures.count >= MAX_STRUCTURES) {
                st.met += nh;  // never reached on the built-in circuits
                continue;
            }

            TrackStructure ts;
            ts.kind = kind;
            ts.what = c.what;
            ts.half_w = c.half_w;
            ts.s = h0.s;
            ts.pos = h0.pos;
            ts.track_h = track_height_at(w, h0.s);
            // Under a bridge of the track: a road or railway that is not in a tunnel of its own, or anything
            // under a deck the track is on already.
            if (kind == TrackStructKind::Underpass) {
                u32 tp = point_at(w, h0.s);
                bool on_deck = tp < w.part.count && w.part[tp] == (u8)TrackPart::Deck;
                bool line = c.what == TrackStructWhat::Road || c.what == TrackStructWhat::Railway;
                ts.open = (on_deck || (line && !tag_under)) ? 1 : 0;
            }
            ts.first = w.struct_pts.count;
            f32 wall_off = c.half_w + WALL_GAP + 0.2f;
            for (u32 k = ra; k <= rb; k++) {
                TrackStructPoint q;
                q.p = pr.p[k];
                if (k < a) {
                    f32 dd = (f32)(a - k) * STEP_M;
                    q.h = kind == TrackStructKind::Overpass ? ha - grade * dd : ha + grade * dd;
                } else if (k > b) {
                    f32 dd = (f32)(k - b) * STEP_M;
                    q.h = kind == TrackStructKind::Overpass ? hb - grade * dd : hb + grade * dd;
                } else {
                    q.h = b > a ? lerpf(ha, hb, (f32)(k - a) / (f32)(b - a)) : ha;
                    q.level = 1;
                }
                Vec2 n = right_of(pr.dir[k]);
                q.ground[0] = terrain_height(w.terrain, q.p - n * wall_off);
                q.ground[1] = terrain_height(w.terrain, q.p + n * wall_off);
                w.struct_pts.push(q);
            }
            ts.count = w.struct_pts.count - ts.first;
            w.structures.push(ts);
            st.structures++;
            st.covered += nh;
            if (kind == TrackStructKind::Underpass) {
                for (u32 k = ts.first; k + 1 < ts.first + ts.count; k++) {
                    const TrackStructPoint &p0 = w.struct_pts[k], &p1 = w.struct_pts[k + 1];
                    f32 g = Min(Min(p0.ground[0], p0.ground[1]), Min(p1.ground[0], p1.ground[1]));
                    if (!p0.level && !p1.level && Min(p0.h, p1.h) > g - 0.15f) continue;
                    TerrainCut ct;
                    ct.a = p0.p;
                    ct.b = p1.p;
                    ct.ha = p0.h - 0.1f;
                    ct.hb = p1.h - 0.1f;
                    ct.half = wall_off + CUT_EXTRA;
                    cuts.push(ct);
                }
            }
        }
    }
    // The cut runs under the corridor too: there the track's own road and run-off meshes cover it (the
    // physics drives on them, not on the terrain), and the tunnel's walls and ceiling close it.
    if (cuts.count) terrain_apply_cuts(&w.terrain, cuts.data, cuts.count, nullptr, nullptr);
    w.struct_stats = st;
}

// =============================================================================================
// Meshes

namespace {

constexpr u32 rgba(u32 r, u32 g, u32 b) { return r | (g << 8) | (b << 16) | 0xFF000000u; }
constexpr u32 CONCRETE = rgba(158, 156, 150);
constexpr u32 CONCRETE_DARK = rgba(124, 122, 117);
constexpr u32 PATH_TOP = rgba(160, 156, 150);
constexpr u32 TUNNEL_DARK = rgba(24, 24, 26) & 0x60FFFFFFu;  // low ambient: a dark opening
constexpr u32 RAIL = rgba(70, 64, 58);
const Vec3 UP(0, 1, 0);

u32 vert(MeshPart* p, Vec3 pos, Vec3 n, f32 u, f32 v, u32 color) {
    MeshVertex& m = p->verts.push();
    m.pos = pos;
    m.normal = n;
    m.u = u;
    m.v = v;
    m.color = color;
    return p->verts.count - 1;
}

void tri_facing(MeshPart* p, u32 a, u32 b, u32 c, Vec3 want) {
    Vec3 pa = p->verts[a].pos, pb = p->verts[b].pos, pc = p->verts[c].pos;
    f32 d = dot(cross(pb - pa, pc - pa), want);
    if (fabsf(d) < 1e-9f) return;
    p->indices.push(a);
    p->indices.push(d > 0.0f ? b : c);
    p->indices.push(d > 0.0f ? c : b);
}

// A flat-shaded quad (four corners in order around it) facing `want`.
void quad(MeshPart* p, Vec3 a, Vec3 b, Vec3 c, Vec3 d, Vec3 want, u32 color, f32 tex = 4.0f) {
    Vec3 n = cross(b - a, d - a);
    if (length_sq(n) < 1e-12f) n = cross(c - b, a - b);
    n = normalize(n);
    if (dot(n, want) < 0.0f) n = -n;
    f32 la = distance(a, b), lb = distance(a, d);
    u32 i0 = vert(p, a, n, 0, 0, color), i1 = vert(p, b, n, la / tex, 0, color);
    u32 i2 = vert(p, c, n, la / tex, lb / tex, color), i3 = vert(p, d, n, 0, lb / tex, color);
    tri_facing(p, i0, i1, i2, n);
    tri_facing(p, i0, i2, i3, n);
}

// Axis-aligned-in-plan box: centre c (world, y = bottom), half sizes along dir / across, height.
void box(MeshPart* p, Vec3 c, Vec3 along, Vec3 across, f32 ha, f32 hc, f32 h0, f32 h1, u32 color) {
    Vec3 A = along * ha, C = across * hc;
    Vec3 b0 = c - A - C, b1 = c + A - C, b2 = c + A + C, b3 = c - A + C;
    Vec3 y0(0, h0, 0), y1(0, h1, 0);
    Vec3 base[4] = {b0, b1, b2, b3};
    Vec3 mid = c;
    for (int i = 0; i < 4; i++) {
        Vec3 e0 = base[i], e1 = base[(i + 1) % 4];
        Vec3 out = (e0 + e1) * 0.5f - mid;
        out.y = 0;
        quad(p, e0 + y0, e1 + y0, e1 + y1, e0 + y1, out, color);
    }
    quad(p, b0 + y1, b1 + y1, b2 + y1, b3 + y1, UP, color);
}

Vec3 at(Vec2 p, f32 y) {
    Vec3 r = track_to_world(p);
    r.y = y;
    return r;
}

struct Frame {
    Vec2 p, n;  // centre, unit right (track space)
    f32 h;
};

Frame frame_of(const TrackWorld& w, const TrackStructure& s, u32 k) {
    const TrackStructPoint& q = w.struct_pts[s.first + k];
    u32 a = k > 0 ? k - 1 : k, b = k + 1 < s.count ? k + 1 : k;
    Vec2 d = normalize(w.struct_pts[s.first + b].p - w.struct_pts[s.first + a].p);
    Frame f;
    f.p = q.p;
    f.n = right_of(d);
    f.h = q.h;
    return f;
}

// The lid beside a trench wall: from the wall top out to the land, in the terrain's own look.
void lid_quad(const TrackWorld& w, MeshPart* lid, Vec2 i0, f32 h0, Vec2 o0, Vec2 i1, f32 h1, Vec2 o1) {
    f32 g0 = terrain_height(w.terrain, o0) + 0.04f, g1 = terrain_height(w.terrain, o1) + 0.04f;
    Vec3 a = at(i0, h0), b = at(i1, h1), c = at(o1, g1), d = at(o0, g0);
    Vec3 n = normalize(cross(b - a, d - a));
    if (n.y < 0.0f) n = -n;
    u32 idx[4];
    Vec3 ps[4] = {a, b, c, d};
    Vec2 qs[4] = {i0, i1, o1, o0};
    for (int k = 0; k < 4; k++) {
        u32 col, bl;
        terrain_vertex_look(w.terrain, qs[k], n.y, &col, &bl);
        MeshVertex& v = lid->verts.push();
        v.pos = ps[k];
        v.normal = n;
        v.color = col;
        v.blend = bl;
        idx[k] = lid->verts.count - 1;
    }
    tri_facing(lid, idx[0], idx[1], idx[2], UP);
    tri_facing(lid, idx[0], idx[2], idx[3], UP);
}

void build_overpass(const TrackWorld& w, const TrackStructure& s, MeshPart* top, MeshPart* con) {
    const WhatSpec& sp = SPEC[(int)s.what];
    f32 hw = s.half_w, pw = hw + WALL_GAP;
    bool stairs = s.what == TrackStructWhat::Path;
    f32 u = 0;
    f32 last_pier = -1e30f;
    for (u32 k = 0; k + 1 < s.count; k++) {
        Frame f0 = frame_of(w, s, k), f1 = frame_of(w, s, k + 1);
        const TrackStructPoint &q0 = w.struct_pts[s.first + k], &q1 = w.struct_pts[s.first + k + 1];
        f32 len = distance(f0.p, f1.p);
        Vec3 l0 = at(f0.p - f0.n * pw, f0.h), r0 = at(f0.p + f0.n * pw, f0.h);
        Vec3 l1 = at(f1.p - f1.n * pw, f1.h), r1 = at(f1.p + f1.n * pw, f1.h);
        // Running surface (road, path or ballast) and, for railways, the rails.
        Vec3 sl0 = at(f0.p - f0.n * hw, f0.h + 0.02f), sr0 = at(f0.p + f0.n * hw, f0.h + 0.02f);
        Vec3 sl1 = at(f1.p - f1.n * hw, f1.h + 0.02f), sr1 = at(f1.p + f1.n * hw, f1.h + 0.02f);
        {
            Vec3 n = normalize(cross(sr0 - sl0, sl1 - sl0));
            if (n.y < 0.0f) n = -n;
            f32 v0 = u / 8.0f, v1 = (u + len) / 8.0f;
            u32 c = stairs ? ((k & 1) ? PATH_TOP : CONCRETE) : 0xFFFFFFFFu;
            u32 a0 = vert(top, sl0, n, 0, v0, c), b0 = vert(top, sr0, n, hw * 2 / 8.0f, v0, c);
            u32 a1 = vert(top, sl1, n, 0, v1, c), b1 = vert(top, sr1, n, hw * 2 / 8.0f, v1, c);
            tri_facing(top, a0, b0, b1, n);
            tri_facing(top, a0, b1, a1, n);
        }
        if (s.what == TrackStructWhat::Railway)
            for (int r = -1; r <= 1; r += 2) {
                f32 o = 0.75f * (f32)r;
                quad(con, at(f0.p + f0.n * (o - 0.05f), f0.h + 0.18f), at(f0.p + f0.n * (o + 0.05f), f0.h + 0.18f),
                     at(f1.p + f1.n * (o + 0.05f), f1.h + 0.18f), at(f1.p + f1.n * (o - 0.05f), f1.h + 0.18f), UP, RAIL);
            }
        // Kerb strips between the surface and the parapets.
        quad(con, sl0, l0 + Vec3(0, 0.15f, 0), l1 + Vec3(0, 0.15f, 0), sl1, UP, CONCRETE);
        quad(con, sr0, r0 + Vec3(0, 0.15f, 0), r1 + Vec3(0, 0.15f, 0), sr1, UP, CONCRETE);
        // Deck slab over the corridor and wherever the ramp is high above the land; solid ramp elsewhere.
        f32 g0 = Min(q0.ground[0], q0.ground[1]) - 0.4f, g1 = Min(q1.ground[0], q1.ground[1]) - 0.4f;
        bool deck0 = q0.level || f0.h - g0 > 4.5f, deck1 = q1.level || f1.h - g1 > 4.5f;
        f32 b0 = deck0 ? f0.h - sp.deck : g0, b1 = deck1 ? f1.h - sp.deck : g1;
        for (int sd = 0; sd < 2; sd++) {
            Vec2 o0 = f0.p + f0.n * ((sd ? 1.0f : -1.0f) * (pw + WALL_T)), o1 = f1.p + f1.n * ((sd ? 1.0f : -1.0f) * (pw + WALL_T));
            Vec2 i0 = f0.p + f0.n * ((sd ? 1.0f : -1.0f) * pw), i1 = f1.p + f1.n * ((sd ? 1.0f : -1.0f) * pw);
            Vec3 out = track_dir_to_world(f0.n * (sd ? 1.0f : -1.0f));
            // Outer face from the slab's underside (or the land) to the parapet top.
            quad(con, at(o0, b0), at(o1, b1), at(o1, f1.h + PARAPET_H), at(o0, f0.h + PARAPET_H), out, CONCRETE);
            // Parapet inner face and top.
            quad(con, at(i0, f0.h + 0.15f), at(i1, f1.h + 0.15f), at(i1, f1.h + PARAPET_H), at(i0, f0.h + PARAPET_H), -out, CONCRETE);
            quad(con, at(i0, f0.h + PARAPET_H), at(i1, f1.h + PARAPET_H), at(o1, f1.h + PARAPET_H), at(o0, f0.h + PARAPET_H), UP, CONCRETE);
        }
        if (deck0 && deck1) {
            Vec3 dl0 = at(f0.p - f0.n * (pw + WALL_T), f0.h - sp.deck), dr0 = at(f0.p + f0.n * (pw + WALL_T), f0.h - sp.deck);
            Vec3 dl1 = at(f1.p - f1.n * (pw + WALL_T), f1.h - sp.deck), dr1 = at(f1.p + f1.n * (pw + WALL_T), f1.h - sp.deck);
            quad(con, dl0, dr0, dr1, dl1, -UP, CONCRETE_DARK);
        }
        // Where slab and solid ramp meet (abutment): the ramp's end face, from the slab down to the land,
        // facing the space under the slab.
        if (deck0 != deck1) {
            const Frame& f = deck0 ? f1 : f0;
            f32 g = deck0 ? g1 : g0;
            Vec2 d(-f.n.y, f.n.x);  // along the structure
            Vec3 face = track_dir_to_world(d * (deck0 ? -1.0f : 1.0f));
            quad(con, at(f.p - f.n * (pw + WALL_T), g), at(f.p + f.n * (pw + WALL_T), g), at(f.p + f.n * (pw + WALL_T), f.h - sp.deck),
                 at(f.p - f.n * (pw + WALL_T), f.h - sp.deck), face, CONCRETE_DARK);
        }
        // Piers under the slab outside the corridor: at the ends of the level part, then every 16 m.
        bool level_end = q0.level != q1.level;
        if (deck0 && (!q0.level || level_end) && (level_end || u - last_pier >= PIER_EVERY_M)) {
            const Frame& f = q0.level ? f1 : f0;
            const TrackStructPoint& q = q0.level ? q1 : q0;
            f32 g = Min(q.ground[0], q.ground[1]) - 0.5f;
            Vec3 along = track_dir_to_world(Vec2(-f.n.y, f.n.x)), across = track_dir_to_world(f.n);
            if (f.h - sp.deck - g > 0.5f) box(con, at(f.p, g), along, across, 0.5f, pw * 0.8f, 0.0f, f.h - sp.deck - g, CONCRETE);
            last_pier = u;
        }
        u += len;
    }
}

void build_underpass(const TrackWorld& w, const TrackStructure& s, MeshPart* top, MeshPart* con, MeshPart* lid) {
    const WhatSpec& sp = SPEC[(int)s.what];
    f32 hw = s.half_w, wo = hw + WALL_GAP;
    f32 u = 0;
    for (u32 k = 0; k + 1 < s.count; k++) {
        Frame f0 = frame_of(w, s, k), f1 = frame_of(w, s, k + 1);
        const TrackStructPoint &q0 = w.struct_pts[s.first + k], &q1 = w.struct_pts[s.first + k + 1];
        f32 len = distance(f0.p, f1.p);
        bool inner = q0.level && q1.level;
        {
            Vec3 sl0 = at(f0.p - f0.n * hw, f0.h), sr0 = at(f0.p + f0.n * hw, f0.h);
            Vec3 sl1 = at(f1.p - f1.n * hw, f1.h), sr1 = at(f1.p + f1.n * hw, f1.h);
            Vec3 n = normalize(cross(sr0 - sl0, sl1 - sl0));
            if (n.y < 0.0f) n = -n;
            bool dark = inner && !s.open;
            u32 c = dark ? (0xFFFFFFFFu & 0x80FFFFFFu) : (s.what == TrackStructWhat::Path ? PATH_TOP : 0xFFFFFFFFu);
            f32 v0 = u / 8.0f, v1 = (u + len) / 8.0f;
            u32 a0 = vert(top, sl0, n, 0, v0, c), b0 = vert(top, sr0, n, hw * 2 / 8.0f, v0, c);
            u32 a1 = vert(top, sl1, n, 0, v1, c), b1 = vert(top, sr1, n, hw * 2 / 8.0f, v1, c);
            tri_facing(top, a0, b0, b1, n);
            tri_facing(top, a0, b1, a1, n);
            if (s.what == TrackStructWhat::Railway)
                for (int r = -1; r <= 1; r += 2) {
                    f32 o = 0.75f * (f32)r;
                    quad(con, at(f0.p + f0.n * (o - 0.05f), f0.h + 0.18f), at(f0.p + f0.n * (o + 0.05f), f0.h + 0.18f),
                         at(f1.p + f1.n * (o + 0.05f), f1.h + 0.18f), at(f1.p + f1.n * (o - 0.05f), f1.h + 0.18f), UP, RAIL);
                }
        }
        // Footways between the road and the walls.
        for (int sd = 0; sd < 2; sd++) {
            f32 sg = sd ? 1.0f : -1.0f;
            quad(con, at(f0.p + f0.n * (sg * hw), f0.h + 0.06f), at(f1.p + f1.n * (sg * hw), f1.h + 0.06f),
                 at(f1.p + f1.n * (sg * wo), f1.h + 0.06f), at(f0.p + f0.n * (sg * wo), f0.h + 0.06f), UP,
                 inner && !s.open ? (CONCRETE_DARK & 0x80FFFFFFu) : CONCRETE_DARK);
        }
        if ((q0.level || q1.level) && !s.open) {
            // Tunnel: walls and ceiling (dark, little ambient light), from the portal on.
            f32 ceil0 = f0.h + sp.headroom_under, ceil1 = f1.h + sp.headroom_under;
            for (int sd = 0; sd < 2; sd++) {
                f32 sg = sd ? 1.0f : -1.0f;
                Vec2 i0 = f0.p + f0.n * (sg * wo), i1 = f1.p + f1.n * (sg * wo);
                quad(con, at(i0, f0.h - 0.1f), at(i1, f1.h - 0.1f), at(i1, ceil1), at(i0, ceil0), track_dir_to_world(f0.n * -sg),
                     TUNNEL_DARK);
            }
            quad(con, at(f0.p - f0.n * wo, ceil0), at(f1.p - f1.n * wo, ceil1), at(f1.p + f1.n * wo, ceil1), at(f0.p + f0.n * wo, ceil0),
                 -UP, TUNNEL_DARK);
        }
        if (!inner) {
            // Trench walls where the land stands above the floor, with lids out to the land.
            for (int sd = 0; sd < 2; sd++) {
                f32 sg = sd ? 1.0f : -1.0f;
                f32 t0 = q0.ground[sd], t1 = q1.ground[sd];
                if (t0 - f0.h < 0.25f && t1 - f1.h < 0.25f) continue;
                t0 = Max(t0, f0.h + 0.25f) + 0.05f;
                t1 = Max(t1, f1.h + 0.25f) + 0.05f;
                Vec2 i0 = f0.p + f0.n * (sg * wo), i1 = f1.p + f1.n * (sg * wo);
                Vec2 o0 = f0.p + f0.n * (sg * (wo + WALL_T)), o1 = f1.p + f1.n * (sg * (wo + WALL_T));
                quad(con, at(i0, f0.h - 0.2f), at(i1, f1.h - 0.2f), at(i1, t1), at(i0, t0), track_dir_to_world(f0.n * -sg), CONCRETE);
                quad(con, at(i0, t0), at(i1, t1), at(o1, t1), at(o0, t0), UP, CONCRETE);
                Vec2 e0 = f0.p + f0.n * (sg * (wo + WALL_T + LID_M)), e1 = f1.p + f1.n * (sg * (wo + WALL_T + LID_M));
                lid_quad(w, lid, o0, t0, e0, o1, t1, e1);
            }
        }
        // Portal where the trench meets the level part: a headwall across, with the opening (none under a
        // bridge of the track: its deck and abutments are drawn with the track's spans).
        if (q0.level != q1.level && !s.open) {
            const Frame& f = q0.level ? f1 : f0;  // the portal stands at the trench's last point
            const TrackStructPoint& q = q0.level ? q1 : q0;
            const Frame& fin = q0.level ? f0 : f1;  // one point into the level part
            f32 lo = f.h, hi = f.h;
            track_corridor_heights(w, fin.p, &lo, &hi);
            f32 top_h = Max(Max(q.ground[0], q.ground[1]), hi) + 0.6f;
            f32 open_h = f.h + sp.headroom_under;
            top_h = Max(top_h, open_h + 0.8f);
            f32 half = wo + WALL_T + 1.2f;
            Vec3 face = track_dir_to_world(fin.p - f.p);
            face = -normalize(face);  // towards the trench
            Vec2 L0 = f.p - f.n * half, R0 = f.p + f.n * half;
            Vec2 Lo = f.p - f.n * wo, Ro = f.p + f.n * wo;
            // Left and right of the opening, and above it.
            quad(con, at(L0, f.h - 0.3f), at(Lo, f.h - 0.3f), at(Lo, top_h), at(L0, top_h), face, CONCRETE);
            quad(con, at(Ro, f.h - 0.3f), at(R0, f.h - 0.3f), at(R0, top_h), at(Ro, top_h), face, CONCRETE);
            quad(con, at(Lo, open_h), at(Ro, open_h), at(Ro, top_h), at(Lo, top_h), face, CONCRETE);
            // A cap reaching back over the tunnel to the corridor (covers the cut behind the portal).
            Vec2 back = normalize(fin.p - f.p) * 3.0f;
            quad(con, at(L0, top_h), at(R0, top_h), at(R0 + back, top_h), at(L0 + back, top_h), UP, CONCRETE);
            quad(con, at(L0, f.h - 0.3f), at(L0 + back, f.h - 0.3f), at(L0 + back, top_h), at(L0, top_h), track_dir_to_world(-f.n), CONCRETE);
            quad(con, at(R0, f.h - 0.3f), at(R0 + back, f.h - 0.3f), at(R0 + back, top_h), at(R0, top_h), track_dir_to_world(f.n), CONCRETE);
            // The bridge's parapet along the headwall's top edge: the track reads as crossing a bridge.
            Vec2 in = normalize(fin.p - f.p) * WALL_T;
            f32 ph = top_h + PARAPET_H;
            quad(con, at(L0, top_h), at(R0, top_h), at(R0, ph), at(L0, ph), face, CONCRETE);
            quad(con, at(L0 + in, top_h), at(R0 + in, top_h), at(R0 + in, ph), at(L0 + in, ph), -face, CONCRETE);
            quad(con, at(L0, ph), at(R0, ph), at(R0 + in, ph), at(L0 + in, ph), UP, CONCRETE);
        }
        u += len;
    }
}

// The track's own crossings: retaining walls along the lower road where the land beside it (the upper
// road's embankment, a cutting) rises well above its run-off, with a cap back to the land. Not in tunnels
// or on decks (they have their own walls).
void build_abutments(const TrackWorld& w, MeshPart* con, MeshPart* lid) {
    if (!w.levels.count || !w.level_leg.count) return;
    u32 segs = w.segment_count();
    for (u32 k = 0; k < segs; k++) {
        u32 i0 = k, i1 = next_pt(w, k);
        if (w.level_leg[i0] != 2 || w.level_leg[i1] != 2) continue;
        if (track_in_tunnel(w, i0) || track_in_tunnel(w, i1)) continue;
        if (w.part.count && (w.part[i0] == (u8)TrackPart::Deck || w.part[i1] == (u8)TrackPart::Deck)) continue;
        for (int sd = 0; sd < 2; sd++) {
            f32 sg = sd ? 1.0f : -1.0f;
            const TrackSide &t0 = w.side[sd][i0], &t1 = w.side[sd][i1];
            Vec2 n0 = right_of(w.dir[i0]) * sg, n1 = right_of(w.dir[i1]) * sg;
            Vec2 a0 = w.pts[i0] + n0 * (t0.outer + 0.05f), a1 = w.pts[i1] + n1 * (t1.outer + 0.05f);
            f32 h0 = terrain_height(w.terrain, a0 + n0 * 4.5f), h1 = terrain_height(w.terrain, a1 + n1 * 4.5f);
            if (h0 - t0.edge_h < 1.5f || h1 - t1.edge_h < 1.5f) continue;
            Vec3 face = track_dir_to_world(-n0);
            quad(con, at(a0, t0.edge_h - 0.3f), at(a1, t1.edge_h - 0.3f), at(a1, h1 + 0.05f), at(a0, h0 + 0.05f), face, CONCRETE);
            Vec2 b0 = a0 + n0 * WALL_T, b1 = a1 + n1 * WALL_T;
            quad(con, at(a0, h0 + 0.05f), at(a1, h1 + 0.05f), at(b1, h1 + 0.05f), at(b0, h0 + 0.05f), UP, CONCRETE);
            lid_quad(w, lid, b0, h0 + 0.05f, b0 + n0 * 4.5f, b1, h1 + 0.05f, b1 + n1 * 4.5f);
        }
    }
}

// ---------------------------------------------------------------------------------------------
// The track's own bridges and tunnels (TrackWorld::spans)

constexpr f32 PIER_MAX_SPAN = 40.0f;   // longer spans get piers in between
constexpr f32 PIER_COL = 0.6f;         // half size of a pier's columns
constexpr f32 PIER_CAP = 0.9f;         // depth of the pier's cap beam
constexpr f32 ABUT_M = 8.0f;           // an abutment reaches this far back under the road
constexpr f32 RAIL_H = 1.4f;           // deck railing above the barrier's foot
constexpr f32 LAMP_EVERY = 6.0f, LAMP_LEN = 3.5f;
constexpr u32 DECK_UNDER = rgba(132, 130, 125) & 0xC8FFFFFFu;
constexpr u32 STEEL = rgba(120, 124, 128);
constexpr u32 TUNNEL_WALL = rgba(178, 176, 168) & 0x50FFFFFFu;  // pale tiles, little ambient light
constexpr u32 TUNNEL_CEIL = rgba(70, 70, 72) & 0x40FFFFFFu;
constexpr u32 LAMP_COLOR = rgba(255, 232, 190);

bool span_pt(const TrackWorld& w, const TrackSpan& sp, i32 m, u32* out) {
    i64 n = (i64)w.pts.count, j = (i64)sp.first + m;
    if (w.closed) j = ((j % n) + n) % n;
    else if (j < 0 || j >= n) return false;
    *out = (u32)j;
    return true;
}

Vec2 side_at(const TrackWorld& w, u32 i, int sd, f32 e) { return w.pts[i] + right_of(w.dir[i]) * ((sd ? 1.0f : -1.0f) * e); }

// Where a pier's footprint (radius r around q) would stand in the way of what passes under the deck at
// height deck_h: another leg of the track (its corridor) or a road, railway or path of a structure.
bool pier_blocked(const TrackWorld& w, Vec2 q, f32 r, f32 deck_h) {
    if (corridor_at(w, q, r + 0.3f, nullptr, nullptr, deck_h - 3.0f)) return true;
    for (const TrackStructure& s : w.structures) {
        if (distance(s.pos, q) > 400.0f) continue;
        f32 keep = s.half_w + WALL_GAP + WALL_T + 1.0f + r;
        for (u32 k = 0; k < s.count; k++)
            if (length_sq(w.struct_pts[s.first + k].p - q) < keep * keep) return true;
    }
    return false;
}

void build_deck(const TrackWorld& w, const TrackSpan& sp, MeshPart* con) {
    if (sp.count < 2) return;
    // Underside and fascias.
    f32 u = 0;
    Array<f32> us;
    us.resize(sp.count);
    for (u32 m = 0; m < sp.count; m++) {
        u32 i, j;
        span_pt(w, sp, (i32)m, &i);
        us[m] = u;
        if (m + 1 < sp.count && span_pt(w, sp, (i32)m + 1, &j)) u += distance(w.pts[i], w.pts[j]);
    }
    f32 total = u;
    for (u32 m = 0; m + 1 < sp.count; m++) {
        u32 i0, i1;
        span_pt(w, sp, (i32)m, &i0);
        span_pt(w, sp, (i32)m + 1, &i1);
        f32 b0 = w.height[i0] - TRACK_DECK_T, b1 = w.height[i1] - TRACK_DECK_T;
        Vec2 l0 = side_at(w, i0, 0, w.side[0][i0].outer), r0 = side_at(w, i0, 1, w.side[1][i0].outer);
        Vec2 l1 = side_at(w, i1, 0, w.side[0][i1].outer), r1 = side_at(w, i1, 1, w.side[1][i1].outer);
        quad(con, at(l0, b0), at(r0, b0), at(r1, b1), at(l1, b1), -UP, DECK_UNDER);
        for (int sd = 0; sd < 2; sd++) {
            const TrackSide &t0 = w.side[sd][i0], &t1 = w.side[sd][i1];
            Vec2 o0 = sd ? r0 : l0, o1 = sd ? r1 : l1;
            Vec3 out = track_dir_to_world(right_of(w.dir[i0]) * (sd ? 1.0f : -1.0f));
            quad(con, at(o0, b0), at(o1, b1), at(o1, t0.edge_h + 0.15f + (t1.edge_h - t0.edge_h)), at(o0, t0.edge_h + 0.15f), out, CONCRETE);
            // Railing on top of the barrier: a steel rail on posts.
            if (t0.wall <= 0.0f || t1.wall <= 0.0f) continue;
            f32 e0 = t0.wall + TRACK_WALL_T * 0.5f, e1 = t1.wall + TRACK_WALL_T * 0.5f;
            f32 f0 = track_side_height(w, i0, sd, t0.wall), f1 = track_side_height(w, i1, sd, t1.wall);
            Vec2 p0 = side_at(w, i0, sd, e0), p1 = side_at(w, i1, sd, e1);
            Vec2 a = right_of(w.dir[i0]) * 0.04f;
            quad(con, at(p0 + a, f0 + RAIL_H - 0.1f), at(p1 + a, f1 + RAIL_H - 0.1f), at(p1 + a, f1 + RAIL_H), at(p0 + a, f0 + RAIL_H), out, STEEL);
            quad(con, at(p0 - a, f0 + RAIL_H - 0.1f), at(p1 - a, f1 + RAIL_H - 0.1f), at(p1 - a, f1 + RAIL_H), at(p0 - a, f0 + RAIL_H), -out, STEEL);
            quad(con, at(p0 - a, f0 + RAIL_H), at(p1 - a, f1 + RAIL_H), at(p1 + a, f1 + RAIL_H), at(p0 + a, f0 + RAIL_H), UP, STEEL);
            if ((m & 1) == 0) {
                Vec3 along = track_dir_to_world(w.dir[i0]), across = track_dir_to_world(right_of(w.dir[i0]));
                box(con, at(p0, f0 + TRACK_WALL_H), along, across, 0.04f, 0.04f, 0.0f, RAIL_H - TRACK_WALL_H - 0.1f, STEEL);
            }
        }
    }
    // Abutments at both ends: a block under the road from the span's end back ABUT_M into the embankment,
    // its front facing the open span.
    for (int end = 0; end < 2; end++) {
        i32 m0 = end ? (i32)sp.count - 1 : 0, dir = end ? 1 : -1;
        u32 f;
        span_pt(w, sp, m0, &f);
        Vec3 face = track_dir_to_world(w.dir[f] * (f32)(-dir));
        f32 g = 1e30f;
        for (int sd = 0; sd < 2; sd++)
            for (f32 e = 0.0f; e <= w.side[sd][f].outer; e += 2.0f) g = Min(g, terrain_height(w.terrain, side_at(w, f, sd, e)));
        g = Min(g, w.height[f] - TRACK_DECK_T) - 0.5f;
        Vec2 L = side_at(w, f, 0, w.side[0][f].outer), R = side_at(w, f, 1, w.side[1][f].outer);
        quad(con, at(L, g), at(R, g), at(R, w.height[f] - TRACK_DECK_T), at(L, w.height[f] - TRACK_DECK_T), face, CONCRETE);
        // Wing walls along the sides.
        u32 a = f;
        f32 back = 0;
        for (i32 k = 1; back < ABUT_M; k++) {
            u32 b;
            if (!span_pt(w, sp, m0 + dir * k, &b)) break;
            for (int sd = 0; sd < 2; sd++) {
                Vec2 pa = side_at(w, a, sd, w.side[sd][a].outer), pb = side_at(w, b, sd, w.side[sd][b].outer);
                f32 ga = Min(terrain_height(w.terrain, pa), w.side[sd][a].edge_h) - 0.5f, gb = Min(terrain_height(w.terrain, pb), w.side[sd][b].edge_h) - 0.5f;
                if (a == f) ga = g;
                Vec3 out = track_dir_to_world(right_of(w.dir[a]) * (sd ? 1.0f : -1.0f));
                quad(con, at(pa, ga), at(pb, gb), at(pb, w.side[sd][b].edge_h + 0.15f), at(pa, w.side[sd][a].edge_h + 0.15f), out, CONCRETE);
            }
            back += distance(w.pts[a], w.pts[b]);
            a = b;
        }
    }
    // Piers: none in the clearance of what passes under; supports at most PIER_MAX_SPAN apart where
    // possible (else the span is longer).
    if (total <= PIER_MAX_SPAN) return;
    Array<u8> ok;
    ok.resize(sp.count);
    for (u32 m = 0; m < sp.count; m++) {
        u32 i;
        span_pt(w, sp, (i32)m, &i);
        ok[m] = 0;
        if (us[m] < 6.0f || total - us[m] < 6.0f) continue;
        f32 under = w.height[i] - TRACK_DECK_T - PIER_CAP;
        f32 off = Min(w.side[0][i].outer, w.side[1][i].outer) - 1.6f;
        bool good = off > 1.0f;
        for (int sd = 0; sd < 2 && good; sd++) {
            Vec2 c = side_at(w, i, sd, off);
            good = !pier_blocked(w, c, PIER_COL * 1.5f, w.height[i]) && terrain_height(w.terrain, c) < under - 1.0f;
        }
        good = good && !pier_blocked(w, w.pts[i], PIER_COL, w.height[i]);
        ok[m] = good ? 1 : 0;
    }
    f32 last = 0;
    for (;;) {
        if (total - last <= PIER_MAX_SPAN) break;
        i32 pick = -1;
        for (u32 m = 0; m < sp.count; m++)
            if (ok[m] && us[m] > last + 8.0f && us[m] <= last + PIER_MAX_SPAN) pick = (i32)m;  // the farthest
        if (pick < 0)
            for (u32 m = 0; m < sp.count && pick < 0; m++)
                if (ok[m] && us[m] > last + PIER_MAX_SPAN) pick = (i32)m;  // the next one: a longer span
        if (pick < 0) break;
        u32 i;
        span_pt(w, sp, pick, &i);
        last = us[(u32)pick];
        f32 top = w.height[i] - TRACK_DECK_T;
        f32 off = Min(w.side[0][i].outer, w.side[1][i].outer) - 1.6f;
        Vec3 along = track_dir_to_world(w.dir[i]), across = track_dir_to_world(right_of(w.dir[i]));
        for (int sd = 0; sd < 2; sd++) {
            Vec2 c = side_at(w, i, sd, off);
            f32 g = terrain_height(w.terrain, c) - 0.5f;
            box(con, at(c, g), along, across, PIER_COL, PIER_COL, 0.0f, top - PIER_CAP - g, CONCRETE);
        }
        f32 cap = Min(w.side[0][i].outer, w.side[1][i].outer) - 0.4f;
        box(con, at(w.pts[i], top - PIER_CAP), along, across, 0.7f, cap, 0.0f, PIER_CAP - 0.02f, CONCRETE);
    }
}

void build_tunnel(const TrackWorld& w, const TrackSpan& sp, MeshPart* con, MeshPart* lamp, MeshPart* lid) {
    if (sp.count < 2) return;
    f32 hw = w.half_width;
    auto wall_e = [&](u32 i, int sd) {
        const TrackSide& t = w.side[sd][i];
        return t.wall > 0.0f ? t.wall + TRACK_WALL_T : hw + TRACK_KERB_W + TRACK_TUNNEL_SIDE + TRACK_WALL_T;
    };
    f32 u = 0;
    for (u32 m = 0; m + 1 < sp.count; m++) {
        u32 i0, i1;
        span_pt(w, sp, (i32)m, &i0);
        span_pt(w, sp, (i32)m + 1, &i1);
        f32 len = distance(w.pts[i0], w.pts[i1]);
        f32 c0 = w.height[i0] + TRACK_TUNNEL_HEADROOM, c1 = w.height[i1] + TRACK_TUNNEL_HEADROOM;
        Vec2 e[2][2];
        for (int sd = 0; sd < 2; sd++) {
            f32 ea = wall_e(i0, sd), eb = wall_e(i1, sd);
            e[sd][0] = side_at(w, i0, sd, ea);
            e[sd][1] = side_at(w, i1, sd, eb);
            Vec3 in = track_dir_to_world(right_of(w.dir[i0]) * (sd ? -1.0f : 1.0f));
            f32 f0 = track_side_height(w, i0, sd, ea) - 0.1f, f1 = track_side_height(w, i1, sd, eb) - 0.1f;
            quad(con, at(e[sd][0], f0), at(e[sd][1], f1), at(e[sd][1], c1), at(e[sd][0], c0), in, TUNNEL_WALL, 2.0f);
            // A concrete walkway from the road's edge to the wall (no grass under the roof).
            f32 ka = hw + 0.05f;
            if (ea > ka + 0.2f && eb > ka + 0.2f) {
                Vec2 k0 = side_at(w, i0, sd, ka), k1 = side_at(w, i1, sd, ka);
                f32 g0 = Max(track_side_height(w, i0, sd, ka), f0 + 0.1f) + 0.05f;
                f32 g1 = Max(track_side_height(w, i1, sd, ka), f1 + 0.1f) + 0.05f;
                quad(con, at(k0, g0), at(k1, g1), at(e[sd][1], g1), at(e[sd][0], g0), UP, TUNNEL_WALL);
            }
            // Roof over the tunnel and a slope of land from its edge down / up to the ground.
            Vec2 r0 = side_at(w, i0, sd, ea + 0.6f), r1 = side_at(w, i1, sd, eb + 0.6f);
            Vec3 out = -in;
            quad(con, at(r0, c0), at(r1, c1), at(r1, c1 + 0.6f), at(r0, c0 + 0.6f), out, CONCRETE);
            Vec2 o0 = side_at(w, i0, sd, ea + 0.6f + LID_M), o1 = side_at(w, i1, sd, eb + 0.6f + LID_M);
            lid_quad(w, lid, r0, c0 + 0.6f, o0, r1, c1 + 0.6f, o1);
        }
        quad(con, at(e[0][0], c0), at(e[1][0], c0), at(e[1][1], c1), at(e[0][1], c1), -UP, TUNNEL_CEIL);
        Vec2 t0 = side_at(w, i0, 0, wall_e(i0, 0) + 0.6f), t1 = side_at(w, i1, 0, wall_e(i1, 0) + 0.6f);
        Vec2 s0 = side_at(w, i0, 1, wall_e(i0, 1) + 0.6f), s1 = side_at(w, i1, 1, wall_e(i1, 1) + 0.6f);
        quad(con, at(t0, c0 + 0.6f), at(s0, c0 + 0.6f), at(s1, c1 + 0.6f), at(t1, c1 + 0.6f), UP, CONCRETE);
        // Two strips of lights along the ceiling.
        if (fmodf(u, LAMP_EVERY) < LAMP_LEN)
            for (int sd = 0; sd < 2; sd++) {
                f32 off = hw * 0.45f * (sd ? 1.0f : -1.0f);
                Vec2 a0 = w.pts[i0] + right_of(w.dir[i0]) * (off - 0.18f), b0 = w.pts[i0] + right_of(w.dir[i0]) * (off + 0.18f);
                Vec2 a1 = w.pts[i1] + right_of(w.dir[i1]) * (off - 0.18f), b1 = w.pts[i1] + right_of(w.dir[i1]) * (off + 0.18f);
                quad(lamp, at(a0, c0 - 0.06f), at(b0, c0 - 0.06f), at(b1, c1 - 0.06f), at(a1, c1 - 0.06f), -UP, LAMP_COLOR);
            }
        u += len;
    }
    // Portals: a headwall across the whole run-off at both ends, with the opening.
    for (int end = 0; end < 2; end++) {
        i32 m0 = end ? (i32)sp.count - 1 : 0;
        u32 f;
        span_pt(w, sp, m0, &f);
        Vec2 fwd = w.dir[f] * (end ? 1.0f : -1.0f);
        Vec3 face = track_dir_to_world(fwd);
        f32 h = w.height[f], top = h + TRACK_TUNNEL_HEADROOM + 1.0f;
        f32 el = wall_e(f, 0), er = wall_e(f, 1);
        f32 ol = Max(w.side[0][f].outer, el + 1.0f) + 0.6f, orr = Max(w.side[1][f].outer, er + 1.0f) + 0.6f;
        Vec2 L0 = side_at(w, f, 0, ol), Lo = side_at(w, f, 0, el), Ro = side_at(w, f, 1, er), R0 = side_at(w, f, 1, orr);
        f32 bot = h - 0.6f;
        quad(con, at(L0, bot), at(Lo, bot), at(Lo, top), at(L0, top), face, CONCRETE);
        quad(con, at(Ro, bot), at(R0, bot), at(R0, top), at(Ro, top), face, CONCRETE);
        quad(con, at(Lo, h + TRACK_TUNNEL_HEADROOM), at(Ro, h + TRACK_TUNNEL_HEADROOM), at(Ro, top), at(Lo, top), face, CONCRETE);
        Vec2 back = -fwd * 0.8f;
        quad(con, at(L0, top), at(R0, top), at(R0 + back, top), at(L0 + back, top), UP, CONCRETE);
        quad(con, at(L0, bot), at(L0 + back, bot), at(L0 + back, top), at(L0, top), track_dir_to_world(right_of(fwd) * -1.0f), CONCRETE);
        quad(con, at(R0, bot), at(R0 + back, bot), at(R0 + back, top), at(R0, top), track_dir_to_world(right_of(fwd)), CONCRETE);
    }
}

}  // namespace

void track_structures_mesh(const TrackWorld& w, MeshData* out) {
    bool abut = w.levels.count > 0;
    bool any_tunnel = false;
    for (const TrackSpan& sp : w.spans) any_tunnel = any_tunnel || sp.part == TrackPart::Tunnel;
    if (!w.structures.count && !abut && !w.spans.count) return;
    bool any_road = false, any_path = false, any_rail = false;
    for (const TrackStructure& s : w.structures) {
        any_road = any_road || s.what == TrackStructWhat::Road || s.what == TrackStructWhat::PitLane;
        any_path = any_path || s.what == TrackStructWhat::Path;
        any_rail = any_rail || s.what == TrackStructWhat::Railway;
    }
    // Create every part first: MeshData::part() may move the array.
    out->part(MeshMaterial::Plain);
    out->part(MeshMaterial::Terrain);
    if (any_road) out->part(MeshMaterial::Asphalt);
    if (any_rail) out->part(MeshMaterial::Gravel);
    if (any_tunnel) out->part(MeshMaterial::Lamp);
    MeshPart* con = out->part(MeshMaterial::Plain);
    MeshPart* lamp = any_tunnel ? out->part(MeshMaterial::Lamp) : nullptr;
    MeshPart* lid = out->part(MeshMaterial::Terrain);
    MeshPart* road = any_road ? out->part(MeshMaterial::Asphalt) : nullptr;
    MeshPart* rail = any_rail ? out->part(MeshMaterial::Gravel) : nullptr;
    (void)any_path;
    for (const TrackStructure& s : w.structures) {
        MeshPart* top = s.what == TrackStructWhat::Railway ? rail : s.what == TrackStructWhat::Path ? con : road;
        if (s.kind == TrackStructKind::Overpass) build_overpass(w, s, top, con);
        else build_underpass(w, s, top, con, lid);
    }
    if (abut) build_abutments(w, con, lid);
    for (const TrackSpan& sp : w.spans) {
        if (sp.part == TrackPart::Deck) build_deck(w, sp, con);
        else build_tunnel(w, sp, con, lamp, lid);
    }
}
