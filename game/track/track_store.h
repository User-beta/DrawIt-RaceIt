// The player's own tracks: <save folder>/tracks/*.drawit.
#pragma once

#include "track_doc.h"

struct SavedTrack {
    StrBuf file;     // file name inside the tracks folder, e.g. "My circuit.drawit"
    StrBuf name;     // name stored in the file
    TrackKind kind = TrackKind::Circuit;
    f32 length_m = 0;
    i64 mtime = 0;
};

// Lists the readable saved tracks, newest first.
void track_store_list(Array<SavedTrack>* out);
// Saves under a file name made from doc.name (characters not allowed in file names removed, "Track"
// when empty). If `file` is not empty that file is overwritten instead; otherwise a new unique name
// ("Name.drawit", "Name 2.drawit", ...) is chosen. The used file name is written back to *file.
bool track_store_save(const TrackDoc& doc, StrBuf* file);
bool track_store_load(Str file, TrackDoc* doc);
bool track_store_delete(Str file);
