// Live battles (Online page › Live battles), included from main.cpp after lmreplay.h.
//
// Watch: a battle being played on the card server, live, on this PC's own Live Monitor with the game's
// "LIVE MONITOR" screen. The players' LiteMonitor (LiveUpload) sends each battle to the server (EXVSServer
// LiveStreams); /ui/live lists the playing rooms, "live" = the id of a room's stream. To watch one:
//   1. Spectate\lmnfig.ini: a second LiteMonitor, private to this PC (RudpPort 48090 / DiscoverPort 49090, no
//      broadcast), with SpectateUrl = <server>/ui/livestream/<id> and the Live Monitor's own adapter.
//   2. 29\testmode_lm.json livemonitorType 1: the game's Live Monitor starts as a "sub" LM. It finds that LiteMonitor
//      as its main, which plays the downloaded battle to it as the game's own main LM forwards a live to its subs.
//   3. When the Live Monitor is closed: LiteMonitor stopped, livemonitorType back to 0 (main).
// Share: EXVSOverlay.ini [Overlay] live_broadcast=1 (the game streams every battle to its Live Monitor) and
// lmnfig.ini [config] LiveUpload=<server> (LiteMonitor sends it to the server). Both need the builds that know them.
#pragma once

static const char *SPECT_TYPE_KEY = ".TestModeParam.livemonitor.livemonitorType";
static std::wstring spect_dir() { return g_dir + L"Spectate\\"; }
static std::wstring spect_lm_file() { return g_dir + L"29\\testmode_lm.json"; }
static std::wstring spect_marker() { return spect_dir() + L"watching.txt"; }   // exists while the LM runs as a sub
static std::atomic<bool> g_spect_on{false};
static std::mutex g_spect_mx;
static std::string g_spect_id;

static bool spect_exe_has(const std::wstring &exe, const char *mark) {
    std::vector<unsigned char> d;
    if (exe.empty() || !read_file(exe, d)) return false;
    return std::search(d.begin(), d.end(), mark, mark + strlen(mark)) != d.end();
}

// livemonitorType of 29\testmode_lm.json (svd1: 16 B head, SHA-1 of head + body, JSON body, tail). "" = done.
static std::string spect_set_type(int value) {
    const std::wstring file = spect_lm_file();
    json j; std::vector<unsigned char> f;
    if (!exists(file)) return "29\\testmode_lm.json not found: start the Live Monitor once first";
    if (!read_svd1(file, j, f) || f.size() < 36) return "29\\testmode_lm.json has an unknown format";
    unsigned long long old_n; memcpy(&old_n, f.data() + 8, 8);
    if (36 + old_n > f.size()) return "29\\testmode_lm.json has an unknown format";
    std::string text((const char *)f.data() + 36, (size_t)old_n);
    size_t at, len; int cur;
    if (!cmg_find(text, SPECT_TYPE_KEY, at, len, cur)) return "29\\testmode_lm.json has no Live Monitor type: start the Live Monitor once first";
    if (cur == value) return "";
    text.replace(at, len, std::to_string(value));
    json check = json::parse(text, nullptr, false);
    if (!check.is_object()) return "29\\testmode_lm.json has an unknown format";
    CreateDirectoryW(spect_dir().c_str(), NULL);
    if (value != 0) CopyFileW(file.c_str(), (spect_dir() + L"testmode_lm.json.before_spectate").c_str(), FALSE);
    std::vector<unsigned char> head(f.begin(), f.begin() + 16), body(text.begin(), text.end());
    unsigned long long n = body.size(); memcpy(head.data() + 8, &n, 8);
    unsigned char dg[20];
    if (!sha1_of(head, body, dg)) return "Could not write 29\\testmode_lm.json";
    std::string out(head.begin(), head.end());
    out.append((const char *)dg, 20);
    out.append(text);
    out.append((const char *)f.data() + 36 + (size_t)old_n, f.size() - 36 - (size_t)old_n);
    if (!cmg_write_file(file, out)) return "Could not write 29\\testmode_lm.json";
    return "";
}

static std::wstring spect_lite() { return path_of(L"LiteMonitor.exe"); }

// LiteMonitor stopped, Live Monitor back to main. Also at launcher start after a crash (marker file left).
static void spect_cleanup(const char *why) {
    std::lock_guard<std::mutex> l(g_spect_mx);
    if (!g_spect_on && !exists(spect_marker())) return;
    kill_at(spect_lite());
    std::vector<unsigned char> mk;   // Watch added InterfaceName to lmnfig.ini for the loader: take it out again
    if (read_file(spect_marker(), mk) && std::string(mk.begin(), mk.end()).find("netkey") != std::string::npos)
        ini_put_net_key(path_of(L"lmnfig.ini"), NULL, "");
    std::string err = spect_set_type(0);
    if (!err.empty()) log_line("spectate: could not put the Live Monitor back to main: %s", err.c_str());
    DeleteFileW(spect_marker().c_str());
    g_spect_on = false;
    g_spect_id.clear();
    log_line("spectate: stopped (%s)", why);
}

static std::string spect_get(const std::string &url, std::string &body) {
    LmrSession ses; std::string err;
    int code = lmr_get(ses, url, body, err, 4u << 20);
    if (code == 200) return "";
    if (code == 404) return "This card server doesn't list live battles (update it)";
    return err.empty() ? "The card server answered " + std::to_string(code) : err;
}

// {ok, playing:[...from /ui/live, rooms with a live], others:[lives not linked to a room], watching, share, canShare}
static json spect_list() {
    std::string base = lmr_server();
    if (base.empty()) return { {"ok", false}, {"error", "No card server address set (Settings › Account)"} };
    std::string body, err = spect_get(base + "/ui/live", body);
    if (!err.empty()) return { {"ok", false}, {"error", err} };
    json live = json::parse(body, nullptr, false), playing = json::array(), others = json::array();
    if (!live.is_object()) return { {"ok", false}, {"error", "The card server sent an unknown answer"} };
    std::vector<std::string> linked;
    for (auto &p : live.value("playing", json::array()))
        if (p.contains("live") && p["live"].is_string()) { linked.push_back(p["live"].get<std::string>()); playing.push_back(p); }
    std::string lb;
    if (spect_get(base + "/ui/livestream", lb).empty()) {   // lives the server could not link to a room (LAN / in-store)
        json all = json::parse(lb, nullptr, false);
        if (all.is_object())
            for (auto &x : all.value("lives", json::array()))
                if (x.value("room", 0) == 0 && std::find(linked.begin(), linked.end(), x.value("id", "")) == linked.end()) others.push_back(x);
    }
    std::lock_guard<std::mutex> l(g_spect_mx);
    return { {"ok", true}, {"now", live.value("now", 0)}, {"playing", playing}, {"others", others},
             {"watching", g_spect_on ? json(g_spect_id) : json(nullptr)} };
}

static json spect_watch(const std::string &id) {
    for (char c : id) if (!isalnum((unsigned char)c)) return { {"ok", false}, {"error", "Unknown battle"} };
    if (id.empty()) return { {"ok", false}, {"error", "Unknown battle"} };
    if (g_spect_on) return { {"ok", false}, {"error", "Already watching a battle: close the Live Monitor first"} };
    if (game_running()) return { {"ok", false}, {"error", "Close the game first: watching uses this PC's Live Monitor"} };
    if (!exists(path_of(LM_EXE))) return { {"ok", false}, {"error", "vsac29_Release_LM.exe (Live Monitor) was not found"} };
    if (!spect_exe_has(spect_lite(), "SpectateUrl")) return { {"ok", false}, {"error", "Your LiteMonitor.exe can't watch live battles: update it"} };
    std::string base = lmr_server();
    if (base.empty()) return { {"ok", false}, {"error", "No card server address set (Settings › Account)"} };
    std::lock_guard<std::mutex> l(g_spect_mx);
    // the Live Monitor's adapter (the game loader reads it from lmnfig.ini too)
    Ini lm(L"lmnfig.ini");
    std::string ip = lm.get("config", "IpAddress"), iface = lm.get("config", "InterfaceName");
    const bool add_net = ip.empty() && iface.empty();   // the Live Monitor's loader refuses to start without one
    if (add_net) {   // Online mode leaves lmnfig without one: the launcher's LM adapter, else the internet one
        Ini sl(L"SnowLauncher.ini");
        iface = trim(sl.get("Game_Config", "LM_InterfaceName"));
        if (iface.empty()) iface = cmg_internet_iface();
    }
    if (ip.empty() && iface.empty()) return { {"ok", false}, {"error", "No network adapter found for the Live Monitor: choose one in Online › VPN / LAN"} };
    CreateDirectoryW(spect_dir().c_str(), NULL);
    std::string cfg = "[config]\r\n" + (ip.empty() ? "InterfaceName=" + iface : "IpAddress=" + ip) + "\r\n"
        "RudpPort=48090\r\nDiscoverPort=49090\r\n"
        "ReplayDir=" + narrow(spect_dir()) + "\r\n"
        "SpectateUrl=" + base + "/ui/livestream/" + id + "\r\n";
    if (!cmg_write_file(spect_dir() + L"lmnfig.ini", cfg)) return { {"ok", false}, {"error", "Could not write Spectate\\lmnfig.ini"} };
    std::string err = spect_set_type(1);
    if (!err.empty()) return { {"ok", false}, {"error", err} };
    cmg_write_file(spect_marker(), id + (add_net ? "\r\nnetkey\r\n" : "\r\n"));
    if (add_net) ini_put_net_key(path_of(L"lmnfig.ini"), "InterfaceName", iface);
    if (!start_process(spect_lite(), L"--config \"" + spect_dir() + L"lmnfig.ini\"", g_dir.substr(0, g_dir.size() - 1), CREATE_NO_WINDOW)) {
        if (add_net) ini_put_net_key(path_of(L"lmnfig.ini"), NULL, "");
        spect_set_type(0); DeleteFileW(spect_marker().c_str());
        return { {"ok", false}, {"error", "Could not start LiteMonitor.exe"} };
    }
    const wchar_t *helper = L"run_iboost_LM_mode_v4.exe";
    bool ok = exists(path_of(helper)) ? start_process(path_of(helper), L"", g_dir.substr(0, g_dir.size() - 1))
                                      : start_process(path_of(LM_EXE), L"", g_dir.substr(0, g_dir.size() - 1));
    if (!ok) {
        kill_at(spect_lite()); if (add_net) ini_put_net_key(path_of(L"lmnfig.ini"), NULL, "");
        spect_set_type(0); DeleteFileW(spect_marker().c_str());
        return { {"ok", false}, {"error", "Could not start the Live Monitor"} };
    }
    g_spect_on = true;
    g_spect_id = id;
    log_line("spectate: watching live %s from %s", id.c_str(), base.c_str());
    std::thread([] {   // the Live Monitor closed -> back to normal
        bool seen = false;
        for (int i = 0; g_spect_on; i++) {
            bool up = !find_procs(LM_EXE, true).empty();
            if (up) seen = true;
            if ((seen && !up) || (!seen && i > 60)) break;   // never appeared in 2 minutes: give up
            Sleep(2000);
        }
        if (g_spect_on) spect_cleanup("Live Monitor closed");
    }).detach();
    return { {"ok", true} };
}

static json spect_stop() {
    if (g_spect_on) kill_procs(LM_EXE, true), kill_procs(L"run_iboost_LM_mode_v4.exe", true);
    spect_cleanup("stopped from the launcher");
    return { {"ok", true} };
}

// "Share my battles": both switches, and whether the installed builds know them
static json spect_share_state() {
    Ini ov(L"EXVSOverlay.ini"), lm(L"lmnfig.ini");
    return { {"on", ov.getb("Overlay", "live_broadcast", false) && !lm.get("config", "LiveUpload").empty()},
             {"lite", spect_exe_has(spect_lite(), "LiveUpload")} };
}
static json spect_share_set(bool on) {
    std::string base = lmr_server();
    if (on && base.empty()) return { {"ok", false}, {"error", "No card server address set (Settings › Account)"} };
    if (on && !spect_exe_has(spect_lite(), "LiveUpload")) return { {"ok", false}, {"error", "Your LiteMonitor.exe can't share live battles: update it"} };
    Ini ov(L"EXVSOverlay.ini");
    ov.set("Overlay", "live_broadcast", on ? "1" : "0");
    if (on) ini_put_net_key(path_of(L"lmnfig.ini"), "LiveUpload", base);
    else Ini(L"lmnfig.ini").del("config", "LiveUpload");
    log_line("live battles shared: %s", on ? "on" : "off");
    json r = spect_share_state(); r["ok"] = true;
    return r;
}
