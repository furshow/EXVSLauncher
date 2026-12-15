// Global replay sync (Settings > Gameplay > Replays), included from main.cpp after cardserver.h.
//
// The game's Live Monitor fills REPLAY > GLOBAL by itself, but one replay per server request (about every 5 minutes).
// With the LM closed, this writes the whole list at once (the server's newest 300: the LM's GLOBAL
// list keeps 300) from the card server (Server-Infinite ClassRate, LmReplay.cs):
//   GET <server>/ui/lmreplay/sync      {id, files:[{name, size, url}], list}
//   each file  -> 29\replay_global\<name>   (svd1, as the game saves it; skipped when already there with that size)
//   list       -> 29\replay_global\replay_list.json   (the LM's own list file, built by the server)
//   id         -> 29\download\data.json, resource entry type 0 slot 0 (the last replay the LM got), so the LM then asks
//                 only for newer ones instead of downloading the same replays again
// Replays in 29\replay_global that the server no longer lists are removed (the folder mirrors the server's list).
// The address is lmnfig.ini's Server (the Live Monitor's), else the card settings. A server without the endpoint
// answers 404: nothing changes.
#pragma once

// one WinHTTP session for a whole sync: it keeps the connection open between the (up to 300) downloads
struct LmrSession {
    HINTERNET s = NULL;
    LmrSession() {
        s = WinHttpOpen((L"EXVS-Launcher/" + widen(VERSION)).c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, NULL, NULL, 0);
        if (!s) s = WinHttpOpen(L"EXVS-Launcher", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, NULL, NULL, 0);
        if (s) WinHttpSetTimeouts(s, 5000, 5000, 10000, 20000);
    }
    ~LmrSession() { if (s) WinHttpCloseHandle(s); }
};

// GET url -> HTTP status (0 = no answer, err says why), body
static int lmr_get(LmrSession &ses, const std::string &url_utf8, std::string &body, std::string &err, size_t limit = 16u << 20) {
    std::wstring url = widen(url_utf8);
    wchar_t host[256] = L"", path[2048] = L"", extra[2048] = L"";
    URL_COMPONENTS uc = { sizeof(uc) };
    uc.lpszHostName = host; uc.dwHostNameLength = 256; uc.lpszUrlPath = path; uc.dwUrlPathLength = 2048;
    uc.lpszExtraInfo = extra; uc.dwExtraInfoLength = 2048;
    body.clear();
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) { err = "bad address"; return 0; }
    std::wstring full = std::wstring(path[0] ? path : L"/") + extra;
    HINTERNET s = ses.s;
    if (!s) { err = "WinHTTP is not available"; return 0; }
    int code = 0;
    HINTERNET c = WinHttpConnect(s, host, uc.nPort, 0), r = NULL;
    if (c) r = WinHttpOpenRequest(c, L"GET", full.c_str(), NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                  uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
    if (r) {
        // the certificate is checked: these files go to the game (replays), so over https nobody in between may
        // swap them. A server with a self-signed certificate is reached with http:// instead.
        if (WinHttpSendRequest(r, L"Cache-Control: no-cache\r\n", (DWORD)-1, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(r, NULL)) {
            DWORD st = 0, sz = sizeof(st);
            WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &st, &sz, WINHTTP_NO_HEADER_INDEX);
            code = (int)st;
            std::vector<char> buf(1 << 16);
            for (;;) {
                DWORD n = 0;
                if (!WinHttpReadData(r, buf.data(), (DWORD)buf.size(), &n)) { err = "download interrupted"; code = 0; break; }
                if (!n) break;
                body.append(buf.data(), n);
                if (body.size() > limit) { err = "answer too big"; code = 0; break; }
            }
        } else {
            DWORD e = GetLastError();
            err = e == ERROR_WINHTTP_SECURE_FAILURE
                ? "the HTTPS certificate of " + narrow(host) + " is not valid (use http:// for a self-signed server)"
                : "no answer from " + narrow(host) + " (error " + std::to_string(e) + ")";
        }
    } else err = "can't reach " + narrow(host);
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    return code;
}

// "20261202_050746_00000000.bin": the only names written or removed
static bool lmr_name_ok(const std::string &n) {
    if (n.size() != 28) return false;
    for (int i = 0; i < 24; i++) {
        bool sep = i == 8 || i == 15;
        if (sep ? n[i] != '_' : !isdigit((unsigned char)n[i])) return false;
    }
    return n.compare(24, 4, ".bin") == 0;
}

static bool lmr_write(const std::wstring &dst, const std::string &data) {
    std::wstring tmp = dst + L".tmp";
    FILE *f = _wfopen(tmp.c_str(), L"wb"); if (!f) return false;
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    ok &= fclose(f) == 0;
    if (ok) ok = MoveFileExW(tmp.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
    if (!ok) DeleteFileW(tmp.c_str());
    return ok;
}

static bool lmr_svd1_ok(const std::string &d) {
    if (d.size() < 36 || d.compare(0, 4, "svd1") != 0) return false;
    unsigned long long len; memcpy(&len, d.data() + 8, 8);
    return len == d.size() - 36;
}

// 29\download\data.json: the replay resource entry (type 0, slot 0) gets this id; the other entries stay
static bool lmr_set_last_id(unsigned id) {
    std::wstring dir = g_dir + L"29\\download\\", p = dir + L"data.json";
    json j; std::vector<unsigned char> f;
    if (!read_svd1(p, j, f)) {   // none yet (LM never downloaded anything): a new one with just this entry
        j = { {"format_version", 1}, {"storage", { {".data.m_ResourceInfoList.size", { {"type", 1}, {"value", 0} }} }} };
        f.assign(16, 0); memcpy(f.data(), "svd1", 4); f[4] = 1;
    }
    json &st = j["storage"];
    const std::string pre = ".data.m_ResourceInfoList.[";
    auto val = [&](const std::string &k) { return st.contains(k) && st[k].is_object() && st[k]["value"].is_number() ? st[k]["value"].get<long long>() : -1; };
    long long n = val(".data.m_ResourceInfoList.size");
    if (n < 0) n = 0;
    long long at = -1;
    for (long long i = 0; i < n && at < 0; i++) {
        std::string e = pre + std::to_string(i) + "].";
        if (val(e + "m_ResrouceType") == 0 && val(e + "m_Slot") == 0) at = i;   // "Resrouce": the game's own spelling
    }
    if (at < 0) {   // add it
        at = n;
        std::string e = pre + std::to_string(at) + "].";
        st[e + "m_BeginTimePosix"] = { {"type", 4}, {"value", {0, 0}} };
        st[e + "m_EndTimePosix"] = { {"type", 4}, {"value", {0, 0}} };
        st[e + "m_IsReleaseFlag"] = { {"type", 2}, {"value", 0} };
        st[e + "m_ResrouceType"] = { {"type", 2}, {"value", 0} };
        st[e + "m_Slot"] = { {"type", 2}, {"value", 0} };
        st[".data.m_ResourceInfoList.size"] = { {"type", 1}, {"value", n + 1} };
    }
    st[pre + std::to_string(at) + "].m_ResourceId"] = { {"type", 4}, {"value", {id, 0}} };
    std::string nb = j.dump(2);
    std::vector<unsigned char> head(f.begin(), f.begin() + 16), bv(nb.begin(), nb.end());
    unsigned long long nl = nb.size(); memcpy(head.data() + 8, &nl, 8);
    unsigned char dg[20]; if (!sha1_of(head, bv, dg)) return false;
    CreateDirectoryW((g_dir + L"29").c_str(), NULL); CreateDirectoryW(dir.c_str(), NULL);
    std::string out((const char *)head.data(), 16); out.append((const char *)dg, 20); out += nb;
    return lmr_write(p, out);
}

#include "lmrclean.h"   // drops replays whose team points at a garbage player slot (they close the LM)

static std::string lmr_server() {
    std::string a = Ini(L"lmnfig.ini").get("config", "Server");
    if (trim(a).empty()) a = card_server_setting();
    bool local = false;
    std::string u = card_url(a, &local);
    while (!u.empty() && u.back() == '/') u.pop_back();
    return u;
}

// {ok, count, downloaded, removed, id} or {ok:false, error[, unsupported]}
static json lmreplay_sync(bool check_lm) {
    if (check_lm && lm_running()) return { {"ok", false}, {"error", "Close the Live Monitor before syncing its replays"} };
    std::string base = lmr_server();
    if (base.empty()) return { {"ok", false}, {"error", "No card server address set (Settings › Account)"} };
    std::string body, err;
    LmrSession ses;
    int code = lmr_get(ses, base + "/ui/lmreplay/sync", body, err, 1u << 20);
    if (code == 404) { log_line("global replays: the server has no replay sync"); return { {"ok", false}, {"unsupported", true}, {"error", "This card server doesn't offer Global replays yet"} }; }
    if (code != 200) { log_line("global replays: %s", code ? ("HTTP " + std::to_string(code)).c_str() : err.c_str()); return { {"ok", false}, {"error", "Couldn't get the replay list: " + (code ? "HTTP " + std::to_string(code) : err)} }; }
    json s = json::parse(body, nullptr, false);
    if (!s.is_object() || !s.contains("files") || !s["files"].is_array() || !s.contains("id") || !s["id"].is_number_unsigned())
        return { {"ok", false}, {"error", "Unexpected answer from the card server"} };
    unsigned id = s["id"].get<unsigned>();
    if (s["files"].empty() || !id) { log_line("global replays: the server has none"); return { {"ok", true}, {"count", 0}, {"downloaded", 0}, {"removed", 0}, {"id", 0} }; }

    std::wstring dir = g_dir + L"29\\replay_global\\";
    CreateDirectoryW((g_dir + L"29").c_str(), NULL); CreateDirectoryW(dir.c_str(), NULL);
    std::vector<std::string> keep;
    int got = 0;
    for (const json &f : s["files"]) {
        std::string name = f.is_object() ? f.value("name", "") : "", url = f.is_object() ? f.value("url", "") : "";
        long long size = f.is_object() && f.contains("size") && f["size"].is_number() ? f["size"].get<long long>() : -1;
        if (!lmr_name_ok(name) || url.empty() || url[0] != '/') continue;
        keep.push_back(name);
        std::wstring dst = dir + widen(name);
        WIN32_FILE_ATTRIBUTE_DATA fa = {};
        if (GetFileAttributesExW(dst.c_str(), GetFileExInfoStandard, &fa) && (((long long)fa.nFileSizeHigh << 32) | fa.nFileSizeLow) == size) continue;
        std::string data;
        int c = lmr_get(ses, base + url, data, err);
        if (c != 200 || !lmr_svd1_ok(data) || (size >= 0 && (long long)data.size() != size)) {
            log_line("global replays: %s failed (%s)", name.c_str(), c != 200 ? (c ? ("HTTP " + std::to_string(c)).c_str() : err.c_str()) : "bad file");
            return { {"ok", false}, {"error", "Couldn't download replay " + name} };
        }
        if (!lmr_write(dst, data)) return { {"ok", false}, {"error", "Couldn't write 29\\replay_global\\" + name} };
        got++;
    }
    std::string list;
    std::string lurl = s.value("list", "");
    int c = lurl.size() && lurl[0] == '/' ? lmr_get(ses, base + lurl, list, err) : 0;
    if (c != 200 || !lmr_svd1_ok(list)) return { {"ok", false}, {"error", "Couldn't download the replay list"} };
    std::vector<std::string> dropped;
    if (!lmr_clean_list(list, dropped)) log_line("global replays: couldn't read the list to check it, written as it came");
    for (const std::string &d : dropped) {   // their .bin goes too (the removal below takes what isn't kept)
        log_line("global replays: left out %s (a team points at a player slot with no valid data: it closes the LM)", d.c_str());
        keep.erase(std::remove(keep.begin(), keep.end(), d), keep.end());
    }
    if (!lmr_write(dir + L"replay_list.json", list)) return { {"ok", false}, {"error", "Couldn't write 29\\replay_global\\replay_list.json"} };

    int removed = 0;   // replays the server no longer lists
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"*.bin").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            std::string n = narrow(fd.cFileName);
            if (lmr_name_ok(n) && std::find(keep.begin(), keep.end(), n) == keep.end() && DeleteFileW((dir + fd.cFileName).c_str())) removed++;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    if (!lmr_set_last_id(id)) return { {"ok", false}, {"error", "Couldn't update 29\\download\\data.json"} };
    log_line("global replays: %d on the list, %d downloaded, %d removed, last id %u", (int)keep.size(), got, removed, id);
    return { {"ok", true}, {"count", (int)keep.size()}, {"downloaded", got}, {"removed", removed}, {"id", id} };
}

// M1kou's replay patch (Replay\, replay.h) has AutoRegisterReplayBins: on the LM it adds every .bin of every
// 29\replay_* folder that isn't listed to 29\replay_store\replay_list.json at startup, so with it the GLOBAL (and
// tournament) replays the LM downloads also show up in LATEST REPLAYS (STORE). The launcher's "Loose replays" setting
// (Launcher/RegisterLooseReplays, off by default) is written there on save and before Play starts the LM (the patch
// reads its ini once, at game start). Off, the store's own replays are still listed by the LM itself.
static void lmr_set_autoregister(bool on) {
    std::wstring ini = g_dir + L"Replay\\xinputPatchConfig.ini";
    if (!exists(ini) || (GetPrivateProfileIntW(L"Replay", L"AutoRegisterReplayBins", 0, ini.c_str()) != 0) == on) return;
    if (WritePrivateProfileStringW(L"Replay", L"AutoRegisterReplayBins", on ? L"1" : L"0", ini.c_str()))
        log_line("replay patch: AutoRegisterReplayBins %s", on ? "on" : "off");
}

// --lmreplay-test <game dir> <out.json>: one sync (lmnfig.ini's server), no window
static int lmreplay_selftest(const wchar_t *dir, const wchar_t *out) {
    init_dir(dir);
    json r = lmreplay_sync(false);   // the test folder is not the running game's
    FILE *f = _wfopen(out, L"wb"); if (!f) return 1;
    std::string s = r.dump(2); fwrite(s.data(), 1, s.size(), f); fclose(f);
    return 0;
}
