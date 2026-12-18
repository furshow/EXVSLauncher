// EXVS Launcher - a modern launcher for EXVSIB (replacement for SnowLauncher).
//
// UI: ui/index.html (embedded as ui_html.h) shown in a WebView2 window through the webview library.
// Settings are kept in SnowLauncher.ini with the same keys SnowLauncher uses, so both launchers (and the
// EXVS Overlay) share them. On Play the game files are written the way SnowLauncher does it:
// config.ini (Client), lmnfig.ini (Live Monitor) and card.ini, then run_iboost_*_mode_v4.exe is started.
// Launcher-only options live in EXVSLauncher.ini.

#ifdef _WIN32
#define PLATFORM_WINDOWS 1
#else
#define PLATFORM_WINDOWS 0
#endif
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <commdlg.h>
#include <iphlpapi.h>
#include <tlhelp32.h>
#include <dwmapi.h>
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#else
// Linux: the Win32 calls the launcher uses, on POSIX (plat_linux.h); the game itself runs under Wine or Proton
#include "plat_linux.h"
#include <linux/joystick.h>
#include <sys/ioctl.h>
#include <gtk/gtk.h>
#endif

#include <algorithm>
#include <cmath>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <fstream>
#include <sstream>

#include "webview/webview.h"
#include "json.hpp"
#include "ui_html.h"
#include "overlay_version.h"   // OVERLAY_BUNDLED_VERSION, generated from ../EXVSOverlay/src/menu.h

using json = nlohmann::json;
static const char *VERSION = "1.12.0";

// ---------------------------------------------------------------------------------------------
// strings / paths
// ---------------------------------------------------------------------------------------------
static std::wstring widen(const std::string &s, UINT cp = CP_UTF8) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(cp, 0, s.data(), (int)s.size(), NULL, 0);
    std::wstring w(n, 0); MultiByteToWideChar(cp, 0, s.data(), (int)s.size(), &w[0], n); return w;
}
static std::string narrow(const std::wstring &w, UINT cp = CP_UTF8) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(cp, 0, w.data(), (int)w.size(), NULL, 0, NULL, NULL);
    std::string s(n, 0); WideCharToMultiByte(cp, 0, w.data(), (int)w.size(), &s[0], n, NULL, NULL); return s;
}
static std::string trim(std::string s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
static bool truthy(const std::string &s) { std::string t = trim(s); return _stricmp(t.c_str(), "true") == 0 || t == "1"; }
static const char *tf(bool b) { return b ? "True" : "False"; }

static std::wstring g_dir;   // game folder, with trailing backslash (Linux: slash)
#ifndef _WIN32
static json g_linux_monitors = json::array();   // [{w, h, primary}] in pixels, read on the GTK thread at start
#endif
static std::wstring path_of(const wchar_t *name) { return g_dir + name; }
static bool exists(const std::wstring &p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

static void log_line(const char *fmt, ...) {
    FILE *f = _wfopen(path_of(L"EXVSLauncher.log").c_str(), L"a");
    if (!f) return;
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(f, "[%04d-%02d-%02d %02d:%02d:%02d] ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f); fclose(f);
}

// ---------------------------------------------------------------------------------------------
// INI files. The game's files are ANSI, so values go through the system code page; the UI uses UTF-8.
// ---------------------------------------------------------------------------------------------
struct Ini {
    std::wstring path;
    explicit Ini(const wchar_t *name) : path(path_of(name)) {}
    std::string get(const char *sec, const char *key, const char *def = "") const {
        wchar_t buf[2048];
        GetPrivateProfileStringW(widen(sec).c_str(), widen(key).c_str(), widen(def).c_str(), buf, 2048, path.c_str());
        return trim(narrow(buf));
    }
    int geti(const char *sec, const char *key, int def) const {
        std::string v = get(sec, key, "");
        return v.empty() ? def : atoi(v.c_str());
    }
    bool getb(const char *sec, const char *key, bool def) const {
        std::string v = get(sec, key, "");
        return v.empty() ? def : truthy(v);
    }
    // Written with the ANSI API so existing non-ASCII bytes in the file are preserved as they are.
    void set(const char *sec, const char *key, const std::string &val) const {
        std::string a = narrow(widen(val), CP_ACP);
        WritePrivateProfileStringA(sec, key, a.c_str(), narrow(path, CP_ACP).c_str());
    }
    void del(const char *sec, const char *key) const {
        WritePrivateProfileStringA(sec, key, NULL, narrow(path, CP_ACP).c_str());
    }
};

// ---------------------------------------------------------------------------------------------
// Constants shared with SnowLauncher
// ---------------------------------------------------------------------------------------------
static const char *RES_NAMES[] = { "4k", "2k", "1080p", "720p", "480p", "240p", "144p" };
static const char *SKIP_NAMES[] = { "None", "SkipReminder", "SkipBrand", "SkipAll" };
struct WinSize { int w, h; };
static const WinSize WIN_SIZES[] = {   // SnowLauncher window list; 0/1 are borderless fullscreen
    {0, 0}, {0, 0}, {3840, 2160}, {3440, 1440}, {3200, 1800}, {2560, 1440}, {2560, 1080}, {2048, 1536}, {1920, 1200},
    {1920, 1080}, {1920, 823}, {1792, 768}, {1680, 1050}, {1680, 945}, {1600, 1200}, {1440, 900}, {1440, 810},
    {1400, 1050}, {1280, 1024}, {1280, 960}, {1280, 800}, {1280, 720}, {800, 640}, {800, 600}, {640, 480}, {320, 240} };
static const int WIN_COUNT = sizeof(WIN_SIZES) / sizeof(WIN_SIZES[0]);
static const char *KB_KEYS[] = { "Enabled", "Up", "Down", "Left", "Right", "ButtonA", "ButtonB", "ButtonC", "ButtonD", "ButtonAB",
                                 "ButtonBC", "ButtonAC", "ButtonABC", "Coin", "Card", "Kill", "Start", "Test" };
static const char *PAD_KEYS[] = { "Enabled", "Name", "ButtonA", "ButtonB", "ButtonC", "ButtonD", "ButtonAB", "ButtonBC", "ButtonAC",
                                  "ButtonABC", "Coin", "Card", "Start", "Test", "Service", "Kill", "KillBool", "TestBool", "ServiceBool" };
static const wchar_t *CLIENT_EXE = L"vsac29_Release.exe", *LM_EXE = L"vsac29_Release_LM.exe";

// ---------------------------------------------------------------------------------------------
// Processes
// ---------------------------------------------------------------------------------------------
static std::vector<DWORD> find_procs(const wchar_t *exe, bool in_game_dir = false) {
    std::vector<DWORD> out;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return out;
    PROCESSENTRY32W pe = { sizeof(pe) };
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
        if (_wcsicmp(pe.szExeFile, exe) != 0) continue;
        if (in_game_dir) {
            HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
            wchar_t p[MAX_PATH]; DWORD n = MAX_PATH; bool mine = false;
            if (h && QueryFullProcessImageNameW(h, 0, p, &n)) mine = _wcsnicmp(p, g_dir.c_str(), g_dir.size()) == 0;
            if (h) CloseHandle(h);
            if (!mine) continue;
        }
        out.push_back(pe.th32ProcessID);
    }
    CloseHandle(snap);
    return out;
}
static void kill_procs(const wchar_t *exe, bool in_game_dir) {
    for (DWORD pid : find_procs(exe, in_game_dir)) {
        HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
        if (h) { TerminateProcess(h, 0); CloseHandle(h); }
    }
}
static bool start_process(const std::wstring &exe, const std::wstring &args, const std::wstring &cwd, DWORD flags = 0, PROCESS_INFORMATION *out = NULL) {
    std::wstring cmd = L"\"" + exe + L"\"" + (args.empty() ? L"" : L" " + args);
    STARTUPINFOW si = { sizeof(si) }; PROCESS_INFORMATION pi;
    if (!CreateProcessW(NULL, &cmd[0], NULL, NULL, FALSE, flags, NULL, cwd.c_str(), &si, &pi)) {
        log_line("start failed: %s (%lu)", narrow(cmd).c_str(), GetLastError());
        return false;
    }
    log_line("started: %s", narrow(cmd).c_str());
    if (out) *out = pi; else { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
    return true;
}
static DWORD run_hidden_wait(const std::wstring &cmdline, DWORD timeout_ms) {
    std::wstring cmd = cmdline;
    STARTUPINFOW si = { sizeof(si) }; PROCESS_INFORMATION pi;
    if (!CreateProcessW(NULL, &cmd[0], NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, g_dir.c_str(), &si, &pi)) return (DWORD)-1;
    WaitForSingleObject(pi.hProcess, timeout_ms);
    DWORD code = 0; GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return code;
}

// ---------------------------------------------------------------------------------------------
// Programs the user can pick: the Live Monitor exe (the game's own LM or e.g. LiteMonitor) and the card server
// exe. EXVSLauncher.ini [Programs] LMExe / ServerExe hold the one in use ("" = the default), LMList / ServerList
// the ones the user added (paths separated by |). Paths inside the game folder are stored relative to it.
// ---------------------------------------------------------------------------------------------
static std::mutex g_prog_mx;
static std::string g_lm_sel, g_server_sel;   // as stored in the ini
static std::wstring abs_path(const std::string &p) {
    if (p.empty()) return L"";
    std::wstring w = widen(p);
#ifdef _WIN32
    for (auto &c : w) if (c == L'/') c = L'\\';
    bool absolute = (w.size() > 2 && w[1] == L':') || (w.size() > 1 && w[0] == L'\\' && w[1] == L'\\');
#else
    bool absolute = !w.empty() && w[0] == L'/';
#endif
    return absolute ? w : g_dir + w;
}
static std::string rel_path(const std::wstring &p) {   // relative to the game folder when inside it
    if (p.size() > g_dir.size() && _wcsnicmp(p.c_str(), g_dir.c_str(), g_dir.size()) == 0) return narrow(p.substr(g_dir.size()));
    return narrow(p);
}
static std::wstring file_name(const std::wstring &p) { size_t i = p.find_last_of(L"\\/"); return i == std::wstring::npos ? p : p.substr(i + 1); }
static std::wstring dir_name(const std::wstring &p) { size_t i = p.find_last_of(L"\\/"); return i == std::wstring::npos ? g_dir.substr(0, g_dir.size() - 1) : p.substr(0, i); }

static std::wstring lm_path() {
    std::lock_guard<std::mutex> l(g_prog_mx);
    return g_lm_sel.empty() ? path_of(LM_EXE) : abs_path(g_lm_sel);
}
static bool lm_is_default() { return _wcsicmp(lm_path().c_str(), path_of(LM_EXE).c_str()) == 0; }
static std::wstring server_exe() {
    {
        std::lock_guard<std::mutex> l(g_prog_mx);
        if (!g_server_sel.empty()) return abs_path(g_server_sel);
    }
    for (const wchar_t *n : { L"Server\\Server.exe", L"Server.exe", L"Server-Infinite\\Server-Infinite.exe" })
        if (exists(path_of(n))) return path_of(n);
    return L"";
}
// processes started from exactly this exe
static std::vector<DWORD> procs_at(const std::wstring &full) {
    std::vector<DWORD> out;
    if (full.empty()) return out;
    std::wstring name = file_name(full);
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return out;
    PROCESSENTRY32W pe = { sizeof(pe) };
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
        if (_wcsicmp(pe.szExeFile, name.c_str()) != 0) continue;
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
        wchar_t p[MAX_PATH]; DWORD n = MAX_PATH;
        bool same = h && QueryFullProcessImageNameW(h, 0, p, &n) && _wcsicmp(p, full.c_str()) == 0;
        if (h) CloseHandle(h);
        if (same) out.push_back(pe.th32ProcessID);
    }
    CloseHandle(snap);
    return out;
}
static void kill_at(const std::wstring &full) {
    for (DWORD pid : procs_at(full)) {
        HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
        if (h) { TerminateProcess(h, 0); CloseHandle(h); }
    }
}
// Solo mode's Live Monitor: the selected one when it isn't the game's own LM (e.g. LiteMonitor), else LiteMonitor.exe
static std::wstring solo_lm_path() { return lm_is_default() ? path_of(L"LiteMonitor.exe") : lm_path(); }
static bool lm_running() { return !procs_at(lm_path()).empty() || !procs_at(solo_lm_path()).empty() || !find_procs(LM_EXE, true).empty(); }
static bool server_running() { return !procs_at(server_exe()).empty(); }
static std::string start_server() {   // "" = ok (or already running), else an error
    std::wstring s = server_exe();
    if (s.empty() || !exists(s)) return "The card server program was not found (Settings › Launcher › Programs)";
    if (server_running()) return "";
    return start_process(s, L"", dir_name(s), CREATE_NEW_CONSOLE) ? "" : "Could not start the card server (see EXVSLauncher.log)";
}

// ---------------------------------------------------------------------------------------------
// Status shared with the UI
// ---------------------------------------------------------------------------------------------
static std::mutex g_mx;
static std::string g_busy;
static std::vector<std::string> g_logbuf;          // N2N log lines
static std::atomic<bool> g_n2n_running{false}, g_n2n_connected{false};
static std::string g_n2n_ip;
static void set_busy(const std::string &s) { std::lock_guard<std::mutex> l(g_mx); g_busy = s; }
static void n2n_log(const std::string &s) {
    std::lock_guard<std::mutex> l(g_mx);
    g_logbuf.push_back(s);
    if (g_logbuf.size() > 2000) g_logbuf.erase(g_logbuf.begin(), g_logbuf.begin() + 500);
}

// ---------------------------------------------------------------------------------------------
// State <-> ini
// ---------------------------------------------------------------------------------------------
static std::vector<std::string> list_interfaces() {
    std::vector<std::string> out;
    ULONG sz = 32768; std::vector<char> buf(sz);
    if (GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, NULL,
                             (IP_ADAPTER_ADDRESSES *)buf.data(), &sz) == ERROR_BUFFER_OVERFLOW) {
        buf.resize(sz);
        if (GetAdaptersAddresses(AF_INET, 0, NULL, (IP_ADAPTER_ADDRESSES *)buf.data(), &sz) != NO_ERROR) return out;
    }
    for (auto *a = (IP_ADAPTER_ADDRESSES *)buf.data(); a; a = a->Next)
        if (a->IfType != IF_TYPE_SOFTWARE_LOOPBACK) out.push_back(narrow(a->FriendlyName));
    return out;
}

// The network key of [config] (InterfaceName or IpAddress), written as text, the value as UTF-8 bytes.
// The loader (bngrw.dll) turns each adapter's FriendlyName into UTF-8 and compares it byte for byte with
// InterfaceName, and LiteMonitor does the same, so a Japanese "イーサネット" written through the ANSI API
// (Shift-JIS bytes) gave "Failed to find interface" / "could not resolve NIC". Ini::set can't be used: it goes
// through the system code page. The loader also refuses both keys together and reads every [config] section
// as one (inih), so every InterfaceName / IpAddress line of every [config] is removed first, and a UTF-8 BOM
// too (WritePrivateProfileString doesn't see the first section behind one). key = NULL: only that cleanup.
// Call it after the last Ini::set on the file, so the UTF-8 bytes never go through the ANSI API.
static void ini_put_net_key(const std::wstring &file, const char *key, const std::string &utf8) {
    std::string text;
    if (FILE *f = _wfopen(file.c_str(), L"rb")) {
        char buf[4096]; size_t n;
        while ((n = fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
        fclose(f);
    } else if (!key) return;
    if (text.size() >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) text.erase(0, 3);
    const std::string nl = text.find("\r\n") != std::string::npos || text.empty() ? "\r\n" : "\n";
    const std::string entry = key ? std::string(key) + "=" + utf8 + nl : "";
    std::string out;
    bool in_config = false, placed = false;
    for (size_t pos = 0; pos < text.size();) {
        size_t end = text.find('\n', pos);
        size_t next = end == std::string::npos ? text.size() : end + 1;
        std::string line = text.substr(pos, next - pos);
        pos = next;
        std::string low = trim(line);
        for (auto &ch : low) ch = (char)tolower((unsigned char)ch);
        if (!low.empty() && low[0] == '[') {
            in_config = low.compare(0, 8, "[config]") == 0;
            if (line.back() != '\n') line += nl;
            out += line;
            if (in_config && !placed) { out += entry; placed = true; }
            continue;
        }
        if (in_config && !low.empty() && low[0] != ';' && low[0] != '#') {
            size_t eq = low.find('=');
            std::string k = eq == std::string::npos ? "" : trim(low.substr(0, eq));
            if (k == "interfacename" || k == "ipaddress") continue;
        }
        out += line;
    }
    if (!placed && key) out = "[config]" + nl + entry + out;
    if (out == text) return;
    if (FILE *f = _wfopen(file.c_str(), L"wb")) { fwrite(out.data(), 1, out.size(), f); fclose(f); }
}

static std::string base64(const std::string &in) {
    static const char *t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out; out.reserve((in.size() + 2) / 3 * 4);
    size_t i = 0;
    for (; i + 2 < in.size(); i += 3) {
        unsigned v = ((unsigned char)in[i] << 16) | ((unsigned char)in[i + 1] << 8) | (unsigned char)in[i + 2];
        out += t[v >> 18]; out += t[(v >> 12) & 63]; out += t[(v >> 6) & 63]; out += t[v & 63];
    }
    if (i < in.size()) {
        unsigned v = (unsigned char)in[i] << 16; if (i + 1 < in.size()) v |= (unsigned char)in[i + 1] << 8;
        out += t[v >> 18]; out += t[(v >> 12) & 63]; out += i + 1 < in.size() ? t[(v >> 6) & 63] : '='; out += '=';
    }
    return out;
}
static json image_data_url(const std::wstring &p) {
    FILE *f = _wfopen(p.c_str(), L"rb");
    if (!f) return nullptr;
    std::string data; char buf[65536]; size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) data.append(buf, n);
    fclose(f);
    std::wstring ext = p.substr(p.find_last_of(L'.') + 1);
    for (auto &c : ext) c = towlower(c);
    const char *mime = ext == L"png" ? "image/png" : ext == L"webp" ? "image/webp" : "image/jpeg";
    return std::string("data:") + mime + ";base64," + base64(data);
}

#include "update.h"   // self-update from the GitHub releases

static bool overlay_installed() { return exists(path_of(L"xinput9_1_0.dll")); }

// Version of an overlay DLL from its "EXVSOverlayVersion=x.y.z;" marker (0.13.0 and later), else "".
static std::string overlay_file_version(const char *data, size_t n) {
    static const char tag[] = "EXVSOverlayVersion=";
    const char *end = data + n, *p = std::search(data, end, tag, tag + sizeof(tag) - 1);
    if (p == end) return "";
    p += sizeof(tag) - 1;
    const char *q = p; while (q < end && q - p < 24 && *q != ';' && *q) q++;
    return std::string(p, q);
}

// "missing", "current" (same bytes or same version as the overlay inside this launcher), "outdated",
// or "newer" (the overlay updated itself past the bundled one: nothing to offer)
static const char *overlay_status() {
    std::wstring p = path_of(L"xinput9_1_0.dll");
    if (!exists(p)) return "missing";
    HRSRC r = FindResourceW(NULL, L"OVERLAY_DLL", MAKEINTRESOURCEW(10));
    if (!r) return "current";
    DWORD size = SizeofResource(NULL, r);
    const char *data = (const char *)LockResource(LoadResource(NULL, r));
    HANDLE f = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return "current";
    LARGE_INTEGER fs; GetFileSizeEx(f, &fs);
    std::vector<char> buf(fs.QuadPart > 0 && fs.QuadPart < (64ll << 20) ? (size_t)fs.QuadPart : 0); DWORD rd = 0;
    bool read = !buf.empty() && ReadFile(f, buf.data(), (DWORD)buf.size(), &rd, NULL) && rd == buf.size();
    CloseHandle(f);
    if (!read) return "outdated";
    if (buf.size() == size && memcmp(buf.data(), data, size) == 0) return "current";
    std::string installed = overlay_file_version(buf.data(), buf.size());
    if (installed.empty()) return "outdated";   // 0.12.0 or older
    int c = cmp_version(installed, OVERLAY_BUNDLED_VERSION);
    return c > 0 ? "newer" : c == 0 ? "current" : "outdated";
}

static json split_get_state(const json &cfg);   // split.h
static json training_get_state();                // training.h
static json replay_get_state();                  // replay.h
static json lite_state();                        // litemonitor.h
static json lmreplay_sync(bool check_lm);         // lmreplay.h
static json lmreplay_clean_local(bool check_game); // lmrclean.h
static void lmr_set_autoregister(bool on);        // lmreplay.h
static std::string serial_claim(const json &state); // serialclaim.h
static void replay_set_record_small(bool on);     // replay.h

// Game volume (Settings > Gameplay > Sound): [Overlay] volume / mute of EXVSOverlay.ini. The EXVS Overlay
// (VOLUME_OVERLAY_MIN or newer) sets the game's Windows audio level from it when the game starts; its Sound tab
// changes it while playing. volume -1 = not set: the overlay leaves the level Windows remembers alone.
static const char *VOLUME_OVERLAY_MIN = "1.2.8";
static json volume_get_state() {
    Ini ov(L"EXVSOverlay.ini");
    int v = ov.geti("Overlay", "volume", -1);
    if (v < -1 || v > 100) v = -1;
    return { {"volume", v}, {"mute", ov.getb("Overlay", "mute", false)}, {"overlayMin", VOLUME_OVERLAY_MIN} };
}
static json volume_set(int pct, bool mute) {
    if (pct < 0) pct = 0; if (pct > 100) pct = 100;
    Ini ov(L"EXVSOverlay.ini");
    ov.set("Overlay", "volume", std::to_string(pct));
    ov.set("Overlay", "mute", mute ? "1" : "0");
    if (ov.geti("Overlay", "volume", -1) != pct) return { {"ok", false}, {"error", "Could not write EXVSOverlay.ini"} };
    log_line("game volume %d%s", pct, mute ? " (muted)" : "");
    return { {"ok", true}, {"volume", pct}, {"mute", mute} };
}
static json steam_get_state();                   // steam.h
static json cmg_get_state();                     // classmatch.h
static bool cmg_online();
static void split_save_state(const json &sp);
static json profiles_get_state(const json &cfg);             // profiles.h
static void profiles_save_state(const json &p, const json &cfg);
#ifndef _WIN32
static json linux_get_state();                   // Linux part, below: how Windows programs are run
static void linux_save_state(const json &l);
#endif
static json get_state() {
    Ini sl(L"SnowLauncher.ini"), cfg(L"config.ini"), card(L"card.ini"), me(L"EXVSLauncher.ini");
    bool have_sl = exists(sl.path);
    json s;
    s["version"] = VERSION;
    s["gameDir"] = narrow(g_dir.substr(0, g_dir.size() - 1));
    s["files"] = {
        {"client", exists(path_of(CLIENT_EXE))}, {"lm", exists(path_of(LM_EXE))}, {"edge", exists(path_of(L"edge.exe"))},
        {"server", exists(path_of(L"Server\\Server.exe")) || exists(path_of(L"Server.exe"))},
        {"modManager", exists(path_of(L"EXVSIB_Mod_Manager.exe"))}, {"overlay", overlay_installed()}, {"overlayStatus", overlay_status()}, {"overlayVersion", OVERLAY_BUNDLED_VERSION}, {"lite", lite_state()},
        {"snowLauncherIni", have_sl} };

    // card: SnowLauncher keeps it in Game_Config, the game reads card.ini
    std::string chip = sl.get("Game_Config", "ChipId", card.get("card", "chipId").c_str());
    std::string code = sl.get("Game_Config", "AccessCode", card.get("card", "accessCode").c_str());
    int region_idx = sl.geti("Game_Config", "Region", cfg.geti("config", "Region", 40) - 1);
    json c = {
        {"chipId", chip}, {"accessCode", code},
        {"serial", sl.get("Game_Config", "Serial", cfg.get("config", "serial").c_str())},
        {"server", sl.get("Game_Config", "Server", cfg.get("config", "Server").c_str())},
        {"region", region_idx + 1},
        {"openingSkip", sl.geti("Game_Config", "OpeningScreenSkip", 3)},
        {"bootToken", sl.get("Game_Config", "BootToken", cfg.get("config", "BootToken").c_str())},
        {"disableSocketHook", sl.getb("Game_Config", "DisableSocketHook", false)},
        {"enableQuickSkinChange", sl.getb("Game_Config", "EnableQuickSkinChange", true)},
        {"framerateLimit", sl.getb("Game_Config", "FramerateLimit", true)},
        {"useRealCardReader", sl.getb("Game_Config", "UseRealCardReader", false)},
        {"cardReaderComPort", sl.get("Game_Config", "CardReaderComPort")},
        {"client", { {"window", sl.geti("AppSettings", "ClientWindow", 0)}, {"resolution", sl.geti("Game_Config", "PCB_Resolution", 2)},
                     {"iface", sl.get("Game_Config", "PCB_InterfaceName", cfg.get("config", "InterfaceName").c_str())},
                     {"ipRun", sl.getb("Game_Config", "PCB_IpAddressRun", false)}, {"ip", sl.get("Game_Config", "PCB_IpAddress")} }},
        {"lm", { {"window", sl.geti("AppSettings", "LMWindow", 9)}, {"resolution", sl.geti("Game_Config", "LM_Resolution", 2)},
                 {"iface", sl.get("Game_Config", "LM_InterfaceName")},
                 {"ipRun", sl.getb("Game_Config", "LM_IpAddressRun", false)}, {"ip", sl.get("Game_Config", "LM_IpAddress")} }},
    };
    s["cfg"] = c;
    s["profiles"] = profiles_get_state(c);
    s["split"] = split_get_state(c);
    s["training"] = training_get_state();
    s["replay"] = replay_get_state();
    s["volume"] = volume_get_state();
    s["steam"] = steam_get_state();
    s["cmg"] = cmg_get_state();

    json kb = json::object();
    const char *kb_secs[][2] = { {"client", "Game_Client_Keyboard"}, {"lm", "Game_LM_Keyboard"} };
    for (auto &ks : kb_secs) {
        json k = json::object();
        for (const char *key : KB_KEYS) k[key] = sl.get(ks[1], key);
        if (k["Enabled"].get<std::string>().empty()) k["Enabled"] = "True";
        kb[ks[0]] = k;
    }
    s["keyboard"] = kb;
    json pads = json::array();
    const char *layout_keys[] = { "Pad1Layout", "Pad2Layout" };
    int pad_i = 0;
    for (const char *sec : { "Game_Controller", "Game_Controller_1" }) {
        json p = json::object();
        for (const char *key : PAD_KEYS) p[key] = sl.get(sec, key);
        p["Layout"] = me.get("Controller", layout_keys[pad_i++]);   // "" auto, "native", "custom"
        pads.push_back(p);
    }
    s["controller"] = pads;

    s["n2n"] = {
        {"host", sl.get("AppSettings", "N2N_Host")}, {"community", sl.get("AppSettings", "N2N_Community")},
        {"playerName", sl.get("AppSettings", "N2N_PlayerName", chip.c_str())}, {"virtualIp", sl.get("AppSettings", "N2N_VirtualIp")},
        {"dhcp", sl.getb("AppSettings", "N2N_DHCP", true)}, {"relay", sl.getb("AppSettings", "N2N_Relay", false)},
        {"noPortForwarding", sl.getb("AppSettings", "N2N_NoPortForwarding", false)}, {"multicast", sl.getb("AppSettings", "N2N_MulticastMAC", true)},
        {"iface", me.get("N2N", "Interface", "N2N")}, {"conf", sl.get("AppSettings", "N2N_Conf")} };

    bool sc = sl.getb("AppSettings", "StartClient", true), slm = sl.getb("AppSettings", "StartLM", false);
    // hidden Solo mode (7 clicks on the logo): client + background LiteMonitor on 127.0.0.1, no network adapter needed
    bool solo_on = me.getb("Launcher", "SoloUnlocked", false);
    std::string pm = solo_on && me.get("Launcher", "PlayMode") == "solo" ? "solo" : sc && slm ? "both" : slm ? "lm" : "client";
    s["app"] = { {"mode", pm}, {"solo", solo_on},
                 {"syncMods", me.getb("Launcher", "SyncMods", false)}, {"closeOnPlay", me.getb("Launcher", "CloseOnPlay", false)},
                 {"streamer", me.getb("Launcher", "StreamerMode", false)},
                 {"lang", me.get("Launcher", "Language")},   // "" = follow the Windows language
                 {"autoUpdate", me.getb("Launcher", "CheckUpdates", true)}, {"updatesEnabled", updates_enabled()},
                 {"autoServer", me.getb("Launcher", "AutoStartServer", false)},
                 {"syncReplays", me.getb("Launcher", "SyncGlobalReplays", true)},
                 {"looseReplays", me.getb("Launcher", "RegisterLooseReplays", false)},
                 {"smallReplays", me.getb("Launcher", "RecordSmallMatches", false)} };
    {   // Programs
        auto split = [](const std::string &s) {
            json a = json::array(); size_t p = 0;
            while (p <= s.size()) { size_t q = s.find('|', p); if (q == std::string::npos) q = s.size(); std::string x = trim(s.substr(p, q - p)); if (!x.empty()) a.push_back(x); p = q + 1; }
            return a;
        };
        std::string lm = me.get("Programs", "LMExe"), sv = me.get("Programs", "ServerExe");
        { std::lock_guard<std::mutex> l(g_prog_mx); g_lm_sel = lm; g_server_sel = sv; }
        std::wstring auto_sv;
        for (const wchar_t *n : { L"Server\\Server.exe", L"Server.exe", L"Server-Infinite\\Server-Infinite.exe" })
            if (exists(path_of(n))) { auto_sv = path_of(n); break; }
        json found = json::object();
        for (auto &x : split(me.get("Programs", "LMList")))     found[x.get<std::string>()] = exists(abs_path(x));
        for (auto &x : split(me.get("Programs", "ServerList"))) found[x.get<std::string>()] = exists(abs_path(x));
        s["programs"] = { {"lm", lm}, {"lmList", split(me.get("Programs", "LMList"))}, {"lmDefault", narrow(LM_EXE)},
                          {"server", sv}, {"serverList", split(me.get("Programs", "ServerList"))}, {"serverAuto", rel_path(auto_sv)},
                          {"found", found} };
        s["files"]["lm"] = exists(lm_path());
        s["files"]["server"] = !server_exe().empty() && exists(server_exe());
        s["files"]["serverPath"] = rel_path(server_exe());
    }
    s["interfaces"] = list_interfaces();
    {   // main monitor, to recommend a resolution
#ifdef _WIN32
        MONITORINFO mi = { sizeof(mi) };
        GetMonitorInfoW(MonitorFromWindow(NULL, MONITOR_DEFAULTTOPRIMARY), &mi);
        s["monitor"] = { {"w", mi.rcMonitor.right - mi.rcMonitor.left}, {"h", mi.rcMonitor.bottom - mi.rcMonitor.top} };
#else
        json m = { {"w", 0}, {"h", 0} };
        for (auto &x : g_linux_monitors) if (x.value("primary", false) || m["w"] == 0) m = { {"w", x["w"]}, {"h", x["h"]} };
        s["monitor"] = m;
#endif
    }
    s["platform"] =
#ifdef _WIN32
        "windows";
#else
        "linux";
    s["linux"] = linux_get_state();
#endif

    std::string img = sl.get("AppSettings", "ImagePath");
    s["background"] = nullptr;
    if (!img.empty()) {
        std::wstring p = widen(img);
#ifdef _WIN32
        if (p.size() < 2 || p[1] != L':') p = g_dir + p;
#else
        if (p.empty() || p[0] != L'/') p = g_dir + p;
#endif
        if (!exists(p)) {   // SnowLauncher keeps the original extension when it copies the picture
            for (const wchar_t *e : { L".jpg", L".jpeg", L".png", L".webp" }) {
                std::wstring q = p.substr(0, p.find_last_of(L'.')) + e;
                if (exists(q)) { p = q; break; }
            }
        }
        if (exists(p) && p.find(L".mp4") == std::wstring::npos) s["background"] = image_data_url(p);
    }
    return s;
}

static std::string js(const json &o, const char *k, const char *def = "") {
    if (!o.contains(k) || o[k].is_null()) return def;
    if (o[k].is_string()) return o[k].get<std::string>();
    if (o[k].is_boolean()) return tf(o[k].get<bool>());
    return o[k].dump();
}
static int ji(const json &o, const char *k, int def) {
    if (!o.contains(k)) return def;
    if (o[k].is_number()) return o[k].get<int>();
    if (o[k].is_string()) return atoi(o[k].get<std::string>().c_str());
    return def;
}
static bool jb(const json &o, const char *k, bool def) {
    if (!o.contains(k)) return def;
    if (o[k].is_boolean()) return o[k].get<bool>();
    if (o[k].is_string()) return truthy(o[k].get<std::string>());
    return def;
}

// don't add empty keys that weren't in the file (keeps SnowLauncher.ini tidy)
static void set_if_needed(const Ini &ini, const char *sec, const char *key, const std::string &v) {
    if (v.empty() && ini.get(sec, key).empty()) return;
    ini.set(sec, key, v);
}

static void save_state(const json &s) {
    Ini sl(L"SnowLauncher.ini"), card(L"card.ini"), me(L"EXVSLauncher.ini");
    const json &c = s.at("cfg");
    sl.set("Game_Config", "ChipId", js(c, "chipId"));
    sl.set("Game_Config", "AccessCode", js(c, "accessCode"));
    sl.set("Game_Config", "Serial", js(c, "serial"));
    sl.set("Game_Config", "Server", js(c, "server"));
    sl.set("Game_Config", "Region", std::to_string(ji(c, "region", 40) - 1));
    sl.set("Game_Config", "OpeningScreenSkip", std::to_string(ji(c, "openingSkip", 3)));
    sl.set("Game_Config", "BootToken", js(c, "bootToken"));
    sl.set("Game_Config", "DisableSocketHook", tf(jb(c, "disableSocketHook", false)));
    sl.set("Game_Config", "EnableQuickSkinChange", tf(jb(c, "enableQuickSkinChange", true)));
    sl.set("Game_Config", "FramerateLimit", tf(jb(c, "framerateLimit", true)));
    sl.set("Game_Config", "UseRealCardReader", tf(jb(c, "useRealCardReader", false)));
    sl.set("Game_Config", "CardReaderComPort", js(c, "cardReaderComPort"));
    const json &cl = c.at("client"), &lm = c.at("lm");
    sl.set("AppSettings", "ClientWindow", std::to_string(ji(cl, "window", 0)));
    sl.set("AppSettings", "LMWindow", std::to_string(ji(lm, "window", 9)));
    sl.set("Game_Config", "PCB_Resolution", std::to_string(ji(cl, "resolution", 2)));
    sl.set("Game_Config", "LM_Resolution", std::to_string(ji(lm, "resolution", 2)));
    sl.set("Game_Config", "PCB_InterfaceName", js(cl, "iface"));
    sl.set("Game_Config", "LM_InterfaceName", js(lm, "iface"));
    sl.set("Game_Config", "PCB_IpAddressRun", tf(jb(cl, "ipRun", false)));
    sl.set("Game_Config", "LM_IpAddressRun", tf(jb(lm, "ipRun", false)));
    sl.set("Game_Config", "PCB_IpAddress", js(cl, "ip"));
    sl.set("Game_Config", "LM_IpAddress", js(lm, "ip"));

    const char *kb_secs[][2] = { {"client", "Game_Client_Keyboard"}, {"lm", "Game_LM_Keyboard"} };
    for (auto &ks : kb_secs) {
        if (!s["keyboard"].contains(ks[0])) continue;
        const json &k = s["keyboard"][ks[0]];
        for (const char *key : KB_KEYS) if (k.contains(key)) set_if_needed(sl, ks[1], key, js(k, key));
    }
    const char *pad_secs[] = { "Game_Controller", "Game_Controller_1" };
    for (int i = 0; i < 2 && i < (int)s["controller"].size(); i++) {
        const json &p = s["controller"][i];
        for (const char *key : PAD_KEYS) if (p.contains(key)) set_if_needed(sl, pad_secs[i], key, js(p, key));
        if (p.contains("Layout")) me.set("Controller", i == 0 ? "Pad1Layout" : "Pad2Layout", js(p, "Layout"));
    }

    const json &n = s.at("n2n");
    sl.set("AppSettings", "N2N_Host", js(n, "host"));
    sl.set("AppSettings", "N2N_Community", js(n, "community"));
    sl.set("AppSettings", "N2N_PlayerName", js(n, "playerName"));
    sl.set("AppSettings", "N2N_VirtualIp", js(n, "virtualIp"));
    sl.set("AppSettings", "N2N_DHCP", tf(jb(n, "dhcp", true)));
    sl.set("AppSettings", "N2N_Relay", tf(jb(n, "relay", false)));
    sl.set("AppSettings", "N2N_NoPortForwarding", tf(jb(n, "noPortForwarding", false)));
    sl.set("AppSettings", "N2N_MulticastMAC", tf(jb(n, "multicast", true)));
    sl.set("AppSettings", "N2N_Conf", js(n, "conf"));
    me.set("N2N", "Interface", js(n, "iface"));

    if (s.contains("split") && s["split"].is_object()) split_save_state(s["split"]);
#ifndef _WIN32
    if (s.contains("linux") && s["linux"].is_object()) linux_save_state(s["linux"]);
#endif
    if (s.contains("profiles")) profiles_save_state(s["profiles"], c);

    const json &a = s.at("app");
    std::string mode = js(a, "mode", "client");
    sl.set("AppSettings", "StartClient", tf(mode != "lm"));
    sl.set("AppSettings", "StartLM", tf(mode != "client"));
    me.set("Launcher", "PlayMode", mode == "solo" ? "solo" : "");
    me.set("Launcher", "SoloUnlocked", tf(jb(a, "solo", false)));
    me.set("Launcher", "SyncMods", tf(jb(a, "syncMods", false)));
    me.set("Launcher", "SyncGlobalReplays", tf(jb(a, "syncReplays", true)));
    me.set("Launcher", "RegisterLooseReplays", tf(jb(a, "looseReplays", false)));
    lmr_set_autoregister(jb(a, "looseReplays", false));
    me.set("Launcher", "RecordSmallMatches", tf(jb(a, "smallReplays", false)));
    replay_set_record_small(jb(a, "smallReplays", false));
    me.set("Launcher", "CloseOnPlay", tf(jb(a, "closeOnPlay", false)));
    me.set("Launcher", "StreamerMode", tf(jb(a, "streamer", false)));
    if (!js(a, "lang").empty()) me.set("Launcher", "Language", js(a, "lang"));
    me.set("Launcher", "CheckUpdates", tf(jb(a, "autoUpdate", true)));
    me.set("Launcher", "AutoStartServer", tf(jb(a, "autoServer", false)));
    if (s.contains("programs") && s["programs"].is_object()) {
        const json &p = s["programs"];
        auto join = [](const json &arr) {
            std::string o;
            if (arr.is_array()) for (auto &x : arr) if (x.is_string() && !x.get<std::string>().empty()) { if (!o.empty()) o += "|"; o += x.get<std::string>(); }
            return o;
        };
        std::string lm = js(p, "lm"), sv = js(p, "server");
        me.set("Programs", "LMExe", lm);
        me.set("Programs", "ServerExe", sv);
        me.set("Programs", "LMList", join(p.value("lmList", json::array())));
        me.set("Programs", "ServerList", join(p.value("serverList", json::array())));
        std::lock_guard<std::mutex> l(g_prog_mx); g_lm_sel = lm; g_server_sel = sv;
    }
}

// ---------------------------------------------------------------------------------------------
// Writing the game's own files (what SnowLauncher does on Start)
// ---------------------------------------------------------------------------------------------
static std::string join_keys(std::initializer_list<std::string> parts) {
    std::string out;
    for (const auto &p : parts) {
        std::stringstream ss(p); std::string item;
        while (std::getline(ss, item, ',')) {
            item = trim(item);
            if (item.empty()) continue;
            if (("," + out + ",").find("," + item + ",") != std::string::npos) continue;
            out += (out.empty() ? "" : ",") + item;
        }
    }
    return out;
}
static void set_or_del(const Ini &ini, const char *sec, const char *key, const std::string &v) {
    if (v.empty()) ini.del(sec, key); else ini.set(sec, key, v);
}
static void write_buttons(const Ini &ini, const char *sec, const json &k, bool combos) {
    auto g = [&](const char *key) { return k.contains(key) ? js(k, key) : std::string(); };
    if (combos) {
        set_or_del(ini, sec, "A", join_keys({ g("ButtonA"), g("ButtonAB"), g("ButtonAC"), g("ButtonABC") }));
        set_or_del(ini, sec, "B", join_keys({ g("ButtonB"), g("ButtonAB"), g("ButtonBC"), g("ButtonABC") }));
        set_or_del(ini, sec, "C", join_keys({ g("ButtonC"), g("ButtonAC"), g("ButtonBC"), g("ButtonABC") }));   // SnowLauncher's order
    } else {
        set_or_del(ini, sec, "A", g("ButtonA")); set_or_del(ini, sec, "B", g("ButtonB")); set_or_del(ini, sec, "C", g("ButtonC"));
    }
    set_or_del(ini, sec, "D", g("ButtonD"));
    for (const char *key : { "Start", "Coin", "Card" }) set_or_del(ini, sec, key, join_keys({ g(key) }));
}

// Same test as SnowLauncher: these names use the game's native XInput support.
static bool pad_is_xinput(std::string name) {
    for (auto &ch : name) ch = (char)tolower((unsigned char)ch);
    return name.find("xbox") != std::string::npos || name.find("x-box") != std::string::npos || name.find("xinput") != std::string::npos;
}

static void write_game_files(const json &s) {
    const json &c = s.at("cfg");
    bool lm_side[] = { false, true };
    for (bool lm : lm_side) {
        Ini ini(lm ? L"lmnfig.ini" : L"config.ini");
        if (lm && !exists(ini.path) && !exists(lm_path())) continue;
        const json &side = c.at(lm ? "lm" : "client");
        ini_put_net_key(ini.path, NULL, "");   // the UTF-8 name of the last run never goes through the ANSI API
        int win = ji(side, "window", lm ? 9 : 0);
        ini.set("config", lm ? "Mode" : "mode", lm ? "LM" : "Client");
        ini.set("config", "Server", js(c, "server"));
        ini.set("config", "Windowed", "True");
        // Like SnowLauncher: the loader's own borderless mode doesn't give a real fullscreen window, so the game
        // starts windowed and the window is sized afterwards (by the EXVS Overlay, or by watch_window below).
        (void)win;
        ini.set("config", "BorderlessWindow", "False");
        if (!lm) ini.set("config", "DisableSocketHook", tf(jb(c, "disableSocketHook", false)));   // the LM keeps its own (True)
        int skip = ji(c, "openingSkip", 3); if (skip < 0 || skip > 3) skip = 3;
        ini.set("config", "OpeningScreenSkip", SKIP_NAMES[skip]);
        ini.set("config", "BootToken", js(c, "bootToken"));
        // the loader refuses both keys together: a fixed address replaces the interface (written last, as UTF-8)
        const bool by_ip = jb(side, "ipRun", false) && !js(side, "ip").empty();
        const std::string net_val = by_ip ? js(side, "ip") : js(side, "iface");
        if (!lm) {
            ini.set("config", "serial", js(c, "serial"));
            ini.set("config", "Region", std::to_string(ji(c, "region", 40)));
            ini.set("config", "CardReaderComPort", js(c, "cardReaderComPort"));
            ini.set("config", "UseRealCardReader", tf(jb(c, "useRealCardReader", false)));
            ini.set("config", "EnableQuickSkinChange", tf(jb(c, "enableQuickSkinChange", true)));
        }
        int res = ji(side, "resolution", 2); if (res < 0 || res > 6) res = 2;
        ini.set("display", "Resolution", RES_NAMES[res]);
        ini.set("display", "FramerateLimit", tf(jb(c, "framerateLimit", true)));

        const json &k = s["keyboard"][lm ? "lm" : "client"];
        ini.set("keyboard", "Enabled", tf(truthy(js(k, "Enabled", "True"))));
        for (const char *key : { "Up", "Down", "Left", "Right", "Kill", "Test" }) set_or_del(ini, "keyboard", key, js(k, key));
        write_buttons(ini, "keyboard", k, !lm);

        if (!lm && s["controller"].size() >= 2) {
            // [controller] = Controller 1, [controller-1] = Controller 2 (the loader, bngrw.dll, reads both the same way).
            // Xbox / XInput pads: Mode = xinput-native, the game reads the pad itself with its own layout (like SnowLauncher),
            // unless the player picked "Custom buttons" (Layout = custom): then, like any other pad, it goes through
            // DirectInput with the button numbers mapped in the launcher.
            const char *pad_sec[] = { "controller", "controller-1" };
            for (int i = 0; i < 2; i++) {
                const json &p = s["controller"][i];
                const char *sec = pad_sec[i];
                std::string name = js(p, "Name");
                ini.set(sec, "Enabled", tf(truthy(js(p, "Enabled"))));
                if (!name.empty()) ini.set(sec, "Name", name);
                std::string layout = js(p, "Layout");
                bool native = layout == "native" || (layout != "custom" && pad_is_xinput(name));
                if (native) ini.set(sec, "Mode", "xinput-native");
                else ini.del(sec, "Mode");
                write_buttons(ini, sec, p, true);
                const char *opt[][2] = { {"Test", "TestBool"}, {"Service", "ServiceBool"}, {"Kill", "KillBool"} };
                for (auto &o : opt) {
                    if (truthy(js(p, o[1])) && !js(p, o[0]).empty()) ini.set(sec, o[0], join_keys({ js(p, o[0]) }));
                    else ini.del(sec, o[0]);
                }
            }
        }
        ini_put_net_key(ini.path, by_ip ? "IpAddress" : "InterfaceName", net_val);
    }
    Ini card(L"card.ini");
    card.set("card", "chipId", js(c, "chipId"));
    card.set("card", "accessCode", js(c, "accessCode"));
}

// ---------------------------------------------------------------------------------------------
// Window placement (for players without the EXVS Overlay, which does this itself)
// ---------------------------------------------------------------------------------------------
#ifdef _WIN32
struct FindWin { DWORD pid; HWND best; int area; };
static BOOL CALLBACK find_win_cb(HWND h, LPARAM lp) {
    FindWin *f = (FindWin *)lp; DWORD pid;
    GetWindowThreadProcessId(h, &pid);
    if (pid != f->pid || !IsWindowVisible(h) || GetWindow(h, GW_OWNER)) return TRUE;
    RECT r; GetWindowRect(h, &r); int a = (r.right - r.left) * (r.bottom - r.top);
    if (a > f->area) { f->area = a; f->best = h; }
    return TRUE;
}
static void place_window(HWND h, int idx) {
    MONITORINFO mi = { sizeof(mi) };
    GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTOPRIMARY), &mi);
    LONG_PTR st = GetWindowLongPtrW(h, GWL_STYLE);
    RECT rc;
    if (idx <= 1) {
        st = (st & ~(WS_OVERLAPPEDWINDOW)) | WS_POPUP;
        rc = idx == 0 ? mi.rcMonitor : mi.rcWork;
    } else {
        st = (st & ~(WS_POPUP | WS_THICKFRAME | WS_MAXIMIZEBOX)) | WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
        RECT c = { 0, 0, WIN_SIZES[idx].w, WIN_SIZES[idx].h };
        AdjustWindowRectEx(&c, (DWORD)st, FALSE, (DWORD)GetWindowLongPtrW(h, GWL_EXSTYLE));
        int w = c.right - c.left, hh = c.bottom - c.top;
        int x = mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - w) / 2, y = mi.rcWork.top + ((mi.rcWork.bottom - mi.rcWork.top) - hh) / 2;
        rc = { x < mi.rcWork.left ? mi.rcWork.left : x, y < mi.rcWork.top ? mi.rcWork.top : y, 0, 0 };
        rc.right = rc.left + w; rc.bottom = rc.top + hh;
    }
    SetWindowLongPtrW(h, GWL_STYLE, st | WS_VISIBLE);
    SetWindowPos(h, NULL, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top, SWP_FRAMECHANGED | SWP_NOZORDER | SWP_ASYNCWINDOWPOS);
}
static bool window_ok(HWND h, int idx) {
    MONITORINFO mi = { sizeof(mi) };
    GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTOPRIMARY), &mi);
    RECT wr, cr; GetWindowRect(h, &wr); GetClientRect(h, &cr);
    if (idx <= 1) {
        RECT t = idx == 0 ? mi.rcMonitor : mi.rcWork;
        return EqualRect(&wr, &t) && cr.right == t.right - t.left && cr.bottom == t.bottom - t.top &&
               !(GetWindowLongPtrW(h, GWL_STYLE) & (WS_CAPTION | WS_THICKFRAME | WS_BORDER | WS_DLGFRAME));
    }
    return cr.right == WIN_SIZES[idx].w && cr.bottom == WIN_SIZES[idx].h;
}
static void watch_window(const wchar_t *exe, int idx) {
    if (idx < 0 || idx >= WIN_COUNT) return;
    std::wstring e = exe;
    std::thread([e, idx] {
        for (int t = 0; t < 90; t++) {   // ~90 s after start, like the overlay's keep_window
            Sleep(1000);
            auto pids = find_procs(e.c_str(), true);
            if (pids.empty()) { if (t > 30) return; continue; }
            FindWin f = { pids[0], NULL, 0 };
            EnumWindows(find_win_cb, (LPARAM)&f);
            if (!f.best || t < 4) continue;
            static thread_local bool forced = false;   // apply once at startup, then only when it's wrong
            if (!forced) { forced = true; place_window(f.best, idx); continue; }
            if (!window_ok(f.best, idx)) place_window(f.best, idx);
        }
    }).detach();
}

// Brings the game's window to the front once it shows up. Started from Steam (Big Picture, Steam Link) the game
// window used to open behind the launcher or Steam. Windows only lets the foreground process hand the focus over,
// so the launcher allows it (AllowSetForegroundWindow) and joins the input of the current foreground thread.
static void focus_window_once(HWND h) {
    HWND fg = GetForegroundWindow();
    DWORD me = GetCurrentThreadId(), fg_t = fg ? GetWindowThreadProcessId(fg, NULL) : 0, win_t = GetWindowThreadProcessId(h, NULL);
    bool a1 = fg_t && fg_t != me && AttachThreadInput(me, fg_t, TRUE), a2 = win_t && win_t != me && AttachThreadInput(me, win_t, TRUE);
    if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
    BringWindowToTop(h);
    SetForegroundWindow(h);
    SetActiveWindow(h);
    if (a2) AttachThreadInput(me, win_t, FALSE);
    if (a1) AttachThreadInput(me, fg_t, FALSE);
}
static std::atomic<int> g_focus_pending{0};   // the launcher waits for these before it exits (Close launcher on Play)
static void focus_game(const wchar_t *exe) {
    AllowSetForegroundWindow(ASFW_ANY);
    std::wstring e = exe;
    g_focus_pending++;
    std::thread([e] {
        struct Done { ~Done() { g_focus_pending--; } } done;
        HWND seen = NULL; int stable = 0;
        for (int t = 0; t < 240; t++) {   // up to ~60 s for the window to show up
            Sleep(250);
            auto pids = find_procs(e.c_str(), true);
            if (pids.empty()) continue;
            FindWin f = { pids[0], NULL, 0 };
            EnumWindows(find_win_cb, (LPARAM)&f);
            if (!f.best) continue;
            stable = f.best == seen ? stable + 1 : 0; seen = f.best;
            if (stable < 6) continue;   // let it finish creating (and the overlay place) the window
            for (int i = 0; i < 12 && GetForegroundWindow() != f.best; i++) { focus_window_once(f.best); Sleep(250); }
            log_line("focus: %s window %s", narrow(e).c_str(), GetForegroundWindow() == f.best ? "in front" : "could not be brought to the front");
            return;
        }
    }).detach();
}
#else   // Linux: Wine and the desktop place and focus the game's window (the EXVS Overlay sizes it)
static std::atomic<int> g_focus_pending{0};
static void watch_window(const wchar_t *, int) {}
static void focus_game(const wchar_t *) {}
#endif

// ---------------------------------------------------------------------------------------------
// Play / stop
// ---------------------------------------------------------------------------------------------
// Solo mode needs the loader (bngrw.dll) to accept IpAddress=127.0.0.1. Its select-by-address loop tests
// "adapter->Next != NULL" before looking at each adapter, so the LAST adapter of GetAdaptersAddresses is never
// checked, and Windows lists the loopback adapter last. Fix: test the adapter itself ("cmp qword [rdi+8],0"
// -> "test rdi,rdi; nop; nop", same length) at the loop entry and at its end. One backup, bngrw.dll.before_solo.
// "" = ok (patched now or already), else an error.
static std::string patch_loader_loopback() {
    const std::wstring path = path_of(L"bngrw.dll");
    FILE *f = _wfopen(path.c_str(), L"rb");
    if (!f) return "bngrw.dll (game loader) not found";
    std::vector<unsigned char> d;
    unsigned char buf[65536]; size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) d.insert(d.end(), buf, buf + n);
    fclose(f);
    auto find_all = [&](const std::vector<unsigned char> &pat) {
        std::vector<size_t> at;
        for (size_t i = 0; i + pat.size() <= d.size(); i++) if (memcmp(&d[i], pat.data(), pat.size()) == 0) at.push_back(i);
        return at;
    };
    // loop entry: cmp [rdi+8],0 / je end / lea rsi,..     loop end: mov rdi,[rdi+8] / cmp [rdi+8],0 / jne top
    const std::vector<unsigned char> entry = { 0x48, 0x83, 0x7F, 0x08, 0x00, 0x0F, 0x84 }, entry_fix = { 0x48, 0x85, 0xFF, 0x90, 0x90, 0x0F, 0x84 };
    const std::vector<unsigned char> tail = { 0x48, 0x8B, 0x7F, 0x08, 0x48, 0x83, 0x7F, 0x08, 0x00, 0x0F, 0x85 },
                                     tail_fix = { 0x48, 0x8B, 0x7F, 0x08, 0x48, 0x85, 0xFF, 0x90, 0x90, 0x0F, 0x85 };
    auto e = find_all(entry), t = find_all(tail);
    if (e.empty() && t.empty() && find_all(entry_fix).size() == 1 && find_all(tail_fix).size() == 1) return "";   // already patched
    if (e.size() != 1 || t.size() != 1) {
        log_line("solo: unknown bngrw.dll (entry %zu, tail %zu matches), not patched", e.size(), t.size());
        return "Solo mode doesn't know this version of bngrw.dll (the game loader)";
    }
    const std::wstring bak = path_of(L"bngrw.dll.before_solo");
    if (!exists(bak) && !CopyFileW(path.c_str(), bak.c_str(), TRUE)) return "Could not back up bngrw.dll";
    memcpy(&d[e[0]], entry_fix.data(), entry_fix.size());
    memcpy(&d[t[0]], tail_fix.data(), tail_fix.size());
    f = _wfopen(path.c_str(), L"wb");
    if (!f) return "Could not write bngrw.dll (is the game still running?)";
    bool ok = fwrite(d.data(), 1, d.size(), f) == d.size();
    ok = fclose(f) == 0 && ok;
    if (!ok) { CopyFileW(bak.c_str(), path.c_str(), FALSE); return "Could not write bngrw.dll"; }
    log_line("solo: bngrw.dll patched to also check the last network adapter (loopback); backup bngrw.dll.before_solo");
    return "";
}

static std::atomic<bool> g_launching{false};
static bool game_running() { return !find_procs(CLIENT_EXE, true).empty() || lm_running(); }

static json do_play(const std::string &mode, json state) {
    if (g_launching.exchange(true)) return { {"ok", false}, {"error", "Already starting"} };
    struct Done { ~Done() { g_launching = false; set_busy(""); } } done;
    // "solo" (hidden): client + a background LiteMonitor, both on 127.0.0.1, so no network adapter, VPN or other PC is needed
    const bool solo = mode == "solo";
    bool want_client = mode != "lm", want_lm = mode != "client";
    if (want_client && !exists(path_of(CLIENT_EXE))) return { {"ok", false}, {"error", "vsac29_Release.exe not found next to the launcher"} };
    const std::wstring lm_exe = solo ? solo_lm_path() : lm_path();
    const bool lm_default = !solo && lm_is_default();
    if (solo && !exists(lm_exe)) return { {"ok", false}, {"error", "Solo mode needs LiteMonitor.exe in the game folder"} };
    if (solo && cmg_online()) return { {"ok", false}, {"error", "Turn the online mode off first (Online page): Solo plays on this PC only"} };
    if (solo && !find_procs(CLIENT_EXE, true).empty()) return { {"ok", false}, {"error", "The game is already running"} };
    if (solo) { std::string err = patch_loader_loopback(); if (!err.empty()) return { {"ok", false}, {"error", err} }; }
    if (want_lm && !exists(lm_exe)) return { {"ok", false}, {"error", narrow(file_name(lm_exe)) + " (Live Monitor program) was not found"} };
    if ((want_client && !find_procs(CLIENT_EXE, true).empty()) || (want_lm && lm_running()))
        return { {"ok", false}, {"error", "The game is already running"} };
    for (wchar_t ch : g_dir) if (ch >= 0x2E80) return { {"ok", false}, {"error", "The game folder path has non-Latin characters; the game can't start from there"} };

    // one serial per PC: a copied game folder repeats another player's serial and breaks both players' online rooms;
    // the card server then gives this PC a free one (serialclaim.h). Not in Solo, nor with the online mode on (the
    // card server's admin allowed that serial by hand)
    std::string new_serial;
    if (want_client && !solo && !cmg_online()) {
        set_busy("Checking the serial…");
        new_serial = serial_claim(state);
        if (!new_serial.empty()) {
            log_line("serial %s is used by another PC on the card server: this PC now has %s", js(state["cfg"], "serial").c_str(), new_serial.c_str());
            state["cfg"]["serial"] = new_serial;
            Ini(L"SnowLauncher.ini").set("Game_Config", "Serial", new_serial);
        }
    }
    write_game_files(state);
    if (solo) {   // both sides on the loopback adapter (the loader takes IpAddress or InterfaceName, never both)
        for (const wchar_t *f : { L"config.ini", L"lmnfig.ini" })
            ini_put_net_key(path_of(f), "IpAddress", "127.0.0.1");
    }
    log_line("play: %s", mode.c_str());

    if (jb(state["app"], "syncMods", false) && exists(path_of(L"EXVSIB_Mod_Manager.exe"))) {
        set_busy("Syncing online mods…");
        std::wstring cmd = L"\"" + path_of(L"EXVSIB_Mod_Manager.exe") + L"\" --sync";
        DWORD rc = run_hidden_wait(cmd, 10 * 60 * 1000);
        log_line("mod sync exit code %lu", rc);
    }

    // 1on1 / CPU matches replays (replay.h): the patch reads its ini at game start
    if (want_client) replay_set_record_small(jb(state["app"], "smallReplays", false));
    // the game's Live Monitor: its whole REPLAY > GLOBAL list at once (lmreplay.h); a failure only goes to the log
    if (want_lm && lm_default) lmr_set_autoregister(jb(state["app"], "looseReplays", false));
    if (want_lm && lm_default && jb(state["app"], "syncReplays", true)) {
        set_busy("Syncing Global replays…");
        json r = lmreplay_sync(true);
        if (!r.value("ok", false) && !r.value("unsupported", false)) log_line("global replay sync before play: %s", r.value("error", "").c_str());
    }
    // replays with a garbage player slot close the Live Monitor's replay lists (lmrclean.h): every list on this PC
    // loses them before the game starts (the button in Settings does the same by hand); nothing to do = no change
    if (want_lm) {
        set_busy("Checking replays…");
        json r = lmreplay_clean_local(true);
        if (!r.value("ok", false)) log_line("bad replay check before play: %s", r.value("error", "").c_str());
    }

    if (jb(state["app"], "autoServer", false) && !server_running()) {
        set_busy("Starting the card server…");
        std::string err = start_server();
        if (!err.empty()) log_line("auto-start card server: %s", err.c_str());
        else { for (int i = 0; i < 10 && !server_running(); i++) Sleep(200); Sleep(1000); }   // let it listen before the game asks for the card
    }

    set_busy("Starting the game…");
    auto launch = [&](bool lm) {
        if (lm && !lm_default) {   // another Live Monitor (e.g. LiteMonitor): run it directly; it reads lmnfig.ini from the game folder
            DWORD_PTR et = SHGetFileInfoW(lm_exe.c_str(), 0, NULL, 0, SHGFI_EXETYPE);
            bool console = et && HIWORD(et) == 0;
            // Solo: the Live Monitor runs in the background, without a console window
            bool ok = start_process(lm_exe, L"", g_dir.substr(0, g_dir.size() - 1), console ? (solo ? CREATE_NO_WINDOW : CREATE_NEW_CONSOLE) : 0);
            if (ok && solo) return true;
            if (ok && !console && !overlay_installed()) watch_window(file_name(lm_exe).c_str(), ji(state["cfg"]["lm"], "window", 9));
            return ok;
        }
        const wchar_t *helper = lm ? L"run_iboost_LM_mode_v4.exe" : L"run_iboost_CLIENT_mode_v4.exe";
        bool ok = exists(path_of(helper)) ? start_process(path_of(helper), L"", g_dir.substr(0, g_dir.size() - 1))
                                          : start_process(path_of(lm ? LM_EXE : CLIENT_EXE), L"", g_dir.substr(0, g_dir.size() - 1));
        if (ok && !overlay_installed()) watch_window(lm ? LM_EXE : CLIENT_EXE, ji(state["cfg"][lm ? "lm" : "client"], "window", lm ? 9 : 0));
        return ok;
    };
    bool ok = true;
    if (want_client) ok &= launch(false);
    if (want_lm) { if (want_client) Sleep(1500); ok &= launch(true); }
    if (!ok) return { {"ok", false}, {"error", "Could not start the game (see EXVSLauncher.log)"} };
    if (want_client) focus_game(CLIENT_EXE); else if (lm_default) focus_game(LM_EXE);
    for (int i = 0; i < 20 && !game_running(); i++) Sleep(500);
    json done_r = { {"ok", true} };
    if (!new_serial.empty()) done_r["newSerial"] = new_serial;
    return done_r;
}

// mode "client" / "lm" closes only that part (the Play button closes what the selected mode runs); "" = everything
static void stop_game(const std::string &mode = "") {
    bool client = mode != "lm", lm = mode != "client";
    if (client) { kill_procs(CLIENT_EXE, true); kill_procs(L"run_iboost_CLIENT_mode_v4.exe", true); }
    if (lm) {
        kill_procs(LM_EXE, true);
        if (!lm_is_default()) kill_at(lm_path());
        if (mode == "solo" || mode.empty()) kill_at(solo_lm_path());
        kill_procs(L"run_iboost_LM_mode_v4.exe", true);
    }
    log_line("%s closed from the launcher", client && lm ? "game" : client ? "client" : "Live Monitor");
}

// ---------------------------------------------------------------------------------------------
// N2N (edge.exe) and the local card server
// ---------------------------------------------------------------------------------------------
static std::wstring quote_arg(const std::string &s) {
    std::wstring w = widen(s);
    if (w.find_first_of(L" \t\"") == std::wstring::npos && !w.empty()) return w;
    std::wstring o = L"\"";
    for (wchar_t c : w) { if (c == L'"') o += L'\\'; o += c; }
    return o + L"\"";
}

// The launcher runs without administrator rights. Only N2N needs them (edge.exe sets up the TAP adapter, and the
// adapter's IP and metric are changed with netsh / Set-NetIPInterface), so N2N runs in a helper: this same exe
// started elevated with --n2n-helper (one UAC prompt per connect). The helper reads its request from a named pipe
// the launcher creates, runs edge.exe and sends its output back through the pipe. The launcher can't touch an
// elevated process, so it stops N2N through a named event. If the launcher is closed while the game runs, the
// helper keeps N2N up (an online match must not drop) and stops it when the game closes.
#ifdef _WIN32
static const wchar_t *N2N_STOP_EVENT = L"Local\\EXVSLauncher.N2NStop";
static const wchar_t *g_n2n_verb = L"runas";   // --n2n-test uses "open" (no UAC prompt)
static HANDLE n2n_stop_event() {
    static HANDLE ev = CreateEventW(NULL, TRUE, FALSE, N2N_STOP_EVENT);
    return ev;
}
static bool edge_line_connected(const std::string &line) { return line.find("edge <<< ================ >>> supernode") != std::string::npos; }

// synchronous read/write on an overlapped pipe handle
static bool pipe_io(HANDLE h, bool write, void *buf, DWORD len, DWORD *done) {
    OVERLAPPED ov = {}; ov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    BOOL ok = write ? WriteFile(h, buf, len, NULL, &ov) : ReadFile(h, buf, len, NULL, &ov);
    if (!ok && GetLastError() != ERROR_IO_PENDING) { CloseHandle(ov.hEvent); return false; }
    ok = GetOverlappedResult(h, &ov, done, TRUE);
    CloseHandle(ov.hEvent);
    return ok && *done > 0;
}
#endif

static void init_dir(const wchar_t *override_dir);
static HWND g_hwnd;   // main window (parent of the UAC prompt)
#ifdef _WIN32
static int n2n_helper(const wchar_t *dir, const wchar_t *pipe_name, DWORD launcher_pid) {
    init_dir(dir);
    HANDLE p = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 50 && p == INVALID_HANDLE_VALUE; i++) {
        p = CreateFileW(pipe_name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (p == INVALID_HANDLE_VALUE) { if (GetLastError() == ERROR_PIPE_BUSY) WaitNamedPipeW(pipe_name, 2000); else Sleep(100); }
    }
    if (p == INVALID_HANDLE_VALUE) return 2;
    ULONG server = 0;   // only take requests from the launcher that started this helper
    if (!GetNamedPipeServerProcessId(p, &server) || server != launcher_pid) { CloseHandle(p); return 3; }
    auto say = [p](const std::string &s) { std::string l = s + "\n"; DWORD w; WriteFile(p, l.data(), (DWORD)l.size(), &w, NULL); };

    std::string req; char c; DWORD n;
    while (req.size() < 65536 && ReadFile(p, &c, 1, &n, NULL) && n && c != '\n') req += c;
    json j = json::parse(req, nullptr, false);
    std::string iface = j.is_object() ? j.value("iface", "") : "";
    if (iface.empty() || iface.find_first_of("'\"") != std::string::npos) { say("[N2N helper] bad request"); CloseHandle(p); return 4; }
    if (j.value("dhcp", false)) run_hidden_wait(L"netsh interface ip set address name=" + quote_arg(iface) + L" source=dhcp", 15000);

    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE rd, wr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) { say("[N2N helper] could not create a pipe"); CloseHandle(p); return 5; }
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    std::wstring cmd = L"\"" + path_of(L"edge.exe") + L"\" " + widen(j.value("args", ""));
    STARTUPINFOW si = { sizeof(si) }; si.dwFlags = STARTF_USESTDHANDLES; si.hStdOutput = wr; si.hStdError = wr; si.hStdInput = NULL;
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(NULL, &cmd[0], NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, g_dir.c_str(), &si, &pi)) {
        say("[N2N helper] could not start edge.exe (error " + std::to_string(GetLastError()) + ")");
        CloseHandle(rd); CloseHandle(wr); CloseHandle(p); return 6;
    }
    CloseHandle(wr); CloseHandle(pi.hThread);

    std::thread reader([rd, &say, iface] {   // edge output -> launcher; set the adapter metric once connected
        std::string acc; char buf[1024]; DWORD got; bool metric = false;
        while (ReadFile(rd, buf, sizeof(buf), &got, NULL) && got) {
            acc.append(buf, got);
            size_t q;
            while ((q = acc.find('\n')) != std::string::npos) {
                std::string line = trim(acc.substr(0, q)); acc.erase(0, q + 1);
                if (line.empty()) continue;
                say(line);
                if (!metric && edge_line_connected(line)) {
                    metric = true;   // prefer the N2N adapter for game traffic (SnowLauncher sets its metric to 1)
                    run_hidden_wait(L"powershell -NoProfile -Command \"Set-NetIPInterface -InterfaceAlias '" + widen(iface) +
                                    L"' -AddressFamily IPv4 -InterfaceMetric 1\"", 15000);
                }
            }
        }
        CloseHandle(rd);
    });

    HANDLE stop = OpenEventW(SYNCHRONIZE, FALSE, N2N_STOP_EVENT);
    HANDLE launcher = OpenProcess(SYNCHRONIZE, FALSE, launcher_pid);
    bool orphan = false;
    for (;;) {
        std::vector<HANDLE> hs = { pi.hProcess };
        if (stop) hs.push_back(stop);
        if (launcher && !orphan) hs.push_back(launcher);
        DWORD r = WaitForMultipleObjects((DWORD)hs.size(), hs.data(), FALSE, orphan ? 2000 : INFINITE);
        if (r == WAIT_TIMEOUT) { if (!game_running()) { TerminateProcess(pi.hProcess, 0); break; } continue; }
        if (r == WAIT_FAILED || r == WAIT_OBJECT_0) break;   // edge exited
        HANDLE h = hs[r - WAIT_OBJECT_0];
        if (h == stop) { say("[N2N] stopped from the launcher"); TerminateProcess(pi.hProcess, 0); break; }
        orphan = true;   // launcher closed: keep N2N while the game runs
        if (!game_running()) { TerminateProcess(pi.hProcess, 0); break; }
    }
    WaitForSingleObject(pi.hProcess, 5000);
    reader.join();
    CloseHandle(pi.hProcess);
    if (stop) CloseHandle(stop);
    if (launcher) CloseHandle(launcher);
    CloseHandle(p);
    return 0;
}

static json n2n_start(const json &state) {
    if (g_n2n_running) return { {"ok", false}, {"error", "N2N is already running"} };
    const json &n = state.at("n2n");
    std::string host = trim(js(n, "host")), community = trim(js(n, "community")), name = trim(js(n, "playerName")), iface = trim(js(n, "iface"));
    if (!exists(path_of(L"edge.exe"))) return { {"ok", false}, {"error", "edge.exe is missing from the game folder"} };
    if (host.empty() || host.find(':') == std::string::npos) return { {"ok", false}, {"error", "Enter the supernode as host:port"} };
    if (community.empty()) return { {"ok", false}, {"error", "Enter the community (room) name"} };
    if (name.empty()) return { {"ok", false}, {"error", "Enter a player name"} };
    if (iface.empty()) return { {"ok", false}, {"error", "Choose the TAP adapter"} };
    if (iface.find_first_of("'\"") != std::string::npos) return { {"ok", false}, {"error", "The adapter name can't contain quotes"} };
    bool dhcp = jb(n, "dhcp", true);

    std::wstring args = L"-l " + quote_arg(host) + L" -c " + quote_arg(community);
    if (jb(n, "relay", false)) args += L" -S1";
    if (jb(n, "noPortForwarding", false)) args += L" --no-port-forwarding";
    if (!dhcp && !trim(js(n, "virtualIp")).empty()) args += L" -a " + quote_arg(trim(js(n, "virtualIp")));
    if (jb(n, "multicast", true)) args += L" -E";
    args += L" -d " + quote_arg(iface) + L" -I " + quote_arg(name);
    std::string extra = trim(js(n, "conf"));
    if (!extra.empty()) args += L" " + widen(extra);

    // N2N left running by an earlier launcher (closed during a match): stop it first, two edges can't share the adapter
    HANDLE stop_ev = n2n_stop_event();
    if (!find_procs(L"edge.exe", true).empty()) {
        SetEvent(stop_ev);
        for (int i = 0; i < 30 && !find_procs(L"edge.exe", true).empty(); i++) Sleep(100);
        kill_procs(L"edge.exe", true);   // one this launcher can close (not elevated)
    }
    ResetEvent(stop_ev);

    std::wstring pipe_name = L"\\\\.\\pipe\\EXVSLauncher.n2n." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetTickCount());
    HANDLE pipe = CreateNamedPipeW(pipe_name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                   PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 4096, 4096, 0, NULL);
    if (pipe == INVALID_HANDLE_VALUE) return { {"ok", false}, {"error", "Could not create a pipe"} };

    wchar_t self[MAX_PATH]; GetModuleFileNameW(NULL, self, MAX_PATH);
    std::wstring params = L"--n2n-helper \"" + g_dir.substr(0, g_dir.size() - 1) + L"\" " + pipe_name + L" " + std::to_wstring(GetCurrentProcessId());
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    SHELLEXECUTEINFOW se = { sizeof(se) };
    se.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    se.hwnd = g_hwnd; se.lpVerb = g_n2n_verb; se.lpFile = self; se.lpParameters = params.c_str(); se.nShow = SW_HIDE;
    BOOL launched = ShellExecuteExW(&se);
    DWORD err = GetLastError();
    CoUninitialize();
    if (!launched) {
        CloseHandle(pipe);
        log_line("n2n: helper not started (%lu)", err);
        if (err == ERROR_CANCELLED) return { {"ok", false}, {"error", "N2N needs administrator rights: accept the Windows prompt to connect"} };
        return { {"ok", false}, {"error", "Could not start the N2N helper (error " + std::to_string(err) + ")"} };
    }

    // wait for the helper to connect (or to die)
    OVERLAPPED ov = {}; ov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    bool connected = ConnectNamedPipe(pipe, &ov) != FALSE;
    err = GetLastError();
    if (!connected && err == ERROR_PIPE_CONNECTED) connected = true;
    else if (!connected && err == ERROR_IO_PENDING) {
        HANDLE hs[2] = { ov.hEvent, se.hProcess };
        DWORD r = WaitForMultipleObjects(se.hProcess ? 2 : 1, hs, FALSE, 20000);
        DWORD x;
        if (r != WAIT_OBJECT_0) CancelIoEx(pipe, &ov);
        connected = GetOverlappedResult(pipe, &ov, &x, TRUE) != FALSE && r == WAIT_OBJECT_0;
    }
    CloseHandle(ov.hEvent);
    if (se.hProcess) CloseHandle(se.hProcess);
    std::string req = json({ {"iface", iface}, {"dhcp", dhcp}, {"args", narrow(args)} }).dump() + "\n";
    DWORD w;
    if (!connected || !pipe_io(pipe, true, &req[0], (DWORD)req.size(), &w)) {
        CloseHandle(pipe);
        return { {"ok", false}, {"error", "The N2N helper did not start"} };
    }

    g_n2n_running = true; g_n2n_connected = false;
    { std::lock_guard<std::mutex> l(g_mx); g_n2n_ip.clear(); }
    n2n_log("> edge " + narrow(args));
    log_line("n2n: edge %s", narrow(args).c_str());

    std::thread([pipe] {
        std::string acc; char buf[1024]; DWORD n;
        while (pipe_io(pipe, false, buf, sizeof(buf), &n)) {
            acc.append(buf, n);
            size_t p;
            while ((p = acc.find('\n')) != std::string::npos) {
                std::string line = trim(acc.substr(0, p)); acc.erase(0, p + 1);
                if (line.empty()) continue;
                n2n_log(line);
                size_t k = line.find("created local tap device IP:");
                if (k != std::string::npos) { std::lock_guard<std::mutex> l(g_mx); g_n2n_ip = trim(line.substr(k + 28)); g_n2n_ip = g_n2n_ip.substr(0, g_n2n_ip.find_first_of(" ,")); }
                if (edge_line_connected(line)) g_n2n_connected = true;
            }
        }
        CloseHandle(pipe);
        g_n2n_running = false; g_n2n_connected = false;
        n2n_log("[Disconnected]");
    }).detach();
    return { {"ok", true} };
}
static void n2n_stop() {
    SetEvent(n2n_stop_event());          // the elevated helper stops edge.exe
    for (int i = 0; i < 20 && !find_procs(L"edge.exe", true).empty(); i++) Sleep(100);
    kill_procs(L"edge.exe", true);      // fallback for an edge.exe this launcher may close itself
}
#else   // Linux: no N2N from the launcher yet (any VPN works: pick its adapter on the VPN / LAN tab)
static json n2n_start(const json &) { return { {"ok", false}, {"error", "N2N isn't available in the Linux launcher yet: connect with your VPN and pick its adapter on the VPN / LAN tab"} }; }
static void n2n_stop() {}
#endif


// ---------------------------------------------------------------------------------------------
// Controllers (DirectInput): list devices and capture a button number for the mapping UI
// ---------------------------------------------------------------------------------------------
#ifdef _WIN32
static IDirectInput8W *g_di;
// g_hwnd is declared with the N2N helper
static std::atomic<bool> g_capture_cancel{false};
struct DevInfo { GUID guid; std::string name; };
static BOOL CALLBACK enum_dev_cb(LPCDIDEVICEINSTANCEW d, LPVOID ctx) {
    ((std::vector<DevInfo> *)ctx)->push_back({ d->guidInstance, narrow(d->tszProductName) });
    return DIENUM_CONTINUE;
}
static std::vector<DevInfo> list_devices() {
    std::vector<DevInfo> v;
    if (!g_di && FAILED(DirectInput8Create(GetModuleHandleW(NULL), DIRECTINPUT_VERSION, IID_IDirectInput8W, (void **)&g_di, NULL))) return v;
    g_di->EnumDevices(DI8DEVCLASS_GAMECTRL, enum_dev_cb, &v, DIEDFL_ATTACHEDONLY);
    return v;
}
// XInput backup for Xbox pads: on some PCs DirectInput opens an Xbox controller but never gets a press in the
// launcher. Buttons are numbered like DirectInput numbers them for an Xbox pad (A 1, B 2, X 3, Y 4, LB 5, RB 6,
// Back 7, Start 8, LS 9, RS 10), so the mapping stays the same. The system DLL is loaded by full path: the game
// folder has the overlay's xinput9_1_0.dll proxy.
struct XPad { WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; };
struct XState { DWORD packet; XPad pad; };
typedef DWORD(WINAPI *XInputGetState_t)(DWORD, XState *);
static XInputGetState_t xinput_get() {
    static XInputGetState_t fn = [] {
        HMODULE m = LoadLibraryExW(L"xinput1_4.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!m) m = LoadLibraryExW(L"xinput1_3.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return m ? (XInputGetState_t)GetProcAddress(m, "XInputGetState") : (XInputGetState_t)NULL;
    }();
    return fn;
}
struct XRead { bool connected = false; std::vector<int> buttons; int pov = -1; int x = 0, y = 0; };
static XRead xinput_read() {   // every connected XInput pad together
    XRead r;
    auto get = xinput_get(); if (!get) return r;
    static const WORD bits[] = { 0x1000, 0x2000, 0x4000, 0x8000, 0x0100, 0x0200, 0x0020, 0x0010, 0x0040, 0x0080 };
    bool held[10] = {};
    WORD dpad = 0;
    for (DWORD i = 0; i < 4; i++) {
        XState s = {};
        if (get(i, &s) != ERROR_SUCCESS) continue;
        r.connected = true;
        for (int b = 0; b < 10; b++) if (s.pad.buttons & bits[b]) held[b] = true;
        dpad |= s.pad.buttons & 0x000F;
        if (abs(s.pad.lx) > abs(r.x * 32)) r.x = s.pad.lx * 1000 / 32767;
        if (abs(s.pad.ly) > abs(r.y * 32)) r.y = -s.pad.ly * 1000 / 32767;
    }
    for (int b = 0; b < 10; b++) if (held[b]) r.buttons.push_back(b + 1);
    int dx = (dpad & 8 ? 1 : 0) - (dpad & 4 ? 1 : 0), dy = (dpad & 2 ? 1 : 0) - (dpad & 1 ? 1 : 0);
    if (dx || dy) r.pov = ((int)lround(atan2((double)dx, (double)-dy) * 180.0 / 3.14159265358979) + 360) % 360;
    return r;
}

// Listens to every attached controller at once and returns the first button pressed, with the name of the
// controller it came from (the UI switches the device to it: the loader finds the pad by that name).
// Watching only the selected device failed when its name didn't match (e.g. a GP2040-CE in PS3 mode plugged
// in after the list was read): the first device in the list was used instead and the presses never showed up.
static json capture_button(const std::string &name, int timeout_ms) {
    auto devs = list_devices();
    if (devs.empty()) return { {"error", "No controller found"} };
    struct Open { IDirectInputDevice8W *dev; std::string name; DIJOYSTATE2 base; };
    std::vector<Open> open;
    for (auto &d : devs) {
        IDirectInputDevice8W *dev = NULL;
        HRESULT hr = g_di->CreateDevice(d.guid, &dev, NULL);
        if (FAILED(hr)) { log_line("capture: can't open '%s' (0x%08lx)", d.name.c_str(), (unsigned long)hr); continue; }
        if (FAILED(hr = dev->SetDataFormat(&c_dfDIJoystick2))) { log_line("capture: SetDataFormat '%s' failed (0x%08lx)", d.name.c_str(), (unsigned long)hr); dev->Release(); continue; }
        if (FAILED(dev->SetCooperativeLevel(g_hwnd, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE)))
            dev->SetCooperativeLevel(NULL, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE);
        hr = dev->Acquire();
        if (FAILED(hr)) log_line("capture: Acquire '%s' failed (0x%08lx)", d.name.c_str(), (unsigned long)hr);
        Open o = { dev, d.name, {} };
        dev->Poll(); dev->GetDeviceState(sizeof(o.base), &o.base);
        open.push_back(o);
    }
    std::string xbox_name;   // an Xbox device in the list: its presses can also come from XInput
    for (auto &d : devs) if (pad_is_xinput(d.name)) { xbox_name = (pad_is_xinput(name) ? name : d.name); break; }
    if (open.empty() && xbox_name.empty()) return { {"error", "Could not open the controller"} };
    log_line("capture: listening to %zu controller(s), selected '%s'%s", open.size(), name.c_str(), xbox_name.empty() ? "" : " (+XInput)");
    json result = { {"error", "No button pressed"} };
    g_capture_cancel = false;
    std::vector<int> xbase = xbox_name.empty() ? std::vector<int>() : xinput_read().buttons;
    for (int t = 0; t < timeout_ms / 15 && !g_capture_cancel && result.contains("error"); t++) {
        Sleep(15);
        if (!xbox_name.empty()) {
            std::vector<int> now = xinput_read().buttons;
            for (int b : now) if (std::find(xbase.begin(), xbase.end(), b) == xbase.end()) {
                result = { {"button", b}, {"device", xbox_name} }; log_line("capture: button %d on '%s' (XInput)", b, xbox_name.c_str()); break;
            }
            xbase = now;   // released buttons can be pressed again
            if (!result.contains("error")) break;
        }
        for (auto &o : open) {
            DIJOYSTATE2 st;
            if (FAILED(o.dev->Poll())) o.dev->Acquire();
            if (FAILED(o.dev->GetDeviceState(sizeof(st), &st))) continue;
            int hit = -1;
            for (int b = 0; b < 128; b++) {
                bool now = st.rgbButtons[b] & 0x80, before = o.base.rgbButtons[b] & 0x80;
                if (now && !before) { hit = b; break; }
                if (!now && before) o.base.rgbButtons[b] = 0;   // released: allow it next time
            }
            if (hit >= 0) { result = { {"button", hit + 1}, {"device", o.name} }; log_line("capture: button %d on '%s'", hit + 1, o.name.c_str()); break; }
        }
    }
    if (g_capture_cancel) result = { {"cancelled", true} };
    for (auto &o : open) { o.dev->Unacquire(); o.dev->Release(); }
    return result;
}

// Input tester: live state of one controller (buttons held, D-pad/POV, left stick), polled by the UI ~30 times
// a second. The device stays open between polls; padRelease closes it when the tester stops.
static std::mutex g_pad_mtx;
static IDirectInputDevice8W *g_pad_dev;
static std::string g_pad_name;
static DWORD g_pad_retry;   // GetTickCount() before which a missing device is not searched again
static void pad_close() {
    if (g_pad_dev) { g_pad_dev->Unacquire(); g_pad_dev->Release(); g_pad_dev = NULL; }
    g_pad_name.clear();
}
static json pad_state_di(const std::string &name);
static json pad_state(const std::string &name) {
    json r = pad_state_di(name);
    if (!pad_is_xinput(name)) return r;
    XRead x = xinput_read();   // Xbox pad: add what XInput sees (DirectInput may get nothing)
    if (!x.connected) return r;
    std::vector<int> b = x.buttons;
    if (r.value("connected", false)) for (auto &v : r["buttons"]) if (std::find(b.begin(), b.end(), v.get<int>()) == b.end()) b.push_back(v.get<int>());
    std::sort(b.begin(), b.end());
    int pov = x.pov >= 0 ? x.pov : r.value("pov", -1);
    int sx = abs(x.x) > abs(r.value("x", 0)) ? x.x : r.value("x", 0), sy = abs(x.y) > abs(r.value("y", 0)) ? x.y : r.value("y", 0);
    return { {"connected", true}, {"buttons", b}, {"pov", pov}, {"x", sx}, {"y", sy} };
}
static json pad_state_di(const std::string &name) {
    std::lock_guard<std::mutex> lk(g_pad_mtx);
    if (g_pad_dev && g_pad_name != name) pad_close();
    if (!g_pad_dev) {
        if (GetTickCount() < g_pad_retry) return { {"connected", false} };
        g_pad_retry = GetTickCount() + 1500;
        auto devs = list_devices();
        const DevInfo *pick = NULL;
        for (auto &d : devs) if (d.name == name) { pick = &d; break; }
        if (!pick && name.empty() && !devs.empty()) pick = &devs[0];
        if (!pick) return { {"connected", false} };
        IDirectInputDevice8W *dev = NULL;
        if (FAILED(g_di->CreateDevice(pick->guid, &dev, NULL))) return { {"connected", false} };
        if (FAILED(dev->SetDataFormat(&c_dfDIJoystick2))) { dev->Release(); return { {"connected", false} }; }
        if (FAILED(dev->SetCooperativeLevel(g_hwnd, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE)))
            dev->SetCooperativeLevel(NULL, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE);
        for (DWORD axis : { (DWORD)DIJOFS_X, (DWORD)DIJOFS_Y }) {   // sticks report -1000..1000
            DIPROPRANGE r = {}; r.diph.dwSize = sizeof(r); r.diph.dwHeaderSize = sizeof(r.diph);
            r.diph.dwHow = DIPH_BYOFFSET; r.diph.dwObj = axis; r.lMin = -1000; r.lMax = 1000;
            dev->SetProperty(DIPROP_RANGE, &r.diph);
        }
        dev->Acquire();
        g_pad_dev = dev; g_pad_name = name;
    }
    DIJOYSTATE2 st;
    if (FAILED(g_pad_dev->Poll())) g_pad_dev->Acquire();
    if (FAILED(g_pad_dev->GetDeviceState(sizeof(st), &st))) { pad_close(); return { {"connected", false} }; }   // unplugged
    json b = json::array();
    for (int i = 0; i < 128; i++) if (st.rgbButtons[i] & 0x80) b.push_back(i + 1);
    int pov = LOWORD(st.rgdwPOV[0]) == 0xFFFF ? -1 : (int)(st.rgdwPOV[0] / 100);   // degrees, -1 = centred
    return { {"connected", true}, {"buttons", b}, {"pov", pov}, {"x", st.lX}, {"y", st.lY} };
}
#else
// Linux: the kernel's joystick devices (/dev/input/js*). Their names and button order (by key code) are the ones
// Wine's DirectInput shows the game, so a button captured here is button N in the game too.
static std::atomic<bool> g_capture_cancel{false};
struct DevInfo { std::string path, name; };
static std::vector<DevInfo> list_devices() {
    std::vector<DevInfo> v;
    for (int i = 0; i < 32; i++) {
        std::string p = "/dev/input/js" + std::to_string(i);
        int fd = open(p.c_str(), O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        char name[128] = "";
        if (ioctl(fd, JSIOCGNAME(sizeof(name)), name) < 0 || !name[0]) snprintf(name, sizeof name, "Joystick %d", i);
        close(fd);
        v.push_back({ p, name });
    }
    return v;
}
struct JsDev { int fd = -1; std::string name, path; std::vector<bool> btn; std::vector<int> axis; std::vector<uint8_t> axmap; };
static bool js_open(JsDev &d, const DevInfo &i) {
    d.fd = open(i.path.c_str(), O_RDONLY | O_NONBLOCK);
    if (d.fd < 0) return false;
    unsigned char nb = 0, na = 0;
    ioctl(d.fd, JSIOCGBUTTONS, &nb); ioctl(d.fd, JSIOCGAXES, &na);
    d.name = i.name; d.path = i.path; d.btn.assign(nb, false); d.axis.assign(na, 0); d.axmap.assign(ABS_CNT, 0);
    ioctl(d.fd, JSIOCGAXMAP, d.axmap.data());
    return true;
}
static void js_close(JsDev &d) { if (d.fd >= 0) close(d.fd); d.fd = -1; }
// reads what's waiting; buttons newly pressed (1-based) go to pressed. False = the device is gone.
static bool js_pump(JsDev &d, std::vector<int> *pressed) {
    js_event e;
    for (;;) {
        ssize_t n = read(d.fd, &e, sizeof e);
        if (n != sizeof e) return !(n < 0 && errno == ENODEV);
        bool init = e.type & JS_EVENT_INIT;
        if ((e.type & ~JS_EVENT_INIT) == JS_EVENT_BUTTON && e.number < d.btn.size()) {
            if (e.value && !d.btn[e.number] && !init && pressed) pressed->push_back(e.number + 1);
            d.btn[e.number] = e.value != 0;
        } else if ((e.type & ~JS_EVENT_INIT) == JS_EVENT_AXIS && e.number < d.axis.size()) d.axis[e.number] = e.value;
    }
}
static json capture_button(const std::string &name, int timeout_ms) {
    auto devs = list_devices();
    if (devs.empty()) return { {"error", "No controller found"} };
    std::vector<JsDev> open_devs;
    for (auto &i : devs) { JsDev d; if (js_open(d, i)) { js_pump(d, NULL); open_devs.push_back(d); } else log_line("capture: can't open %s (%s)", i.path.c_str(), i.name.c_str()); }
    if (open_devs.empty()) return { {"error", "Could not open the controller (is your user allowed to read /dev/input?)"} };
    log_line("capture: listening to %zu controller(s), selected '%s'", open_devs.size(), name.c_str());
    json result = { {"error", "No button pressed"} };
    g_capture_cancel = false;
    for (int t = 0; t < timeout_ms / 15 && !g_capture_cancel && result.contains("error"); t++) {
        Sleep(15);
        for (auto &d : open_devs) {
            std::vector<int> hit;
            if (d.fd < 0) continue;
            if (!js_pump(d, &hit)) { js_close(d); continue; }
            if (!hit.empty()) { result = { {"button", hit[0]}, {"device", d.name} }; log_line("capture: button %d on '%s'", hit[0], d.name.c_str()); break; }
        }
    }
    if (g_capture_cancel) result = { {"cancelled", true} };
    for (auto &d : open_devs) js_close(d);
    return result;
}
static std::mutex g_pad_mtx;
static JsDev g_pad;
static DWORD g_pad_retry;
static void pad_close() { js_close(g_pad); g_pad.name.clear(); }
static json pad_state(const std::string &name) {
    std::lock_guard<std::mutex> lk(g_pad_mtx);
    if (g_pad.fd >= 0 && g_pad.name != name) pad_close();
    if (g_pad.fd < 0) {
        if (GetTickCount() < g_pad_retry) return { {"connected", false} };
        g_pad_retry = GetTickCount() + 1500;
        auto devs = list_devices();
        const DevInfo *pick = NULL;
        for (auto &d : devs) if (d.name == name) { pick = &d; break; }
        if (!pick && name.empty() && !devs.empty()) pick = &devs[0];
        if (!pick || !js_open(g_pad, *pick)) return { {"connected", false} };
        g_pad.name = name;
    }
    if (!js_pump(g_pad, NULL)) { pad_close(); return { {"connected", false} }; }   // unplugged
    json b = json::array();
    for (size_t i = 0; i < g_pad.btn.size(); i++) if (g_pad.btn[i]) b.push_back((int)i + 1);
    int hx = 0, hy = 0, x = 0, y = 0;
    for (size_t i = 0; i < g_pad.axis.size(); i++) {
        int code = g_pad.axmap[i], v = g_pad.axis[i];
        if (code == ABS_HAT0X) hx = v > 0 ? 1 : v < 0 ? -1 : 0;
        else if (code == ABS_HAT0Y) hy = v > 0 ? 1 : v < 0 ? -1 : 0;
        else if (code == ABS_X) x = v * 1000 / 32767;
        else if (code == ABS_Y) y = v * 1000 / 32767;
    }
    int pov = hx || hy ? ((int)lround(atan2((double)hx, (double)-hy) * 180.0 / 3.14159265358979) + 360) % 360 : -1;
    return { {"connected", true}, {"buttons", b}, {"pov", pov}, {"x", x}, {"y", y} };
}
#endif

#include "split.h"   // splitscreen (2-4 copies of the game on this PC)
#include "classmatch.h"   // Class Match G (online mode switch)
#include "training.h"   // Custom Training (custom VS Training matches, run by the overlay)
#include "replay.h"   // replays on every machine (M1kou's replay patch, loaded by the overlay)
#include "cardserver.h"   // card server status chip (local or remote)
#include "lmreplay.h"   // Global replay sync (whole REPLAY > GLOBAL list of the Live Monitor at once)
#include "spectate.h"   // Live battles: watch a battle of the card server on this PC's Live Monitor
#include "steam.h"   // Add to Steam (non-Steam game shortcut, so Steam Input reaches the launcher)
#include "profiles.h"   // card profiles and card server list
#include "netextras.h"   // router port (UPnP), change cabinet and restart, server list probe
#include "litemonitor.h"   // LiteMonitor inside the launcher: installed and kept up to date in the game folder
#include "serialclaim.h"   // one serial per PC: the card server gives a copied serial a free one

// ---------------------------------------------------------------------------------------------
// Overlay (embedded EXVS Overlay DLL) and background picture
// ---------------------------------------------------------------------------------------------
static json install_overlay() {
    HRSRC r = FindResourceW(NULL, L"OVERLAY_DLL", MAKEINTRESOURCEW(10) /*RT_RCDATA*/);
    if (!r) return { {"ok", false}, {"error", "This launcher build doesn't include the overlay"} };
    HGLOBAL g = LoadResource(NULL, r); DWORD size = SizeofResource(NULL, r);
    const void *data = LockResource(g);
    std::wstring dst = path_of(L"xinput9_1_0.dll");
    if (exists(dst)) {   // in use by a running game: move it aside, the overlay deletes the .old file on next start
        DeleteFileW(path_of(L"xinput9_1_0.old.dll").c_str());
        if (!DeleteFileW(dst.c_str())) MoveFileW(dst.c_str(), path_of(L"xinput9_1_0.old.dll").c_str());
    }
    HANDLE f = CreateFileW(dst.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return { {"ok", false}, {"error", "Could not write xinput9_1_0.dll"} };
    DWORD w; WriteFile(f, data, size, &w, NULL); CloseHandle(f);
    log_line("overlay installed (%lu bytes)", size);
    return { {"ok", w == size} };
}
static json remove_overlay() {
    std::wstring dst = path_of(L"xinput9_1_0.dll");
    if (!DeleteFileW(dst.c_str())) {
        DeleteFileW(path_of(L"xinput9_1_0.old.dll").c_str());
        if (!MoveFileW(dst.c_str(), path_of(L"xinput9_1_0.old.dll").c_str())) return { {"ok", false}, {"error", "Could not remove xinput9_1_0.dll"} };
    }
    log_line("overlay removed");
    return { {"ok", true} };
}
#ifndef _WIN32
// GTK file dialog on the launcher window; "" = cancelled
static std::string gtk_pick(const char *title, const std::vector<std::pair<const char *, std::vector<const char *>>> &filters, const std::string &start) {
    GtkWidget *d = gtk_file_chooser_dialog_new(title, GTK_WINDOW(g_hwnd), GTK_FILE_CHOOSER_ACTION_OPEN, "_Cancel", GTK_RESPONSE_CANCEL, "_Open", GTK_RESPONSE_ACCEPT, NULL);
    for (auto &fl : filters) {
        GtkFileFilter *f = gtk_file_filter_new();
        gtk_file_filter_set_name(f, fl.first);
        for (const char *p : fl.second) gtk_file_filter_add_pattern(f, p);
        gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(d), f);
    }
    if (!start.empty()) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(d), start.c_str());
    std::string out;
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT) {
        if (char *fn = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d))) { out = fn; g_free(fn); }
    }
    gtk_widget_destroy(d);
    return out;
}
static json pick_exe() {   // {path} relative to the game folder when inside it; a Linux program can be picked too
    std::string f = gtk_pick("Choose a program", { { "Programs (*.exe, Linux programs)", { "*.exe", "*.EXE", "*" } }, { "Windows programs (*.exe)", { "*.exe", "*.EXE" } } },
                             narrow(g_dir.substr(0, g_dir.size() - 1)));
    if (f.empty()) return { {"cancelled", true} };
    return { {"path", rel_path(widen(f))} };
}
static json pick_background() {
    std::string f = gtk_pick("Choose a picture", { { "Images (*.jpg, *.jpeg, *.png, *.webp)", { "*.jpg", "*.jpeg", "*.png", "*.webp", "*.JPG", "*.JPEG", "*.PNG", "*.WEBP" } } }, "");
    if (f.empty()) return { {"cancelled", true} };
    std::wstring src = widen(f), ext = src.substr(src.find_last_of(L'.'));
    for (auto &c : ext) c = towlower(c);
    std::wstring dst = path_of((L"LauncherImage" + ext).c_str());
    if (src != dst && !CopyFileW(src.c_str(), dst.c_str(), FALSE)) return { {"error", "Could not copy the picture"} };
    Ini(L"SnowLauncher.ini").set("AppSettings", "ImagePath", narrow(L"LauncherImage" + ext));
    return { {"dataUrl", image_data_url(dst)} };
}
#else
static json pick_exe() {   // {path} relative to the game folder when inside it
    wchar_t file[MAX_PATH] = L"";
    OPENFILENAMEW of = { sizeof(of) };
    std::wstring start = g_dir.substr(0, g_dir.size() - 1);
    of.hwndOwner = g_hwnd; of.lpstrFile = file; of.nMaxFile = MAX_PATH; of.lpstrInitialDir = start.c_str();
    of.lpstrFilter = L"Programs (*.exe)\0*.exe\0";
    of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&of)) return { {"cancelled", true} };
    return { {"path", rel_path(file)} };
}
static json pick_background() {
    wchar_t file[MAX_PATH] = L"";
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hwnd; of.lpstrFile = file; of.nMaxFile = MAX_PATH;
    of.lpstrFilter = L"Images (*.jpg;*.jpeg;*.png;*.webp)\0*.jpg;*.jpeg;*.png;*.webp\0";
    of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&of)) return { {"cancelled", true} };
    std::wstring src = file, ext = src.substr(src.find_last_of(L'.'));
    std::wstring dst = path_of((L"LauncherImage" + ext).c_str());
    if (_wcsicmp(src.c_str(), dst.c_str()) != 0 && !CopyFileW(src.c_str(), dst.c_str(), FALSE)) return { {"error", "Could not copy the picture"} };
    Ini(L"SnowLauncher.ini").set("AppSettings", "ImagePath", narrow(L"LauncherImage" + ext));
    return { {"dataUrl", image_data_url(dst)} };
}
#endif

// ---------------------------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------------------------
#ifdef _WIN32
static void init_dir(const wchar_t *override_dir) {
    wchar_t p[MAX_PATH];
    if (override_dir) wcsncpy(p, override_dir, MAX_PATH - 1), p[MAX_PATH - 1] = 0;
    else { GetModuleFileNameW(NULL, p, MAX_PATH); *wcsrchr(p, L'\\') = 0; }
    g_dir = p;
    if (g_dir.back() != L'\\') g_dir += L'\\';
}
#else
// Linux: the game folder is the launcher's folder, or --game-dir, or EXVS_GAME_DIR (an AppImage or a copy in
// ~/bin can then be used for a game folder elsewhere); the real path, so Wine's paths compare equal
static void init_dir(const wchar_t *override_dir) {
    std::string d;
    if (override_dir) d = plat_utf8(override_dir);
    else if (const char *e = getenv("EXVS_GAME_DIR")) d = e;
    else { d = plat_self_exe(); size_t s = d.find_last_of('/'); d = s == std::string::npos ? "." : d.substr(0, s); }
    char rp[MAX_PATH];
    if (realpath(plat_path(d).c_str(), rp)) d = rp;
    g_dir = widen(d);
    if (g_dir.empty() || g_dir.back() != L'/') g_dir += L'/';
}
#endif

#ifndef _WIN32
// ---------------------------------------------------------------------------------------------
// Linux: how the game's Windows programs are run. EXVSLauncher.ini [Linux]:
//   Runner  = wine (default) | proton | custom
//   Wine    = the wine program (default "wine", from PATH)        Prefix = WINEPREFIX ("" = Wine's default, ~/.wine)
//   Proton  = the "proton" script of a Proton folder ("" = the newest one Steam has)
//   CompatData = Proton's prefix folder (STEAM_COMPAT_DATA_PATH, "" = ~/.local/share/EXVSLauncher/proton)
//   Command = custom: the command that runs a Windows program, e.g. "umu-run" (the program and its arguments follow)
//   Env     = extra variables for the game, "NAME=value NAME2=value"
//   Log     = True: Wine's output goes to EXVSLauncher.wine.log in the game folder
// The overlay is a DLL named xinput9_1_0.dll in the game folder: Wine only loads it with a native override, so
// WINEDLLOVERRIDES always has xinput9_1_0=n,b.
// ---------------------------------------------------------------------------------------------
static std::string linux_home() { const char *h = getenv("HOME"); return h ? h : ""; }
static std::vector<std::string> linux_steam_roots() {
    std::vector<std::string> v;
    for (const char *p : { "/.local/share/Steam", "/.steam/steam", "/.steam/root", "/.var/app/com.valvesoftware.Steam/.local/share/Steam" }) {
        std::string r = linux_home() + p; char rp[MAX_PATH];
        if (realpath(r.c_str(), rp) && std::find(v.begin(), v.end(), std::string(rp)) == v.end()) v.push_back(rp);
    }
    return v;
}
// Proton folders Steam has installed ("<library>/steamapps/common/Proton*/proton" and compatibilitytools.d)
static std::vector<std::string> linux_protons() {
    std::vector<std::string> out;
    auto scan = [&](const std::string &dir, bool any_name) {
        DIR *d = opendir(dir.c_str()); if (!d) return;
        while (dirent *e = readdir(d)) {
            std::string n = e->d_name;
            if (n == "." || n == ".." || (!any_name && n.rfind("Proton", 0) != 0)) continue;
            std::string p = dir + "/" + n + "/proton";
            if (access(p.c_str(), X_OK) == 0) out.push_back(p);
        }
        closedir(d);
    };
    for (auto &r : linux_steam_roots()) { scan(r + "/steamapps/common", false); scan(r + "/compatibilitytools.d", true); }
    std::sort(out.begin(), out.end(), [](const std::string &a, const std::string &b) {   // newest version first, Experimental last
        auto key = [](const std::string &p) { std::string n = plat_base(p.substr(0, p.size() - 7)); return n; };
        return cmp_version(key(a), key(b)) > 0 || (cmp_version(key(a), key(b)) == 0 && key(a) > key(b));
    });
    return out;
}
static std::vector<std::string> linux_words(const std::string &s) {   // "a 'b c' d" -> a, b c, d
    std::vector<std::string> v; std::string cur; char q = 0; bool any = false;
    for (char c : s) {
        if (q) { if (c == q) q = 0; else cur += c; continue; }
        if (c == '"' || c == '\'') { q = c; any = true; continue; }
        if (c == ' ' || c == '\t') { if (any || !cur.empty()) v.push_back(cur); cur.clear(); any = false; continue; }
        cur += c;
    }
    if (any || !cur.empty()) v.push_back(cur);
    return v;
}
static std::string linux_compat_data(const Ini &me) {
    std::string c = me.get("Linux", "CompatData");
    return c.empty() ? linux_home() + "/.local/share/EXVSLauncher/proton" : c;
}
static void plat_runner(const std::string &exe, const std::vector<std::string> &args, bool console, std::vector<std::string> &argv, std::vector<std::string> &env) {
    Ini me(L"EXVSLauncher.ini");
    std::string runner = me.get("Linux", "Runner", "wine");
    std::string overrides = "xinput9_1_0=n,b";
    if (const char *o = getenv("WINEDLLOVERRIDES")) if (*o) overrides = std::string(o) + ";" + overrides;
    env.push_back("WINEDLLOVERRIDES=" + overrides);
    for (auto &kv : linux_words(me.get("Linux", "Env"))) if (kv.find('=') != std::string::npos && kv[0] != '=') env.push_back(kv);
    if (runner == "proton") {
        std::string proton = me.get("Linux", "Proton");
        if (proton.empty()) { auto all = linux_protons(); if (!all.empty()) proton = all[0]; }
        std::string data = linux_compat_data(me);
        std::string mk = "mkdir -p '" + data + "'"; if (system(mk.c_str()) != 0) log_line("linux: could not create %s", data.c_str());
        auto roots = linux_steam_roots();
        env.push_back("STEAM_COMPAT_DATA_PATH=" + data);
        if (!roots.empty()) env.push_back("STEAM_COMPAT_CLIENT_INSTALL_PATH=" + roots[0]);
        argv = { proton.empty() ? "proton" : proton, "run", exe };
    } else if (runner == "custom") {
        argv = linux_words(me.get("Linux", "Command"));
        if (argv.empty()) argv = { "wine" };
        argv.push_back(exe);
    } else {
        std::string wine = me.get("Linux", "Wine", "wine"), prefix = me.get("Linux", "Prefix");
        if (wine.empty()) wine = "wine";
        if (!prefix.empty()) env.push_back("WINEPREFIX=" + prefix);
        // a console program (a Live Monitor like LiteMonitor) opens in a console window of its own
        argv = console ? std::vector<std::string>{ wine, "start", "/unix", exe } : std::vector<std::string>{ wine, exe };
    }
    for (auto &a : args) argv.push_back(a);
    std::string line; for (auto &a : argv) line += (line.empty() ? "" : " ") + a;
    log_line("linux: %s", line.c_str());
}
static std::string plat_runner_log() {
    return Ini(L"EXVSLauncher.ini").getb("Linux", "Log", true) ? narrow(path_of(L"EXVSLauncher.wine.log")) : "";
}
static bool linux_on_path(const std::string &prog) {
    if (prog.empty()) return false;
    if (prog.find('/') != std::string::npos) return access(prog.c_str(), X_OK) == 0;
    const char *p = getenv("PATH"); std::string path = p ? p : "/usr/bin:/bin";
    for (size_t s = 0; s <= path.size();) {
        size_t e = path.find(':', s); if (e == std::string::npos) e = path.size();
        std::string d = path.substr(s, e - s);
        if (!d.empty() && access((d + "/" + prog).c_str(), X_OK) == 0) return true;
        s = e + 1;
    }
    return false;
}
static json linux_get_state() {
    Ini me(L"EXVSLauncher.ini");
    json protons = json::array();
    for (auto &p : linux_protons()) protons.push_back(p);
    std::string wine = me.get("Linux", "Wine", "wine");
    return { {"runner", me.get("Linux", "Runner", "wine")}, {"wine", wine}, {"prefix", me.get("Linux", "Prefix")},
             {"proton", me.get("Linux", "Proton")}, {"compatData", me.get("Linux", "CompatData")}, {"compatDefault", linux_compat_data(Ini(L"__none__.ini"))},
             {"command", me.get("Linux", "Command")}, {"env", me.get("Linux", "Env")}, {"log", me.getb("Linux", "Log", true)},
             {"protons", protons}, {"wineFound", linux_on_path(wine.empty() ? "wine" : wine)}, {"curlFound", linux_on_path("curl")} };
}
static void linux_save_state(const json &l) {
    Ini me(L"EXVSLauncher.ini");
    std::string r = js(l, "runner", "wine");
    me.set("Linux", "Runner", r == "proton" || r == "custom" ? r : "wine");
    for (const char *k : { "wine", "prefix", "proton", "compatData", "command", "env" }) {
        std::string key = k; key[0] = (char)toupper((unsigned char)key[0]);
        set_if_needed(me, "Linux", key.c_str(), trim(js(l, k)));
    }
    me.set("Linux", "Log", tf(jb(l, "log", true)));
}
// dark title bar, the app icon, centred, and the monitors (for the resolution advice and the splitscreen page)
static void linux_window_setup(GtkWindow *win) {
    g_object_set(gtk_settings_get_default(), "gtk-application-prefer-dark-theme", TRUE, NULL);
    if (HANDLE r = FindResourceW(NULL, L"APPICON_PNG", NULL)) {
        GdkPixbufLoader *l = gdk_pixbuf_loader_new();
        if (gdk_pixbuf_loader_write(l, (const guchar *)LockResource(r), SizeofResource(NULL, r), NULL) && gdk_pixbuf_loader_close(l, NULL))
            if (GdkPixbuf *pb = gdk_pixbuf_loader_get_pixbuf(l)) { gtk_window_set_icon(win, pb); gtk_window_set_default_icon(pb); }
        g_object_unref(l);
    }
    json mons = json::array();
    if (GdkDisplay *d = gdk_display_get_default()) {
        GdkMonitor *prim = gdk_display_get_primary_monitor(d);
        int n = gdk_display_get_n_monitors(d);
        for (int i = 0; i < n; i++) {
            GdkMonitor *m = gdk_display_get_monitor(d, i);
            GdkRectangle g; gdk_monitor_get_geometry(m, &g);
            int sc = gdk_monitor_get_scale_factor(m);
            mons.push_back({ {"w", g.width * sc}, {"h", g.height * sc}, {"primary", m == prim || (!prim && i == 0)} });
        }
        GdkMonitor *m = prim ? prim : n ? gdk_display_get_monitor(d, 0) : NULL;
        if (m) {   // centre the window on the main monitor
            GdkRectangle wa; gdk_monitor_get_workarea(m, &wa);
            int w = 1100, h = 680;   // the size asked for (GTK reports the new size only once the window is mapped)
            if (w > wa.width || h > wa.height) { w = std::min(w, wa.width); h = std::min(h, wa.height); gtk_window_resize(win, w, h); }
            gtk_window_move(win, wa.x + (wa.width - w) / 2, wa.y + (wa.height - h) / 2);
        }
    }
    g_linux_monitors = mons;
}
// --linux-test [<game dir>] <out.json>: the Linux parts without a window (paths, INI files, processes, runner,
// adapters, controllers, curl); writes a few files in the game folder: use a copy
static int linux_selftest(const wchar_t *dir, const wchar_t *out) {
    init_dir(dir);
    json r;
    r["gameDir"] = narrow(g_dir);
    r["self"] = plat_self_exe();
    r["linux"] = linux_get_state();
    {   // INI: Windows rules (case, quotes, line endings kept, key deleted, new section)
        std::wstring t = path_of(L"EXVSLauncher.linuxtest.ini");
        if (FILE *f = _wfopen(t.c_str(), L"wb")) { fputs("[Config]\r\nMode = Client\r\nName=\"quoted\"\r\n\r\n[other]\r\nk=1\r\n", f); fclose(f); }
        Ini ini(L"EXVSLauncher.linuxtest.ini");
        json x;
        x["mode"] = ini.get("config", "MODE"); x["quoted"] = ini.get("CONFIG", "name"); x["missing"] = ini.get("config", "nope", "def");
        ini.set("config", "Mode", "LM"); ini.set("config", "New", "1"); ini.set("third", "a", "b"); ini.del("other", "k");
        std::string text; if (FILE *f = _wfopen(t.c_str(), L"rb")) { char b[4096]; size_t n = fread(b, 1, sizeof b, f); text.assign(b, n); fclose(f); }
        x["after"] = text;
        DeleteFileW(t.c_str());
        r["ini"] = x;
    }
    {   // a Windows-style path finds a file with other case
        std::wstring d = g_dir + L"LinuxTest_Dir";
        CreateDirectoryW(d.c_str(), NULL);
        if (FILE *f = _wfopen((d + L"/File.TXT").c_str(), L"wb")) { fputs("x", f); fclose(f); }
        r["caseLookup"] = exists(g_dir + L"linuxtest_dir\\file.txt");
        DeleteFileW((d + L"/File.TXT").c_str()); rmdir(plat_path(d).c_str());
    }
    {   // runner command lines for each runner
        json rn = json::object();
        Ini me(L"EXVSLauncher.ini");
        std::string before = me.get("Linux", "Runner");
        for (const char *k : { "wine", "proton", "custom" }) {
            me.set("Linux", "Runner", k);
            if (!strcmp(k, "custom")) me.set("Linux", "Command", "umu-run --flag");
            std::vector<std::string> a, e;
            plat_runner(narrow(path_of(CLIENT_EXE)), { "arg 1" }, !strcmp(k, "wine"), a, e);
            rn[k] = { {"argv", a}, {"env", e} };
        }
        if (before.empty()) me.del("Linux", "Runner"); else me.set("Linux", "Runner", before);
        me.del("Linux", "Command");
        r["runner"] = rn;
    }
    {   // a Linux program through CreateProcessW, waited for, found in the process list while it runs
        PROCESS_INFORMATION pi = {};
        bool ok = start_process(L"/bin/sleep", L"2", g_dir.substr(0, g_dir.size() - 1), 0, &pi);
        r["spawn"] = ok;
        if (ok) {
            Sleep(200);
            r["sleepListed"] = !find_procs(L"sleep").empty();
            r["waitTimeout"] = WaitForSingleObject(pi.hProcess, 100) == WAIT_TIMEOUT;
            r["waitDone"] = WaitForSingleObject(pi.hProcess, 5000) == WAIT_OBJECT_0;
            DWORD code = 1; GetExitCodeProcess(pi.hProcess, &code); r["exitCode"] = code;
            CloseHandle(pi.hProcess);
        }
        r["exeType"] = { {"self", (unsigned long long)SHGetFileInfoW(widen(plat_self_exe()).c_str(), 0, NULL, 0, SHGFI_EXETYPE)} };
    }
    r["interfaces"] = list_interfaces();
    DWORD idx = 0; in_addr a; inet_pton(AF_INET, "1.1.1.1", &a);
    r["bestInterface"] = GetBestInterface(a.s_addr, &idx) == NO_ERROR ? (int)idx : -1;
    r["internetIface"] = cmg_internet_iface();
    json devs = json::array(); for (auto &d : list_devices()) devs.push_back(d.name + " (" + d.path + ")");
    r["controllers"] = devs;
    r["sha256_abc"] = lite_sha256("abc", 3);
    { unsigned char dg[20]; std::vector<unsigned char> x = { 'a', 'b', 'c' }; sha1_of(x, {}, dg); char h[41]; for (int i = 0; i < 20; i++) sprintf(h + i * 2, "%02x", dg[i]); r["sha1_abc"] = h; }
    r["machine"] = serial_machine_id();
    std::string body, err;
    r["httpsGitHub"] = https_get(std::string("https://api.github.com/repos/") + UPDATE_REPO + "/releases/latest", L"application/vnd.github+json",
                                 [&](const char *d, DWORD n) { body.append(d, n); return true; }, err) ? json(json::parse(body, nullptr, false).value("tag_name", "?")) : json("error: " + err);
    r["updateCheck"] = check_update();
    r["cardProbeNothing"] = card_probe("http://127.0.0.1:9/");
    r["resources"] = { {"overlay", SizeofResource(NULL, FindResourceW(NULL, L"OVERLAY_DLL", NULL))}, {"lite", SizeofResource(NULL, FindResourceW(NULL, L"LITEMONITOR_EXE", NULL))},
                       {"icon", SizeofResource(NULL, FindResourceW(NULL, L"APPICON_PNG", NULL))} };
    json st = get_state(); st["background"] = nullptr;
    r["stateKeys"] = json::array(); for (auto it = st.begin(); it != st.end(); ++it) r["stateKeys"].push_back(it.key());
    r["platform"] = st["platform"];
    FILE *f = _wfopen(out, L"wb"); if (!f) return 2;
    std::string t = r.dump(2); fwrite(t.data(), 1, t.size(), f); fclose(f);
    return 0;
}
#endif

static int selftest(const wchar_t *dir, const wchar_t *out) {
    // --selftest <game dir> <out.json>: exercise state/ini logic on a copy of a game folder, no window
    init_dir(dir);
    json r;
    json st = get_state();
    st["background"] = st["background"].is_null() ? json(nullptr) : json("<data url>");
    r["state"] = st;
    save_state(get_state());
    write_game_files(get_state());
    r["devices"] = json::array();
    for (auto &d : list_devices()) r["devices"].push_back(d.name);
    r["running"] = game_running();
    FILE *f = _wfopen(out, L"wb");
    if (!f) return 2;
    std::string txt = r.dump(2); fwrite(txt.data(), 1, txt.size(), f); fclose(f);
    return 0;
}

#ifdef _WIN32
static int n2n_test(const wchar_t *dir, const wchar_t *out) {
    // --n2n-test <game dir> <out.json>: connect and disconnect N2N through the helper without the UAC prompt
    // (the helper runs unelevated, so use it with a stand-in edge.exe), no window
    init_dir(dir);
    g_n2n_verb = L"open";
    json st = { {"n2n", { {"host", "127.0.0.1:7654"}, {"community", "test room"}, {"playerName", "tester"}, {"iface", "N2N"},
                          {"dhcp", false}, {"relay", true}, {"multicast", true}, {"virtualIp", "10.0.0.9"} }} };
    json r;
    r["start"] = n2n_start(st);
    for (int i = 0; i < 100 && g_n2n_running && !g_n2n_connected; i++) Sleep(100);
    r["connected"] = (bool)g_n2n_connected;
    { std::lock_guard<std::mutex> l(g_mx); r["ip"] = g_n2n_ip; }
    r["edgeRunning"] = !find_procs(L"edge.exe", true).empty();
    n2n_stop();
    for (int i = 0; i < 100 && g_n2n_running; i++) Sleep(100);
    r["runningAfterStop"] = (bool)g_n2n_running;
    r["edgeAfterStop"] = !find_procs(L"edge.exe", true).empty();
    { std::lock_guard<std::mutex> l(g_mx); r["log"] = g_logbuf; }
    FILE *f = _wfopen(out, L"wb");
    if (!f) return 2;
    std::string t = r.dump(2); fwrite(t.data(), 1, t.size(), f); fclose(f);
    return 0;
}

// --split-selftest <game dir> <out.json>: the splitscreen steps that need no admin rights and start nothing (player
// settings check, free address search, players' folders, window tiles), on a copy of a game folder, no window
static int split_selftest(const wchar_t *dir, const wchar_t *out) {
    init_dir(dir);
    json r, st = get_state();
    r["split"] = st["split"];
    int count = std::max(2, std::min(4, ji(st["split"], "players", 2)));
    std::vector<SplitPlayer> pl;
    r["playersError"] = split_players(st, count, pl);
    for (auto &x : pl) r["serials"].push_back(x.serial);
    std::vector<std::string> ips;
    for (int i = 0; i < count; i++) ips.push_back("192.0.2." + std::to_string(10 + i));
    if (r["playersError"].get<std::string>().empty()) { write_game_files(st); split_write_players(st, pl, ips, 3); }
    std::string iface = js(st["split"], "iface");
    if (!iface.empty()) {
        AdapterInfo ad = adapter_info(iface);
        r["adapter"] = { {"found", ad.found}, {"ip", ip_str(ad.ip)}, {"prefix", ad.prefix}, {"up", ad.up} };
        if (ad.found && ad.ip && ad.up) r["freeIps"] = pick_free_ips(ad, count, {});
    }
    RECT mon = monitor_rect(0);
    json tiles = json::array();
    for (int c = 1; c <= 4; c++) for (int n = 1; n <= c; n++) { RECT t = split_tile(mon, n, c); tiles.push_back({ c, n, t.left, t.top, t.right - t.left, t.bottom - t.top }); }
    r["tiles"] = tiles;
    json pr = json::array();   // the players' windows with their monitors from the settings
    for (const RECT &t : split_rects(pl)) pr.push_back({ t.left, t.top, t.right - t.left, t.bottom - t.top });
    r["playerRects"] = pr;
    r["pads"] = split_pads();
    FILE *f = _wfopen(out, L"wb");
    if (!f) return 2;
    std::string t = r.dump(2); fwrite(t.data(), 1, t.size(), f); fclose(f);
    return 0;
}

#endif

static HANDLE g_mtx;   // single instance (Windows: a named mutex)
#ifndef _WIN32
static int g_lock_fd = -1;   // Linux: a lock file in the user's runtime folder
static bool take_single_instance() {
    const char *rt = getenv("XDG_RUNTIME_DIR");
    std::string p = std::string(rt && *rt ? rt : "/tmp") + "/EXVSLauncher-" + std::to_string(getuid()) + ".lock";
    g_lock_fd = open(p.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    return g_lock_fd < 0 || lockf(g_lock_fd, F_TLOCK, 0) == 0;
}
#endif
static void release_single_instance() {
#ifdef _WIN32
    if (g_mtx) { ReleaseMutex(g_mtx); CloseHandle(g_mtx); g_mtx = NULL; }
#else
    if (g_lock_fd >= 0) { close(g_lock_fd); g_lock_fd = -1; }
#endif
}

// ---------------------------------------------------------------------------------------------
// Splash screen. webview shows its window (640x480, white) right away and then waits for WebView2 to start, so the
// launcher keeps that window hidden (the "webview" window class is subclassed as it is created and its first show is
// dropped) and shows this splash instead. The page calls uiReady() once it has rendered; then the main window is
// shown under the splash and the splash goes away.
// ---------------------------------------------------------------------------------------------
#ifdef _WIN32
static HWND g_splash;
static bool g_hold_main = false;
static WNDPROC g_wv_proc;
static HHOOK g_cbt;
static HICON g_splash_icon;
static std::wstring g_splash_text = L"Loading…";
static int g_splash_tick = 0;
static UINT_PTR g_ready_timer;

static LRESULT CALLBACK hold_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (g_hold_main) {
        if (m == WM_WINDOWPOSCHANGING) ((WINDOWPOS *)lp)->flags &= ~SWP_SHOWWINDOW;
        if (m == WM_SHOWWINDOW && wp) return 0;
    }
    return CallWindowProcW(g_wv_proc, h, m, wp, lp);
}
static bool g_splash_test = false;   // --splash-test: the webview window is created off-screen with no taskbar button
static LRESULT CALLBACK cbt_proc(int code, WPARAM wp, LPARAM lp) {
    if (code == HCBT_CREATEWND && !g_wv_proc) {
        wchar_t cls[32] = L"";
        GetClassNameW((HWND)wp, cls, 32);
        if (wcscmp(cls, L"webview") == 0) {
            g_wv_proc = (WNDPROC)SetWindowLongPtrW((HWND)wp, GWLP_WNDPROC, (LONG_PTR)hold_proc);
            if (g_splash_test) { auto *cs = ((CBT_CREATEWNDW *)lp)->lpcs; cs->x = cs->y = -32000; cs->dwExStyle |= WS_EX_TOOLWINDOW; }
        }
    }
    return CallNextHookEx(g_cbt, code, wp, lp);
}

static void splash_paint(HWND h, HDC dc) {
    RECT rc; GetClientRect(h, &rc);
    int W = rc.right, H = rc.bottom;
    float s = GetDpiForWindow(h) / 96.0f;
    auto S = [s](float v) { return (int)(v * s + 0.5f); };
    HDC m = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, W, H);
    HGDIOBJ ob = SelectObject(m, bmp);
    // background: navy, a bit lighter at the top (launcher colours)
    for (int y = 0; y < H; y += 2) {
        float t = (float)y / H;
        HBRUSH b = CreateSolidBrush(RGB((int)(16 - 9 * t), (int)(30 - 20 * t), (int)(62 - 45 * t)));
        RECT r = { 0, y, W, y + 2 }; FillRect(m, &r, b); DeleteObject(b);
    }
    {   // thin blue rim
        HPEN p = CreatePen(PS_SOLID, 1, RGB(38, 74, 140));
        HGDIOBJ op = SelectObject(m, p), obr = SelectObject(m, GetStockObject(NULL_BRUSH));
        Rectangle(m, 0, 0, W, H);
        SelectObject(m, op); SelectObject(m, obr); DeleteObject(p);
    }
    int icon = S(84);
    if (g_splash_icon) DrawIconEx(m, (W - icon) / 2, S(40), g_splash_icon, icon, icon, 0, NULL, DI_NORMAL);
    SetBkMode(m, TRANSPARENT);
    auto text = [&](const wchar_t *str, int size, int weight, COLORREF col, int top, int spacing) {
        HFONT f = CreateFontW(-S((float)size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Bahnschrift");
        HGDIOBJ of = SelectObject(m, f);
        int extra = S((float)spacing);
        SetTextColor(m, col); SetTextCharacterExtra(m, extra);
        SIZE sz = {}; int n = (int)wcslen(str);
        GetTextExtentPoint32W(m, str, n, &sz);
        TextOutW(m, (W - (sz.cx - extra)) / 2, top, str, n);   // centred without the spacing after the last letter
        SelectObject(m, of); DeleteObject(f);
    };
    text(L"EXVS LAUNCHER", 22, FW_BOLD, RGB(236, 242, 255), S(140), 3);
    text(g_splash_text.c_str(), 13, FW_NORMAL, RGB(140, 160, 200), S(176), 0);
    {   // indeterminate progress bar: a blue segment sliding across a dark track
        int bw = S(220), bh = S(4), bx = (W - bw) / 2, by = S(212);
        HBRUSH track = CreateSolidBrush(RGB(22, 34, 62));
        RECT tr = { bx, by, bx + bw, by + bh }; FillRect(m, &tr, track); DeleteObject(track);
        int seg = bw / 3, period = 90;   // ticks of 16 ms
        float p = (float)(g_splash_tick % period) / period;
        int x0 = bx - seg + (int)((bw + seg) * p), x1 = x0 + seg;
        x0 = std::max(x0, bx); x1 = std::min(x1, bx + bw);
        if (x1 > x0) {
            HBRUSH glow = CreateSolidBrush(RGB(47, 140, 255));
            RECT gr = { x0, by, x1, by + bh }; FillRect(m, &gr, glow); DeleteObject(glow);
        }
    }
    BitBlt(dc, 0, 0, W, H, m, 0, 0, SRCCOPY);
    SelectObject(m, ob); DeleteObject(bmp); DeleteDC(m);
}
static LRESULT CALLBACK splash_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_TIMER: g_splash_tick++; InvalidateRect(h, NULL, FALSE); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_NCHITTEST: return HTCAPTION;   // can be dragged
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); splash_paint(h, dc); EndPaint(h, &ps); return 0; }
    }
    return DefWindowProcW(h, msg, wp, lp);
}
static void splash_show() {
    std::string lang = Ini(L"EXVSLauncher.ini").get("Launcher", "Language");
    if (lang.empty()) {
        LANGID id = PRIMARYLANGID(GetUserDefaultUILanguage());
        lang = id == LANG_SPANISH ? "es" : id == LANG_CHINESE ? "zh" : id == LANG_JAPANESE ? "ja" : "en";
    }
    g_splash_text = lang == "es" ? L"Cargando…" : lang == "zh" ? L"正在加载…" : lang == "ja" ? L"読み込み中…" : L"Loading…";
    HINSTANCE hi = GetModuleHandleW(NULL);
    g_splash_icon = (HICON)LoadImageW(hi, L"APPICON", IMAGE_ICON, 256, 256, LR_DEFAULTCOLOR);
    WNDCLASSW wc = {}; wc.lpfnWndProc = splash_proc; wc.hInstance = hi; wc.lpszClassName = L"EXVSLauncherSplash";
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW); wc.hIcon = LoadIconW(hi, L"APPICON");
    RegisterClassW(&wc);
    g_splash = CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, L"EXVS Launcher", WS_POPUP, 0, 0, 10, 10, NULL, NULL, hi, NULL);
    if (!g_splash) return;
    float s = GetDpiForWindow(g_splash) / 96.0f;
    int w = (int)(420 * s), h = (int)(260 * s);
    RECT wa; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    SetWindowPos(g_splash, NULL, wa.left + (wa.right - wa.left - w) / 2, wa.top + (wa.bottom - wa.top - h) / 2, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    DWORD round = 2 /*DWMWCP_ROUND*/; DwmSetWindowAttribute(g_splash, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &round, sizeof(round));
    ShowWindow(g_splash, SW_SHOW);
    UpdateWindow(g_splash);
    SetTimer(g_splash, 1, 16, NULL);
}
static void main_window_ready() {   // show the main window (once), then drop the splash a moment later
    if (!g_hold_main) return;
    g_hold_main = false;
    if (g_ready_timer) { KillTimer(NULL, g_ready_timer); g_ready_timer = 0; }
    if (g_splash) {
        SetWindowPos(g_hwnd, g_splash, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        SetTimer(NULL, 0, 180, [](HWND, UINT, UINT_PTR id, DWORD) {
            KillTimer(NULL, id);
            if (g_splash) { DestroyWindow(g_splash); g_splash = NULL; }
            SetForegroundWindow(g_hwnd); SetFocus(g_hwnd);
        });
    } else ShowWindow(g_hwnd, SW_SHOW);
    if (g_cbt) { UnhookWindowsHookEx(g_cbt); g_cbt = NULL; }
}

// --splash-test <dir> <out.bmp> <out.json>: draws the splash into a bitmap (never shown) and checks that the webview
// window stays hidden until main_window_ready() (that window is off-screen, without a taskbar button).
static int splash_test(const wchar_t *bmp_out, const wchar_t *json_out) {
    g_splash_test = true;
    HINSTANCE hi = GetModuleHandleW(NULL);
    g_splash_icon = (HICON)LoadImageW(hi, L"APPICON", IMAGE_ICON, 256, 256, LR_DEFAULTCOLOR);
    WNDCLASSW wc = {}; wc.lpfnWndProc = splash_proc; wc.hInstance = hi; wc.lpszClassName = L"EXVSLauncherSplashTest";
    RegisterClassW(&wc);
    HWND h = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"", WS_POPUP, -32000, -32000, 420, 260, NULL, NULL, hi, NULL);
    g_splash_tick = 40;
    HDC sdc = GetDC(NULL), m = CreateCompatibleDC(sdc);
    BITMAPINFO bi = {}; bi.bmiHeader = { sizeof(BITMAPINFOHEADER), 420, -260, 1, 32, BI_RGB };
    void *bits = NULL; HBITMAP bmp = CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    HGDIOBJ ob = SelectObject(m, bmp);
    splash_paint(h, m);
    GdiFlush();
    if (FILE *f = _wfopen(bmp_out, L"wb")) {
        BITMAPFILEHEADER fh = { 0x4D42, (DWORD)(sizeof(fh) + sizeof(BITMAPINFOHEADER) + 420 * 260 * 4), 0, 0, (DWORD)(sizeof(fh) + sizeof(BITMAPINFOHEADER)) };
        fwrite(&fh, sizeof(fh), 1, f); fwrite(&bi.bmiHeader, sizeof(BITMAPINFOHEADER), 1, f); fwrite(bits, 420 * 260 * 4, 1, f); fclose(f);
    }
    SelectObject(m, ob); DeleteObject(bmp); DeleteDC(m); ReleaseDC(NULL, sdc); DestroyWindow(h);

    json r;
    g_hold_main = true;
    g_cbt = SetWindowsHookExW(WH_CBT, cbt_proc, NULL, GetCurrentThreadId());
    webview::webview w(false, nullptr);
    UnhookWindowsHookEx(g_cbt); g_cbt = NULL;
    g_hwnd = (HWND)w.window().value();
    r["subclassed"] = g_wv_proc != NULL;
    r["visibleBeforeReady"] = (bool)IsWindowVisible(g_hwnd);
    w.bind("uiReady", [&](const std::string &) {
        r["readyCalled"] = true;
        main_window_ready();
        r["visibleAfterReady"] = (bool)IsWindowVisible(g_hwnd);
        w.dispatch([&w] { w.terminate(); });
        return std::string("{}");
    });
    SetTimer(NULL, 0, 20000, [](HWND, UINT, UINT_PTR, DWORD) { ExitProcess(3); });
    w.set_html("<html><body><script>setTimeout(() => uiReady(), 30)</script></body></html>");
    w.run();
    std::string t = r.dump(2);
    if (FILE *f = _wfopen(json_out, L"wb")) { fwrite(t.data(), 1, t.size(), f); fclose(f); }
    return 0;
}

#else
static void main_window_ready() {}   // Linux: GTK shows the window when the page is ready enough
#endif

#ifdef _WIN32
int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
    int argc; wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
#else
static int launcher_main(int argc, wchar_t **argv);
int main(int argc, char **argv) {
    static std::vector<std::wstring> wa;
    static std::vector<wchar_t *> wp;
    for (int i = 0; i < argc; i++) wa.push_back(plat_wide(argv[i]));
    for (auto &w : wa) wp.push_back(&w[0]);
    wp.push_back(NULL);
    signal(SIGPIPE, SIG_IGN);
    return launcher_main(argc, wp.data());
}
static int launcher_main(int argc, wchar_t **argv) {
#endif
    if (argc >= 4 && wcscmp(argv[1], L"--selftest") == 0) return selftest(argv[2], argv[3]);
#ifdef _WIN32
    if (argc >= 5 && wcscmp(argv[1], L"--n2n-helper") == 0) return n2n_helper(argv[2], argv[3], wcstoul(argv[4], NULL, 10));
    if (argc >= 4 && wcscmp(argv[1], L"--n2n-test") == 0) return n2n_test(argv[2], argv[3]);
    if (argc >= 5 && wcscmp(argv[1], L"--split-helper") == 0) return split_helper(argv[2], argv[3], wcstoul(argv[4], NULL, 10));
    if (argc >= 4 && wcscmp(argv[1], L"--split-selftest") == 0) return split_selftest(argv[2], argv[3]);
#else
    if (argc >= 3 && wcscmp(argv[1], L"--linux-test") == 0) return linux_selftest(argc >= 4 ? argv[2] : NULL, argv[argc - 1]);
#endif
    if (argc >= 4 && wcscmp(argv[1], L"--training-test") == 0) return training_selftest(argv[2], argv[3]);
    if (argc >= 4 && wcscmp(argv[1], L"--replay-test") == 0) return replay_selftest(argv[2], argv[3]);
    if (argc >= 4 && wcscmp(argv[1], L"--volume-test") == 0) {   // --volume-test <game dir> <out.json>: EXVSOverlay.ini volume / mute
        init_dir(argv[2]);
        json r; r["before"] = volume_get_state(); r["set"] = volume_set(37, true); r["after"] = volume_get_state();
        r["clamp"] = volume_set(250, false); r["afterClamp"] = volume_get_state();
        FILE *f = _wfopen(argv[3], L"wb"); if (!f) return 1;
        std::string t = r.dump(2); fwrite(t.data(), 1, t.size(), f); fclose(f);
        return 0;
    }
    if (argc >= 4 && wcscmp(argv[1], L"--classmatch-test") == 0) return cmg_selftest(argv[2], argv[3]);
    if (argc >= 4 && wcscmp(argv[1], L"--netextras-test") == 0) return netextras_selftest(argv[2], argv[3], argc >= 5 ? argv[4] : L"");
    if (argc >= 4 && wcscmp(argv[1], L"--card-test") == 0) return card_selftest(argv[2], argv[3]);
    if (argc >= 4 && wcscmp(argv[1], L"--profiles-test") == 0) return profiles_selftest(argv[2], argv[3]);
    if (argc >= 4 && wcscmp(argv[1], L"--lite-test") == 0) return lite_selftest(argv[2], argv[3]);
    if (argc >= 3 && wcscmp(argv[1], L"--spect-battle-test") == 0) {   // <live file>...: prints battle / no battle (last 16 KB)
        for (int i = 2; i < argc; i++) {
            std::string d; if (FILE *f = _wfopen(argv[i], L"rb")) { char buf[4096]; size_t n; while ((n = fread(buf, 1, sizeof buf, f)) > 0) d.append(buf, n); fclose(f); }
            printf("%s %s\n", narrow(argv[i]).c_str(), d.empty() ? "unreadable" : spect_tail_has_frames(d.size() > 16384 ? d.substr(d.size() - 16384) : d) ? "battle" : "no battle");
        }
        return 0;
    }
    if (argc >= 4 && wcscmp(argv[1], L"--spect-list-test") == 0) {   // <game dir> <out.json>: the Live list as the page gets it
        init_dir(argv[2]);
        json r;
        try { r = spect_list(); } catch (const std::exception &e) { r = { {"exception", e.what()} }; }
        if (FILE *f = _wfopen(argv[3], L"wb")) { std::string d = r.dump(1); fwrite(d.data(), 1, d.size(), f); fclose(f); }
        return 0;
    }
    if (argc >= 4 && wcscmp(argv[1], L"--spect-result-test") == 0) {   // <history.json> <out.json>: every match as an ended live
        std::string hb; if (FILE *f = _wfopen(argv[2], L"rb")) { char buf[4096]; size_t n; while ((n = fread(buf, 1, sizeof buf, f)) > 0) hb.append(buf, n); fclose(f); }
        json h = json::parse(hb, nullptr, false), out = json::array();
        json hist = h.is_object() && h.contains("matches") ? h["matches"] : json::array();
        for (auto &m : hist) {
            json a = json::array(), b = json::array();
            for (auto &p : m["winners"]) a.push_back(p["name"]);
            for (auto &p : m["losers"]) b.push_back(p["name"]);
            json x = { {"id", "t"}, {"since", m["playedAt"]}, {"ended", true}, {"players", json::array({a, b})} };
            try { spect_add_result("", hist, x); } catch (const std::exception &e) { x["error"] = e.what(); }
            out.push_back(x);
        }
        if (FILE *f = _wfopen(argv[3], L"wb")) { std::string d = out.dump(1); fwrite(d.data(), 1, d.size(), f); fclose(f); }
        return 0;
    }
    if (argc >= 4 && wcscmp(argv[1], L"--lmreplay-test") == 0) return lmreplay_selftest(argv[2], argv[3]);
    if (argc >= 4 && wcscmp(argv[1], L"--lmreplay-clean") == 0) return lmreplay_clean_selftest(argv[2], argv[3]);
    if (argc >= 4 && wcscmp(argv[1], L"--lmreplay-clean-dir") == 0) {
        // --lmreplay-clean-dir <game dir> <out.json>: the "Clean bad replays" button on that folder, no window
        init_dir(argv[2]);
        std::string r = lmreplay_clean_local(false).dump(2);
        if (FILE *f = _wfopen(argv[3], L"wb")) { fwrite(r.data(), 1, r.size(), f); fclose(f); }
        return 0;
    }
    if (argc >= 4 && wcscmp(argv[1], L"--steam-test") == 0) return steam_selftest(argv[2], argv[3]);
#ifdef _WIN32
    if (argc >= 4 && wcscmp(argv[1], L"--split-helper-test") == 0) {
        // --split-helper-test <game dir> <out.json>: the network helper without the UAC prompt (unelevated, so Windows
        // refuses the change): checks the pipe, the PowerShell scripts and the error path. Changes nothing.
        init_dir(argv[2]);
        g_split_verb = L"open";
        json r;
        std::string reply, err;
        HANDLE h = split_helper_start({ {"op", "session"}, {"iface", "EXVS test adapter that does not exist"}, {"ips", {"192.0.2.250"}}, {"prefix", 24} }, reply, err);
        if (h) CloseHandle(h);
        r["session"] = { {"reply", reply}, {"error", err} };
        reply.clear(); err.clear();
        h = split_helper_start({ {"op", "cleanup"}, {"iface", "EXVS test adapter that does not exist"}, {"ips", {"192.0.2.250"}} }, reply, err);
        if (h) CloseHandle(h);
        r["cleanup"] = { {"reply", reply}, {"error", err} };
        r["scripts"] = { net_add_script("Wi-Fi", { "192.0.2.250", "192.0.2.249" }, 24), net_remove_script("Wi-Fi", { "192.0.2.250" }, true) };
        FILE *f = _wfopen(argv[3], L"wb"); if (!f) return 2;
        std::string t = r.dump(2); fwrite(t.data(), 1, t.size(), f); fclose(f);
        return 0;
    }
    if (argc >= 5 && wcscmp(argv[1], L"--splash-test") == 0) { init_dir(argv[2]); CoInitializeEx(NULL, COINIT_APARTMENTTHREADED); return splash_test(argv[3], argv[4]); }
#endif
    if (argc >= 3 && wcscmp(argv[1], L"--update-test") == 0) {   // --update-test <out.json> [install]: check (+ download and swap), no window
        init_dir(NULL);
        json r = { {"check", check_update()} };
        if (argc >= 4 && r["check"].value("available", false)) r["install"] = install_update();
        FILE *f = _wfopen(argv[2], L"wb"); if (!f) return 2;
        std::string t = r.dump(2); fwrite(t.data(), 1, t.size(), f); fclose(f);
        return 0;
    }
    // --uitest <game dir> <out.json>: load the real UI in a hidden window, exercise it, write a report
    bool uitest = argc >= 4 && wcscmp(argv[1], L"--uitest") == 0;
    std::wstring uitest_out = uitest ? argv[3] : L"";
    init_dir(uitest || (argc >= 3 && wcscmp(argv[1], L"--game-dir") == 0) ? argv[2] : NULL);

#ifdef _WIN32
    g_mtx = uitest ? NULL : CreateMutexW(NULL, TRUE, L"EXVSLauncher.SingleInstance");
    if (!uitest && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND other = FindWindowW(NULL, L"EXVS Launcher");
        if (other) { ShowWindow(other, SW_RESTORE); SetForegroundWindow(other); }
        return 0;
    }
#else
    if (!uitest && !take_single_instance()) { fprintf(stderr, "EXVS Launcher is already running\n"); return 0; }
#endif
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    log_line("---- EXVS Launcher %s started in %s", VERSION, narrow(g_dir).c_str());
    if (!uitest) { cleanup_update_files(); lite_sync(); }

    try {
#ifdef _WIN32
        HWND test_parent = NULL;
        if (uitest) {   // a window that is never shown; webview doesn't show windows it doesn't own
            WNDCLASSW wc = {}; wc.lpfnWndProc = DefWindowProcW; wc.hInstance = GetModuleHandleW(NULL); wc.lpszClassName = L"EXVSLauncherTest";
            RegisterClassW(&wc);
            test_parent = CreateWindowW(wc.lpszClassName, L"EXVS Launcher test", WS_OVERLAPPEDWINDOW, 0, 0, 1100, 680, NULL, NULL, wc.hInstance, NULL);
        }
        if (!uitest) {
            splash_show();
            g_hold_main = true;
            g_cbt = SetWindowsHookExW(WH_CBT, cbt_proc, NULL, GetCurrentThreadId());
        }
        webview::webview w(false, uitest ? (void *)&test_parent : nullptr);
        if (g_cbt) { UnhookWindowsHookEx(g_cbt); g_cbt = NULL; }
        if (!uitest) g_ready_timer = SetTimer(NULL, 0, 15000, [](HWND, UINT, UINT_PTR, DWORD) { main_window_ready(); });   // the page never said it's ready
#else
        if (!getenv("WEBKIT_DISABLE_DMABUF_RENDERER")) setenv("WEBKIT_DISABLE_DMABUF_RENDERER", "1", 0);   // blank page on some GPU drivers otherwise
        webview::webview w(false, nullptr);
#endif
        w.bind("uiReady", [](const std::string &) { main_window_ready(); return std::string("{}"); });
        w.set_title("EXVS Launcher");
        w.set_size(1100, 680, WEBVIEW_HINT_NONE);
        if (!uitest) w.set_size(960, 600, WEBVIEW_HINT_MIN);
        g_hwnd = (HWND)w.window().value();
        if (uitest) {
            w.bind("__report", [&](const std::string &req) {
                json a = json::parse(req, nullptr, false);
                FILE *f = _wfopen(uitest_out.c_str(), L"wb");
                if (f) { std::string t = (a.is_array() && !a.empty() ? a[0] : a).dump(2); fwrite(t.data(), 1, t.size(), f); fclose(f); }
                w.dispatch([&w] { w.terminate(); });
                return std::string("{}");
            });
            w.init("window.__errors = []; window.addEventListener('error', e => __errors.push(String(e.message)));"
                   "window.addEventListener('unhandledrejection', e => __errors.push('promise: ' + String(e.reason)));"
                   "setTimeout(async () => { const r = { errors: __errors }; try {"
                   "  r.card = document.querySelector('#q-card').textContent; r.server = document.querySelector('#q-server').textContent;"
                   "  r.display = document.querySelector('#q-display').textContent; r.res = document.querySelector('#q-res').textContent;"
                   "  r.cats = {}; for (const k of CAT_KEYS) { openCat(k); r.cats[k] = CATS[k].custom ? document.querySelectorAll('#ctrl-body .cap').length + ' keys' : rows.map(x => x.el.querySelector('.lbl').textContent + '=' + (x.el.querySelector('.val')?.childNodes[0]?.textContent || x.el.querySelector('.onoff .on')?.textContent || x.el.querySelector('input,select')?.value || '')).join(' | '); }"
                   "  r.mm = { open: !document.querySelector('#mm-open').disabled, status: document.querySelector('#mm-status').textContent };"
                   "  showPage('online'); document.querySelector('#online-tabs [data-ot=cmg]').click(); await new Promise(f => setTimeout(f, 600));"
                   "  r.cmg = document.querySelector('[data-ot=cmg].otab').textContent.replace(/\\s+/g, ' ');"
                   "  r.status = await getStatus(0); r.controllers = await listControllers();"
                   "  r.save = await saveState(Object.assign({}, S, {background: null, interfaces: null}));"
                   "  r.playButton = document.querySelector('#play-btn').textContent.trim(); r.hasHost = HAS_HOST;"
                   "} catch (e) { r.errors.push('test: ' + e); } __report(r); }, 4000);");
#ifdef _WIN32
            SetTimer(NULL, 0, 30000, [](HWND, UINT, UINT_PTR, DWORD) { ExitProcess(3); });   // safety net
#else
            std::thread([] { Sleep(30000); _exit(3); }).detach();   // safety net
#endif
        }
#ifdef _WIN32
        BOOL dark = TRUE; DwmSetWindowAttribute(g_hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
        COLORREF cap = RGB(8, 10, 17); DwmSetWindowAttribute(g_hwnd, 35 /*DWMWA_CAPTION_COLOR*/, &cap, sizeof(cap));
        HICON icon = LoadIconW(GetModuleHandleW(NULL), L"APPICON");
        if (icon) { SendMessageW(g_hwnd, WM_SETICON, ICON_BIG, (LPARAM)icon); SendMessageW(g_hwnd, WM_SETICON, ICON_SMALL, (LPARAM)icon); }
        RECT wa; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
        RECT r; GetWindowRect(g_hwnd, &r);
        SetWindowPos(g_hwnd, NULL, wa.left + ((wa.right - wa.left) - (r.right - r.left)) / 2, wa.top + ((wa.bottom - wa.top) - (r.bottom - r.top)) / 2, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
#else
        linux_window_setup(GTK_WINDOW(g_hwnd));
#endif

        auto arg0 = [](const std::string &req) { json a = json::parse(req, nullptr, false); return a.is_array() && !a.empty() ? a[0] : json(); };
        auto async = [&w](const char *name, std::function<json(json)> fn) {
            w.bind(name, [&w, fn](const std::string &id, const std::string &req, void *) {
                json args = json::parse(req, nullptr, false);
                std::thread([&w, fn, id, args] {
                    json r;
                    try { r = fn(args); } catch (const std::exception &e) { r = { {"ok", false}, {"error", e.what()} }; }
                    w.resolve(id, 0, r.dump());
                }).detach();
            }, nullptr);
        };

        static json last_state;
        w.bind("getState", [&](const std::string &) { last_state = get_state(); return last_state.dump(); });
        w.bind("saveState", [&](const std::string &req) {
            json s = arg0(req);
            try { save_state(s); last_state = s; card_check_now(); return json({ {"ok", true} }).dump(); }
            catch (const std::exception &e) { return json({ {"ok", false}, {"error", e.what()} }).dump(); }
        });
        w.bind("getStatus", [&](const std::string &req) {
            json a = arg0(req); size_t from = a.is_number() ? a.get<size_t>() : 0;
            std::lock_guard<std::mutex> l(g_mx);
            json log = json::array();
            for (size_t i = from; i < g_logbuf.size(); i++) log.push_back(g_logbuf[i]);
            json st = { {"client", !find_procs(CLIENT_EXE, true).empty()}, {"lm", lm_running()},
                        {"server", server_running()}, {"busy", g_busy}, {"update", update_progress()}, {"log", log}, {"logTotal", g_logbuf.size()},
                        {"n2n", { {"running", (bool)g_n2n_running}, {"connected", (bool)g_n2n_connected}, {"ip", g_n2n_ip} }} };
            st["split"] = split_status();
            st["training"] = training_status();
            st["card"] = card_status();
            st["upnp"] = upnp_status();
            return st.dump();
        });
        async("play", [&](json a) {
            std::string mode = a.is_array() && !a.empty() && a[0].is_string() ? a[0].get<std::string>() : "client";
            json r = do_play(mode, last_state);
            if (r.contains("newSerial")) last_state["cfg"]["serial"] = r["newSerial"];
            if (r.value("ok", false) && last_state["app"].value("closeOnPlay", false))
                std::thread([&w] { Sleep(3000); w.dispatch([&w] { w.terminate(); }); }).detach();
            return r;
        });
        async("stopGame", [](json a) {
            std::string mode = a.is_array() && !a.empty() && a[0].is_string() ? a[0].get<std::string>() : "";
            stop_game(mode == "both" ? "" : mode);
            return json({ {"ok", true} });
        });
        async("splitStart", [&](json) { return do_split(last_state); });
        async("splitStop", [](json) { split_stop(); return json({ {"ok", true} }); });
        async("splitCleanup", [](json) { return split_cleanup(); });
        async("splitPads", [](json) { return split_pads(); });
        async("n2nStart", [&](json) { return n2n_start(last_state); });
        async("n2nStop", [](json) { n2n_stop(); return json({ {"ok", true} }); });
        async("serverStart", [](json) {
            std::string err = start_server();
            return err.empty() ? json({ {"ok", true} }) : json({ {"ok", false}, {"error", err} });
        });
        async("serverStop", [](json) { kill_at(server_exe()); return json({ {"ok", true} }); });
        w.bind("pickExe", [](const std::string &) { return pick_exe().dump(); });
        async("listControllers", [](json) {
            json out = json::array();
            for (auto &d : list_devices()) {
                std::string low = d.name; for (auto &c : low) c = (char)tolower((unsigned char)c);
                out.push_back({ {"name", d.name}, {"xinput", low.find("xbox") != std::string::npos || low.find("xinput") != std::string::npos} });
            }
            return out;
        });
        async("captureButton", [](json a) {
            std::string name = a.is_array() && !a.empty() && a[0].is_string() ? a[0].get<std::string>() : "";
            int timeout = a.is_array() && a.size() > 1 && a[1].is_number() ? a[1].get<int>() : 6000;
            return capture_button(name, timeout);
        });
        w.bind("cancelCapture", [](const std::string &) { g_capture_cancel = true; return std::string("{}"); });
        async("padState", [](json a) { return pad_state(a.is_array() && !a.empty() && a[0].is_string() ? a[0].get<std::string>() : ""); });
        async("padRelease", [](json) { std::lock_guard<std::mutex> lk(g_pad_mtx); pad_close(); g_pad_retry = 0; return json({ {"ok", true} }); });
        async("checkUpdate", [uitest](json) { return uitest ? json({ {"ok", true}, {"available", false}, {"disabled", true} }) : check_update(); });
        async("installUpdate", [&w](json) {
            if (game_running()) return json({ {"ok", false}, {"error", "Close the game before updating the launcher"} });
            json r = install_update();
            if (!r.value("ok", false)) return r;
            release_single_instance();
            if (!start_new_launcher()) { r = { {"ok", false}, {"error", "Updated. Start EXVS Launcher again to use the new version."} }; return r; }
            std::thread([&w] { Sleep(700); w.dispatch([&w] { w.terminate(); }); }).detach();
            return r;
        });
        async("trainingApply", [&](json a) {
            json r = training_apply(a.is_array() && !a.empty() ? a[0] : json());
            if (r.value("ok", false)) last_state["training"] = training_get_state();
            return r;
        });
        w.bind("trainingAccept", [](const std::string &) {
            Ini(L"EXVSLauncher.ini").set("Training", "LicenseAccepted", TRAINING_LICENSE_ID);
            return std::string("{\"ok\":true}");
        });
        w.bind("trainingNpcs", [](const std::string &) {   // the game's CPU units for the unit list (ui/training_npcs.json)
            HRSRC r = FindResourceW(NULL, L"TRAINING_NPCS", MAKEINTRESOURCEW(10));
            std::string text = r ? std::string((const char *)LockResource(LoadResource(NULL, r)), SizeofResource(NULL, r)) : "";
            if (text.size() >= 3 && (unsigned char)text[0] == 0xEF) text = text.substr(3);
            return text.empty() ? std::string("[]") : text;
        });
        w.bind("trainingLicense", [](const std::string &) {   // the license text (Chinese, as published)
            HRSRC r = FindResourceW(NULL, L"TRAINING_LICENSE", MAKEINTRESOURCEW(10));
            std::string text = r ? std::string((const char *)LockResource(LoadResource(NULL, r)), SizeofResource(NULL, r)) : "";
            if (text.size() >= 3 && (unsigned char)text[0] == 0xEF) text = text.substr(3);
            return json({ {"text", text} }).dump();
        });
        async("replaySet", [&](json a) {
            json r = replay_set(a.is_array() && !a.empty() && a[0].is_boolean() && a[0].get<bool>());
            if (r.value("ok", false)) last_state["replay"] = replay_get_state();
            return r;
        });
        async("volumeSet", [&](json a) {   // [0..100, mute]
            int pct = a.is_array() && !a.empty() && a[0].is_number() ? a[0].get<int>() : 100;
            bool mute = a.is_array() && a.size() > 1 && a[1].is_boolean() && a[1].get<bool>();
            json r = volume_set(pct, mute);
            if (r.value("ok", false)) last_state["volume"] = volume_get_state();
            return r;
        });
        async("cmgState", [](json) { return cmg_get_state(); });
        async("cmgSet", [](json a) {   // [on, {adapters, mode and Live Monitor program in use}]
            bool on = a.is_array() && !a.empty() && a[0].is_boolean() && a[0].get<bool>();
            return cmg_set(on, a.is_array() && a.size() > 1 ? a[1] : json());
        });
        async("upnpSet", [](json a) { return upnp_enable(a.is_array() && !a.empty() && a[0].is_boolean() && a[0].get<bool>()); });
        async("seatRestart", [&](json a) { return seat_restart(a.is_array() && !a.empty() && a[0].is_number_integer() ? a[0].get<int>() : -2, last_state); });
        async("serversProbe", [](json a) { return servers_probe(a.is_array() && !a.empty() ? a[0] : json::array()); });
        async("cmgPort", [](json a) { return cmg_set_port(a.is_array() && !a.empty() && a[0].is_number_integer() ? a[0].get<int>() : -1); });
        async("installOverlay", [](json) { return install_overlay(); });
        async("installLite", [](json) { return lite_install(); });
        async("steamAdd", [&](json) {
            set_busy("Adding to Steam…");
            json r = steam_add();
            set_busy("");
            if (r.value("ok", false)) last_state["steam"] = r["state"];
            return r;
        });
        async("steamOpen", [&w](json) {
            if (game_running()) return json({ {"ok", false}, {"error", "Close the game first: the launcher opens again from Steam"} });
            json r = steam_open();
            if (!r.value("ok", false)) return r;
            release_single_instance();   // the copy Steam starts must not find this one
            std::thread([&w] { Sleep(300); w.dispatch([&w] { w.terminate(); }); }).detach();
            return r;
        });
        async("openCardServer", [](json) { return open_card_server(); });
        async("removeOverlay", [](json) { return remove_overlay(); });
        w.bind("pickBackground", [](const std::string &) { return pick_background().dump(); });
        w.bind("resetBackground", [](const std::string &) { Ini(L"SnowLauncher.ini").set("AppSettings", "ImagePath", ""); return std::string("{}"); });
        async("openModManager", [](json) {
            std::wstring mm = path_of(L"EXVSIB_Mod_Manager.exe");
            if (!exists(mm)) return json({ {"ok", false}, {"error", "EXVSIB_Mod_Manager.exe isn't in the game folder"} });
            return json({ {"ok", start_process(mm, L"", g_dir.substr(0, g_dir.size() - 1))} });
        });
        async("syncReplaysNow", [](json) {
            set_busy("Syncing Global replays…");
            json r = lmreplay_sync(true);
            set_busy("");
            return r;
        });
        async("cleanBadReplays", [](json) {
            set_busy("Checking replays…");
            json r = lmreplay_clean_local(true);
            set_busy("");
            return r;
        });
        async("syncModsNow", [](json) {
            std::wstring mm = path_of(L"EXVSIB_Mod_Manager.exe");
            if (!exists(mm)) return json({ {"ok", false}, {"error", "EXVSIB_Mod_Manager.exe isn't in the game folder"} });
            if (game_running()) return json({ {"ok", false}, {"error", "Close the game before syncing mods"} });
            set_busy("Syncing online mods…");
            DWORD rc = run_hidden_wait(L"\"" + mm + L"\" --sync", 10 * 60 * 1000);
            set_busy("");
            log_line("manual mod sync exit code %lu", rc);
            return rc == 0 ? json({ {"ok", true} }) : json({ {"ok", false}, {"error", "Mod sync failed (code " + std::to_string(rc) + ")"} });
        });
        w.bind("openFolder",[](const std::string &) { ShellExecuteW(NULL, L"open", g_dir.c_str(), NULL, NULL, SW_SHOWNORMAL); return std::string("{}"); });

        // Live battles (spectate.h)
        async("spectList", [](json) { return spect_list(); });
        async("spectWatch", [](json a) { return spect_watch(a.is_array() && !a.empty() && a[0].is_string() ? a[0].get<std::string>() : ""); });
        async("spectStop", [](json) { return spect_stop(); });
        async("spectShare", [](json a) { return a.is_array() && !a.empty() && a[0].is_boolean() ? spect_share_set(a[0].get<bool>()) : spect_share_state(); });
        if (exists(spect_marker()) && find_procs(LM_EXE, true).empty()) spect_cleanup("left over from the last run");

        card_start();
        std::thread(upnp_thread).detach();   // router port while the client runs (netextras.h)
        w.set_html(UI_HTML);
        w.run();
    } catch (const std::exception &e) {
        log_line("fatal: %s", e.what());
#ifdef _WIN32
        if (g_cbt) { UnhookWindowsHookEx(g_cbt); g_cbt = NULL; }
        if (g_splash) { DestroyWindow(g_splash); g_splash = NULL; }
        MessageBoxW(NULL, (L"EXVS Launcher could not start:\n" + widen(e.what()) +
                           L"\n\nIt needs the Microsoft Edge WebView2 Runtime (included in Windows 11).").c_str(), L"EXVS Launcher", MB_ICONERROR);
#else
        fprintf(stderr, "EXVS Launcher could not start: %s\nIt needs GTK 3 and WebKitGTK 4.1 (libwebkit2gtk-4.1).\n", e.what());
#endif
        return 1;
    }
    for (int i = 0; i < 300 && g_focus_pending > 0; i++) Sleep(200);   // a pending "bring the game to the front"
    // keep N2N up if the game is still running (closing the launcher must not drop an online match)
    if (g_n2n_running && !game_running()) n2n_stop();
    release_single_instance();
    return 0;
}
