#include "updater.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../engine/base/log.h"
#include "../engine/base/sha256.h"
#include "../engine/base/version.h"
#include "../engine/io/json.h"
#include "settings.h"
#include "update_key.h"
#include "version.h"

namespace {

const char* DEFAULT_URL = "https://github.com/User-beta/DrawIt-RaceIt/releases/latest/download/update.json";
const char* DOWNLOAD_PAGE = "https://github.com/User-beta/DrawIt-RaceIt/releases/latest";
const i64 MAX_SETUP_BYTES = 512ll * 1024 * 1024;

struct State {
    plat::Mutex lock;
    UpdateState state = UpdateState::Idle;
    StrBuf message;          // error text for Failed
    UpdateInfo info;         // written by the worker before it sets Available
    StrBuf setup_path;       // the downloaded Setup (Ready)
    plat::HttpProgress progress;
    StrBuf url;
    bool installed = false;
    bool busy = false;       // a worker thread is running
};

State g;

void set_state(UpdateState s, Str message = Str()) {
    plat::mutex_lock(&g.lock);
    g.state = s;
    g.message.set(message);
    plat::mutex_unlock(&g.lock);
}

int hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool parse_hex(Str s, u8* out, usize n) {
    s = str_trim(s);
    if (s.len != n * 2) return false;
    for (usize i = 0; i < n; i++) {
        int hi = hex_value(s.ptr[i * 2]), lo = hex_value(s.ptr[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = (u8)(hi * 16 + lo);
    }
    return true;
}

const char* http_text(plat::HttpResult r, i32 status) {
    switch (r) {
        case plat::HttpResult::Ok: return "ok";
        case plat::HttpResult::Cancelled: return "cancelled";
        case plat::HttpResult::TooLarge: return "the download is larger than expected";
        case plat::HttpResult::HttpError: return status == 404 ? "no release found" : "the server refused";
        default: return "no connection";
    }
}

// Reads update.json and its signature. Runs on the worker thread (or directly in the update test).
bool do_check() {
    set_state(UpdateState::Checking);
    Array<u8> body, sig_text;
    i32 status = 0;
    plat::HttpResult r = plat::http_get(g.url.str(), &body, &status, nullptr, 64 * 1024);
    if (r != plat::HttpResult::Ok) {
        set_state(UpdateState::Failed, str_format("Could not check for updates: %s.", http_text(r, status)).str());
        return false;
    }
    StrBuf sig_url = str_copy(g.url.str());
    sig_url.append(".sig");
    r = plat::http_get(sig_url.str(), &sig_text, &status, nullptr, 4 * 1024);
    u8 key[64], sig[64];
    bool key_ok = parse_hex(Str(UPDATE_PUBLIC_KEY_HEX), key, 64);
    if (r != plat::HttpResult::Ok || !key_ok || !parse_hex(Str((const char*)sig_text.data, sig_text.count), sig, 64) ||
        !plat::verify_p256(key, body.data, body.count, sig)) {
        LOG_WARN("update.json signature missing or wrong");
        set_state(UpdateState::Failed, "The update information could not be verified, so it was ignored.");
        return false;
    }

    json::Doc doc;
    if (!json::parse(&doc, Str((const char*)body.data, body.count)) ||
        !str_eq(json::get_str(doc.root, "format", ""), "drawit-update")) {
        set_state(UpdateState::Failed, "The update information is not readable.");
        return false;
    }
    UpdateInfo info;
    info.version.set(json::get_str(doc.root, "version", ""));
    if (const json::Value* notes = json::get_array(doc.root, "notes"))
        for (const json::Value* n = notes->first; n; n = n->next)
            if (n->type == json::Type::String) info.notes.push().set(n->string);
    const json::Value* win = json::get_object(doc.root, "windows");
    info.url.set(json::get_str(win, "url", ""));
    info.sha256.set(json::get_str(win, "sha256", ""));
    info.size = (i64)json::get_num(win, "size", 0);

    Version mine, theirs;
    version_parse(DRAWIT_VERSION, &mine);
    if (!version_parse(info.version.str(), &theirs) || info.url.len() == 0 || info.sha256.len() != 64 || info.size <= 0) {
        set_state(UpdateState::Failed, "The update information is incomplete.");
        return false;
    }
    if (version_compare(theirs, mine) <= 0) {
        set_state(UpdateState::UpToDate);
        return true;
    }
    plat::mutex_lock(&g.lock);
    g.info = static_cast<UpdateInfo&&>(info);
    g.state = UpdateState::Available;
    plat::mutex_unlock(&g.lock);
    LOG_INFO("Update available: %s", g.info.version.c_str());
    return true;
}

bool do_download() {
    set_state(UpdateState::Downloading);
    g.progress.cancel = false;
    Array<u8> data;
    i32 status = 0;
    plat::HttpResult r = plat::http_get(g.info.url.str(), &data, &status, &g.progress, Min(g.info.size, MAX_SETUP_BYTES));
    if (r != plat::HttpResult::Ok) {
        set_state(UpdateState::Failed, str_format("The download did not finish: %s.", http_text(r, status)).str());
        return false;
    }
    u8 digest[32];
    char hex[65];
    sha256(data.data, data.count, digest);
    sha256_hex(digest, hex);
    if ((i64)data.count != g.info.size || !str_eq_nocase(Str(hex), g.info.sha256.str())) {
        LOG_WARN("Downloaded Setup does not match update.json (size %u, sha256 %s)", data.count, hex);
        set_state(UpdateState::Failed, "The download was damaged, so it was not used. Try again later.");
        return false;
    }
    StrBuf dir = str_copy(plat::user_data_dir());
    dir.append("/updates");
    plat::dir_create_all(dir.str());
    StrBuf path = str_format("%s/DrawIt-RaceIt-Setup-%s.exe", dir.c_str(), g.info.version.c_str());
    if (!plat::file_write_atomic(path.str(), data.data, data.count)) {
        set_state(UpdateState::Failed, "The download could not be saved.");
        return false;
    }
    plat::mutex_lock(&g.lock);
    g.setup_path = static_cast<StrBuf&&>(path);
    g.state = UpdateState::Ready;
    plat::mutex_unlock(&g.lock);
    return true;
}

void check_job(void*) {
    do_check();
    g.busy = false;
}

void download_job(void*) {
    do_download();
    g.busy = false;
}

// Setup arguments: silent, wait for this game to close, keep the user's choices, start the game again.
StrBuf setup_args(Str relaunch_args) {
    StrBuf a = str_format("/S /WAIT=%u /LAUNCH", plat::process_id());
    if (relaunch_args.len) {
        a.append(" \"/ARGS=");
        for (usize i = 0; i < relaunch_args.len; i++) {
            if (relaunch_args.ptr[i] == '"') a.append_char('\\');
            a.append_char(relaunch_args.ptr[i]);
        }
        a.append("\"");
    }
    return a;
}

void clean_old_downloads() {
    StrBuf dir = str_copy(plat::user_data_dir());
    dir.append("/updates");
    Array<StrBuf> names;
    if (!plat::dir_list(dir.str(), &names)) return;
    for (const StrBuf& n : names) {
        StrBuf p = str_format("%s/%s", dir.c_str(), n.c_str());
        plat::file_delete(p.str());
    }
}

}  // namespace

void updater_init(const AppArgs& args) {
    plat::mutex_init(&g.lock);
    g.url.set(args.value("--update-url", DEFAULT_URL));
    StrBuf uninstaller = str_copy(plat::exe_dir());
    uninstaller.append("/Uninstall.exe");
    g.installed = plat::file_exists(uninstaller.str());
    if (args.has("--update-preview")) {  // render tests: show the screens as if an update were found
        g.info.version.set(args.value("--update-preview"));
        g.info.notes.push().set("A preview of the update notes.");
        g.installed = true;
        g.state = UpdateState::Available;
        return;
    }
    if (plat::is_headless()) return;
    clean_old_downloads();
    if (settings().check_updates) updater_check();
}

void updater_check() {
    if (g.busy || g.state == UpdateState::Downloading) return;
    g.busy = true;
    if (!plat::thread_start(check_job, nullptr)) g.busy = false;
}

void updater_download() {
    if (g.busy || g.state != UpdateState::Available || !g.installed) return;
    g.busy = true;
    if (!plat::thread_start(download_job, nullptr)) g.busy = false;
}

void updater_install() {
    if (g.state != UpdateState::Ready) return;
    LOG_INFO("Starting %s to update to %s", g.setup_path.c_str(), g.info.version.c_str());
    if (plat::run_program(g.setup_path.str(), setup_args(Str()).str())) plat::request_quit();
    else set_state(UpdateState::Failed, "The installer could not be started.");
}

void updater_open_download_page() { plat::open_url(DOWNLOAD_PAGE); }

UpdateState updater_state() {
    plat::mutex_lock(&g.lock);
    UpdateState s = g.state;
    plat::mutex_unlock(&g.lock);
    return s;
}

const UpdateInfo& updater_info() { return g.info; }

f32 updater_progress() {
    i64 total = g.progress.total, got = g.progress.received;
    return total > 0 ? Clamp((f32)((f64)got / (f64)total), 0.0f, 1.0f) : -1.0f;
}

bool updater_installed_copy() { return g.installed; }

void updater_message(StrBuf* out) {
    plat::mutex_lock(&g.lock);
    switch (g.state) {
        case UpdateState::Idle: out->set("Not checked yet."); break;
        case UpdateState::Checking: out->set("Checking for updates..."); break;
        case UpdateState::UpToDate: out->set("You have the newest version (" DRAWIT_VERSION ")."); break;
        case UpdateState::Available: *out = str_format("Version %s is available.", g.info.version.c_str()); break;
        case UpdateState::Downloading: out->set("Downloading the update..."); break;
        case UpdateState::Ready: *out = str_format("Version %s is ready to install.", g.info.version.c_str()); break;
        case UpdateState::Failed: out->set(g.message.str()); break;
    }
    plat::mutex_unlock(&g.lock);
}

bool updater_command_line(const AppArgs& args, i32* exit_code) {
    if (args.has("--version-report")) {
        StrBuf text = str_format("%s\n", DRAWIT_VERSION);
        *exit_code = plat::file_write_atomic(args.value("--version-report"), text.c_str(), text.len()) ? 0 : 1;
        return true;
    }
    if (!args.has("--update-test")) return false;
    plat::mutex_init(&g.lock);
    g.url.set(args.value("--update-test"));
    g.installed = true;
    StrBuf msg;
    if (!do_check() || g.state != UpdateState::Available) {
        updater_message(&msg);
        printf("Update test: no update found: %s\n", msg.c_str());
        if (args.has("--report")) {
            StrBuf line = str_format("no update: %s\n", msg.c_str());
            plat::file_write_atomic(args.value("--report"), line.c_str(), line.len());
        }
        *exit_code = 1;
        return true;
    }
    printf("Update test: %s offers %s\n", g.url.c_str(), g.info.version.c_str());
    if (!do_download()) {
        updater_message(&msg);
        printf("Update test: download failed: %s\n", msg.c_str());
        *exit_code = 1;
        return true;
    }
    printf("Update test: downloaded and verified %s\n", g.setup_path.c_str());
    Str report = args.value("--report"), user_dir = args.value("--user-dir");
    StrBuf relaunch = str_format("--version-report \"%.*s\"", (int)report.len, report.ptr);
    if (user_dir.len) relaunch.appendf(" --user-dir \"%.*s\"", (int)user_dir.len, user_dir.ptr);
    StrBuf setup = setup_args(relaunch.str());
    setup.append(" /NOSTARTMENU /NODESKTOP");
    *exit_code = plat::run_program(g.setup_path.str(), setup.str()) ? 0 : 1;
    printf("Update test: started Setup %s\n", setup.c_str());
    fflush(stdout);
    return true;
}
