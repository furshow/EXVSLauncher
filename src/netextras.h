// Online extras, included from main.cpp after profiles.h:
//   - Router port (UPnP): while the client runs, the router forwards the game's online UDP port (48001 + cabinet - 1)
//     to this PC, and the mapping is taken away again when the client closes. Own UPnP IGD client: SSDP search on the
//     game's adapter, the router's description, then SOAP AddPortMapping / DeletePortMapping on its WAN connection.
//     EXVSLauncher.ini [Launcher] RouterPort=True. Lease 2 h, renewed every 30 min while the game runs.
//   - Change cabinet and restart: closes only the client (asks its window to close, then ends it), writes the cabinet
//     number (networkId of 29\testmode_pcb.json, backed up as testmode_pcb.json.before_seat) and starts the client again.
//     The Live Monitor keeps running. Undo puts the backup back the same way.
//   - Servers: probes every saved card server at once (GET /ui/live): answers or not, round trip, battles being
//     played and their rooms, for the Servers list of the Live page.
#pragma once

// ---------------------------------------------------------------------------------------------- router port (UPnP)
static std::mutex g_upnp_mx;
static std::string g_upnp_state = "off", g_upnp_msg, g_upnp_ip, g_upnp_ext, g_upnp_ctrl, g_upnp_svc;
static int g_upnp_port = 0;
static ULONGLONG g_upnp_since = 0;
static std::atomic<ULONGLONG> g_upnp_retry{0};

static bool upnp_enabled() { return Ini(L"EXVSLauncher.ini").getb("Launcher", "RouterPort", false); }

// the IPv4 the game uses: config.ini IpAddress, else the adapter of InterfaceName, else the one of the default route
static std::string upnp_local_ip() {
    Ini cfg(L"config.ini");
    std::string ip = trim(cfg.get("config", "IpAddress"));
    if (!ip.empty() && ip != "127.0.0.1") return ip;
    std::string name = trim(cfg.get("config", "InterfaceName"));
    if (!name.empty()) {
        ULONG sz = 32768; std::vector<char> buf(sz);
        ULONG r = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, NULL, (IP_ADAPTER_ADDRESSES *)buf.data(), &sz);
        if (r == ERROR_BUFFER_OVERFLOW) { buf.resize(sz); r = GetAdaptersAddresses(AF_INET, 0, NULL, (IP_ADAPTER_ADDRESSES *)buf.data(), &sz); }
        if (r == NO_ERROR)
            for (auto *a = (IP_ADAPTER_ADDRESSES *)buf.data(); a; a = a->Next) {
                std::string fn = narrow(a->FriendlyName), fa = narrow(a->FriendlyName, CP_ACP);
                if (fn != name && fa != name) continue;
                for (auto *u = a->FirstUnicastAddress; u; u = u->Next) {
                    char s[64] = "";
                    inet_ntop(AF_INET, &((sockaddr_in *)u->Address.lpSockaddr)->sin_addr, s, sizeof(s));
                    if (s[0]) return s;
                }
            }
    }
    SOCKET s = socket(AF_INET, SOCK_DGRAM, 0);   // connect only picks the route: nothing is sent
    if (s == INVALID_SOCKET) return "";
    sockaddr_in d{}; d.sin_family = AF_INET; d.sin_port = htons(53); inet_pton(AF_INET, "1.1.1.1", &d.sin_addr);
    std::string out;
    if (connect(s, (sockaddr *)&d, sizeof(d)) == 0) {
        sockaddr_in me{}; int n = sizeof(me);
        char t[64] = "";
        if (getsockname(s, (sockaddr *)&me, &n) == 0 && inet_ntop(AF_INET, &me.sin_addr, t, sizeof(t))) out = t;
    }
    closesocket(s);
    return out;
}

static std::string xml_tag(const std::string &x, const std::string &tag, size_t from = 0, size_t *at = nullptr) {
    size_t a = x.find("<" + tag + ">", from);
    if (a == std::string::npos) {   // with a namespace prefix: <m:tag>
        size_t p = from;
        while ((p = x.find(":" + tag + ">", p)) != std::string::npos) { size_t lt = x.rfind('<', p); if (lt != std::string::npos && x[lt + 1] != '/') { a = lt; break; } p++; }
        if (a == std::string::npos) return "";
    }
    size_t s = x.find('>', a) + 1, e = x.find("</", s);
    if (e == std::string::npos) return "";
    if (at) *at = e;
    return trim(x.substr(s, e - s));
}

// SSDP search on local_ip: the LOCATION of every gateway that answers within ~2.5 s
static std::vector<std::string> upnp_search(const std::string &local_ip) {
    std::vector<std::string> out;
    SOCKET s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s == INVALID_SOCKET) return out;
    sockaddr_in me{}; me.sin_family = AF_INET; inet_pton(AF_INET, local_ip.c_str(), &me.sin_addr);
    bind(s, (sockaddr *)&me, sizeof(me));
    DWORD to = 500; setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&to, sizeof(to));
    in_addr ifa = me.sin_addr; setsockopt(s, IPPROTO_IP, IP_MULTICAST_IF, (const char *)&ifa, sizeof(ifa));
    sockaddr_in mc{}; mc.sin_family = AF_INET; mc.sin_port = htons(1900); inet_pton(AF_INET, "239.255.255.250", &mc.sin_addr);
    for (const char *st : { "urn:schemas-upnp-org:device:InternetGatewayDevice:1", "urn:schemas-upnp-org:device:InternetGatewayDevice:2",
                            "urn:schemas-upnp-org:service:WANIPConnection:1" }) {
        std::string q = std::string("M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\nST: ") + st + "\r\n\r\n";
        sendto(s, q.data(), (int)q.size(), 0, (sockaddr *)&mc, sizeof(mc));
    }
    const ULONGLONG end = GetTickCount64() + 2500;
    char buf[2048];
    while (GetTickCount64() < end) {
        int n = recv(s, buf, sizeof(buf) - 1, 0);
        if (n <= 0) continue;
        buf[n] = 0;
        std::string r(buf), low = r;
        for (auto &c : low) c = (char)tolower((unsigned char)c);
        size_t l = low.find("\nlocation:");
        if (l == std::string::npos) continue;
        size_t e = r.find('\r', l + 10);
        std::string loc = trim(r.substr(l + 10, e == std::string::npos ? std::string::npos : e - l - 10));
        if (!loc.empty() && std::find(out.begin(), out.end(), loc) == out.end()) out.push_back(loc);
    }
    closesocket(s);
    return out;
}

// the router's WAN connection service: control URL + service type ("" = none in that description)
static bool upnp_find_service(const std::string &location, std::string &ctrl, std::string &svc) {
    LmrSession ses; std::string body, err;
    if (lmr_get(ses, location, body, err, 1u << 20) != 200) return false;
    size_t h = location.find("://"); if (h == std::string::npos) return false;
    size_t p = location.find('/', h + 3);
    std::string base = xml_tag(body, "URLBase");
    if (base.empty()) base = location.substr(0, p);
    while (!base.empty() && base.back() == '/') base.pop_back();
    for (const char *want : { "urn:schemas-upnp-org:service:WANIPConnection:2", "urn:schemas-upnp-org:service:WANIPConnection:1",
                              "urn:schemas-upnp-org:service:WANPPPConnection:1" }) {
        size_t at = body.find(std::string(">") + want + "<");
        if (at == std::string::npos) continue;
        size_t svc_end = body.find("</service>", at);
        std::string c = xml_tag(body.substr(at, svc_end == std::string::npos ? std::string::npos : svc_end - at), "controlURL");
        if (c.empty()) continue;
        ctrl = c.rfind("http", 0) == 0 ? c : base + (c[0] == '/' ? "" : "/") + c;
        svc = want;
        return true;
    }
    return false;
}

// SOAP action -> HTTP status (0 = no answer), body
static int upnp_soap(const std::string &ctrl, const std::string &svc, const char *action, const std::string &args, std::string &resp) {
    std::wstring url = widen(ctrl);
    wchar_t host[256] = L"", path[2048] = L"";
    URL_COMPONENTS uc = { sizeof(uc) };
    uc.lpszHostName = host; uc.dwHostNameLength = 256; uc.lpszUrlPath = path; uc.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) return 0;
    LmrSession ses;
    if (!ses.s) return 0;
    std::string body = "<?xml version=\"1.0\"?>\r\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                       "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:" + std::string(action) +
                       " xmlns:u=\"" + svc + "\">" + args + "</u:" + action + "></s:Body></s:Envelope>\r\n";
    std::wstring hdr = L"Content-Type: text/xml; charset=\"utf-8\"\r\nSOAPAction: \"" + widen(svc) + L"#" + widen(action) + L"\"\r\n";
    int code = 0;
    resp.clear();
    HINTERNET c = WinHttpConnect(ses.s, host, uc.nPort, 0), r = NULL;
    if (c) r = WinHttpOpenRequest(c, L"POST", path[0] ? path : L"/", NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
    if (r && WinHttpSendRequest(r, hdr.c_str(), (DWORD)-1, (void *)body.data(), (DWORD)body.size(), (DWORD)body.size(), 0) &&
        WinHttpReceiveResponse(r, NULL)) {
        DWORD st = 0, sz = sizeof(st);
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &st, &sz, WINHTTP_NO_HEADER_INDEX);
        code = (int)st;
        char buf[4096];
        for (DWORD n = 0; WinHttpReadData(r, buf, sizeof(buf), &n) && n && resp.size() < (1u << 20);) resp.append(buf, n);
    }
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    return code;
}

static std::string upnp_fault(const std::string &resp) {
    std::string d = xml_tag(resp, "errorDescription"), c = xml_tag(resp, "errorCode");
    return c.empty() ? "the router refused" : "the router refused: " + c + (d.empty() ? "" : " " + d);
}

static void upnp_set(const char *state, const std::string &msg) {
    std::lock_guard<std::mutex> l(g_upnp_mx);
    if (g_upnp_state != state || g_upnp_msg != msg) log_line("router port: %s%s%s", state, msg.empty() ? "" : " - ", msg.c_str());
    g_upnp_state = state; g_upnp_msg = msg;
}

static int upnp_game_port() {
    std::vector<unsigned char> f; std::string text; size_t at, len; int v = 0;
    if (cmg_read(f, text).empty() && cmg_find(text, CMG_NET_KEY, at, len, v) && v >= 0 && v <= 15) return 48001 + v;
    return 48001;
}

// "" = open, else why not
static std::string upnp_open(int port, std::string &ip) {
    ip = upnp_local_ip();
    if (ip.empty()) return "this PC has no network address";
    std::string ctrl, svc;
    for (auto &loc : upnp_search(ip)) if (upnp_find_service(loc, ctrl, svc)) break;
    if (ctrl.empty()) return "no router answered on " + ip + " (turn UPnP on in the router)";
    const std::string p = std::to_string(port);
    std::string args = "<NewRemoteHost></NewRemoteHost><NewExternalPort>" + p + "</NewExternalPort><NewProtocol>UDP</NewProtocol>"
                       "<NewInternalPort>" + p + "</NewInternalPort><NewInternalClient>" + ip + "</NewInternalClient>"
                       "<NewEnabled>1</NewEnabled><NewPortMappingDescription>EXVS game</NewPortMappingDescription><NewLeaseDuration>7200</NewLeaseDuration>";
    std::string resp;
    int code = upnp_soap(ctrl, svc, "AddPortMapping", args, resp);
    if (code != 200 && resp.find(">725<") != std::string::npos) {   // OnlyPermanentLeasesSupported
        args.replace(args.find("<NewLeaseDuration>7200"), 22, "<NewLeaseDuration>0");
        code = upnp_soap(ctrl, svc, "AddPortMapping", args, resp);
    }
    if (code != 200) return code ? upnp_fault(resp) : "the router didn't answer";
    std::string ext;
    if (upnp_soap(ctrl, svc, "GetExternalIPAddress", "", resp) == 200) ext = xml_tag(resp, "NewExternalIPAddress");
    std::lock_guard<std::mutex> l(g_upnp_mx);
    g_upnp_ctrl = ctrl; g_upnp_svc = svc; g_upnp_ip = ip; g_upnp_port = port; g_upnp_ext = ext; g_upnp_since = GetTickCount64();
    return "";
}

static void upnp_close() {
    std::string ctrl, svc; int port;
    { std::lock_guard<std::mutex> l(g_upnp_mx); ctrl = g_upnp_ctrl; svc = g_upnp_svc; port = g_upnp_port; g_upnp_ctrl.clear(); g_upnp_port = 0; }
    if (ctrl.empty()) return;
    std::string resp;
    int code = upnp_soap(ctrl, svc, "DeletePortMapping", "<NewRemoteHost></NewRemoteHost><NewExternalPort>" + std::to_string(port) +
                         "</NewExternalPort><NewProtocol>UDP</NewProtocol>", resp);
    log_line("router port: UDP %d closed (%s)", port, code == 200 ? "ok" : code ? upnp_fault(resp).c_str() : "no answer");
}

static void upnp_thread() {
    for (;;) {
        const bool on = upnp_enabled(), client = !find_procs(CLIENT_EXE, true).empty();
        bool mapped; int port; ULONGLONG since;
        { std::lock_guard<std::mutex> l(g_upnp_mx); mapped = !g_upnp_ctrl.empty(); port = g_upnp_port; since = g_upnp_since; }
        if (mapped && (!on || !client || port != upnp_game_port())) {
            upnp_close();
            upnp_set(on ? "waiting" : "off", "");
        } else if (on && client && (!mapped || GetTickCount64() - since > 30 * 60 * 1000ull) && GetTickCount64() >= g_upnp_retry) {
            const int want = upnp_game_port();
            std::string ip, err = upnp_open(want, ip);
            if (err.empty()) {
                std::string ext; { std::lock_guard<std::mutex> l(g_upnp_mx); ext = g_upnp_ext; }
                std::string note;
                unsigned a = 0, b = 0;
                if (sscanf(ext.c_str(), "%u.%u.", &a, &b) == 2 && (a == 10 || (a == 172 && b >= 16 && b < 32) || (a == 192 && b == 168) || (a == 100 && b >= 64 && b < 128)))
                    note = ". The router's internet address is shared by your provider (CGNAT): players outside it may still not reach you";
                upnp_set("open", "UDP " + std::to_string(want) + " -> " + ip + (ext.empty() ? "" : " (router address " + ext + ")") + note);
            } else { upnp_set("error", err); g_upnp_retry = GetTickCount64() + 60000; }
        } else if (!mapped) {
            std::lock_guard<std::mutex> l(g_upnp_mx);
            if (g_upnp_state != "error" || !on || !client) { g_upnp_state = on ? "waiting" : "off"; if (!on || !client) g_upnp_msg.clear(); }
            if (!client) g_upnp_retry = 0;
        }
        Sleep(3000);
    }
}

static json upnp_status() {
    std::lock_guard<std::mutex> l(g_upnp_mx);
    return { {"enabled", upnp_enabled()}, {"state", g_upnp_state}, {"message", g_upnp_msg}, {"port", g_upnp_port} };
}

static json upnp_enable(bool on) {
    Ini(L"EXVSLauncher.ini").set("Launcher", "RouterPort", tf(on));
    g_upnp_retry = 0;
    log_line("router port (UPnP): %s", on ? "on" : "off");
    return { {"ok", true}, {"upnp", upnp_status()} };
}

// ---------------------------------------------------------------------------------------------- cabinet + restart
static std::wstring seat_backup() { return cmg_backup_dir() + L"testmode_pcb.json.before_seat"; }

static BOOL CALLBACK seat_close_cb(HWND h, LPARAM pid) {
    DWORD p = 0; GetWindowThreadProcessId(h, &p);
    if (p == (DWORD)pid && IsWindowVisible(h)) PostMessageW(h, WM_CLOSE, 0, 0);
    return TRUE;
}

// asks the client to close (its windows get WM_CLOSE), ends what is still there after 5 s; true = it's gone
static bool seat_close_client() {
    for (DWORD pid : find_procs(CLIENT_EXE, true)) EnumWindows(seat_close_cb, (LPARAM)pid);
    for (int i = 0; i < 25 && !find_procs(CLIENT_EXE, true).empty(); i++) Sleep(200);
    if (!find_procs(CLIENT_EXE, true).empty()) { log_line("cabinet change: the client didn't close by itself, ending it"); kill_procs(CLIENT_EXE, true); }
    kill_procs(L"run_iboost_CLIENT_mode_v4.exe", true);
    for (int i = 0; i < 50 && !find_procs(CLIENT_EXE, true).empty(); i++) Sleep(200);
    return find_procs(CLIENT_EXE, true).empty();
}

// net_id 0-15, or -1 = undo (the backup comes back). state = the launcher state Play uses.
static json seat_restart(int net_id, const json &state) {
    std::lock_guard<std::mutex> l(g_cmg_mx);
    if (g_split_running || g_split_starting) return { {"ok", false}, {"error", "Stop the splitscreen first"} };
    if (g_launching) return { {"ok", false}, {"error", "The game is starting, try again in a moment"} };
    if (net_id < -1 || net_id > 15) return { {"ok", false}, {"error", "The cabinet number goes from 1 to 16"} };
    if (net_id == -1 && !exists(seat_backup())) return { {"ok", false}, {"error", "Nothing to undo"} };
    if (net_id == -1) {   // the backup must be a sound file before anything is closed
        json j; std::vector<unsigned char> f;
        if (!read_svd1(seat_backup(), j, f)) return { {"ok", false}, {"error", "The saved copy of 29\\testmode_pcb.json is damaged"} };
    }
    if (net_id >= 0) {   // already that cabinet: nothing to close, the Undo of the last change stays
        std::vector<unsigned char> f; std::string text; size_t at, len; int cur = -1;
        std::string e = cmg_read(f, text);
        if (!e.empty()) return { {"ok", false}, {"error", e} };
        if (cmg_find(text, CMG_NET_KEY, at, len, cur) && cur == net_id)
            return { {"ok", true}, {"cabinet", cur + 1}, {"restarted", false}, {"undo", exists(seat_backup())}, {"state", cmg_get_state()} };
    }
    const bool was_running = !find_procs(CLIENT_EXE, true).empty();
    if (was_running) {
        set_busy("Closing the game…");
        if (!seat_close_client()) { set_busy(""); return { {"ok", false}, {"error", "The game didn't close"} }; }
    }
    std::string err;
    if (net_id >= 0) {
        DeleteFileW(seat_backup().c_str());   // the backup is the file as it was before this change
        err = cmg_set_number(CMG_NET_KEY, net_id, L"seat");
    } else {
        if (!CopyFileW(seat_backup().c_str(), cmg_pcb_file().c_str(), FALSE)) err = "Could not put 29\\testmode_pcb.json back";
        else DeleteFileW(seat_backup().c_str());
    }
    std::vector<unsigned char> f; std::string text; size_t at, len; int now_id = -1;
    if (cmg_read(f, text).empty()) cmg_find(text, CMG_NET_KEY, at, len, now_id);
    log_line("cabinet change: %s, cabinet now %d%s", net_id < 0 ? "undo" : "set", now_id + 1, err.empty() ? "" : (" - " + err).c_str());
    json r = { {"ok", err.empty()}, {"cabinet", now_id + 1}, {"restarted", false}, {"undo", exists(seat_backup())} };
    if (!err.empty()) r["error"] = err;
    if (was_running) {
        set_busy("Starting the game again…");
        json p = do_play("client", state);   // also when the change failed: the game was running before
        r["restarted"] = p.value("ok", false);
        if (!p.value("ok", false)) r["restartError"] = p.value("error", "");
    }
    set_busy("");
    r["state"] = cmg_get_state();
    return r;
}

// ---------------------------------------------------------------------------------------------- servers
// [{name, address}] -> [{address, ok, ms, live (has /ui/live), playing: [...], error}], probed in parallel
static json servers_probe(const json &list) {
    std::vector<json> out(list.is_array() ? list.size() : 0);
    std::vector<std::thread> th;
    for (size_t i = 0; i < out.size(); i++) {
        th.emplace_back([&, i] {
            const json &e = list[i];
            std::string addr = e.is_object() ? e.value("address", "") : e.is_string() ? e.get<std::string>() : "";
            json r = { {"address", addr}, {"ok", false}, {"ms", -1}, {"live", false}, {"playing", json::array()} };
            bool local = false;
            std::string base = card_url(addr, &local);
            while (!base.empty() && base.back() == '/') base.pop_back();
            if (base.empty()) { r["error"] = "No address"; out[i] = r; return; }
            LmrSession ses; std::string body, err;
            const ULONGLONG t0 = GetTickCount64();
            int code = lmr_get(ses, base + "/ui/live", body, err, 1u << 20);
            const int ms = (int)(GetTickCount64() - t0);
            if (code > 0) {
                r["ok"] = true; r["ms"] = ms;
                json live = code == 200 ? json::parse(body, nullptr, false) : json();
                if (live.is_object()) { r["live"] = true; r["playing"] = live.value("playing", json::array()); }
            } else r["error"] = err.empty() ? "No answer" : err;
            out[i] = r;
        });
    }
    for (auto &t : th) t.join();
    json a = json::array();
    for (auto &r : out) a.push_back(r);
    return { {"ok", true}, {"servers", a} };
}

// --netextras-test <game dir> <out.json> [server address]: cabinet change + undo on a copy of the game's files (no game
// there, so nothing is closed or started), the servers probe, and the router search (read only: no port is mapped)
static int netextras_selftest(const wchar_t *dir, const wchar_t *out, const wchar_t *server) {
    init_dir(dir);
    json r;
    r["before"] = cmg_get_state();
    r["set5"] = seat_restart(5, json::object());
    r["set5again"] = seat_restart(5, json::object());   // same number: no change, the backup is the file itself
    r["undo"] = seat_restart(-1, json::object());
    r["undoAgain"] = seat_restart(-1, json::object());
    r["bad"] = seat_restart(16, json::object());
    json list = json::array({ { {"name", "closed"}, {"address", "127.0.0.1:1"} }, { {"name", "empty"}, {"address", ""} } });
    if (server && *server) list.push_back({ {"name", "given"}, {"address", narrow(server)} });
    r["servers"] = servers_probe(list);
    const std::string ip = upnp_local_ip();
    r["upnpIp"] = ip;
    json gw = json::array();
    for (auto &loc : upnp_search(ip)) {
        std::string ctrl, svc;
        bool ok = upnp_find_service(loc, ctrl, svc);
        gw.push_back({ {"location", loc}, {"wan", ok}, {"service", svc}, {"control", ctrl} });
    }
    r["upnpGateways"] = gw;
    r["gamePort"] = upnp_game_port();
    FILE *f = _wfopen(out, L"wb"); if (!f) return 1;
    std::string s = r.dump(2); fwrite(s.data(), 1, s.size(), f); fclose(f);
    return 0;
}
