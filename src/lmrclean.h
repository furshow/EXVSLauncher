// Global replay list cleaning, included from lmreplay.h.
//
// A match recorded with fewer than 4 humans can keep uninitialized memory in its empty player slots (m_IsHuman 6,
// m_ClassId 2624396752, m_PlayerLevel 32758). When a team's m_PlayerNo points at such a slot, LATEST REPLAYS
// (GLOBAL) draws its plate and the Live Monitor closes (2026-12-09, a friend's server). New servers leave those
// replays out; this also takes them out of the list an older server sends, so the LM never reaches one.
//
// The list is svd1 around the LM download format: u64 CRC-64, i32 zlib length, i16 0x389, i16 100, then zlib of
// the JSON. So this needs inflate (below, after zlib's puff) and writes the cleaned JSON back as stored (not
// compressed) deflate blocks, which every zlib reads.
#pragma once

struct LmrInflate {
    const unsigned char *in; size_t n, pos = 0;
    unsigned buf = 0; int cnt = 0; bool bad = false;
    std::string out;
    struct Huff { unsigned short count[16], sym[320]; };

    LmrInflate(const unsigned char *p, size_t len) : in(p), n(len) {}
    unsigned bits(int k) {
        unsigned v = buf;
        while (cnt < k) {
            if (pos >= n) { bad = true; return 0; }
            v |= (unsigned)in[pos++] << cnt; cnt += 8;
        }
        buf = v >> k; cnt -= k;
        return v & ((1u << k) - 1);
    }
    static void build(Huff &h, const unsigned char *len, int num) {
        memset(h.count, 0, sizeof(h.count));
        for (int i = 0; i < num; i++) h.count[len[i]]++;
        unsigned short offs[16]; offs[1] = 0;
        for (int l = 1; l < 15; l++) offs[l + 1] = offs[l] + h.count[l];
        for (int i = 0; i < num; i++) if (len[i]) h.sym[offs[len[i]]++] = (unsigned short)i;
    }
    int decode(const Huff &h) {
        int code = 0, first = 0, index = 0;
        for (int l = 1; l < 16; l++) {
            code |= (int)bits(1);
            if (bad) return -1;
            int c = h.count[l];
            if (code - c < first) return h.sym[index + (code - first)];
            index += c; first += c; first <<= 1; code <<= 1;
        }
        bad = true; return -1;
    }
    bool codes(const Huff &lit, const Huff &dst, size_t limit) {
        static const unsigned short lb[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
        static const unsigned char le[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
        static const unsigned short db[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
        static const unsigned char de[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
        for (;;) {
            int s = decode(lit);
            if (s < 0) return false;
            if (s < 256) { out.push_back((char)s); if (out.size() > limit) return false; continue; }
            if (s == 256) return true;
            s -= 257;
            if (s >= 29) return false;
            size_t len = lb[s] + bits(le[s]);
            int d = decode(dst);
            if (d < 0 || d >= 30) return false;
            size_t dist = db[d] + bits(de[d]);
            if (bad || dist > out.size() || out.size() + len > limit) return false;
            size_t from = out.size() - dist;
            for (size_t i = 0; i < len; i++) out.push_back(out[from + i]);
        }
    }
    bool run(size_t limit) {
        int last;
        do {
            last = (int)bits(1);
            int type = (int)bits(2);
            if (bad) return false;
            if (type == 0) {
                buf = 0; cnt = 0;
                if (pos + 4 > n) return false;
                unsigned len = in[pos] | in[pos + 1] << 8, nlen = in[pos + 2] | in[pos + 3] << 8;
                pos += 4;
                if (len != (~nlen & 0xffff) || pos + len > n || out.size() + len > limit) return false;
                out.append((const char *)in + pos, len); pos += len;
            } else if (type == 1) {
                static Huff lit, dst; static bool made = false;
                if (!made) {
                    unsigned char l[288];
                    for (int i = 0; i < 288; i++) l[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
                    build(lit, l, 288);
                    for (int i = 0; i < 30; i++) l[i] = 5;
                    build(dst, l, 30);
                    made = true;
                }
                if (!codes(lit, dst, limit)) return false;
            } else if (type == 2) {
                static const unsigned char order[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
                int nlit = (int)bits(5) + 257, ndst = (int)bits(5) + 1, ncode = (int)bits(4) + 4;
                if (bad || nlit > 286 || ndst > 30) return false;
                unsigned char l[320] = {0};
                for (int i = 0; i < ncode; i++) l[order[i]] = (unsigned char)bits(3);
                Huff cl, lit, dst;
                build(cl, l, 19);
                memset(l, 0, sizeof(l));
                for (int i = 0; i < nlit + ndst;) {
                    int s = decode(cl);
                    if (s < 0) return false;
                    if (s < 16) { l[i++] = (unsigned char)s; continue; }
                    int rep; unsigned char v = 0;
                    if (s == 16) { if (!i) return false; v = l[i - 1]; rep = 3 + (int)bits(2); }
                    else if (s == 17) rep = 3 + (int)bits(3);
                    else rep = 11 + (int)bits(7);
                    if (bad || i + rep > nlit + ndst) return false;
                    while (rep--) l[i++] = v;
                }
                if (!l[256]) return false;
                build(lit, l, nlit);
                build(dst, l + nlit, ndst);
                if (!codes(lit, dst, limit)) return false;
            } else return false;
        } while (!last);
        return true;
    }
};

// zlib stream -> bytes (false = not zlib or damaged)
static bool lmr_unzlib(const unsigned char *p, size_t n, std::string &out, size_t limit = 64u << 20) {
    if (n < 6 || (p[0] & 0x0f) != 8 || ((p[0] << 8) | p[1]) % 31 || (p[1] & 0x20)) return false;
    LmrInflate z(p + 2, n - 2);
    if (!z.run(limit)) return false;
    out.swap(z.out);
    return true;
}

// bytes -> zlib stream of stored blocks
static std::string lmr_zlib_stored(const std::string &d) {
    std::string o = "\x78\x01";
    size_t at = 0;
    do {
        size_t k = std::min<size_t>(65535, d.size() - at);
        bool last = at + k == d.size();
        unsigned short len = (unsigned short)k, nlen = (unsigned short)~len;
        o.push_back(last ? 1 : 0);
        o.append((const char *)&len, 2); o.append((const char *)&nlen, 2);
        o.append(d, at, k);
        at += k;
    } while (at < d.size());
    unsigned a = 1, b = 0;
    for (unsigned char c : d) { a = (a + c) % 65521; b = (b + a) % 65521; }
    unsigned ad = b << 16 | a;
    for (int i = 3; i >= 0; i--) o.push_back((char)(ad >> (i * 8)));
    return o;
}

// CRC-64 of the LM download format: ECMA poly reflected, init ~0, no final xor (EXVSServer LmReplay.Crc)
static unsigned long long lmr_crc64(const std::string &d) {
    static unsigned long long t[256]; static bool made = false;
    if (!made) {
        for (unsigned i = 0; i < 256; i++) {
            unsigned long long c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? (c >> 1) ^ 0xC96C5795D7870F42ULL : c >> 1;
            t[i] = c;
        }
        made = true;
    }
    unsigned long long c = ~0ULL;
    for (unsigned char b : d) c = (c >> 8) ^ t[(unsigned char)(c ^ b)];
    return c;
}

// a team never points at a player slot the game didn't fill (EXVSServer LmReplay.PlayersSound)
static bool lmr_players_sound(const json &st, const std::string &pre) {
    auto num = [&](const std::string &k, long long &v) {
        auto it = st.find(pre + k);
        if (it == st.end() || !it->is_object() || !it->contains("value") || !(*it)["value"].is_number_integer()) return false;
        v = (*it)["value"].get<long long>();
        return true;
    };
    bool seen[4] = {false, false, false, false};
    for (int t = 0; t < 2; t++) {
        int in_team = 0;
        for (int j = 0; j < 2; j++) {
            long long p;
            if (!num(".m_BattleInfo.m_TeamInfo.[" + std::to_string(t) + "].m_PlayerNo.[" + std::to_string(j) + "]", p)) return false;
            if (p == -1) continue;
            if (p < 0 || p > 3 || seen[p]) return false;
            seen[p] = true;
            std::string q = ".m_BattleInfo.m_PlayerInfo.[" + std::to_string(p) + "]";
            long long human, cls, lvl, awake, unit;
            if (!num(q + ".m_IsHuman", human) || !num(q + ".m_ClassId", cls) || !num(q + ".m_PlayerLevel", lvl)
                || !num(q + ".m_AwakingType", awake) || !num(q + ".m_CharacterNetowrkId", unit)) return false;
            if ((human != 0 && human != 1) || cls < 0 || cls >= 1000 || lvl < 0 || lvl >= 10000
                || awake < 0 || awake >= 100 || unit < 0 || unit >= 100000) return false;
            in_team++;
        }
        if (!in_team) return false;
    }
    return true;
}

// The svd1 replay_list.json without the replays a team of which points at a garbage slot. list is replaced only when
// one was dropped; dropped gets their .bin names. False = the list couldn't be read (it is then left as it came).
static bool lmr_clean_list(std::string &list, std::vector<std::string> &dropped, int *total = nullptr) {
    if (list.size() < 36 + 16 || list.compare(0, 4, "svd1") != 0) return false;
    const unsigned char *b = (const unsigned char *)list.data() + 36;
    int zlen; memcpy(&zlen, b + 8, 4);
    if (zlen <= 0 || (size_t)zlen > list.size() - 36 - 16) return false;
    std::string text;
    if (!lmr_unzlib(b + 16, (size_t)zlen, text)) return false;
    json j = json::parse(text, nullptr, false);
    if (!j.is_object() || !j.contains("storage") || !j["storage"].is_object()) return false;
    json &st = j["storage"];
    auto it = st.find(".list.m_FileList.size");
    if (it == st.end() || !it->is_object() || !(*it)["value"].is_number_integer()) return false;
    long long size = (*it)["value"].get<long long>();
    if (size < 0 || size > 100000) return false;
    if (total) *total = (int)size;

    // entries by index (the keys are flat: ".list.m_FileList.[i].<field>")
    std::vector<std::vector<std::pair<std::string, json>>> fields((size_t)size);
    json rest = json::object();
    const std::string head = ".list.m_FileList.[";
    for (auto &kv : st.items()) {
        const std::string &k = kv.key();
        size_t close;
        if (k.compare(0, head.size(), head) == 0 && (close = k.find(']', head.size())) != std::string::npos) {
            long long i = atoll(k.c_str() + head.size());
            if (i >= 0 && i < size) { fields[(size_t)i].push_back({k.substr(close + 1), kv.value()}); continue; }
        }
        rest[k] = kv.value();
    }
    std::vector<bool> drop((size_t)size, false);
    for (long long i = 0; i < size; i++) {
        std::string pre = head + std::to_string(i) + "]";
        if (lmr_players_sound(st, pre)) continue;
        drop[(size_t)i] = true;
        std::string name;   // m_FileName: base64 of "./29/replay_global/<name>" padded with zeros
        auto f = st.find(pre + ".m_FileName");
        if (f != st.end() && f->is_object() && (*f)["value"].is_string()) {
            std::string raw;   // base64 -> bytes
            unsigned acc = 0; int nb = 0;
            for (char c : (*f)["value"].get<std::string>()) {
                int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
                if (v < 0) continue;
                acc = acc << 6 | (unsigned)v; nb += 6;
                if (nb >= 8) { nb -= 8; raw.push_back((char)(acc >> nb & 0xff)); }
            }
            std::string path = raw.substr(0, strnlen(raw.c_str(), raw.size()));
            size_t sl = path.find_last_of('/');
            name = sl == std::string::npos ? path : path.substr(sl + 1);
        }
        dropped.push_back(name.empty() ? "entry " + std::to_string(i) : name);
    }
    if (dropped.empty()) return true;

    json ns = rest;
    long long n = 0;
    for (long long i = 0; i < size; i++) {
        if (drop[(size_t)i]) continue;
        std::string pre = head + std::to_string(n) + "]";
        for (auto &f : fields[(size_t)i]) ns[pre + f.first] = f.second;
        n++;
    }
    ns[".list.m_FileList.size"] = { {"type", 1}, {"value", n} };
    j["storage"] = ns;
    std::string z = lmr_zlib_stored(j.dump());
    std::string body(16, '\0');
    unsigned long long crc = lmr_crc64(z);
    int zl = (int)z.size(); short tag = 0x389, ver = 100;
    memcpy(&body[0], &crc, 8); memcpy(&body[8], &zl, 4); memcpy(&body[12], &tag, 2); memcpy(&body[14], &ver, 2);
    body += z;
    std::vector<unsigned char> h(list.begin(), list.begin() + 16), bv(body.begin(), body.end());
    unsigned long long bl = body.size(); memcpy(h.data() + 8, &bl, 8);
    unsigned char dg[20];
    if (!sha1_of(h, bv, dg)) return false;
    list.assign((const char *)h.data(), 16);
    list.append((const char *)dg, 20);
    list += body;
    return true;
}

// The "Clean bad replays" button (Settings > Gameplay > Replays): every 29\replay_*\replay_list.json (GLOBAL, STORE,
// tournament) loses the replays that close the LM. The list is kept first as replay_list.json.bak_badreplays. GLOBAL's .bin
// files go too (the server's copies); the other folders keep theirs (a player's own replays, never deleted).
// {ok, lists, dropped, files:[...]} or {ok:false, error}
static json lmreplay_clean_local(bool check_game) {
    if (check_game && game_running()) return { {"ok", false}, {"error", "Close the game and the Live Monitor first"} };
    std::wstring root = g_dir + L"29\\";
    json files = json::array();
    int lists = 0, bad = 0;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((root + L"replay_*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return { {"ok", true}, {"lists", 0}, {"dropped", 0}, {"files", files} };
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        std::wstring dir = root + fd.cFileName + L"\\", p = dir + L"replay_list.json";
        std::vector<unsigned char> f;
        if (!read_file(p, f)) continue;
        std::string list(f.begin(), f.end());
        std::vector<std::string> dropped;
        if (!lmr_clean_list(list, dropped)) { log_line("bad replays: couldn't read %s", narrow(p).c_str()); continue; }
        lists++;
        if (dropped.empty()) continue;
        std::string orig(f.begin(), f.end());
        if (!lmr_write(p + L".bak_badreplays", orig) || !lmr_write(p, list)) return { {"ok", false}, {"error", "Couldn't write 29\\" + narrow(fd.cFileName) + "\\replay_list.json"} };
        bool global = _wcsicmp(fd.cFileName, L"replay_global") == 0;
        for (const std::string &d : dropped) {
            if (global && lmr_name_ok(d)) DeleteFileW((dir + widen(d)).c_str());
            log_line("bad replays: left out %s of 29\%s", d.c_str(), narrow(fd.cFileName).c_str());
            files.push_back(narrow(fd.cFileName) + "/" + d);
            bad++;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    log_line("bad replays: %d list(s) checked, %d replay(s) left out", lists, bad);
    return { {"ok", true}, {"lists", lists}, {"dropped", bad}, {"files", files} };
}

// --lmreplay-clean <in replay_list.json> <out>: cleans a list file as a sync would, writes {total, dropped, crc_ok}
// next to out (out + ".txt")
static int lmreplay_clean_selftest(const wchar_t *in, const wchar_t *out) {
    std::vector<unsigned char> f;
    if (!read_file(in, f)) return 1;
    std::string list(f.begin(), f.end());
    bool crc_ok = false;
    if (list.size() > 52) {   // the server's CRC-64 matches ours: the header we write is the one the LM checks
        int zl; memcpy(&zl, list.data() + 44, 4);
        unsigned long long c; memcpy(&c, list.data() + 36, 8);
        crc_ok = zl > 0 && (size_t)zl <= list.size() - 52 && lmr_crc64(list.substr(52, (size_t)zl)) == c;
    }
    std::vector<std::string> dropped; int total = -1;
    bool ok = lmr_clean_list(list, dropped, &total);
    if (ok) lmr_write(out, list);
    json r = { {"ok", ok}, {"total", total}, {"dropped", dropped}, {"crc_ok", crc_ok} };
    std::string s = r.dump(2);
    if (FILE *o = _wfopen((std::wstring(out) + L".txt").c_str(), L"wb")) { fwrite(s.data(), 1, s.size(), o); fclose(o); }
    return ok ? 0 : 2;
}
