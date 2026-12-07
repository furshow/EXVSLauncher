// Card profiles and card server list (Settings > Account, Play page).
//
// The card in use stays where SnowLauncher keeps it (SnowLauncher.ini [Game_Config] ChipId / AccessCode / Server),
// and Play still writes card.ini / config.ini from those keys. These lists only remember the other cards and
// servers, in EXVSLauncher.ini:
//   [Cards]   Count, Selected (0-based), Name<n>, ChipId<n>, AccessCode<n>   (n = 1..Count)
//   [Servers] Count, Selected, Name<n>, Address<n>
// When there is no list yet (first start after the update, or SnowLauncher only), the current card and server
// become the first entry. The selected entry always follows the card / server in use, so editing them in
// SnowLauncher or in the Account rows updates it.
#pragma once

static bool profile_is_local(const std::string &addr) {
    std::string a = addr;
    for (auto &ch : a) ch = (char)tolower((unsigned char)ch);
    return a.find("127.0.0.1") != std::string::npos || a.find("localhost") != std::string::npos;
}

static json profiles_read(const Ini &me, const char *sec, std::initializer_list<const char *> keys) {
    json list = json::array();
    int n = me.geti(sec, "Count", 0);
    for (int i = 1; i <= n && i <= 200; i++) {
        json e = json::object();
        for (const char *k : keys) e[k] = me.get(sec, (std::string(k) + std::to_string(i)).c_str());
        list.push_back(e);
    }
    return list;
}

static void profiles_write(const Ini &me, const char *sec, const json &list, int sel, std::initializer_list<const char *> keys) {
    WritePrivateProfileStringA(sec, NULL, NULL, narrow(me.path, CP_ACP).c_str());   // drop the old entries
    me.set(sec, "Count", std::to_string(list.size()));
    me.set(sec, "Selected", std::to_string(sel));
    int i = 1;
    for (const auto &e : list) {
        for (const char *k : keys) me.set(sec, (std::string(k) + std::to_string(i)).c_str(), js(e, k));
        i++;
    }
}

// State for the UI: { cards: [{Name, ChipId, AccessCode}], card: sel, servers: [{Name, Address}], server: sel }
static json profiles_get_state(const json &cfg) {
    Ini me(L"EXVSLauncher.ini");
    json cards = profiles_read(me, "Cards", { "Name", "ChipId", "AccessCode" });
    json servers = profiles_read(me, "Servers", { "Name", "Address" });
    int cs = me.geti("Cards", "Selected", 0), ss = me.geti("Servers", "Selected", 0);
    std::string chip = js(cfg, "chipId"), code = js(cfg, "accessCode"), addr = js(cfg, "server");
    if (cards.empty()) { cards.push_back({ {"Name", chip.empty() ? "Card 1" : chip}, {"ChipId", chip}, {"AccessCode", code} }); cs = 0; }
    if (servers.empty()) {   // named after its host: "https://card.example.com/" -> "card.example.com"
        std::string host = addr;
        size_t k = host.find("://"); if (k != std::string::npos) host = host.substr(k + 3);
        while (!host.empty() && host.back() == '/') host.pop_back();
        servers.push_back({ {"Name", profile_is_local(addr) ? "Local" : host.empty() ? "Server 1" : host}, {"Address", addr} }); ss = 0;
    }
    if (cs < 0 || cs >= (int)cards.size()) cs = 0;
    if (ss < 0 || ss >= (int)servers.size()) ss = 0;
    // the card / server in use wins (it may have been changed in SnowLauncher)
    cards[cs]["ChipId"] = chip; cards[cs]["AccessCode"] = code;
    servers[ss]["Address"] = addr;
    return { {"cards", cards}, {"card", cs}, {"servers", servers}, {"server", ss} };
}

static void profiles_save_state(const json &p, const json &cfg) {
    if (!p.is_object() || !p.contains("cards") || !p["cards"].is_array() || !p.contains("servers") || !p["servers"].is_array()) return;
    json cards = p["cards"], servers = p["servers"];
    if (cards.empty() || servers.empty()) return;   // the UI never deletes the last one
    int cs = ji(p, "card", 0), ss = ji(p, "server", 0);
    if (cs < 0 || cs >= (int)cards.size()) cs = 0;
    if (ss < 0 || ss >= (int)servers.size()) ss = 0;
    cards[cs]["ChipId"] = js(cfg, "chipId"); cards[cs]["AccessCode"] = js(cfg, "accessCode");
    servers[ss]["Address"] = js(cfg, "server");
    Ini me(L"EXVSLauncher.ini");
    profiles_write(me, "Cards", cards, cs, { "Name", "ChipId", "AccessCode" });
    profiles_write(me, "Servers", servers, ss, { "Name", "Address" });
}

// --profiles-test <game dir> <out.json>: migration from a single card/server, then a 2-entry round trip, no window
static int profiles_selftest(const wchar_t *dir, const wchar_t *out) {
    init_dir(dir);
    json r;
    json st = get_state();
    r["migrated"] = st["profiles"];
    // add a second card and server, select them, save like the UI does
    json p = st["profiles"];
    p["cards"].push_back({ {"Name", "Alt"}, {"ChipId", "AltChip"}, {"AccessCode", "1234"} });
    p["servers"].push_back({ {"Name", "Friends"}, {"Address", "example.net:5000"} });
    p["card"] = 1; p["server"] = 1;
    st["profiles"] = p;
    st["cfg"]["chipId"] = "AltChip"; st["cfg"]["accessCode"] = "1234"; st["cfg"]["server"] = "example.net:5000";
    save_state(st);
    write_game_files(get_state());
    json back = get_state();
    r["reloaded"] = back["profiles"];
    r["cfg"] = { {"chipId", back["cfg"]["chipId"]}, {"accessCode", back["cfg"]["accessCode"]}, {"server", back["cfg"]["server"]} };
    Ini card(L"card.ini"), cfgi(L"config.ini");
    r["cardIni"] = { {"chipId", card.get("card", "chipId")}, {"accessCode", card.get("card", "accessCode")} };
    r["configServer"] = cfgi.get("config", "Server");
    r["ok"] = back["profiles"]["cards"].size() == 2 && back["profiles"]["card"] == 1 && back["profiles"]["server"] == 1 &&
              r["cardIni"]["chipId"] == "AltChip" && r["configServer"] == "example.net:5000";
    FILE *f = _wfopen(out, L"wb");
    if (!f) return 2;
    std::string txt = r.dump(2); fwrite(txt.data(), 1, txt.size(), f); fclose(f);
    return r["ok"].get<bool>() ? 0 : 1;
}
