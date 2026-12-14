#pragma once
// One serial per PC. The serial of config.ini is the cabinet's identity in the card server's matchmaking and relay:
// two PCs with the same one (a game folder copied from a friend) break each other's online rooms. Before the game
// starts, the launcher sends
//   POST <card server>/ui/serial/claim  {"serial":"iyOx","machine":"<sha-256 hex>"}
// machine = SHA-256 of "exvs-serial|" + this PC's Windows MachineGuid (the id itself never leaves the PC). The first
// PC to claim a serial keeps it; another PC gets {"ok":true,"taken":true,"serial":"Xk2p"} and uses that one from
// now on. No answer, an old server (404) or anything else = keep the serial, start the game as always.

// SHA-256 hex of this PC's Windows id ("" = none could be read: then a random one, kept in EXVSLauncher.ini)
static std::string serial_machine_id() {
    std::string id;
    HKEY k;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Cryptography", 0, KEY_READ | KEY_WOW64_64KEY, &k) == ERROR_SUCCESS) {
        wchar_t buf[128]; DWORD sz = sizeof(buf), type = 0;
        if (RegQueryValueExW(k, L"MachineGuid", NULL, &type, (BYTE *)buf, &sz) == ERROR_SUCCESS && type == REG_SZ) {
            buf[127] = 0;
            id = narrow(buf);
        }
        RegCloseKey(k);
    }
    if (id.empty()) {
        Ini me(L"EXVSLauncher.ini");
        id = me.get("Serial", "Machine");
        if (id.empty()) {
            unsigned char rnd[16] = {};
            if (BCryptGenRandom(NULL, rnd, sizeof(rnd), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) return "";
            for (unsigned char b : rnd) { id += "0123456789abcdef"[b >> 4]; id += "0123456789abcdef"[b & 15]; }
            me.set("Serial", "Machine", id);
        }
    }
    std::string salted = "exvs-serial|" + id;
    return lite_sha256(salted.data(), salted.size());
}

// POST json -> HTTP status (0 = no answer), body
static int serial_post(const std::string &url_utf8, const std::string &body, std::string &resp) {
    std::wstring url = widen(url_utf8);
    wchar_t host[256] = L"", path[2048] = L"";
    URL_COMPONENTS uc = { sizeof(uc) };
    uc.lpszHostName = host; uc.dwHostNameLength = 256; uc.lpszUrlPath = path; uc.dwUrlPathLength = 2048;
    resp.clear();
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) return 0;
    LmrSession ses;
    if (!ses.s) return 0;
    WinHttpSetTimeouts(ses.s, 3000, 3000, 4000, 4000);   // the game waits for this: short
    int code = 0;
    HINTERNET c = WinHttpConnect(ses.s, host, uc.nPort, 0), r = NULL;
    if (c) r = WinHttpOpenRequest(c, L"POST", path[0] ? path : L"/", NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                  uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
    if (r && WinHttpSendRequest(r, L"Content-Type: application/json\r\n", (DWORD)-1, (void *)body.data(), (DWORD)body.size(), (DWORD)body.size(), 0) &&
        WinHttpReceiveResponse(r, NULL)) {
        DWORD st = 0, sz = sizeof(st);
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &st, &sz, WINHTTP_NO_HEADER_INDEX);
        code = (int)st;
        char buf[1024];
        for (DWORD n = 0; WinHttpReadData(r, buf, sizeof(buf), &n) && n && resp.size() < 4096;) resp.append(buf, n);
    }
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    return code;
}

static bool serial_shape_ok(const std::string &s) {
    if (s.size() != 4) return false;
    for (char ch : s) if (!isalnum((unsigned char)ch)) return false;
    return true;
}

// the new serial for this PC, "" = keep the one it has
static std::string serial_claim(const json &state) {
    const json &c = state["cfg"];
    std::string serial = js(c, "serial");
    if (!serial_shape_ok(serial)) return "";
    bool local = false;
    std::string base = card_url(js(c, "server"), &local);
    if (base.empty() || local) return "";   // a server on this PC only ever sees this PC
    while (!base.empty() && base.back() == '/') base.pop_back();
    std::string machine = serial_machine_id();
    if (machine.empty()) return "";
    std::string resp;
    int code = serial_post(base + "/ui/serial/claim", json({ {"serial", serial}, {"machine", machine} }).dump(), resp);
    if (code != 200) {
        if (code != 404) log_line("serial check: %s", code ? ("HTTP " + std::to_string(code)).c_str() : "no answer");
        return "";
    }
    json a = json::parse(resp, nullptr, false);
    if (!a.is_object() || !a.value("taken", false)) return "";
    std::string fresh = a.value("serial", "");
    return serial_shape_ok(fresh) && fresh != serial ? fresh : "";
}
