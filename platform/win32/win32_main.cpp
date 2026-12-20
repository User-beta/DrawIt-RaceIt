// Program entry, window, messages and the main loop.
#include "win32_internal.h"

#include <mmsystem.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>

#include "../../engine/base/log.h"
#include "../../engine/gfx/gfx.h"
#include "../../engine/input/input.h"
#include "../../engine/perf.h"
#include "version.h"

namespace {

struct MainState {
    bool running = true;
    bool headless = false;
    bool fullscreen = false;
    WINDOWPLACEMENT placement = {sizeof(WINDOWPLACEMENT)};
    i32 width = 0, height = 0;
    f32 dpi_scale = 1.0f;
    bool vsync = true;
    f32 frame_cap = 0;
    bool minimized = false;
    bool in_sizemove = false;
    wchar_t high_surrogate = 0;
    f64 last_time = 0;
    f64 next_frame_time = 0;
    HCURSOR arrow = nullptr, hand = nullptr;
    FILE* log_file = nullptr;
    bool console = false;
    plat::Mutex log_lock;
    StrBuf title;
};

MainState g;

void log_sink(LogLevel level, const char* msg) {
    const char* tag = level == LogLevel::Error ? "error" : level == LogLevel::Warn ? "warn " : "info ";
    plat::mutex_lock(&g.log_lock);
    SYSTEMTIME st;
    GetLocalTime(&st);
    char line[2300];
    snprintf(line, sizeof(line), "%02d:%02d:%02d.%03d %s %s\n", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
             tag, msg);
    if (g.log_file) {
        fputs(line, g.log_file);
        fflush(g.log_file);
    }
    if (g.console) {
        fputs(line, stdout);
        fflush(stdout);
    }
    Array<wchar_t> w;
    OutputDebugStringW(win32::widen(line, &w));
    plat::mutex_unlock(&g.log_lock);
}

void fatal_handler(const char* message) {
    if (g.headless || g.console) return;
    Array<wchar_t> w;
    MessageBoxW(win32::g_hwnd, win32::widen(message, &w), L"DrawIt-RaceIt", MB_OK | MB_ICONERROR);
}

input::Key map_key(WPARAM vk, LPARAM lp) {
    using input::Key;
    bool extended = (lp & (1 << 24)) != 0;
    if (vk >= 'A' && vk <= 'Z') return (Key)((u32)Key::A + (u32)(vk - 'A'));
    if (vk >= '0' && vk <= '9') return (Key)((u32)Key::Num0 + (u32)(vk - '0'));
    if (vk >= VK_F1 && vk <= VK_F12) return (Key)((u32)Key::F1 + (u32)(vk - VK_F1));
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return (Key)((u32)Key::Kp0 + (u32)(vk - VK_NUMPAD0));
    switch (vk) {
        case VK_ESCAPE: return Key::Escape;
        case VK_RETURN: return extended ? Key::KpEnter : Key::Enter;
        case VK_TAB: return Key::Tab;
        case VK_BACK: return Key::Backspace;
        case VK_DELETE: return Key::Delete;
        case VK_INSERT: return Key::Insert;
        case VK_HOME: return Key::Home;
        case VK_END: return Key::End;
        case VK_PRIOR: return Key::PageUp;
        case VK_NEXT: return Key::PageDown;
        case VK_LEFT: return Key::Left;
        case VK_RIGHT: return Key::Right;
        case VK_UP: return Key::Up;
        case VK_DOWN: return Key::Down;
        case VK_SPACE: return Key::Space;
        case VK_SHIFT: return ((lp >> 16) & 0xFF) == 0x36 ? Key::RShift : Key::LShift;
        case VK_CONTROL: return extended ? Key::RCtrl : Key::LCtrl;
        case VK_MENU: return extended ? Key::RAlt : Key::LAlt;
        case VK_OEM_MINUS: return Key::Minus;
        case VK_OEM_PLUS: return Key::Equals;
        case VK_OEM_4: return Key::LBracket;
        case VK_OEM_6: return Key::RBracket;
        case VK_OEM_5: return Key::Backslash;
        case VK_OEM_1: return Key::Semicolon;
        case VK_OEM_7: return Key::Apostrophe;
        case VK_OEM_COMMA: return Key::Comma;
        case VK_OEM_PERIOD: return Key::Period;
        case VK_OEM_2: return Key::Slash;
        case VK_OEM_3: return Key::Grave;
        case VK_ADD: return Key::KpAdd;
        case VK_SUBTRACT: return Key::KpSubtract;
        case VK_MULTIPLY: return Key::KpMultiply;
        case VK_DIVIDE: return Key::KpDivide;
        case VK_DECIMAL: return Key::KpDecimal;
        default: return Key::None;
    }
}

u32 current_mods() {
    u32 m = 0;
    if (GetKeyState(VK_SHIFT) & 0x8000) m |= input::MODIFIER_SHIFT;
    if (GetKeyState(VK_CONTROL) & 0x8000) m |= input::MODIFIER_CTRL;
    if (GetKeyState(VK_MENU) & 0x8000) m |= input::MODIFIER_ALT;
    return m;
}

bool from_touch() {
    // Mouse messages synthesised from touch or pen carry this signature.
    return (GetMessageExtraInfo() & 0xFFFFFF00) == 0xFF515700;
}

void push_mouse(input::EventType type, LPARAM lp, input::MouseButton b = input::MouseButton::Left) {
    input::Event e;
    e.type = type;
    e.pos = Vec2((f32)(i16)LOWORD(lp), (f32)(i16)HIWORD(lp));
    e.button = b;
    e.mods = current_mods();
    e.touch = from_touch();
    input::push_event(e);
}

void toggle_fullscreen(bool on) {
    HWND hwnd = win32::g_hwnd;
    if (!hwnd || on == g.fullscreen) return;
    DWORD style = (DWORD)GetWindowLongW(hwnd, GWL_STYLE);
    if (on) {
        MONITORINFO mi = {sizeof(mi)};
        if (GetWindowPlacement(hwnd, &g.placement) && GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY), &mi)) {
            SetWindowLongW(hwnd, GWL_STYLE, (LONG)(style & ~WS_OVERLAPPEDWINDOW));
            SetWindowPos(hwnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                         mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        }
    } else {
        SetWindowLongW(hwnd, GWL_STYLE, (LONG)(style | WS_OVERLAPPEDWINDOW));
        SetWindowPlacement(hwnd, &g.placement);
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    }
    g.fullscreen = on;
}

void run_frame() {
    f64 now = plat::now_seconds();
    f64 dt = g.last_time > 0 ? now - g.last_time : 1.0 / 60.0;
    g.last_time = now;
    if (dt > 0.1) dt = 0.1;
    if (dt < 0) dt = 0;
    win32::gamepad_poll();
    win32::gfx_begin_frame();
    game_frame(dt);
    {
        perf::Scope ps(perf::Present);
        win32::gfx_present(g.vsync);
    }

    if (g.frame_cap > 0) {
        f64 period = 1.0 / g.frame_cap;
        if (g.next_frame_time == 0 || now - g.next_frame_time > period) g.next_frame_time = now;
        g.next_frame_time += period;
        for (;;) {
            f64 left = g.next_frame_time - plat::now_seconds();
            if (left <= 0) break;
            if (left > 0.002) Sleep((DWORD)((left - 0.0015) * 1000.0));
            else YieldProcessor();
        }
    }
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CLOSE: g.running = false; return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_SIZE:
            g.minimized = wp == SIZE_MINIMIZED;
            if (!g.minimized) {
                g.width = LOWORD(lp);
                g.height = HIWORD(lp);
                win32::gfx_resize(g.width, g.height);
            }
            return 0;
        case WM_DPICHANGED: {
            g.dpi_scale = (f32)HIWORD(wp) / 96.0f;
            const RECT* r = (const RECT*)lp;
            SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_GETMINMAXINFO: {
            MINMAXINFO* mm = (MINMAXINFO*)lp;
            mm->ptMinTrackSize.x = (LONG)(640 * g.dpi_scale);
            mm->ptMinTrackSize.y = (LONG)(400 * g.dpi_scale);
            return 0;
        }
        case WM_ENTERSIZEMOVE:
            g.in_sizemove = true;
            SetTimer(hwnd, 1, 16, nullptr);
            return 0;
        case WM_EXITSIZEMOVE:
            g.in_sizemove = false;
            KillTimer(hwnd, 1);
            return 0;
        case WM_TIMER:
            if (g.in_sizemove && !g.minimized) run_frame();
            return 0;
        case WM_PAINT:
            ValidateRect(hwnd, nullptr);
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                SetCursor(win32::g_want_hand_cursor ? g.hand : g.arrow);
                return TRUE;
            }
            break;
        case WM_KILLFOCUS: {
            input::Event e;
            e.type = input::EventType::FocusLost;
            input::push_event(e);
            return 0;
        }
        case WM_SYSKEYDOWN:
        case WM_KEYDOWN: {
            bool alt = (lp & (1 << 29)) != 0;
            if ((wp == VK_RETURN && alt) || wp == VK_F11) {
                if (!(lp & (1 << 30))) toggle_fullscreen(!g.fullscreen);
                return 0;
            }
            if (msg == WM_SYSKEYDOWN && wp == VK_F4) break;  // Alt+F4 closes the window
            input::Event e;
            e.type = input::EventType::KeyDown;
            e.key = map_key(wp, lp);
            e.repeat = (lp & (1 << 30)) != 0;
            e.mods = current_mods();
            input::push_event(e);
            return 0;
        }
        case WM_SYSKEYUP:
        case WM_KEYUP: {
            input::Event e;
            e.type = input::EventType::KeyUp;
            e.key = map_key(wp, lp);
            e.mods = current_mods();
            input::push_event(e);
            return 0;
        }
        case WM_SYSCHAR: return 0;  // no beep on Alt+key
        case WM_CHAR: {
            wchar_t c = (wchar_t)wp;
            u32 cp = c;
            if (c >= 0xD800 && c <= 0xDBFF) {
                g.high_surrogate = c;
                return 0;
            }
            if (c >= 0xDC00 && c <= 0xDFFF) {
                if (!g.high_surrogate) return 0;
                cp = 0x10000 + (((u32)g.high_surrogate - 0xD800) << 10) + ((u32)c - 0xDC00);
                g.high_surrogate = 0;
            }
            input::Event e;
            e.type = input::EventType::Char;
            e.codepoint = cp;
            input::push_event(e);
            return 0;
        }
        case WM_MOUSEMOVE: push_mouse(input::EventType::MouseMove, lp); return 0;
        // Any held button captures the mouse, so a drag released outside the window still ends.
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN:
            SetCapture(hwnd);
            push_mouse(input::EventType::MouseDown, lp,
                       msg == WM_LBUTTONDOWN   ? input::MouseButton::Left
                       : msg == WM_RBUTTONDOWN ? input::MouseButton::Right
                                               : input::MouseButton::Middle);
            return 0;
        case WM_LBUTTONUP:
        case WM_RBUTTONUP:
        case WM_MBUTTONUP:
            if (!(wp & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON))) ReleaseCapture();
            push_mouse(input::EventType::MouseUp, lp,
                       msg == WM_LBUTTONUP   ? input::MouseButton::Left
                       : msg == WM_RBUTTONUP ? input::MouseButton::Right
                                             : input::MouseButton::Middle);
            return 0;
        case WM_MOUSEWHEEL: {
            input::Event e;
            e.type = input::EventType::MouseWheel;
            e.wheel = (f32)GET_WHEEL_DELTA_WPARAM(wp) / (f32)WHEEL_DELTA;
            e.mods = current_mods();
            input::push_event(e);
            return 0;
        }
        default: break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void parse_size(Str s, i32* w, i32* h) {
    isize x = str_find(s, 'x');
    if (x <= 0) return;
    StrBuf a = str_copy(str_sub(s, 0, (usize)x));
    StrBuf b = str_copy(str_sub(s, (usize)x + 1));
    i32 aw = atoi(a.c_str()), bh = atoi(b.c_str());
    if (aw > 0 && bh > 0) {
        *w = aw;
        *h = bh;
    }
}

StrBuf known_folder(const KNOWNFOLDERID& id) {
    StrBuf out;
    PWSTR p = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_CREATE, nullptr, &p)) && p) {
        win32::narrow(p, &out);
        CoTaskMemFree(p);
    }
    return out;
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// AppArgs

bool AppArgs::has(Str flag) const {
    for (i32 i = 1; i < count; i++)
        if (str_eq(values[i], flag)) return true;
    return false;
}

Str AppArgs::value(Str flag, Str def) const {
    for (i32 i = 1; i + 1 < count; i++)
        if (str_eq(values[i], flag)) return values[i + 1];
    return def;
}

// ---------------------------------------------------------------------------------------------
// plat window functions

namespace plat {

void window_set_title(Str title) {
    g.title.set(title);
    if (!win32::g_hwnd) return;
    Array<wchar_t> w;
    SetWindowTextW(win32::g_hwnd, win32::widen(title, &w));
}

void window_set_fullscreen(bool on) { toggle_fullscreen(on); }
bool window_is_fullscreen() { return g.fullscreen; }
f32 window_dpi_scale() { return g.dpi_scale; }
void request_quit() { g.running = false; }
bool is_headless() { return g.headless; }
void set_vsync(bool on) { g.vsync = on; }
void set_frame_cap(f32 fps) {
    g.frame_cap = fps;
    g.next_frame_time = 0;
}

}  // namespace plat

// ---------------------------------------------------------------------------------------------

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    plat::mutex_init(&g.log_lock);

    // Per-monitor DPI awareness (the manifest asks for it too; this covers running without it).
    typedef BOOL(WINAPI * SetCtxFn)(HANDLE);
    if (HMODULE user = GetModuleHandleW(L"user32.dll")) {
        SetCtxFn set_ctx = (SetCtxFn)(void*)GetProcAddress(user, "SetProcessDpiAwarenessContext");
        if (set_ctx) set_ctx((HANDLE)-4);  // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
    }

    // Arguments as UTF-8.
    int argc = 0;
    LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &argc);
    Array<StrBuf> arg_bufs;
    Array<const char*> argv;
    for (int i = 0; i < argc; i++) win32::narrow(wargv[i], &arg_bufs.push());
    for (StrBuf& a : arg_bufs) argv.push(a.c_str());
    LocalFree(wargv);
    AppArgs args;
    args.count = (i32)argv.count;
    args.values = argv.data;

    g.headless = args.has("--render-test") || args.has("--headless") || args.has("--update-test") || args.has("--drive-test") ||
                 args.has("--version-report");
    if (g.headless || args.has("--console")) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            freopen("CONOUT$", "w", stdout);
            freopen("CONOUT$", "w", stderr);
            g.console = true;
        }
    }

    // Folders.
    wchar_t exe_path[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, exe_path, ARRAY_COUNT(exe_path));
    StrBuf exe_dir;
    win32::narrow(exe_path, &exe_dir);
    isize slash = -1;
    for (usize i = 0; i < exe_dir.len(); i++)
        if (exe_dir.c_str()[i] == '\\' || exe_dir.c_str()[i] == '/') slash = (isize)i;
    if (slash >= 0) exe_dir.truncate((usize)slash);
    StrBuf data_dir = str_copy(exe_dir.str());
    data_dir.append("\\data");
    {
        // Builds in the source tree's build folder (debug and release) read the source tree's data, so edits
        // to shaders, circuit detail and landscape files show on the next run without a rebuild (debug
        // builds also reload shaders while the game runs). Installed and packaged copies use their own.
        bool dev = false;
#ifndef NDEBUG
        dev = true;
#else
        StrBuf build_root = str_copy(DRAWIT_SOURCE_DIR "/build/");
        if (exe_dir.len() >= build_root.len()) {
            dev = true;
            for (usize i = 0; i < build_root.len() && dev; i++) {
                char a = exe_dir.c_str()[i], b = build_root.c_str()[i];
                if (a == '\\') a = '/';
                if (b == '\\') b = '/';
                if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
                if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
                dev = a == b;
            }
        }
#endif
        StrBuf src = str_copy(DRAWIT_SOURCE_DIR "/data");
        StrBuf probe = str_copy(src.str());
        probe.append("/shaders/ui2d.hlsl");
        if (dev && plat::file_exists(probe.str())) data_dir = static_cast<StrBuf&&>(src);
    }
    StrBuf user_dir;
    if (args.has("--user-dir")) {
        user_dir.set(args.value("--user-dir"));
    } else {
        user_dir = known_folder(FOLDERID_RoamingAppData);
        user_dir.append("\\NWorks\\DrawIt-RaceIt");
    }
    win32::set_paths(exe_dir.str(), data_dir.str(), user_dir.str());

    StrBuf log_path = str_copy(user_dir.str());
    log_path.append(g.headless ? "\\log-headless.txt" : "\\log.txt");
    Array<wchar_t> wl;
    g.log_file = _wfopen(win32::widen(log_path.str(), &wl), L"w");
    log_set_sink(log_sink);
    set_fatal_handler(fatal_handler);

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    timeBeginPeriod(1);

    {
        i32 code = 0;
        if (game_command_line(args, &code)) return code;
    }

    i32 width = 1280, height = 760;
    bool warp = args.has("--warp");
    bool gfx_debug = args.has("--gfx-debug");
    int exit_code = 0;

    if (g.headless) {
        parse_size(args.value("--size"), &width, &height);
        StrBuf sc = str_copy(args.value("--scale", "1"));
        g.dpi_scale = (f32)atof(sc.c_str());
        if (g.dpi_scale <= 0) g.dpi_scale = 1;
        g.width = width;
        g.height = height;
        f64 tg = plat::now_seconds();
        bool gfx_ok = win32::gfx_init(nullptr, width, height, warp, gfx_debug);
        LOG_INFO("Graphics started in %.0f ms", (plat::now_seconds() - tg) * 1000.0);
        if (!gfx_ok) {
            LOG_ERROR("Graphics could not start");
            return 3;
        }
        if (!game_init(args)) return 2;
        for (int frame = 0; frame < 100000; frame++) {
            win32::gfx_begin_frame();
            game_frame(1.0 / 60.0);
            {
                perf::Scope ps(perf::Present);
                win32::gfx_present(false);
            }
            i32 code = 0;
            if (game_headless_done(&code)) {
                exit_code = code;
                break;
            }
        }
        game_shutdown();
    } else {
        g.arrow = LoadCursorW(nullptr, IDC_ARROW);
        g.hand = LoadCursorW(nullptr, IDC_HAND);
        WNDCLASSEXW wc = {sizeof(wc)};
        wc.style = CS_OWNDC;
        wc.lpfnWndProc = wnd_proc;
        wc.hInstance = inst;
        wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
        wc.hIconSm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                       GetSystemMetrics(SM_CYSMICON), 0);
        wc.hCursor = g.arrow;
        wc.lpszClassName = L"DrawItRaceItWindow";
        RegisterClassExW(&wc);

        // Size the window for the DPI of the monitor it opens on.
        POINT origin = {0, 0};
        HMONITOR mon = MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi = {sizeof(mi)};
        GetMonitorInfoW(mon, &mi);
        UINT dpi = 96;
        typedef UINT(WINAPI * GetDpiForSystemFn)();
        if (HMODULE user = GetModuleHandleW(L"user32.dll")) {
            GetDpiForSystemFn fn = (GetDpiForSystemFn)(void*)GetProcAddress(user, "GetDpiForSystem");
            if (fn) dpi = fn();
        }
        g.dpi_scale = (f32)dpi / 96.0f;
        i32 work_w = mi.rcWork.right - mi.rcWork.left, work_h = mi.rcWork.bottom - mi.rcWork.top;
        i32 ww = Min((i32)(1280 * g.dpi_scale), (i32)(work_w * 0.92f));
        i32 wh = Min((i32)(760 * g.dpi_scale), (i32)(work_h * 0.92f));
        RECT wr = {0, 0, ww, wh};
        AdjustWindowRectEx(&wr, WS_OVERLAPPEDWINDOW, FALSE, 0);
        i32 x = mi.rcWork.left + (work_w - (wr.right - wr.left)) / 2;
        i32 y = mi.rcWork.top + (work_h - (wr.bottom - wr.top)) / 2;
        HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"DrawIt-RaceIt", WS_OVERLAPPEDWINDOW, x, y, wr.right - wr.left,
                                    wr.bottom - wr.top, nullptr, nullptr, inst, nullptr);
        if (!hwnd) {
            MessageBoxW(nullptr, L"Could not create the game window.", L"DrawIt-RaceIt", MB_OK | MB_ICONERROR);
            return 1;
        }
        win32::g_hwnd = hwnd;
        typedef UINT(WINAPI * GetDpiForWindowFn)(HWND);
        if (HMODULE user = GetModuleHandleW(L"user32.dll")) {
            GetDpiForWindowFn fn = (GetDpiForWindowFn)(void*)GetProcAddress(user, "GetDpiForWindow");
            if (fn) g.dpi_scale = (f32)fn(hwnd) / 96.0f;
        }
        RECT cr;
        GetClientRect(hwnd, &cr);
        g.width = cr.right - cr.left;
        g.height = cr.bottom - cr.top;
        if (!win32::gfx_init(hwnd, g.width, g.height, warp, gfx_debug)) {
            MessageBoxW(hwnd,
                        L"DrawIt-RaceIt needs Direct3D 11 graphics. Please update your graphics driver.\n\nDetails are in "
                        L"log.txt in %APPDATA%\\NWorks\\DrawIt-RaceIt.",
                        L"DrawIt-RaceIt", MB_OK | MB_ICONERROR);
            return 3;
        }
        if (!game_init(args)) {
            DestroyWindow(hwnd);
            return 2;
        }
        {
            Array<wchar_t> wt;
            if (g.title.len()) SetWindowTextW(hwnd, win32::widen(g.title.str(), &wt));
        }
        ShowWindow(hwnd, show == SW_SHOWMINIMIZED ? SW_SHOWNORMAL : show);
        UpdateWindow(hwnd);

        while (g.running) {
            MSG m;
            while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
                if (m.message == WM_QUIT) g.running = false;
                TranslateMessage(&m);
                DispatchMessageW(&m);
            }
            if (!g.running) break;
            if (g.minimized) {
                WaitMessage();
                g.last_time = plat::now_seconds();
                continue;
            }
            run_frame();
        }
        game_shutdown();
        DestroyWindow(hwnd);
        win32::g_hwnd = nullptr;
    }

    plat::audio_stop();
    win32::fonts_shutdown();
    win32::image_shutdown();
    win32::gfx_shutdown();
    timeEndPeriod(1);
    CoUninitialize();
    LOG_INFO("Exit code %d", exit_code);
    if (g.log_file) fclose(g.log_file);
    g.log_file = nullptr;
    return exit_code;
}
