// Threads, launching programs, HTTPS downloads (WinHTTP) and signature checks (CNG / BCrypt).
#include "win32_internal.h"

#include <stdio.h>
#include <wchar.h>

#include <bcrypt.h>
#include <shellapi.h>
#include <winhttp.h>

#include "../../engine/base/log.h"
#include "version.h"

namespace plat {

// ---- Threads and processes

namespace {
struct ThreadStart {
    void (*fn)(void*);
    void* user;
};
DWORD WINAPI thread_main(void* p) {
    ThreadStart s = *(ThreadStart*)p;
    mem_free(p);
    s.fn(s.user);
    return 0;
}
}  // namespace

bool thread_start(void (*fn)(void* user), void* user) {
    ThreadStart* s = (ThreadStart*)mem_alloc(sizeof(ThreadStart));
    s->fn = fn;
    s->user = user;
    HANDLE h = CreateThread(nullptr, 0, thread_main, s, 0, nullptr);
    if (!h) {
        mem_free(s);
        return false;
    }
    CloseHandle(h);
    return true;
}

namespace {
struct ParallelRun {
    void (*fn)(void*, u32);
    void* user;
    u32 count;
    volatile long next;
};
DWORD WINAPI parallel_worker(void* p) {
    ParallelRun* r = (ParallelRun*)p;
    for (;;) {
        u32 i = (u32)InterlockedIncrement(&r->next) - 1u;
        if (i >= r->count) break;
        r->fn(r->user, i);
    }
    return 0;
}
}  // namespace

void parallel_for(u32 count, void (*fn)(void* user, u32 index), void* user) {
    if (!count) return;
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    u32 workers = Min((u32)Max(1, (i32)si.dwNumberOfProcessors) - 1u, Min(count - 1u, 15u));
    ParallelRun r = {fn, user, count, 0};
    HANDLE threads[15];
    u32 started = 0;
    for (u32 i = 0; i < workers; i++) {
        threads[started] = CreateThread(nullptr, 0, parallel_worker, &r, 0, nullptr);
        if (threads[started]) started++;
    }
    parallel_worker(&r);
    if (started) WaitForMultipleObjects(started, threads, TRUE, INFINITE);
    for (u32 i = 0; i < started; i++) CloseHandle(threads[i]);
}

namespace {
struct JobStart {
    void (*fn)(void*);
    void* user;
};
DWORD WINAPI job_main(void* p) {
    JobStart s = *(JobStart*)p;
    mem_free(p);
    s.fn(s.user);
    return 0;
}
}  // namespace

bool job_start(Job* job, void (*fn)(void* user), void* user) {
    JobStart* s = (JobStart*)mem_alloc(sizeof(JobStart));
    s->fn = fn;
    s->user = user;
    HANDLE h = CreateThread(nullptr, 0, job_main, s, 0, nullptr);
    if (!h) {
        mem_free(s);
        job->handle = nullptr;
        fn(user);  // no thread: run it now
        return false;
    }
    job->handle = h;
    return true;
}

void job_wait(Job* job) {
    if (!job->handle) return;
    WaitForSingleObject((HANDLE)job->handle, INFINITE);
    CloseHandle((HANDLE)job->handle);
    job->handle = nullptr;
}

u32 process_id() { return (u32)GetCurrentProcessId(); }

bool run_program(Str exe, Str args) {
    Array<wchar_t> we, wa;
    SHELLEXECUTEINFOW info = {};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_NOASYNC;
    info.lpVerb = L"open";
    info.lpFile = win32::widen(exe, &we);
    info.lpParameters = win32::widen(args, &wa);
    info.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&info)) {
        LOG_ERROR("Could not start %.*s (error %lu)", (int)exe.len, exe.ptr, GetLastError());
        return false;
    }
    return true;
}

// ---- HTTPS

HttpResult http_get(Str url, Array<u8>* out, i32* status, HttpProgress* progress, i64 max_bytes) {
    out->clear();
    *status = 0;
    Array<wchar_t> wurl;
    const wchar_t* u = win32::widen(url, &wurl);

    URL_COMPONENTS parts = {};
    parts.dwStructSize = sizeof(parts);
    wchar_t host[256], path[2048];
    parts.lpszHostName = host;
    parts.dwHostNameLength = ARRAY_COUNT(host);
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = ARRAY_COUNT(path);
    wchar_t extra[1024];
    parts.lpszExtraInfo = extra;
    parts.dwExtraInfoLength = ARRAY_COUNT(extra);
    if (!WinHttpCrackUrl(u, 0, 0, &parts)) {
        LOG_ERROR("Bad address: %.*s", (int)url.len, url.ptr);
        return HttpResult::NetworkError;
    }
    wchar_t full_path[3072];
    _snwprintf(full_path, ARRAY_COUNT(full_path), L"%s%s", path, extra);
    full_path[ARRAY_COUNT(full_path) - 1] = 0;

    wchar_t agent[64];
    _snwprintf(agent, ARRAY_COUNT(agent), L"DrawIt-RaceIt/%hs", DRAWIT_VERSION);
    HINTERNET session = WinHttpOpen(agent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session)  // Windows before 8.1 lacks the automatic proxy mode
        session = WinHttpOpen(agent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) return HttpResult::NetworkError;
    DEFER { WinHttpCloseHandle(session); };
    WinHttpSetTimeouts(session, 10000, 10000, 15000, 30000);
    DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | 0x00002000 /* TLS 1.3 */;
    if (!WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols))) {
        protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
        WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols));
    }

    HINTERNET connect = WinHttpConnect(session, host, parts.nPort, 0);
    if (!connect) return HttpResult::NetworkError;
    DEFER { WinHttpCloseHandle(connect); };
    DWORD flags = parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET request = WinHttpOpenRequest(connect, L"GET", full_path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!request) return HttpResult::NetworkError;
    DEFER { WinHttpCloseHandle(request); };

    if (!WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request, nullptr)) {
        LOG_WARN("Download failed: %.*s (error %lu)", (int)url.len, url.ptr, GetLastError());
        return HttpResult::NetworkError;
    }
    DWORD code = 0, size = sizeof(code);
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX);
    *status = (i32)code;
    if (code != 200) {
        LOG_WARN("Download answered %lu: %.*s", code, (int)url.len, url.ptr);
        return HttpResult::HttpError;
    }
    wchar_t length_text[32];
    DWORD length_size = sizeof(length_text);
    i64 total = -1;
    if (WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, length_text, &length_size, WINHTTP_NO_HEADER_INDEX))
        total = _wtoi64(length_text);
    if (total > max_bytes) return HttpResult::TooLarge;
    if (progress) {
        progress->total = total;
        progress->received = 0;
    }
    if (total > 0) out->reserve((usize)total);

    u8 chunk[64 * 1024];
    for (;;) {
        if (progress && progress->cancel) return HttpResult::Cancelled;
        DWORD got = 0;
        if (!WinHttpReadData(request, chunk, sizeof(chunk), &got)) return HttpResult::NetworkError;
        if (got == 0) break;
        if ((i64)out->count + (i64)got > max_bytes) return HttpResult::TooLarge;
        out->push_many(chunk, got);
        if (progress) progress->received = (i64)out->count;
    }
    if (total >= 0 && (i64)out->count != total) return HttpResult::NetworkError;
    return HttpResult::Ok;
}

// ---- Signatures

bool verify_p256(const u8 public_key[64], const void* message, usize size, const u8 signature[64]) {
    u8 digest[32];
    {
        BCRYPT_ALG_HANDLE alg = nullptr;
        if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return false;
        DEFER { BCryptCloseAlgorithmProvider(alg, 0); };
        BCRYPT_HASH_HANDLE hash = nullptr;
        if (BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) != 0) return false;
        DEFER { BCryptDestroyHash(hash); };
        if (BCryptHashData(hash, (PUCHAR)message, (ULONG)size, 0) != 0) return false;
        if (BCryptFinishHash(hash, digest, sizeof(digest), 0) != 0) return false;
    }
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) != 0) return false;
    DEFER { BCryptCloseAlgorithmProvider(alg, 0); };
    u8 blob[sizeof(BCRYPT_ECCKEY_BLOB) + 64];
    BCRYPT_ECCKEY_BLOB* header = (BCRYPT_ECCKEY_BLOB*)blob;
    header->dwMagic = BCRYPT_ECDSA_PUBLIC_P256_MAGIC;
    header->cbKey = 32;
    for (int i = 0; i < 64; i++) blob[sizeof(BCRYPT_ECCKEY_BLOB) + i] = public_key[i];
    BCRYPT_KEY_HANDLE key = nullptr;
    if (BCryptImportKeyPair(alg, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key, blob, sizeof(blob), 0) != 0) return false;
    DEFER { BCryptDestroyKey(key); };
    return BCryptVerifySignature(key, nullptr, digest, sizeof(digest), (PUCHAR)signature, 64, 0) == 0;
}

}  // namespace plat
