// In-game updater: reads the signed update.json of the newest GitHub release, downloads the new
// Setup, checks it, and runs it silently (it waits for the game to close, installs, and starts the
// new version). Copies that were not installed (the portable zip) are pointed to the download page.
#pragma once

#include "../engine/base/array.h"
#include "../engine/base/str.h"
#include "../engine/platform.h"

enum class UpdateState { Idle, Checking, UpToDate, Available, Downloading, Ready, Failed };

struct UpdateInfo {
    StrBuf version;
    Array<StrBuf> notes;
    StrBuf url;
    StrBuf sha256;
    i64 size = 0;
};

void updater_init(const AppArgs& args);   // remembers --update-url; starts the automatic check if allowed
void updater_check();                     // "Check for updates"
void updater_download();                  // download the new Setup (state Downloading, then Ready)
void updater_install();                   // run the downloaded Setup and quit the game
void updater_open_download_page();

UpdateState updater_state();
const UpdateInfo& updater_info();         // filled once an update is Available
f32 updater_progress();                   // download progress 0..1 (-1 when unknown)
void updater_message(StrBuf* out);        // one line describing the current state
bool updater_installed_copy();            // false for the portable zip: no self-update there

// --update-test <update.json url> --report <file>: checks, downloads, verifies and starts Setup so
// that it relaunches the new version with --version-report <file>. --version-report <file>: writes
// this version to the file and exits.
bool updater_command_line(const AppArgs& args, i32* exit_code);
