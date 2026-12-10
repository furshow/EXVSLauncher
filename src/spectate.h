// Live battles (Live page), included from main.cpp after lmreplay.h.
//
// Watch: a battle being played on the card server, live, on this PC's own Live Monitor with the game's "LIVE" screen.
// The players' side sends each battle to the server (EXVSServer LiveStreams); /ui/live lists the playing rooms, "live" =
// the id of a room's stream. Watching is done by the EXVS Overlay inside the Live Monitor (spectate.cpp, 1.3.4+):
//   1. Spectate\watch.txt = <server>/ui/livestream/<id>.
//   2. The Live Monitor runs as usual (main, nothing to switch): started here if it isn't open. Its overlay reads the
//      file, downloads the battle and puts it in the Live Monitor's own live queue; the battle starts about 30 s later
//      (awakening selection + a few seconds of buffer). Progress: Spectate\status.ini [spectate] state / message.
//   3. Stop: Spectate\stop (the overlay ends the download); a Live Monitor opened only to watch is closed too.
// Earlier launchers ran a second LiteMonitor and switched 29\testmode_lm.json to a "sub" Live Monitor, which never
// found it (it stayed on its first black screen): a run that was left like that is put back at start.
// Share: EXVSOverlay.ini [Overlay] live_broadcast=1 (the game streams every battle to its Live Monitor) and
// lmnfig.ini [config] LiveUpload=<server> (LiteMonitor sends it to the server). Both need the builds that know them.
#pragma once

static const char *SPECT_TYPE_KEY = ".TestModeParam.livemonitor.livemonitorType";
static std::wstring spect_dir() { return g_dir + L"Spectate\\"; }
static std::wstring spect_lm_file() { return g_dir + L"29\\testmode_lm.json"; }
static std::wstring spect_marker() { return spect_dir() + L"watching.txt"; }   // old launchers: LM switched to "sub"
static std::wstring spect_file(const wchar_t *name) { return spect_dir() + name; }
static std::atomic<bool> g_spect_on{false};
static std::mutex g_spect_mx;
static std::string g_spect_id;
static bool g_spect_opened_lm = false, g_spect_netkey = false;
static ULONGLONG g_spect_since = 0;

static bool spect_exe_has(const std::wstring &exe, const char *mark) {
    std::vector<unsigned char> d;
    if (exe.empty() || !read_file(exe, d)) return false;
    return std::search(d.begin(), d.end(), mark, mark + strlen(mark)) != d.end();
}

// livemonitorType of 29\testmode_lm.json (svd1: 16 B head, SHA-1 of head + body, JSON body, tail). "" = done.
// Only used to undo what earlier launchers did (type 1 = sub).
static std::string spect_set_type(int value) {
    const std::wstring file = spect_lm_file();
    json j; std::vector<unsigned char> f;
    if (!exists(file)) return "29\\testmode_lm.json not found";
    if (!read_svd1(file, j, f) || f.size() < 36) return "29\\testmode_lm.json has an unknown format";
    unsigned long long old_n; memcpy(&old_n, f.data() + 8, 8);
    if (36 + old_n > f.size()) return "29\\testmode_lm.json has an unknown format";
    std::string text((const char *)f.data() + 36, (size_t)old_n);
    size_t at, len; int cur;
    if (!cmg_find(text, SPECT_TYPE_KEY, at, len, cur)) return "29\\testmode_lm.json has no Live Monitor type";
    if (cur == value) return "";
    text.replace(at, len, std::to_string(value));
    json check = json::parse(text, nullptr, false);
    if (!check.is_object()) return "29\\testmode_lm.json has an unknown format";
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

// A watch left over by an earlier launcher (LiteMonitor + "sub" Live Monitor): everything back to normal.
static void spect_undo_old(const char *why) {
    if (!exists(spect_marker())) return;
    std::vector<unsigned char> mk;
    if (read_file(spect_marker(), mk) && std::string(mk.begin(), mk.end()).find("netkey") != std::string::npos)
        ini_put_net_key(path_of(L"lmnfig.ini"), NULL, "");
    kill_at(path_of(L"LiteMonitor.exe"));
    std::string err = spect_set_type(0);
    if (!err.empty()) log_line("spectate: could not put the Live Monitor back to main: %s", err.c_str());
    DeleteFileW(spect_marker().c_str());
    DeleteFileW(spect_file(L"lmnfig.ini").c_str());
    log_line("spectate: old sub Live Monitor setup undone (%s)", why);
}

// Watch ended: the InterfaceName added for the Live Monitor's loader goes away again.
// Also called at launcher start (main.cpp) when the old marker is left: that setup is undone first.
static void spect_cleanup(const char *why) {
    spect_undo_old(why);
    std::lock_guard<std::mutex> l(g_spect_mx);
    if (!g_spect_on) return;
    if (g_spect_netkey) ini_put_net_key(path_of(L"lmnfig.ini"), NULL, "");
    DeleteFileW(spect_file(L"watch.txt").c_str());
    g_spect_on = false; g_spect_opened_lm = false; g_spect_netkey = false;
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

// What the overlay in the Live Monitor reports while watching: {state, message} (state "" = nothing yet)
static json spect_status() {
    const std::wstring ini = spect_file(L"status.ini");
    wchar_t st[64] = L"", msg[320] = L"";
    GetPrivateProfileStringW(L"spectate", L"state", L"", st, 64, ini.c_str());
    GetPrivateProfileStringW(L"spectate", L"message", L"", msg, 320, ini.c_str());
    std::string state = narrow(st), message = narrow(msg);
    // the request is still there: the Live Monitor's overlay doesn't know Watch (old) or the LM is still starting
    if (exists(spect_file(L"watch.txt")) && GetTickCount64() - g_spect_since > 60000) {
        state = "error";
        message = "The Live Monitor didn't take the request: update the EXVS Overlay and restart the Live Monitor";
    }
    return { {"state", state}, {"message", message} };
}

// Who plays in a live the card server lists only by id (LAN / in-store, or a battle that just ended): its first record
// is the cabinet's LG 27 (battle setup), with 4 player blocks of 0x2E0 bytes from msg +0x20 (UTF-8 name at block
// +0x20, seat at block +0x74; empty name = CPU or no one). Read from the stream's first bytes, once per live.
// -> [[side A names], [side B names]] (seats 0-1 vs 2-3; a 1 on 1 has seats 0 and 1, then they are split), or null.
static json spect_live_players(const std::string &base, const std::string &id) {
    static std::mutex mx; static std::map<std::string, json> cache;
    { std::lock_guard<std::mutex> l(mx); auto it = cache.find(id); if (it != cache.end()) return it->second; }
    LmrSession ses; std::string body, err;
    lmr_get(ses, base + "/ui/livestream/" + id + "?off=0", body, err, 8192);   // stops after the first chunk
    json r = nullptr;
    const size_t need = 12 + 0x20 + 4 * 0x2E0;
    if (body.size() >= need) {
        auto u16 = [&](size_t o) { return (uint32_t)(uint8_t)body[o] | (uint32_t)(uint8_t)body[o + 1] << 8; };
        auto u32 = [&](size_t o) { return u16(o) | u16(o + 2) << 16; };
        const size_t m = 12;   // record: u32 ms, u16 channel, u16 method, u32 length, then the message
        if (u16(6) == 27 && u32(8) >= 0x20 + 4 * 0x2E0) {
            std::vector<std::string> seat(4);
            for (int k = 0; k < 4; k++) {
                const char *n = body.data() + m + 0x20 + k * 0x2E0 + 0x20;
                size_t len = 0; while (len < 0x40 && n[len]) len++;
                seat[k] = std::string(n, len);
                if (!json::accept("\"" + seat[k] + "\"") ) seat[k].clear();   // not text: leave it out
            }
            json a = json::array(), b = json::array();
            for (int k = 0; k < 4; k++) if (!seat[k].empty()) (k < 2 ? a : b).push_back(seat[k]);
            if (b.empty() && a.size() == 2) { b.push_back(a[1]); a.erase(1); }
            if (!a.empty() || !b.empty()) r = json::array({a, b});
        }
    }
    if (!r.is_null() || body.size() >= need) { std::lock_guard<std::mutex> l(mx); if (cache.size() > 200) cache.clear(); cache[id] = r; }
    return r;
}

// Units and result of an ended live, from the card server's Battle History (the live's setup has no unit numbers the
// server uses): the match played within 2 minutes of the live's start with the same players. Names of units and stages
// from the server's own data files (cached). -> sides: [{result: win|lose|draw, players: [{name, msId, unit}]}], stage
static json spect_names(const std::string &base, const char *file) {
    static std::mutex mx; static std::map<std::string, json> cache;
    std::lock_guard<std::mutex> l(mx);
    auto it = cache.find(file); if (it != cache.end()) return it->second;
    std::string body; json m = json::object();
    if (spect_get(base + "/data/" + file, body).empty()) {
        if (body.size() >= 3 && (uint8_t)body[0] == 0xEF) body.erase(0, 3);
        json list = json::parse(body, nullptr, false);
        if (list.is_array()) for (auto &x : list) if (x.contains("Id") && x.contains("Value") && x["Value"].is_string())
            m[std::to_string(x["Id"].get<long long>())] = x["Value"];
        cache[file] = m;
    }
    return m;
}

// A number field of an object, 0 when missing or not a number (the server sends null for some, e.g. rateBefore).
static long long spect_num(const json &o, const char *k) {
    auto it = o.is_object() ? o.find(k) : o.end();
    return o.is_object() && it != o.end() && it->is_number() ? it->get<long long>() : 0;
}

static void spect_add_result(const std::string &base, const json &history, json &x) {
    if (!x.contains("players") || !history.is_array()) return;
    const long long since = spect_num(x, "since");
    std::vector<std::string> want;
    for (auto &side : x["players"]) for (auto &n : side) want.push_back(n.get<std::string>());
    for (auto &m : history) {
        if (!m.is_object() || std::llabs(spect_num(m, "playedAt") - since) > 120) continue;
        // pointers into m itself: m.value(...) is a copy, and a pointer into it was left dangling once the loop ended
        // ("cannot use value() with null" on the player's msId)
        auto find = [&](const std::string &n, bool &won) -> const json * {
            for (const char *k : { "winners", "losers" }) {
                auto it = m.find(k);
                if (it == m.end() || !it->is_array()) continue;
                for (auto &p : *it)
                    if (p.is_object() && p.contains("name") && p["name"].is_string() && p["name"].get<std::string>() == n) {
                        won = k[0] == 'w'; return &p;
                    }
            }
            return nullptr;
        };
        int hits = 0; bool w;
        for (auto &n : want) if (find(n, w)) hits++;
        if (hits == 0 || hits < (int)want.size() - 1) continue;
        json ms = spect_names(base, "MobileSuits.json"), stages = spect_names(base, "Stages.json");
        json sides = json::array(); int wins = 0, losses = 0;
        for (auto &side : x["players"]) {
            json ps = json::array(); int sw = 0, sl = 0;
            for (auto &n : side) {
                bool won = false; const json *p = find(n.get<std::string>(), won);
                json e = { {"name", n} };
                if (p) {
                    long long id = spect_num(*p, "msId");
                    e["msId"] = id; e["unit"] = ms.value(std::to_string(id), "");
                    (won ? sw : sl)++;
                }
                ps.push_back(e);
            }
            const char *res = sw && !sl ? "win" : sl && !sw ? "lose" : "";
            wins += sw > 0; losses += sl > 0;
            sides.push_back({ {"result", res}, {"players", ps} });
        }
        // a draw: the server says so, or (older servers) every side lost
        if ((m.contains("draw") && m["draw"].is_boolean() && m["draw"].get<bool>()) || (losses == (int)sides.size() && wins == 0))
            for (auto &sd : sides) sd["result"] = "draw";
        x["sides"] = sides;
        x["stage"] = stages.value(std::to_string(spect_num(m, "stageId")), "");
        x["mode"] = m.contains("mode") && m["mode"].is_string() ? m["mode"] : json("");
        return;
    }
}

// Did an ended live get to the battle? A battle that never starts (the awakening selection isn't confirmed by every
// player and they all leave, 2026-12-09 16:21) streams only 602 awakening records, no 601 frames. The game sends 601
// until the battle ends, so they are at the end of the stream: its last 16 KB is searched for a record header with
// channel 515 / method 601 (03 02 59 02). Once per ended live. -> false = no battle, true = battle or unknown
static bool spect_tail_has_frames(const std::string &tail) {
    static const char frame_rec[] = { 0x03, 0x02, 0x59, 0x02 };
    return tail.find(std::string(frame_rec, 4)) != std::string::npos;
}
static bool spect_live_has_battle(const std::string &base, const std::string &id, long long bytes) {
    static std::mutex mx; static std::map<std::string, bool> cache;
    { std::lock_guard<std::mutex> l(mx); auto it = cache.find(id); if (it != cache.end()) return it->second; }
    const long long off = bytes > 16384 ? bytes - 16384 : 0;
    LmrSession ses; std::string body, err;
    if (lmr_get(ses, base + "/ui/livestream/" + id + "?off=" + std::to_string(off), body, err, 32768) != 200 || body.empty()) return true;
    const bool battle = spect_tail_has_frames(body);
    std::lock_guard<std::mutex> l(mx); if (cache.size() > 200) cache.clear(); cache[id] = battle;
    return battle;
}

// {ok, playing:[...from /ui/live, rooms with a live], others:[lives not linked to a room], watching, status}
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
    if (spect_get(base + "/ui/livestream", lb).empty()) {   // lives not in a playing room: LAN / in-store, or just ended
        json all = json::parse(lb, nullptr, false), history = nullptr;
        std::string hb;
        if (spect_get(base + "/ui/rank/battle-history?limit=30", hb).empty()) {
            json h = json::parse(hb, nullptr, false);
            if (h.is_object()) history = h.value("matches", json::array());
        }
        if (all.is_object())
            for (auto &x : all.value("lives", json::array()))
                if (std::find(linked.begin(), linked.end(), x.value("id", "")) == linked.end()) {
                    json players = spect_live_players(base, x.value("id", ""));
                    if (!players.is_null()) x["players"] = players;
                    if (x.value("ended", false)) {
                        if (!spect_live_has_battle(base, x.value("id", ""), spect_num(x, "bytes"))) x["noBattle"] = true;
                        else spect_add_result(base, history, x);
                    }
                    others.push_back(x);
                }
    }
    std::lock_guard<std::mutex> l(g_spect_mx);
    json r = { {"ok", true}, {"server", base}, {"now", live.value("now", 0)}, {"playing", playing}, {"others", others},
               {"watching", g_spect_on ? json(g_spect_id) : json(nullptr)} };
    if (g_spect_on) r["status"] = spect_status();
    return r;
}

static json spect_watch(const std::string &id) {
    for (char c : id) if (!isalnum((unsigned char)c)) return { {"ok", false}, {"error", "Unknown battle"} };
    if (id.empty()) return { {"ok", false}, {"error", "Unknown battle"} };
    if (g_spect_on) return { {"ok", false}, {"error", "Already watching a battle: press Stop first"} };
    if (!exists(path_of(LM_EXE))) return { {"ok", false}, {"error", "vsac29_Release_LM.exe (Live Monitor) was not found"} };
    if (!spect_exe_has(path_of(L"xinput9_1_0.dll"), "SpectateHelperW"))
        return { {"ok", false}, {"error", "Watching needs the EXVS Overlay 1.3.4 or newer in the game folder"} };
    std::string base = lmr_server();
    if (base.empty()) return { {"ok", false}, {"error", "No card server address set (Settings › Account)"} };
    spect_undo_old("before a new watch");
    std::lock_guard<std::mutex> l(g_spect_mx);
    CreateDirectoryW(spect_dir().c_str(), NULL);
    DeleteFileW(spect_file(L"status.ini").c_str());
    DeleteFileW(spect_file(L"stop").c_str());
    if (!cmg_write_file(spect_file(L"watch.txt"), base + "/ui/livestream/" + id + "\r\n"))
        return { {"ok", false}, {"error", "Could not write Spectate\\watch.txt"} };
    const bool lm_open = !find_procs(LM_EXE, true).empty();
    bool netkey = false;
    if (!lm_open) {
        // the Live Monitor's loader refuses to start without an adapter in lmnfig.ini; Online mode leaves none
        Ini lm(L"lmnfig.ini");
        std::string ip = lm.get("config", "IpAddress"), iface = lm.get("config", "InterfaceName");
        if (ip.empty() && iface.empty()) {
            Ini sl(L"SnowLauncher.ini");
            iface = trim(sl.get("Game_Config", "LM_InterfaceName"));
            if (iface.empty()) iface = cmg_internet_iface();
            if (iface.empty()) {
                DeleteFileW(spect_file(L"watch.txt").c_str());
                return { {"ok", false}, {"error", "No network adapter found for the Live Monitor: choose one in Online › VPN / LAN"} };
            }
            ini_put_net_key(path_of(L"lmnfig.ini"), "InterfaceName", iface);
            netkey = true;
        }
        const wchar_t *helper = L"run_iboost_LM_mode_v4.exe";
        bool ok = exists(path_of(helper)) ? start_process(path_of(helper), L"", g_dir.substr(0, g_dir.size() - 1))
                                          : start_process(path_of(LM_EXE), L"", g_dir.substr(0, g_dir.size() - 1));
        if (!ok) {
            if (netkey) ini_put_net_key(path_of(L"lmnfig.ini"), NULL, "");
            DeleteFileW(spect_file(L"watch.txt").c_str());
            return { {"ok", false}, {"error", "Could not start the Live Monitor"} };
        }
    }
    g_spect_on = true;
    g_spect_id = id;
    g_spect_opened_lm = !lm_open;
    g_spect_netkey = netkey;
    g_spect_since = GetTickCount64();
    log_line("spectate: watching live %s from %s (%s)", id.c_str(), base.c_str(), lm_open ? "Live Monitor already open" : "Live Monitor started");
    std::thread([] {   // the Live Monitor closed, or the battle is over -> back to normal
        bool seen = false;
        for (int i = 0; g_spect_on; i++) {
            bool up = !find_procs(LM_EXE, true).empty();
            if (up) seen = true;
            if ((seen && !up) || (!seen && i > 60)) { spect_cleanup(seen ? "Live Monitor closed" : "the Live Monitor didn't start"); break; }
            std::string st = spect_status().value("state", "");
            if (st == "done" || st == "error" || st == "stopped") {   // the Live Monitor stays open for the next one
                bool netkey;
                {
                    std::lock_guard<std::mutex> l(g_spect_mx);
                    DeleteFileW(spect_file(L"watch.txt").c_str());
                    netkey = g_spect_netkey;
                    g_spect_on = false; g_spect_netkey = false;
                    log_line("spectate: %s", st.c_str());
                }
                // the adapter added for its loader goes away once that Live Monitor is closed
                while (netkey && !find_procs(LM_EXE, true).empty() && !g_spect_on) Sleep(2000);
                if (netkey && !g_spect_on) ini_put_net_key(path_of(L"lmnfig.ini"), NULL, "");
                break;
            }
            Sleep(2000);
        }
    }).detach();
    return { {"ok", true}, {"started", !lm_open} };
}

static json spect_stop() {
    if (g_spect_on) {
        cmg_write_file(spect_file(L"stop"), "stop\r\n");
        if (g_spect_opened_lm) kill_procs(LM_EXE, true), kill_procs(L"run_iboost_LM_mode_v4.exe", true);
    }
    spect_cleanup("stopped from the launcher");
    return { {"ok", true} };
}

// "Share my battles": both switches, and whether the installed builds know them
static json spect_share_state() {
    Ini ov(L"EXVSOverlay.ini"), lm(L"lmnfig.ini");
    return { {"on", ov.getb("Overlay", "live_broadcast", false) && !lm.get("config", "LiveUpload").empty()},
             {"lite", spect_exe_has(path_of(L"LiteMonitor.exe"), "LiveUpload")} };
}
static json spect_share_set(bool on) {
    std::string base = lmr_server();
    if (on && base.empty()) return { {"ok", false}, {"error", "No card server address set (Settings › Account)"} };
    if (on && !spect_exe_has(path_of(L"LiteMonitor.exe"), "LiveUpload")) return { {"ok", false}, {"error", "Your LiteMonitor.exe can't share live battles: update it"} };
    Ini ov(L"EXVSOverlay.ini");
    ov.set("Overlay", "live_broadcast", on ? "1" : "0");
    if (on) ini_put_net_key(path_of(L"lmnfig.ini"), "LiveUpload", base);
    else Ini(L"lmnfig.ini").del("config", "LiveUpload");
    log_line("live battles shared: %s", on ? "on" : "off");
    json r = spect_share_state(); r["ok"] = true;
    return r;
}
