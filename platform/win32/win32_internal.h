// Shared declarations of the Windows platform layer (not visible to the portable code).
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef UNICODE
#define UNICODE
#endif
#include <windows.h>

#include "../../engine/platform.h"

namespace win32 {

// UTF-8 <-> UTF-16
const wchar_t* widen(Str s, Array<wchar_t>* buf);
void narrow(const wchar_t* w, StrBuf* out);
void narrow(const wchar_t* w, i32 len, StrBuf* out);

extern HWND g_hwnd;
extern bool g_want_hand_cursor;

void set_paths(Str exe_dir, Str data_dir, Str user_dir);

// Graphics (win32_d3d11.cpp). hwnd == nullptr renders into an offscreen back buffer.
bool gfx_init(HWND hwnd, i32 width, i32 height, bool warp, bool debug_layer);
void gfx_resize(i32 width, i32 height);
void gfx_begin_frame();
bool gfx_present(bool vsync);
void gfx_shutdown();

void gamepad_poll();
void fonts_shutdown();
void image_shutdown();

}  // namespace win32
