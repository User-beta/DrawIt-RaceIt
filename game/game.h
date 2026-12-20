// Shared state of the game shell: screens, navigation and common drawing helpers.
#pragma once

#include "../engine/gfx/draw2d.h"
#include "../engine/ui/ui.h"

// Scene3D is a hidden developer screen (--screen scene3d) for checking the 3D renderer.
enum class ScreenId : u8 { Home, Settings, Gallery, ComingSoon, Tracks, Editor, Scene3D, Drive, UpdateLog };

struct ComingSoonInfo {
    const char* title = "";
    const char* text = "";
    ui::Icon icon = ui::Icon::Flag;
};

void go_to(ScreenId screen);
void go_back();
void go_home();  // straight back to the title screen (forgets the screens in between)
ScreenId current_screen();
void show_coming_soon(const char* title, const char* text, ui::Icon icon);
const ComingSoonInfo& coming_soon_info();

// Screen functions (game/screens/*.cpp). Each draws and handles one frame.
void screen_home(Rect area);
void screen_settings(Rect area);
void settings_select_tab(i32 tab);  // 0 display, 1 sound, 2 driving, 3 controls, 4 about
void screen_gallery(Rect area);
void screen_coming_soon(Rect area);
void screen_tracks(Rect area);
void screen_editor(Rect area);
void screen_scene3d(Rect area);  // game/screens/scene_test.cpp
// Release notes (game/screens/update_log.cpp): the update log screen, and the "What's new" popup that
// the title screen shows once after each update (--whats-new [last seen version] forces it in tests).
void screen_update_log(Rect area);
struct AppArgs;
void whats_new_init(const AppArgs& args);
void whats_new_popup(Rect area);  // drawn by screen_home on top of everything else
bool whats_new_open();
struct AppArgs;
// Car showcase options of the test scene (--scene-car, --scene-view, --scene-livery, --scene-lod).
void scene3d_apply_args(const AppArgs& args);
// Opens the editor with a generated layout (style: gp, flowing, technical, street, oval, kart, rally;
// empty = keep the current document). Used by --screen editor --generator <style> --seed <n>.
void editor_open_generated(Str style, u32 seed);
struct TrackDoc;
void editor_open_doc(const TrackDoc& doc);  // render tests (--screen editor --track-file <file>)
void editor_shutdown();  // saves the editor's autosave
// The editor's current track can be driven (it builds into a valid shape).
bool editor_track_drivable();
// Opens the drive screen on the editor's current track (does nothing when it is not drivable).
void editor_drive();

// Driving (game/screens/drive_screen.cpp). The drive screen returns to the screen it was opened from.
struct TrackDoc;
struct TrackInfo;
struct AppArgs;
void screen_drive(Rect area);
// Builds the track and opens the drive screen. hash: key for the saved ghost (0 = from the document).
// Returns false (and shows a message) if the track cannot be driven.
bool drive_open(const TrackDoc& doc, u32 hash);
bool drive_open_circuit(const TrackInfo& t);
// A real circuit as a drivable document and its ghost key (the drive screen and --drive-test --circuit).
bool drive_circuit_doc(const TrackInfo& t, TrackDoc* doc, u32* hash);
// Command-line options for render tests (--camera chase|cockpit|tv, --handling standard|beta, --laps n).
void drive_apply_args(const AppArgs& args);
void drive_shutdown();

struct TrackInfo;
// Draws a circuit map fitted into r; car_s >= 0 shows a car at that distance along the lap.
void draw_track_map(Rect r, const TrackInfo& t, f32 car_s, bool details);
void tracks_select(Str id);

// Common pieces
void draw_background(Rect area, bool with_grid);
// Header row with a back button and a title; returns the remaining area.
Rect screen_header(Rect area, const char* title, bool* back_clicked);
Rect screen_margins(Rect area);

// Interface sounds (game/sounds.cpp)
void sounds_init();
void sound_ui(ui::Sound s);
void sound_test();
