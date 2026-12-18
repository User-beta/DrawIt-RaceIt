// Test helper: loads a built-in circuit and its detail file from the source tree, as the game drives it.
#pragma once

#include "../engine/io/json.h"
#include "../game/track/circuit_detail.h"
#include "../game/track/track_banking.h"
#include "../game/track/track_doc.h"
#include "../game/track/track_structures.h"

#include <stdio.h>

inline bool test_read_file(const char* path, StrBuf* out) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    char buf[65536];
    size_t n;
    out->clear();
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out->append(Str(buf, n));
    fclose(f);
    return true;
}

// The circuit's own tunnels (data/tracks/world/tunnels.json), metres along its layout line.
inline u32 test_load_tunnels(const char* id, Array<Vec2>* out) {
    out->clear();
    StrBuf text;
    StrBuf path = str_format("%s/data/tracks/world/tunnels.json", DRAWIT_SOURCE_DIR);
    if (!test_read_file(path.c_str(), &text)) return 0;
    return track_tunnels_from_json(text.str(), Str(id), out);
}

// A built-in circuit as the game drives it (game/screens/drive_screen.cpp drive_circuit_doc): the
// layout's points thinned to the control-point limit, no smoothing, at the layout's length, with its
// banked corners (data/tracks/world/banking.json).
inline bool test_load_circuit(const char* id, TrackDoc* doc, Array<f32>* cum, CircuitDetail* detail) {
    StrBuf text;
    StrBuf path = str_format("%s/data/tracks/world/%s.json", DRAWIT_SOURCE_DIR, id);
    if (!test_read_file(path.c_str(), &text)) return false;
    json::Doc jd;
    if (!json::parse(&jd, text.str())) return false;
    Array<Vec2> pts;
    const json::Value* arr = json::get_array(jd.root, "points");
    for (const json::Value* p = arr ? arr->first : nullptr; p; p = p->next)
        pts.push(Vec2((f32)json::at(p, 0)->number, (f32)json::at(p, 1)->number));
    if (pts.count < 3) return false;
    cum->resize(pts.count + 1);
    (*cum)[0] = 0;
    for (u32 i = 0; i < pts.count; i++) (*cum)[i + 1] = (*cum)[i] + distance(pts[i], pts[(i + 1) % pts.count]);
    f32 len = (*cum)[pts.count];
    *doc = TrackDoc();
    doc->kind = TrackKind::Circuit;
    doc->length_m = len;
    doc->width_m = Clamp(json::get_f32(jd.root, "width_m", 13), 8.0f, 20.0f);
    doc->smoothing = 0;
    f32 spacing = Max(len / (f32)(TRACK_MAX_CTRL - 20), 10.0f), next = 0;
    for (u32 i = 0; i < pts.count; i++) {
        if (i == 0 || (*cum)[i] >= next) {
            doc->ctrl.push(pts[i]);
            next = (*cum)[i] + spacing;
        }
        if (doc->ctrl.count >= TRACK_MAX_CTRL) break;
    }
    while (doc->ctrl.count > 3 && distance(doc->ctrl[doc->ctrl.count - 1], doc->ctrl[0]) < spacing * 0.5f) doc->ctrl.count--;
    path = str_format("%s/data/tracks/world/banking.json", DRAWIT_SOURCE_DIR);
    if (test_read_file(path.c_str(), &text)) track_banking_from_json(text.str(), Str(id), len, doc);
    path = str_format("%s/data/tracks/world/detail/%s.json", DRAWIT_SOURCE_DIR, id);
    if (!test_read_file(path.c_str(), &text)) return false;
    StrBuf err;
    return circuit_detail_parse(text.str(), detail, &err);
}

