// Class Match G (shown as Online > Online), included from main.cpp after split.h. Replaces the ClassMatchG_ON / _OFF /
// _PUERTO .bat files.
//
// The client picks its versus mode from 29\testmode_pcb.json (svd1): group 0 battleMode 1 = In-Store (Live Monitor),
// 0 = online (the card server makes the match, the PCs then play directly). On:
//   - battleMode 0 (only that number changes in the file, the rest of its text is kept as the game wrote it)
//   - wan_testmode.json and lmnfig.ini TestModeFile, so LiteMonitor says battleMode 0 too
//   - LiteMonitor.exe from <game>\ClassMatchG\ when the installed one doesn't know TestModeFile
// The adapters, Live Monitor program and play mode in use before are kept in EXVSLauncher.ini [ClassMatchG] (the page
// applies and restores them). Backups go to <game>\ClassMatchG\backup. The game's UDP port is 48001 + networkId.
#pragma once

static const char *CMG_MODE_KEY = ".TestModeParam.gameServerPcb.settingFile.[0].group.[0].battleMode";
static const char *CMG_NET_KEY = ".TestModeParam.game.networkId";
static std::mutex g_cmg_mx;

static std::wstring cmg_pcb_file() { return g_dir + L"29\\testmode_pcb.json"; }
static std::wstring cmg_backup_dir() { return g_dir + L"ClassMatchG\\backup\\"; }

// where the number of "key": { ... "value": N ... } is in the text
static bool cmg_find(const std::string &text, const char *key, size_t &at, size_t &len, int &value) {
    size_t k = text.find("\"" + std::string(key) + "\"");
    if (k == std::string::npos) return false;
    size_t open = text.find('{', k), close = text.find('}', k);
    if (open == std::string::npos || close == std::string::npos || open > close) return false;
    size_t v = text.find("\"value\"", open);
    if (v == std::string::npos || v > close) return false;
    v = text.find(':', v);
    if (v == std::string::npos || v > close) return false;
    v = text.find_first_not_of(" \t\r\n", v + 1);
    if (v == std::string::npos || v > close) return false;
    size_t e = v;
    if (text[e] == '-') e++;
    size_t digits = e;
    while (e < close && isdigit((unsigned char)text[e])) e++;
    if (e == digits) return false;
    at = v; len = e - v; value = atoi(text.substr(v, len).c_str());
    return true;
}

// "" = ok, else an error
static std::string cmg_read(std::vector<unsigned char> &f, std::string &text) {
    json j;
    if (!exists(cmg_pcb_file())) return "29\\testmode_pcb.json not found: start the game once first";
    if (!read_svd1(cmg_pcb_file(), j, f)) return "29\\testmode_pcb.json has an unknown format";
    unsigned long long n; memcpy(&n, f.data() + 8, 8);
    std::vector<unsigned char> head(f.begin(), f.begin() + 16), body(f.begin() + 36, f.begin() + 36 + (size_t)n);
    unsigned char dg[20];
    if (!sha1_of(head, body, dg) || memcmp(dg, f.data() + 16, 20) != 0) return "29\\testmode_pcb.json is damaged (wrong checksum)";
    text.assign(body.begin(), body.end());
    return "";
}

static bool cmg_write_file(const std::wstring &dst, const std::string &data) {   // all or nothing
    std::wstring tmp = dst + L".tmp";
    FILE *o = _wfopen(tmp.c_str(), L"wb"); if (!o) return false;
    bool ok = fwrite(data.data(), 1, data.size(), o) == data.size();
    ok = fclose(o) == 0 && ok;
    if (ok && MoveFileExW(tmp.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    DeleteFileW(tmp.c_str());
    return false;
}

static void cmg_backup_folder() {
    CreateDirectoryW((g_dir + L"ClassMatchG").c_str(), NULL);
    CreateDirectoryW(cmg_backup_dir().c_str(), NULL);
}

// sets one number of testmode_pcb.json; tag names the backup (testmode_pcb.json.before_<tag>)
static std::string cmg_set_number(const char *key, int value, const wchar_t *tag) {
    std::vector<unsigned char> f; std::string text;
    std::string err = cmg_read(f, text);
    if (!err.empty()) return err;
    unsigned long long old_n; memcpy(&old_n, f.data() + 8, 8);
    size_t at, len; int cur;
    if (cmg_find(text, key, at, len, cur)) {
        if (cur == value) return "";
        text.replace(at, len, std::to_string(value));
    } else {
        if (text.find("\"" + std::string(key) + "\"") != std::string::npos) return "29\\testmode_pcb.json has an unknown format";
        // never saved by the test menu: add it, the game then reads it like any other
        size_t s = text.find("\"storage\""), b = s == std::string::npos ? s : text.find('{', s);
        if (b == std::string::npos) return "29\\testmode_pcb.json has an unknown format";
        size_t next = text.find_first_not_of(" \t\r\n", b + 1);
        bool empty = next != std::string::npos && text[next] == '}';
        text.insert(b + 1, "\n    \"" + std::string(key) + "\": {\n      \"type\": 1,\n      \"value\": " + std::to_string(value) + "\n    }" + (empty ? "" : ","));
    }
    json check = json::parse(text, nullptr, false);
    if (!check.is_object() || !check.contains("storage") || !check["storage"].contains(key) || check["storage"][key].value("value", -1) != value)
        return "29\\testmode_pcb.json has an unknown format";
    cmg_backup_folder();
    if (!CopyFileW(cmg_pcb_file().c_str(), (cmg_backup_dir() + L"testmode_pcb.json.before_" + tag).c_str(), FALSE)) return "Could not back up 29\\testmode_pcb.json";
    std::vector<unsigned char> head(f.begin(), f.begin() + 16), body(text.begin(), text.end());
    unsigned long long n = body.size(); memcpy(head.data() + 8, &n, 8);
    unsigned char dg[20];
    if (!sha1_of(head, body, dg)) return "Could not write 29\\testmode_pcb.json";
    std::string out(head.begin(), head.end());
    out.append((const char *)dg, 20);
    out.append(text);
    out.append((const char *)f.data() + 36 + (size_t)old_n, f.size() - 36 - (size_t)old_n);
    if (!cmg_write_file(cmg_pcb_file(), out)) return "Could not write 29\\testmode_pcb.json";
    return "";
}

static bool cmg_lm_supports(const std::wstring &exe) {   // LiteMonitor builds that read lmnfig.ini TestModeFile
    if (exe.empty()) return false;
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(exe.c_str(), GetFileExInfoStandard, &a)) return false;
    // the page asks for the state every few seconds: remember the answer per file (path + size + time)
    static std::mutex mx;
    static std::map<std::wstring, std::pair<unsigned long long, bool>> seen;
    const unsigned long long stamp = ((unsigned long long)a.ftLastWriteTime.dwHighDateTime << 32 | a.ftLastWriteTime.dwLowDateTime) ^ ((unsigned long long)a.nFileSizeHigh << 32 | a.nFileSizeLow) * 0x9E3779B97F4A7C15ull;
    std::wstring key = exe; for (auto &c : key) c = towlower(c);
    { std::lock_guard<std::mutex> l(mx); auto it = seen.find(key); if (it != seen.end() && it->second.first == stamp) return it->second.second; }
    std::vector<unsigned char> d;
    if (!read_file(exe, d)) return false;
    static const char mark[] = "TestModeFile";
    const bool ok = std::search(d.begin(), d.end(), mark, mark + sizeof(mark) - 1) != d.end();
    std::lock_guard<std::mutex> l(mx); seen[key] = { stamp, ok };
    return ok;
}

// Every LiteMonitor this PC knows about: the one Solo/online would run, the one in the game folder,
// the Live Monitor program picked in Settings and the ones added to its list. The first that supports
// online mode wins; "" = none does.
static std::vector<std::wstring> cmg_lm_candidates() {
    std::vector<std::wstring> v = { solo_lm_path(), path_of(L"LiteMonitor.exe"), lm_path() };
    Ini me(L"EXVSLauncher.ini");
    const std::string list = me.get("Programs", "LMList");
    for (size_t p = 0; p <= list.size();) {
        size_t q = list.find('|', p); if (q == std::string::npos) q = list.size();
        std::string x = trim(list.substr(p, q - p)); if (!x.empty()) v.push_back(abs_path(x));
        p = q + 1;
    }
    return v;
}
static std::wstring cmg_supported_lm() {
    for (auto &c : cmg_lm_candidates()) if (exists(c) && cmg_lm_supports(c)) return c;
    return L"";
}

static std::string cmg_internet_iface() {   // the adapter Windows uses to reach the internet (asks the routing table, sends nothing)
    in_addr a; inet_pton(AF_INET, "1.1.1.1", &a);
    DWORD idx = 0;
    if (GetBestInterface(a.s_addr, &idx) != NO_ERROR) return "";
    ULONG sz = 65536; std::vector<char> buf(sz);
    DWORD rc = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, NULL, (IP_ADAPTER_ADDRESSES *)buf.data(), &sz);
    if (rc == ERROR_BUFFER_OVERFLOW) { buf.resize(sz); rc = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, NULL, (IP_ADAPTER_ADDRESSES *)buf.data(), &sz); }
    if (rc != NO_ERROR) return "";
    for (auto *p = (IP_ADAPTER_ADDRESSES *)buf.data(); p; p = p->Next) if (p->IfIndex == idx) return narrow(p->FriendlyName);
    return "";
}

static bool cmg_online() {
    std::vector<unsigned char> f; std::string text; size_t at, len; int v;
    return cmg_read(f, text).empty() && cmg_find(text, CMG_MODE_KEY, at, len, v) && v == 0;
}

static json cmg_get_state() {
    std::vector<unsigned char> f; std::string text; size_t at, len; int v;
    std::string err = cmg_read(f, text);
    json r = { {"error", err}, {"on", false}, {"netId", 0}, {"iface", cmg_internet_iface()} };
    if (err.empty()) {
        if (cmg_find(text, CMG_MODE_KEY, at, len, v)) r["on"] = v == 0;
        if (cmg_find(text, CMG_NET_KEY, at, len, v)) r["netId"] = v;
    }
    const std::wstring spare = g_dir + L"ClassMatchG\\LiteMonitor.exe";
    bool any = exists(spare);
    for (auto &c : cmg_lm_candidates()) if (exists(c) && _wcsicmp(file_name(c).c_str(), LM_EXE) != 0) any = true;
    r["lm"] = !cmg_supported_lm().empty() || cmg_lm_supports(spare) ? "ok" : any ? "old" : "missing";
    r["seatUndo"] = exists(cmg_backup_dir() + L"testmode_pcb.json.before_seat");   // netextras.h: Undo of a cabinet change
    return r;
}

// Turns online mode on / off. "before" (on only) is what the page has now; it is kept to be restored by "off".
// Returns {ok, state, lmExe (on: the Live Monitor program to select, "" = none), restore (off: what was kept, or null)}.
static json cmg_set(bool on, const json &before) {
    std::lock_guard<std::mutex> l(g_cmg_mx);
    auto fail = [](const std::string &e) { log_line("class match g: %s", e.c_str()); return json({ {"ok", false}, {"error", e} }); };
    if (g_split_running || g_split_starting || g_launching || game_running() || !find_procs(L"LiteMonitor.exe", true).empty() || !find_procs(CLIENT_EXE).empty())
        return fail("Close the game and the Live Monitor first");
    Ini me(L"EXVSLauncher.ini"), lmn(L"lmnfig.ini");
    const std::wstring spare = g_dir + L"ClassMatchG\\LiteMonitor.exe", json_file = path_of(L"wan_testmode.json");
    std::wstring lm = solo_lm_path();
    if (on && !cmg_lm_supports(lm)) { std::wstring s = cmg_supported_lm(); if (!s.empty()) lm = s; }   // a newer copy elsewhere
    const bool was_on = cmg_online();
    cmg_backup_folder();
    if (on) {
        if (!cmg_lm_supports(lm) && cmg_lm_supports(spare)) {   // the build of the ClassMatchG package
            std::wstring old = cmg_backup_dir() + L"LiteMonitor.original.exe";
            if (exists(lm) && !exists(old) && !CopyFileW(lm.c_str(), old.c_str(), TRUE)) return fail("Could not back up LiteMonitor.exe");
            if (!CopyFileW(spare.c_str(), lm.c_str(), FALSE)) return fail("Could not write LiteMonitor.exe");
        }
        bool lm_ok = cmg_lm_supports(lm);
        std::string err = cmg_set_number(CMG_MODE_KEY, 0, L"on");
        if (!err.empty()) return fail(err);
        if (lm_ok || exists(lmn.path)) {
            if (exists(lmn.path)) CopyFileW(lmn.path.c_str(), (cmg_backup_dir() + L"lmnfig.ini.before_on").c_str(), FALSE);
            std::string j = "{\"storage\": {\".TestModeParam.gameServerPcb.useSettingFile\": {\"type\": 1, \"value\": 0}, \"" + std::string(CMG_MODE_KEY) + "\": {\"type\": 1, \"value\": 0}}}";
            if (!cmg_write_file(json_file, j)) { cmg_set_number(CMG_MODE_KEY, 1, L"off"); return fail("Could not write wan_testmode.json"); }
            // LiteMonitor looks for a relative path next to its exe
            bool beside = _wcsicmp(dir_name(lm).c_str(), g_dir.substr(0, g_dir.size() - 1).c_str()) == 0;
            lmn.set("config", "TestModeFile", beside ? "wan_testmode.json" : narrow(json_file));
        }
        if (!was_on && before.is_object())
            for (const char *k : { "clientIface", "lmIface", "clientIpRun", "lmIpRun", "mode", "lmExe" }) me.set("ClassMatchG", k, js(before, k));
        if (!was_on) me.set("ClassMatchG", "Saved", tf(before.is_object()));
        log_line("class match g: on (Live Monitor: %s)", lm_ok ? narrow(file_name(lm)).c_str() : "none that supports it");
        return { {"ok", true}, {"state", cmg_get_state()}, {"lmExe", lm_ok ? rel_path(lm) : ""} };
    }
    std::string err = cmg_set_number(CMG_MODE_KEY, 1, L"off");
    if (!err.empty()) return fail(err);
    if (exists(lmn.path)) {
        CopyFileW(lmn.path.c_str(), (cmg_backup_dir() + L"lmnfig.ini.before_off").c_str(), FALSE);
        lmn.del("config", "TestModeFile");
    }
    // the LiteMonitor.exe "on" replaced comes back, unless it was updated meanwhile
    std::wstring old = cmg_backup_dir() + L"LiteMonitor.original.exe";
    std::vector<unsigned char> lm_now, lm_spare;
    if (exists(old) && read_file(lm, lm_now) && read_file(spare, lm_spare) && lm_now == lm_spare && CopyFileW(old.c_str(), lm.c_str(), FALSE))
        DeleteFileW(old.c_str());
    json restore = nullptr;
    if (me.getb("ClassMatchG", "Saved", false)) {
        restore = { {"clientIface", me.get("ClassMatchG", "clientIface")}, {"lmIface", me.get("ClassMatchG", "lmIface")},
                    {"clientIpRun", me.getb("ClassMatchG", "clientIpRun", false)}, {"lmIpRun", me.getb("ClassMatchG", "lmIpRun", false)},
                    {"mode", me.get("ClassMatchG", "mode")}, {"lmExe", me.get("ClassMatchG", "lmExe")} };
        me.set("ClassMatchG", "Saved", "False");
    }
    log_line("class match g: off");
    return { {"ok", true}, {"state", cmg_get_state()}, {"restore", restore} };
}

static json cmg_set_port(int net_id) {
    std::lock_guard<std::mutex> l(g_cmg_mx);
    if (net_id < 0 || net_id > 15) return { {"ok", false}, {"error", "Unknown port"} };
    if (g_split_running || g_split_starting || g_launching || game_running() || !find_procs(CLIENT_EXE).empty()) return { {"ok", false}, {"error", "Close the game and the Live Monitor first"} };
    std::string err = cmg_set_number(CMG_NET_KEY, net_id, L"port");
    if (!err.empty()) return { {"ok", false}, {"error", err} };
    log_line("class match g: networkId %d (UDP port %d)", net_id, 48001 + net_id);
    return { {"ok", true}, {"state", cmg_get_state()} };
}

// --classmatch-test <game dir> <out.json>: on, port, off; use a copy of the game's files
static int cmg_selftest(const wchar_t *dir, const wchar_t *out) {
    init_dir(dir);
    get_state();   // loads the selected Live Monitor
    json r;
    r["before"] = cmg_get_state();
    r["on"] = cmg_set(true, { {"clientIface", "VPN A"}, {"lmIface", "VPN B"}, {"clientIpRun", true}, {"lmIpRun", false}, {"mode", "client"}, {"lmExe", ""} });
    r["onLmnfig"] = Ini(L"lmnfig.ini").get("config", "TestModeFile");
    r["onAgain"] = cmg_set(true, { {"clientIface", "must not be kept"} });
    r["port"] = cmg_set_port(5);
    r["portBad"] = cmg_set_port(16);
    r["portBack"] = cmg_set_port(r["before"].value("netId", 0));
    CopyFileW(cmg_pcb_file().c_str(), (g_dir + L"pcb_on.json").c_str(), FALSE);
    r["off"] = cmg_set(false, nullptr);
    r["offLmnfig"] = Ini(L"lmnfig.ini").get("config", "TestModeFile");
    r["offAgain"] = cmg_set(false, nullptr);
    FILE *f = _wfopen(out, L"wb"); if (!f) return 1;
    std::string s = r.dump(2); fwrite(s.data(), 1, s.size(), f); fclose(f);
    return 0;
}
