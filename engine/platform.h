// The only interface between the portable engine/game code and the operating system.
// Each platform (platform/win32, later platform/ios and platform/android) implements these functions.
// All paths and strings are UTF-8.
#pragma once

#include "base/array.h"
#include "base/str.h"

namespace plat {

// ---- Time
f64 now_seconds();     // monotonic clock
i64 unix_time_ms();    // wall clock (UTC)
void sleep_ms(u32 ms);

// ---- Files
bool file_read(Str path, Array<u8>* out);
bool file_read_text(Str path, StrBuf* out);
// Writes to a temporary file first and then replaces the target, so a crash never leaves half a file.
bool file_write_atomic(Str path, const void* data, usize size);
bool file_exists(Str path);
bool file_delete(Str path);
i64 file_mtime(Str path);  // 0 when missing
bool dir_create_all(Str path);
// Lists the plain files in a folder (names only).
bool dir_list(Str path, Array<StrBuf>* names);

// Folder for settings and saves (created on first use).
Str user_data_dir();
// Read-only folder with the game's own data (shaders and so on).
Str game_data_dir();
// Folder of the executable.
Str exe_dir();
void open_folder(Str path);   // shows a folder in the system file manager
void open_url(Str url);

// ---- Threads
struct Mutex {
    void* handle = nullptr;
};
void mutex_init(Mutex* m);
void mutex_lock(Mutex* m);
void mutex_unlock(Mutex* m);
// Starts a background thread that runs fn(user) and then ends by itself.
bool thread_start(void (*fn)(void* user), void* user);
// Runs fn(user, i) for i in 0 .. count - 1 on the calling thread and worker threads (up to the number
// of processor cores); returns when all are done. fn must only touch what index i owns.
void parallel_for(u32 count, void (*fn)(void* user, u32 index), void* user);
// A job on a worker thread: job_start runs fn(user) in the background, job_wait waits for it.
struct Job {
    void* handle = nullptr;
};
bool job_start(Job* job, void (*fn)(void* user), void* user);
void job_wait(Job* job);

// ---- Processes
u32 process_id();
// Starts another program (args already quoted as needed). Does not wait for it.
bool run_program(Str exe, Str args);

// ---- Web (HTTPS downloads; redirects are followed)
struct HttpProgress {
    volatile i64 received = 0;   // bytes so far
    volatile i64 total = -1;     // from Content-Length, -1 if unknown
    volatile bool cancel = false;
};
enum class HttpResult { Ok, Cancelled, NetworkError, HttpError, TooLarge };
// GET url into out. status gets the HTTP status code (0 if no answer). max_bytes guards memory.
HttpResult http_get(Str url, Array<u8>* out, i32* status, HttpProgress* progress, i64 max_bytes);

// ---- Signatures: ECDSA P-256 with SHA-256 over the message, signature as r||s (64 bytes),
// public key as X||Y (64 bytes). Used to trust update.json.
bool verify_p256(const u8 public_key[64], const void* message, usize size, const u8 signature[64]);

// ---- Window and app
void window_set_title(Str title);
void window_set_fullscreen(bool on);
bool window_is_fullscreen();
f32 window_dpi_scale();   // 1.0 at 96 DPI
void request_quit();
bool is_headless();       // true for render tests and other runs without a window
void set_vsync(bool on);
void set_frame_cap(f32 fps);  // 0 = no cap
void clipboard_set(Str text);
bool clipboard_get(StrBuf* out);
void set_cursor_hand(bool hand);

// ---- Fonts (rasterised by the OS so that no font files are shipped)
struct FontFace;
struct FontMetrics {
    f32 ascent = 0;   // pixels above the baseline
    f32 descent = 0;  // pixels below the baseline (positive)
    f32 line_gap = 0;
};
struct GlyphImage {
    i32 width = 0, height = 0;   // coverage bitmap size (may be 0 for spaces)
    i32 left = 0, top = 0;       // bitmap offset from the pen position; top is negative above the baseline
    f32 advance = 0;             // pen advance in pixels
    Array<u8> coverage;          // width * height bytes, 0..255
};
// weight: 100..900, stretch: 1 (ultra condensed) .. 5 (normal) .. 9 (ultra expanded).
FontFace* font_load(Str family, i32 weight, i32 stretch, bool italic);
FontMetrics font_metrics(FontFace* face, f32 pixel_size);
bool font_has_glyph(FontFace* face, u32 codepoint);
bool font_glyph(FontFace* face, u32 codepoint, f32 pixel_size, GlyphImage* out);

// ---- Audio: the platform pulls interleaved stereo float samples from the mixer on its own thread.
typedef void (*AudioCallback)(f32* out, u32 frames, void* user);
bool audio_start(u32 sample_rate, AudioCallback callback, void* user);
void audio_stop();

// ---- Images
bool image_write_png(Str path, const u8* rgba, i32 width, i32 height);
bool image_read(Str path, Array<u8>* rgba, i32* width, i32* height);

}  // namespace plat

// ---- Implemented by the game: called by the platform main loop.
struct AppArgs {
    i32 count = 0;
    const char** values = nullptr;
    bool has(Str flag) const;
    Str value(Str flag, Str def = Str()) const;  // "--flag value"
};

bool game_init(const AppArgs& args);
void game_frame(f64 dt);   // update and draw one frame into the current back buffer
void game_shutdown();
// Headless runs (render tests): the game renders frames and returns an exit code when done.
bool game_headless_done(i32* exit_code);
// Command-line jobs that need no window (for example the update test). Returns true when it handled
// the run; the process then exits with *exit_code.
bool game_command_line(const AppArgs& args, i32* exit_code);
