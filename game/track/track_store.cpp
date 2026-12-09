// The player's own tracks: one .drawit (JSON) file per track in <save folder>/tracks.
#include "track_store.h"

#include "../../engine/platform.h"

namespace {

constexpr usize FILE_BASE_MAX = 60;  // bytes of UTF-8 before ".drawit"
constexpr const char* EXTENSION = ".drawit";

StrBuf tracks_dir() {
    StrBuf p = str_copy(plat::user_data_dir());
    p.append("/tracks");
    return p;
}

StrBuf track_path(Str file) {
    StrBuf p = tracks_dir();
    p.append("/");
    p.append(file);
    return p;
}

bool has_extension(Str file) {
    usize n = strlen(EXTENSION);
    return file.len > n && str_eq_nocase(str_sub(file, file.len - n), EXTENSION);
}

// Characters that file systems (Windows above all) do not allow in a file name.
bool char_forbidden(u8 c) {
    if (c < 32 || c == 127) return true;
    return strchr("\\/:*?\"<>|", (char)c) != nullptr;
}

// A file name handed to load / delete / save must stay inside the tracks folder.
bool file_name_ok(Str file) {
    if (!has_extension(file) || file.len > 255) return false;
    for (usize i = 0; i < file.len; i++)
        if (char_forbidden((u8)file.ptr[i])) return false;
    return file.ptr[0] != '.';
}

// Names Windows keeps for devices, even with an extension ("CON.drawit").
bool reserved_name(Str s) {
    const char* fixed[] = {"CON", "PRN", "AUX", "NUL"};
    for (const char* f : fixed)
        if (str_eq_nocase(s, f)) return true;
    if (s.len == 4 && s.ptr[3] >= '1' && s.ptr[3] <= '9') {
        Str head = str_sub(s, 0, 3);
        if (str_eq_nocase(head, "COM") || str_eq_nocase(head, "LPT")) return true;
    }
    return false;
}

bool trim_char(char c) { return c == ' ' || c == '.' || c == '\t'; }

// The part of the file name before the extension, made from the track name.
void file_base_from_name(Str name, StrBuf* out) {
    StrBuf clean;
    for (usize i = 0; i < name.len; i++) {
        u8 c = (u8)name.ptr[i];
        if (!char_forbidden(c)) clean.append_char((char)c);
    }
    Str s = clean.str();
    // Cut to the byte limit without splitting a UTF-8 character.
    if (s.len > FILE_BASE_MAX) {
        usize n = FILE_BASE_MAX;
        while (n > 0 && ((u8)s.ptr[n] & 0xC0) == 0x80) n--;
        s = str_sub(s, 0, n);
    }
    // Leading dots would hide the file; trailing dots and spaces are dropped by Windows.
    while (s.len && trim_char(s.ptr[0])) s = str_sub(s, 1);
    while (s.len && trim_char(s.ptr[s.len - 1])) s.len--;
    if (s.len == 0) s = "Track";
    out->set(s);
    if (reserved_name(s)) out->append("_");
}

// "Name.drawit", or "Name 2.drawit", "Name 3.drawit"... when taken.
void unique_file_name(Str base, StrBuf* out) {
    out->set(base);
    out->append(EXTENSION);
    for (u32 k = 2; k < 100000 && plat::file_exists(track_path(out->str()).str()); k++) {
        out->set(base);
        out->appendf(" %u", k);
        out->append(EXTENSION);
    }
}

// Newest first; equal times fall back to the file name so the order is always the same.
bool listed_before(const SavedTrack& a, const SavedTrack& b) {
    if (a.mtime != b.mtime) return a.mtime > b.mtime;
    return strcmp(a.file.c_str(), b.file.c_str()) < 0;
}

}  // namespace

void track_store_list(Array<SavedTrack>* out) {
    out->clear();
    Array<StrBuf> names;
    if (!plat::dir_list(tracks_dir().str(), &names)) return;
    for (const StrBuf& n : names) {
        if (!file_name_ok(n.str())) continue;
        StrBuf path = track_path(n.str());
        StrBuf text;
        TrackDoc doc;
        if (!plat::file_read_text(path.str(), &text) || !track_from_json(text.str(), &doc)) continue;
        SavedTrack& s = out->push();
        s.file.set(n.str());
        s.name.set(doc.name.str());
        s.kind = doc.kind;
        s.length_m = doc.length_m;
        s.mtime = plat::file_mtime(path.str());
    }
    // Insertion sort: the list is short and this keeps it stable.
    for (u32 i = 1; i < out->count; i++)
        for (u32 j = i; j > 0 && listed_before((*out)[j], (*out)[j - 1]); j--) Swap((*out)[j], (*out)[j - 1]);
}

bool track_store_save(const TrackDoc& doc, StrBuf* file) {
    if (!plat::dir_create_all(tracks_dir().str())) return false;
    StrBuf name;
    if (file->len() && file_name_ok(file->str())) {
        name.set(file->str());
    } else {
        StrBuf base;
        file_base_from_name(doc.name.str(), &base);
        unique_file_name(base.str(), &name);
    }
    StrBuf text;
    track_to_json(doc, &text);
    if (!plat::file_write_atomic(track_path(name.str()).str(), text.c_str(), text.len())) return false;
    file->set(name.str());
    return true;
}

bool track_store_load(Str file, TrackDoc* doc) {
    if (!file_name_ok(file)) return false;
    StrBuf text;
    if (!plat::file_read_text(track_path(file).str(), &text)) return false;
    return track_from_json(text.str(), doc);
}

bool track_store_delete(Str file) {
    if (!file_name_ok(file)) return false;
    return plat::file_delete(track_path(file).str());
}
