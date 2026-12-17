// Banked corners: see track_banking.h.
#include "track_banking.h"

#include "../../engine/io/json.h"
#include "track_world.h"

namespace {

constexpr f32 RAMP_MIN_M = 15.0f;
constexpr f32 RAMP_MAX_M = 80.0f;
constexpr f32 RAMP_PER_DEG_M = 2.0f;  // steep banks twist in over a longer run (edge grade below ~10 %)
constexpr f32 BIND_EXTRA_M = 30.0f;

// a - b on a loop of length L, in [-L/2, L/2); plain difference on open lines.
f32 wrap_diff(f32 a, f32 b, f32 L, bool closed) {
    f32 d = a - b;
    if (!closed || L <= 0.0f) return d;
    d = fmodf(d, L);
    if (d >= L * 0.5f) d -= L;
    if (d < -L * 0.5f) d += L;
    return d;
}

// Weight (0..1) of a span [a, a + len] with cosine ramps of length ramp, at lap distance s. On a loop
// the span may wrap past the line (and be longer than half the lap).
f32 span_weight(f32 s, f32 a, f32 len, f32 ramp, f32 L, bool closed) {
    f32 out;
    if (closed && L > 0.0f) {
        f32 x = fmodf(s - a, L);
        if (x < 0.0f) x += L;
        out = x <= len ? 0.0f : Min(x - len, L - x);
    } else {
        f32 x = s - a;
        out = x < 0.0f ? -x : (x > len ? x - len : 0.0f);
    }
    if (out <= 0.0f) return 1.0f;
    if (out >= ramp) return 0.0f;
    return 0.5f + 0.5f * cosf(PI * out / ramp);
}

f32 ramp_for(f32 len, f32 deg) { return Clamp(Max(len * 0.5f, fabsf(deg) * RAMP_PER_DEG_M), RAMP_MIN_M, RAMP_MAX_M); }

// Merges one signed contribution: per sign the largest magnitude.
struct SignedMax {
    f32 pos = 0, neg = 0;
    void add(f32 v) {
        if (v > pos) pos = v;
        if (v < neg) neg = v;
    }
    f32 value() const { return pos + neg; }
};

// Turn direction over [a, b] (lap distances) from the shape's curvature: +1 left, -1 right.
f32 span_dir(const TrackShape& sh, f32 a, f32 b) {
    f64 sum = 0;
    u32 n = sh.pts.count;
    for (u32 i = 0; i < n; i++) {
        f32 s = sh.cum[i];
        if (span_weight(s, a, b - a, 0.0f, sh.length, sh.closed) >= 1.0f) sum += sh.curv[i];
    }
    return sum >= 0.0 ? 1.0f : -1.0f;
}

}  // namespace

f32 track_auto_camber_deg(const Corner& c) {
    return TRACK_CAMBER_DEG * saturate(1.0f - c.min_radius / TRACK_CAMBER_FADE_R);
}

i32 track_bank_corner(const TrackShape& shape, const TrackBank& b) {
    if (b.half > 0.0f || !shape.corners.count || shape.length <= 0.0f) return -1;
    f32 at = b.at * shape.length;
    i32 best = -1;
    f32 bd = 0;
    for (u32 k = 0; k < shape.corners.count; k++) {
        const Corner& c = shape.corners[k];
        f32 d = fabsf(wrap_diff(at, c.s_apex, shape.length, shape.closed));
        if (best < 0 || d < bd) {
            best = (i32)k;
            bd = d;
        }
    }
    const Corner& c = shape.corners[(u32)best];
    return bd <= (c.s_end - c.s_start) * 0.5f + BIND_EXTRA_M ? best : -1;
}

i32 track_bank_find(const TrackDoc& doc, const TrackShape& shape, u32 corner) {
    for (u32 i = 0; i < doc.banks.count; i++)
        if (track_bank_corner(shape, doc.banks[i]) == (i32)corner) return (i32)i;
    return -1;
}

void track_bank_set(TrackDoc* doc, const TrackShape& shape, u32 corner, f32 deg) {
    if (corner >= shape.corners.count || shape.length <= 0.0f) return;
    i32 i = track_bank_find(*doc, shape, corner);
    if (i >= 0) {
        for (u32 k = (u32)i; k + 1 < doc->banks.count; k++) doc->banks[k] = doc->banks[k + 1];
        doc->banks.resize(doc->banks.count - 1);
    }
    if (deg != 0.0f && isfinite(deg)) {
        f32 apex = shape.corners[corner].s_apex;
        if (shape.closed) apex = fmodf(apex, shape.length);
        TrackBank b;
        b.at = Clamp(apex / shape.length, 0.0f, 0.9999f);
        b.deg = deg;
        doc->banks.push(b);
    }
    track_banks_sanitize(&doc->banks);
}

void track_bank_build(TrackWorld* wp, const TrackDoc& doc, const TrackShape& shape) {
    TrackWorld& w = *wp;
    u32 n = w.pts.count;
    w.bank.resize(n);
    f32 L = w.length;
    Array<SignedMax> automatic, given;
    Array<f32> weight;
    automatic.resize(n);
    given.resize(n);
    weight.resize(n);
    for (u32 i = 0; i < n; i++) {
        automatic[i] = SignedMax();
        given[i] = SignedMax();
        weight[i] = 0.0f;
    }
    // Calls fn(i, weight) for the points within a span and its ramps (the points are evenly spaced, so
    // only a window of indices is visited; span_weight decides).
    f32 spacing = n > 1 ? (w.closed ? L / (f32)n : (w.cum[n - 1] - w.cum[0]) / (f32)(n - 1)) : 1.0f;
    auto each_near = [&](f32 a, f32 len, f32 ramp, auto&& fn) {
        i64 i0 = (i64)floorf((a - ramp + w.s0) / spacing) - 3, i1 = (i64)ceilf((a + len + ramp + w.s0) / spacing) + 3;
        if (i1 - i0 >= (i64)n) i0 = 0, i1 = (i64)n - 1;
        for (i64 k = i0; k <= i1; k++) {
            i64 i = k;
            if (w.closed) i = ((k % (i64)n) + (i64)n) % (i64)n;
            else if (k < 0 || k >= (i64)n) continue;
            f32 s = w.cum[(u32)i] - w.s0;
            if (!w.closed && (s < 0.0f || s > L)) continue;  // no corners on the rally extensions
            f32 wt = span_weight(s, a, len, ramp, L, w.closed);
            if (wt > 0.0f) fn((u32)i, wt);
        }
    };

    // Automatic camber on every corner.
    for (const Corner& c : shape.corners) {
        f32 deg = track_auto_camber_deg(c);
        if (deg <= 0.0f) continue;
        f32 len = c.s_end - c.s_start, ramp = ramp_for(len, deg);
        each_near(c.s_start, len, ramp, [&](u32 i, f32 k) { automatic[i].add(deg * k * (f32)c.dir); });
    }
    // The document's banked corners.
    for (const TrackBank& b : doc.banks) {
        f32 a, len, dir;
        if (b.half > 0.0f) {
            a = b.at * L - b.half;
            len = b.half * 2.0f;
            if (w.closed && a < 0.0f) a += L;
            dir = span_dir(shape, a, a + len);
        } else {
            i32 k = track_bank_corner(shape, b);
            if (k < 0) continue;
            const Corner& c = shape.corners[(u32)k];
            a = c.s_start;
            len = c.s_end - c.s_start;
            dir = (f32)c.dir;
        }
        f32 ramp = ramp_for(len, b.deg);
        each_near(a, len, ramp, [&](u32 i, f32 k) {
            given[i].add(b.deg * k * dir);
            weight[i] = Max(weight[i], k);
        });
    }

    // Fade out towards the crossings' ramp zones: distance (along the line) to the nearest zone point.
    Array<f32> fade;
    fade.resize(n);
    for (u32 i = 0; i < n; i++) fade[i] = 1e30f;
    bool any_zone = false;
    for (u32 i = 0; i < n; i++)
        if (w.level_zone.count == n && w.level_zone[i]) fade[i] = 0.0f, any_zone = true;
    if (any_zone) {
        u32 passes = w.closed ? 2 : 1;
        for (u32 p = 0; p < passes * n; p++) {
            u32 i = p % n, j = (p + 1) % n;
            if (!w.closed && p + 1 >= n) break;
            fade[j] = Min(fade[j], fade[i] + (w.cum[i + 1] - w.cum[i]));
        }
        for (u32 p = 0; p < passes * n; p++) {
            u32 j = n - 1 - (p % n), i = j == 0 ? n - 1 : j - 1;
            if (!w.closed && j == 0) continue;
            fade[i] = Min(fade[i], fade[j] + (w.cum[i + 1] - w.cum[i]));
        }
    }

    for (u32 i = 0; i < n; i++) {
        f32 deg = automatic[i].value() * (1.0f - weight[i]) + given[i].value();
        deg = Clamp(deg, -TRACK_BANK_MAX_DEG, TRACK_BANK_MAX_DEG);
        if (any_zone) {
            f32 t = saturate(fade[i] / TRACK_BANK_CROSS_FADE_M);
            deg *= t * t * (3.0f - 2.0f * t);
        }
        w.bank[i] = deg * DEG_TO_RAD;
    }
}

u32 track_banking_from_json(Str text, Str id, f32 length_m, TrackDoc* doc) {
    json::Doc jd;
    if (!json::parse(&jd, text) || !jd.root || !jd.root->is_object()) return 0;
    if (!str_eq(json::get_str(jd.root, "format", ""), "drawit-banking")) return 0;
    const json::Value* circuits = json::get_array(jd.root, "circuits");
    for (const json::Value* c = circuits ? circuits->first : nullptr; c; c = c->next) {
        if (!str_eq(json::get_str(c, "id", ""), id)) continue;
        f32 layout = json::get_f32(c, "layout_length_m", length_m);
        if (!(layout > 0.0f) || !(length_m > 0.0f)) return 0;
        f32 scale = length_m / layout;
        u32 added = 0;
        const json::Value* corners = json::get_array(c, "corners");
        for (const json::Value* k = corners ? corners->first : nullptr; k; k = k->next) {
            f32 from = json::get_f32(k, "from_m", -1.0f), to = json::get_f32(k, "to_m", -1.0f);
            f32 deg = json::get_f32(k, "deg", 0.0f);
            if (!(from >= 0.0f) || !(to > from) || !(to - from < layout * 0.5f) || deg == 0.0f) continue;
            TrackBank b;
            b.at = (from + to) * 0.5f / layout;
            b.half = (to - from) * 0.5f * scale;
            b.deg = deg;
            doc->banks.push(b);
            added++;
        }
        track_banks_sanitize(&doc->banks);
        return added;
    }
    return 0;
}
