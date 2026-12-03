// Time, files, folders, threads, clipboard and shell helpers.
#include "win32_internal.h"

#include <shellapi.h>

namespace win32 {

HWND g_hwnd = nullptr;
bool g_want_hand_cursor = false;

static StrBuf g_exe_dir, g_data_dir, g_user_dir;

void set_paths(Str exe_dir, Str data_dir, Str user_dir) {
    g_exe_dir.set(exe_dir);
    g_data_dir.set(data_dir);
    g_user_dir.set(user_dir);
    plat::dir_create_all(user_dir);
}

const wchar_t* widen(Str s, Array<wchar_t>* buf) {
    buf->clear();
    if (s.len == 0) {
        buf->push(0);
        return buf->data;
    }
    int n = MultiByteToWideChar(CP_UTF8, 0, s.ptr, (int)s.len, nullptr, 0);
    buf->resize((u32)n + 1);
    MultiByteToWideChar(CP_UTF8, 0, s.ptr, (int)s.len, buf->data, n);
    (*buf)[(u32)n] = 0;
    return buf->data;
}

void narrow(const wchar_t* w, i32 len, StrBuf* out) {
    out->clear();
    if (!w || len == 0) {
        out->set("");
        return;
    }
    int n = WideCharToMultiByte(CP_UTF8, 0, w, len, nullptr, 0, nullptr, nullptr);
    if (n <= 0) {
        out->set("");
        return;
    }
    out->buf.resize((u32)n + 1);
    WideCharToMultiByte(CP_UTF8, 0, w, len, out->buf.data, n, nullptr, nullptr);
    out->buf[(u32)n] = '\0';
    // Drop an embedded terminator when len was -1.
    if (len < 0) out->buf.count = (u32)strlen(out->buf.data) + 1;
}

void narrow(const wchar_t* w, StrBuf* out) { narrow(w, -1, out); }

}  // namespace win32

using namespace win32;

namespace plat {

// ---- Time

static f64 qpc_freq_inv() {
    static f64 inv = 0;
    if (inv == 0) {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        inv = 1.0 / (f64)f.QuadPart;
    }
    return inv;
}

f64 now_seconds() {
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (f64)c.QuadPart * qpc_freq_inv();
}

i64 unix_time_ms() {
    FILETIME ft;
    GetSystemTimePreciseAsFileTime(&ft);
    u64 t = ((u64)ft.dwHighDateTime << 32) | ft.dwLowDateTime;  // 100 ns since 1601
    return (i64)((t - 116444736000000000ull) / 10000ull);
}

void sleep_ms(u32 ms) { Sleep(ms); }

// ---- Files

bool file_read(Str path, Array<u8>* out) {
    Array<wchar_t> w;
    HANDLE h = CreateFileW(widen(path, &w), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size;
    if (!GetFileSizeEx(h, &size) || size.QuadPart > 0x7FFFFFFF) {
        CloseHandle(h);
        return false;
    }
    out->resize((u32)size.QuadPart);
    DWORD total = 0;
    while (total < (DWORD)size.QuadPart) {
        DWORD got = 0;
        if (!ReadFile(h, out->data + total, (DWORD)size.QuadPart - total, &got, nullptr) || got == 0) break;
        total += got;
    }
    CloseHandle(h);
    if (total != (DWORD)size.QuadPart) {
        out->clear();
        return false;
    }
    return true;
}

bool file_read_text(Str path, StrBuf* out) {
    Array<u8> bytes;
    if (!file_read(path, &bytes)) return false;
    out->set(Str((const char*)bytes.data, bytes.count));
    return true;
}

bool file_write_atomic(Str path, const void* data, usize size) {
    StrBuf tmp = str_copy(path);
    tmp.append(".tmp");
    Array<wchar_t> wtmp, wpath;
    widen(tmp.str(), &wtmp);
    widen(path, &wpath);
    HANDLE h = CreateFileW(wtmp.data, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    const u8* p = (const u8*)data;
    usize left = size;
    bool ok = true;
    while (left > 0) {
        DWORD chunk = (DWORD)Min(left, (usize)(1u << 30));
        DWORD wrote = 0;
        if (!WriteFile(h, p, chunk, &wrote, nullptr) || wrote != chunk) {
            ok = false;
            break;
        }
        p += wrote;
        left -= wrote;
    }
    if (ok) ok = FlushFileBuffers(h) != 0;
    CloseHandle(h);
    if (ok) ok = MoveFileExW(wtmp.data, wpath.data, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
    if (!ok) DeleteFileW(wtmp.data);
    return ok;
}

bool file_exists(Str path) {
    Array<wchar_t> w;
    DWORD a = GetFileAttributesW(widen(path, &w));
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool file_delete(Str path) {
    Array<wchar_t> w;
    return DeleteFileW(widen(path, &w)) != 0;
}

i64 file_mtime(Str path) {
    Array<wchar_t> w;
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(widen(path, &w), GetFileExInfoStandard, &d)) return 0;
    return (i64)(((u64)d.ftLastWriteTime.dwHighDateTime << 32) | d.ftLastWriteTime.dwLowDateTime);
}

bool dir_create_all(Str path) {
    StrBuf p = str_copy(path);
    for (usize i = 0; i < p.len(); i++)
        if (p.buf[(u32)i] == '/') p.buf[(u32)i] = '\\';
    Array<wchar_t> w;
    for (usize i = 1; i <= p.len(); i++) {
        if (i == p.len() || p.c_str()[i] == '\\') {
            Str part = str_sub(p.str(), 0, i);
            if (part.len == 2 && part.ptr[1] == ':') continue;  // drive letter
            DWORD a = GetFileAttributesW(widen(part, &w));
            if (a == INVALID_FILE_ATTRIBUTES) {
                if (!CreateDirectoryW(w.data, nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return false;
            }
        }
    }
    return true;
}

bool dir_list(Str path, Array<StrBuf>* names) {
    names->clear();
    StrBuf pattern = str_copy(path);
    pattern.append("\\*");
    Array<wchar_t> w;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(widen(pattern.str(), &w), &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        StrBuf& n = names->push();
        narrow(fd.cFileName, &n);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return true;
}

Str user_data_dir() { return g_user_dir.str(); }
Str game_data_dir() { return g_data_dir.str(); }
Str exe_dir() { return g_exe_dir.str(); }

void open_folder(Str path) {
    Array<wchar_t> w;
    ShellExecuteW(nullptr, L"open", widen(path, &w), nullptr, nullptr, SW_SHOWNORMAL);
}

void open_url(Str url) {
    if (!str_starts_with(url, "https://")) return;
    Array<wchar_t> w;
    ShellExecuteW(nullptr, L"open", widen(url, &w), nullptr, nullptr, SW_SHOWNORMAL);
}

// ---- Threads

static_assert(sizeof(SRWLOCK) == sizeof(void*), "SRWLOCK is one pointer");

void mutex_init(Mutex* m) { InitializeSRWLock((SRWLOCK*)&m->handle); }
void mutex_lock(Mutex* m) { AcquireSRWLockExclusive((SRWLOCK*)&m->handle); }
void mutex_unlock(Mutex* m) { ReleaseSRWLockExclusive((SRWLOCK*)&m->handle); }

// ---- Clipboard and cursor

void clipboard_set(Str text) {
    if (!OpenClipboard(g_hwnd)) return;
    EmptyClipboard();
    Array<wchar_t> w;
    widen(text, &w);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, w.count * sizeof(wchar_t));
    if (mem) {
        void* dst = GlobalLock(mem);
        memcpy(dst, w.data, w.count * sizeof(wchar_t));
        GlobalUnlock(mem);
        if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
    }
    CloseClipboard();
}

bool clipboard_get(StrBuf* out) {
    if (!OpenClipboard(g_hwnd)) return false;
    bool ok = false;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (h) {
        const wchar_t* w = (const wchar_t*)GlobalLock(h);
        if (w) {
            narrow(w, out);
            ok = true;
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return ok;
}

void set_cursor_hand(bool hand) { g_want_hand_cursor = hand; }

}  // namespace plat
