// Release notes shipped inside the game (RELEASE_NOTES.md, embedded at build time): our own small
// reader for its "## DrawIt-RaceIt X.Y.Z" sections and "- " bullet lines, and the choice of which
// versions the "What's new" popup shows. Portable and unit tested.
#pragma once

#include "../engine/base/array.h"
#include "../engine/base/str.h"
#include "../engine/base/version.h"

struct ReleaseNotesVersion {
    StrBuf name;           // "0.1.8"
    Version version;
    Array<StrBuf> items;   // bullet texts (continuation lines joined with a space)
};

struct ReleaseNotes {
    Array<ReleaseNotesVersion> versions;  // newest first
};

// Reads every "## ... X.Y.Z" section (headings without a version are skipped). Lines starting with
// "- " or "* " start a bullet; other non-empty lines inside a section continue the previous bullet.
// Returns false when no versioned section was found.
bool release_notes_parse(Str text, ReleaseNotes* out);

// The versions the "What's new" popup shows, as indices into notes.versions (newest first):
// every version newer than `seen` and not newer than `current`. When `seen` is not a version
// (nothing stored yet), only `current` itself. Empty when `seen` is `current` or newer.
void release_notes_whats_new(const ReleaseNotes& notes, Str seen, Str current, Array<u32>* out);
