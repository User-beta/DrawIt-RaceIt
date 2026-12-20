// Tests for the release notes reader and the "What's new" version choice.
#include <stdio.h>

#include "../game/release_notes.h"
#include "test.h"

static const char* const SAMPLE =
    "# Release notes\r\n"
    "\r\n"
    "Intro text that belongs to no version.\r\n"
    "\r\n"
    "## DrawIt-RaceIt 0.1.10\r\n"
    "\r\n"
    "- Ten: first bullet\r\n"
    "  continues on the next line.\r\n"
    "- Ten: second bullet\r\n"
    "\r\n"
    "## Some heading without a version\r\n"
    "- ignored\r\n"
    "\r\n"
    "## DrawIt-RaceIt 0.1.2\r\n"
    "- Two\n"
    "\n"
    "## DrawIt-RaceIt v0.1.9\n"
    "* Nine (star bullet)\n"
    "### Details\n"
    "- under a deeper heading: not part of 0.1.9\n"
    "## DrawIt-RaceIt 0.1.5\n"
    "No bullets here.\n";

TEST(release_notes_parse_sections) {
    ReleaseNotes rn;
    CHECK(release_notes_parse(SAMPLE, &rn));
    // 0.1.5 has no bullets and is dropped; the rest is sorted newest first.
    CHECK(rn.versions.count == 3);
    if (rn.versions.count != 3) return;
    CHECK(str_eq(rn.versions[0].name.str(), "0.1.10"));
    CHECK(str_eq(rn.versions[1].name.str(), "0.1.9"));
    CHECK(str_eq(rn.versions[2].name.str(), "0.1.2"));
    CHECK(rn.versions[0].items.count == 2);
    CHECK(str_eq(rn.versions[0].items[0].str(), "Ten: first bullet continues on the next line."));
    CHECK(str_eq(rn.versions[0].items[1].str(), "Ten: second bullet"));
    CHECK(rn.versions[1].items.count == 1 && str_eq(rn.versions[1].items[0].str(), "Nine (star bullet)"));
    CHECK(rn.versions[2].items.count == 1 && str_eq(rn.versions[2].items[0].str(), "Two"));
    CHECK(rn.versions[1].version.major == 0 && rn.versions[1].version.minor == 1 && rn.versions[1].version.patch == 9);

    ReleaseNotes empty;
    CHECK(!release_notes_parse("# Release notes\n\nNothing yet.\n", &empty) && empty.versions.count == 0);
    CHECK(!release_notes_parse("", &empty));
}

TEST(release_notes_whats_new_choice) {
    ReleaseNotes rn;
    CHECK(release_notes_parse(SAMPLE, &rn));
    Array<u32> out;
    // Skipped versions: everything newer than the last one seen, newest first.
    release_notes_whats_new(rn, "0.1.2", "0.1.10", &out);
    CHECK(out.count == 2 && out[0] == 0 && out[1] == 1);
    // One version newer ("0.1.10" is newer than "0.1.9": numbers, not text).
    release_notes_whats_new(rn, "0.1.9", "0.1.10", &out);
    CHECK(out.count == 1 && out[0] == 0);
    // Already seen, or a newer one was seen (a downgrade): nothing.
    release_notes_whats_new(rn, "0.1.10", "0.1.10", &out);
    CHECK(out.count == 0);
    release_notes_whats_new(rn, "0.2.0", "0.1.10", &out);
    CHECK(out.count == 0);
    // Nothing stored yet: only the running version.
    release_notes_whats_new(rn, "", "0.1.10", &out);
    CHECK(out.count == 1 && out[0] == 0);
    release_notes_whats_new(rn, "garbage", "0.1.9", &out);
    CHECK(out.count == 1 && out[0] == 1);
    // Notes of versions newer than the running build are never shown.
    release_notes_whats_new(rn, "0.1.0", "0.1.9", &out);
    CHECK(out.count == 2 && out[0] == 1 && out[1] == 2);
    // A running version without notes: nothing to show.
    release_notes_whats_new(rn, "", "0.1.3", &out);
    CHECK(out.count == 0);
}

// The shipped RELEASE_NOTES.md: every section reads, newest first, and the current VERSION has notes.
TEST(release_notes_shipped_file) {
    auto read_file = [](const char* path, StrBuf* out) {
        FILE* f = fopen(path, "rb");
        if (!f) return false;
        char buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out->append(Str(buf, n));
        fclose(f);
        return true;
    };
    StrBuf text, version;
    CHECK(read_file(DRAWIT_SOURCE_DIR "/RELEASE_NOTES.md", &text));
    CHECK(read_file(DRAWIT_SOURCE_DIR "/VERSION", &version));
    ReleaseNotes rn;
    CHECK(release_notes_parse(text.str(), &rn));
    CHECK(rn.versions.count >= 10);
    if (!rn.versions.count) return;
    CHECK(str_eq(rn.versions[0].name.str(), str_trim(version.str())));
    for (u32 k = 0; k < rn.versions.count; k++) {
        CHECK(rn.versions[k].items.count > 0);
        if (k) CHECK(version_compare(rn.versions[k - 1].version, rn.versions[k].version) > 0);
    }
    Array<u32> out;
    release_notes_whats_new(rn, "", str_trim(version.str()), &out);
    CHECK(out.count == 1 && out[0] == 0);
}
