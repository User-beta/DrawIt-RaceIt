// Headless drive test (--drive-test) and the generator helper it shares with the drive screen.
#pragma once

#include "../engine/platform.h"
#include "track/track_doc.h"

// Generates a layout by style id (gp, flowing, technical, street, oval, kart, rally), the way the
// editor does. False for an unknown style.
bool drive_doc_generate(Str style, u32 seed, TrackDoc* doc);
struct Autopilot;
struct DriveSession;
// Sets up the autopilot for a session's track, car, handling and assists (the drive test and the
// drive screen's --autopilot demo share it).
void drive_autopilot_setup(Autopilot* ap, const DriveSession& s);
// Handles --drive-test; returns false when the flag is absent.
bool drive_test_command_line(const AppArgs& args, i32* exit_code);
