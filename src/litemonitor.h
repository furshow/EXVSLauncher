// LiteMonitor inside the launcher: a light Live Monitor (LazySheep's LiteMonitor, Furshow's fork) embedded as
// LITEMONITOR_EXE (third_party/litemonitor). The launcher writes it next to the game as LiteMonitor.exe and keeps it
// up to date:
//   - missing                      -> installed at start
//   - same bytes as the bundled one -> "current"
//   - the file the launcher wrote last time (its SHA-256 in EXVSLauncher.ini [LiteMonitor] InstalledSha) but a new
//     launcher brings another build -> replaced at start ("updated")
//   - any other LiteMonitor.exe (copied by hand, a test build) -> "custom": never replaced on its own, the Play page
//     offers an Update button.
// A running LiteMonitor.exe is renamed to LiteMonitor.old.exe first (Windows lets a running exe be renamed); the
// .old file is deleted the next time it isn't running.
#pragma once
#include "litemonitor_version.h"   // LITEMONITOR_BUNDLED_VERSION, generated from third_party/litemonitor/VERSION.txt

static std::string lite_sha256(const void *data, size_t n) {
    BCRYPT_ALG_HANDLE alg = NULL; BCRYPT_HASH_HANDLE h = NULL;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, NULL, 0) != 0) return "";
    std::string hex;
    if (BCryptCreateHash(alg, &h, NULL, 0, NULL, 0, 0) == 0) {
        BCryptHashData(h, (PUCHAR)data, (ULONG)n, 0);
        hex = sha256_hex(h);   // update.h
        BCryptDestroyHash(h);
    }
    BCryptCloseAlgorithmProvider(alg, 0);
    return hex;
}
static bool lite_bundled(const char *&data, DWORD &size) {
    HRSRC r = FindResourceW(NULL, L"LITEMONITOR_EXE", MAKEINTRESOURCEW(10) /*RT_RCDATA*/);
    if (!r) return false;
    size = SizeofResource(NULL, r);
    data = (const char *)LockResource(LoadResource(NULL, r));
    return data && size;
}
static std::string lite_file_sha(const std::wstring &p) {   // "" = can't read
    HANDLE f = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return "";
    LARGE_INTEGER fs; GetFileSizeEx(f, &fs);
    std::vector<char> buf(fs.QuadPart > 0 && fs.QuadPart < (64ll << 20) ? (size_t)fs.QuadPart : 0); DWORD rd = 0;
    bool ok = !buf.empty() && ReadFile(f, buf.data(), (DWORD)buf.size(), &rd, NULL) && rd == buf.size();
    CloseHandle(f);
    return ok ? lite_sha256(buf.data(), buf.size()) : "";
}
// Writes the bundled LiteMonitor.exe ("" = ok, else an error)
static std::string lite_write() {
    const char *data; DWORD size;
    if (!lite_bundled(data, size)) return "This launcher build doesn't include LiteMonitor";
    std::wstring dst = path_of(L"LiteMonitor.exe"), old = path_of(L"LiteMonitor.old.exe");
    DeleteFileW(old.c_str());
    if (exists(dst) && !DeleteFileW(dst.c_str()) && !MoveFileExW(dst.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING))
        return "LiteMonitor.exe is in use: close the Live Monitor and try again";
    std::wstring tmp = path_of(L"LiteMonitor.new.exe");
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return "Could not write LiteMonitor.exe in the game folder";
    DWORD w = 0; BOOL ok = WriteFile(f, data, size, &w, NULL); CloseHandle(f);
    if (!ok || w != size || !MoveFileExW(tmp.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmp.c_str());
        if (!exists(dst) && exists(old)) MoveFileW(old.c_str(), dst.c_str());   // put the previous one back
        return "Could not write LiteMonitor.exe in the game folder";
    }
    Ini(L"EXVSLauncher.ini").set("LiteMonitor", "InstalledSha", lite_sha256(data, size));
    log_line("LiteMonitor %s installed (%lu bytes)", LITEMONITOR_BUNDLED_VERSION, size);
    return "";
}
static std::string g_lite_status = "current";   // missing / current / updated / custom / error
static std::string g_lite_error;
// At launcher start: install a missing LiteMonitor, update the one the launcher wrote before.
static void lite_sync() {
    const char *data; DWORD size;
    if (!lite_bundled(data, size)) return;
    if (!exists(path_of(CLIENT_EXE)) && !exists(path_of(LM_EXE))) return;   // not in a game folder
    if (exists(path_of(L"LiteMonitor.old.exe"))) DeleteFileW(path_of(L"LiteMonitor.old.exe").c_str());
    std::wstring p = path_of(L"LiteMonitor.exe");
    std::string bundled = lite_sha256(data, size);
    Ini me(L"EXVSLauncher.ini");
    std::string tracked = me.get("LiteMonitor", "InstalledSha");
    if (!exists(p)) {
        g_lite_error = lite_write();
        g_lite_status = g_lite_error.empty() ? "updated" : "error";
        return;
    }
    std::string cur = lite_file_sha(p);
    if (cur.empty()) { g_lite_status = "current"; return; }   // unreadable: leave it alone
    if (cur == bundled) {
        if (tracked != bundled) me.set("LiteMonitor", "InstalledSha", bundled);
        g_lite_status = "current";
    } else if (!tracked.empty() && cur == tracked) {
        g_lite_error = lite_write();
        g_lite_status = g_lite_error.empty() ? "updated" : "error";
    } else g_lite_status = "custom";
}
static json lite_state() {
    const char *data; DWORD size;
    bool bundled = lite_bundled(data, size);
    std::string st = !bundled ? "none" : exists(path_of(L"LiteMonitor.exe")) ? g_lite_status : "missing";
    return { {"status", st}, {"version", LITEMONITOR_BUNDLED_VERSION}, {"error", g_lite_error} };
}
static json lite_install() {   // Update button: replace any LiteMonitor.exe with the bundled one
    std::string err = lite_write();
    if (!err.empty()) return { {"ok", false}, {"error", err} };
    g_lite_status = "current"; g_lite_error.clear();
    return { {"ok", true}, {"state", lite_state()} };
}

// --lite-test <game dir> <out.json>: install / current / update of the launcher's own / custom left alone / Update
// button / replacing a running LiteMonitor.exe (a hidden copy of ping.exe stands in for it). Runs no window.
static int lite_selftest(const wchar_t *dir, const wchar_t *out) {
    init_dir(dir);
    json r;
    std::wstring p = path_of(L"LiteMonitor.exe");
    const char *data; DWORD size;
    std::string bundled = lite_bundled(data, size) ? lite_sha256(data, size) : "";
    auto put = [&](const std::wstring &src) { CopyFileW(src.c_str(), p.c_str(), FALSE); };
    auto step = [&](const char *name) {
        r[name] = { {"status", g_lite_status}, {"error", g_lite_error}, {"isBundled", lite_file_sha(p) == bundled},
                    {"tracked", Ini(L"EXVSLauncher.ini").get("LiteMonitor", "InstalledSha") == bundled}, {"oldExists", exists(path_of(L"LiteMonitor.old.exe"))} };
    };
    wchar_t sys[MAX_PATH]; GetSystemDirectoryW(sys, MAX_PATH);
    std::wstring ping = std::wstring(sys) + L"\\PING.EXE", where = std::wstring(sys) + L"\\where.exe";
    DeleteFileW(p.c_str());
    lite_sync(); step("1_missing_installed");
    g_lite_status = "?"; lite_sync(); step("2_again_current");
    put(where); Ini(L"EXVSLauncher.ini").set("LiteMonitor", "InstalledSha", lite_file_sha(p));
    lite_sync(); step("3_old_own_updated");
    put(where); lite_sync(); step("4_custom_left_alone");
    r["4_custom_is_where"] = lite_file_sha(p) == lite_file_sha(where);
    r["5_install_button"] = lite_install(); step("5_after_install");
    // running: the launcher-installed file is a running program
    put(ping); Ini(L"EXVSLauncher.ini").set("LiteMonitor", "InstalledSha", lite_file_sha(p));
    STARTUPINFOW si = { sizeof(si) }; PROCESS_INFORMATION pi = {};
    std::wstring cmd = L"\"" + p + L"\" -n 30 127.0.0.1";
    BOOL started = CreateProcessW(p.c_str(), &cmd[0], NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, g_dir.c_str(), &si, &pi);
    r["6_running_started"] = (bool)started;
    Sleep(300);
    lite_sync(); step("6_running_updated");
    if (started) { TerminateProcess(pi.hProcess, 0); WaitForSingleObject(pi.hProcess, 5000); CloseHandle(pi.hProcess); CloseHandle(pi.hThread); }
    lite_sync(); step("7_old_cleaned");
    r["state"] = lite_state();
    FILE *f = _wfopen(out, L"wb"); if (!f) return 1;
    std::string t = r.dump(2); fwrite(t.data(), 1, t.size(), f); fclose(f);
    return 0;
}
