#include "release_notes.h"

namespace {

// The last space-separated word of a heading that reads as a version ("0.1.8" or "v0.1.8").
bool heading_version(Str heading, Version* v, Str* name) {
    bool found = false;
    usize i = 0;
    while (i < heading.len) {
        while (i < heading.len && (heading[i] == ' ' || heading[i] == '\t')) i++;
        usize start = i;
        while (i < heading.len && heading[i] != ' ' && heading[i] != '\t') i++;
        Str word = str_sub(heading, start, i - start);
        if (word.len && (word[0] == 'v' || word[0] == 'V')) word = str_sub(word, 1);
        Version wv;
        if (word.len && version_parse(word, &wv)) {
            *v = wv;
            *name = word;
            found = true;
        }
    }
    return found;
}

}  // namespace

bool release_notes_parse(Str text, ReleaseNotes* out) {
    out->versions.clear();
    ReleaseNotesVersion* cur = nullptr;  // section being read (nullptr outside a versioned section)
    bool can_continue = false;           // the previous line was part of a bullet
    usize i = 0;
    while (i < text.len) {
        usize start = i;
        while (i < text.len && text[i] != '\n') i++;
        Str line = str_trim(str_sub(text, start, i - start));  // also drops a '\r' before the '\n'
        if (i < text.len) i++;

        if (line.empty()) {
            can_continue = false;
            continue;
        }
        if (line[0] == '#') {
            can_continue = false;
            cur = nullptr;
            usize hashes = 0;
            while (hashes < line.len && line[hashes] == '#') hashes++;
            if (hashes != 2) continue;  // "# Release notes" and deeper headings are not versions
            Version v;
            Str name;
            if (!heading_version(str_sub(line, 2), &v, &name)) continue;
            cur = &out->versions.push();
            cur->name.set(name);
            cur->version = v;
            continue;
        }
        if (!cur) continue;
        if (line.len >= 2 && (line[0] == '-' || line[0] == '*') && (line[1] == ' ' || line[1] == '\t')) {
            Str item = str_trim(str_sub(line, 2));
            if (item.empty()) {
                can_continue = false;
                continue;
            }
            cur->items.push_move(StrBuf(item));
            can_continue = true;
        } else if (can_continue && cur->items.count) {
            StrBuf& last = cur->items[cur->items.count - 1];
            last.append_char(' ');
            last.append(line);
        }
    }
    // Sections without bullets say nothing; drop them.
    for (u32 k = out->versions.count; k-- > 0;) {
        if (out->versions[k].items.count) continue;
        for (u32 m = k; m + 1 < out->versions.count; m++) Swap(out->versions[m], out->versions[m + 1]);
        out->versions.pop();
    }
    // Newest first, whatever order the file has (insertion sort keeps equal versions in file order).
    for (u32 k = 1; k < out->versions.count; k++)
        for (u32 m = k; m > 0 && version_compare(out->versions[m - 1].version, out->versions[m].version) < 0; m--)
            Swap(out->versions[m - 1], out->versions[m]);
    return out->versions.count > 0;
}

void release_notes_whats_new(const ReleaseNotes& notes, Str seen, Str current, Array<u32>* out) {
    out->clear();
    Version cur;
    if (!version_parse(current, &cur)) return;
    Version last;
    bool have_last = version_parse(seen, &last);
    if (have_last && version_compare(last, cur) >= 0) return;
    for (u32 k = 0; k < notes.versions.count; k++) {
        const Version& v = notes.versions[k].version;
        if (version_compare(v, cur) > 0) continue;  // notes of a newer version than this build
        if (have_last ? version_compare(v, last) > 0 : version_compare(v, cur) == 0) out->push(k);
    }
}
