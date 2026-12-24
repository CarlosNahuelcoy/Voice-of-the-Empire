// Technologies for the adviser's briefing. In Stellaris nobody can order a given technology: each area
// (physics, society, engineering) offers a few cards, drawn among those whose prerequisites are done and
// whose tier is open. The tree is read from the game's own files, so the way to a technology is worked
// out here and not left to what the AI remembers. Included by vote_brain.cpp; used with g_repMx held.
#pragma once
struct Tech {
    std::string area, category;
    int tier = 0;
    bool rare = false, dangerous = false, repeatable = false, never = false;   // never: not drawn, comes from events or debris
    std::vector<std::vector<std::string>> needs;   // all of them; inside each, any one is enough
};
static std::map<std::string, Tech> g_tech;
static std::map<int, int> g_tierNeeds;       // tier -> technologies of the tier below needed to open it, in the same area
struct TechState { bool full = false; std::set<std::string> known, blocked, building, buildingBlocked, offered; };
static TechState g_ts;

static std::vector<std::string> Tokens(const std::string& s) {
    std::vector<std::string> v; std::string cur; bool q = false, c = false;
    auto put = [&] { if (!cur.empty()) { v.push_back(cur); cur.clear(); } };
    for (char ch : s) {
        if (c) { if (ch == '\n') c = false; continue; }
        if (ch == '"') { q = !q; continue; }
        if (!q && ch == '#') { put(); c = true; continue; }
        if (!q && (ch == '{' || ch == '}' || ch == '=')) { put(); v.push_back(std::string(1, ch)); continue; }
        if (!q && (unsigned char)ch <= ' ') { put(); continue; }
        cur += ch;
    }
    put(); return v;
}

static void LoadTechnologies() {
    std::map<std::string, Tech> all; std::map<std::string, std::string> vars; std::vector<std::vector<std::string>> files;
    auto each = [&](const std::wstring& dir, bool keep) {
        WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((dir + L"\\*.txt").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) return;
        do {
            auto t = Tokens(ReadFileUtf8(dir + L"\\" + fd.cFileName));
            for (size_t i = 0; i + 2 < t.size(); ++i) if (t[i][0] == '@' && t[i + 1] == "=") vars[t[i]] = t[i + 2];
            if (keep) files.push_back(std::move(t));
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    };
    each(GameDir() + L"\\common\\scripted_variables", false);
    each(GameDir() + L"\\common\\technology", true);
    auto value = [&](const std::string& s) { auto it = vars.find(s); return it == vars.end() ? s : it->second; };
    for (auto& t : files) {
        int depth = 0; std::string key; Tech cur;
        for (size_t i = 0; i < t.size(); ++i) {
            if (t[i] == "{") { ++depth; continue; }
            if (t[i] == "}") { if (--depth == 0 && !key.empty()) { all[key] = cur; key.clear(); } continue; }
            if (i + 2 >= t.size() || t[i + 1] != "=") continue;
            const std::string& k = t[i]; const std::string& v = t[i + 2];
            if (depth == 0) { if (v == "{" && k[0] != '@') { key = k; cur = Tech(); } continue; }
            if (depth != 1) continue;
            if (k == "area") cur.area = v;
            else if (k == "tier") cur.tier = atoi(value(v).c_str());
            else if (k == "is_rare") cur.rare = v == "yes";
            else if (k == "is_dangerous") cur.dangerous = v == "yes";
            else if (k == "levels") cur.repeatable = true;
            else if (k == "weight") cur.never = v != "{" && atof(value(v).c_str()) == 0;
            else if (k == "category" && v == "{" && i + 3 < t.size()) cur.category = t[i + 3];
            else if (k == "prerequisites" && v == "{") {
                size_t j = i + 3; int d = 1; bool any = false;
                for (; j < t.size() && d > 0; ++j) {
                    if (t[j] == "OR") { any = true; cur.needs.push_back({}); }
                    else if (t[j] == "{") ++d;
                    else if (t[j] == "}") { --d; any = false; }
                    else if (t[j] != "=" && t[j] != "AND") { if (any) cur.needs.back().push_back(t[j]); else cur.needs.push_back({ t[j] }); }
                }
                i = j - 1; continue;   // the closing brace is already read
            }
        }
    }
    auto tiers = Tokens(ReadFileUtf8(GameDir() + L"\\common\\technology\\tier\\00_tier.txt"));
    int depth = 0, tier = -1; std::map<int, int> needs;
    for (size_t i = 0; i < tiers.size(); ++i) {
        if (tiers[i] == "{") ++depth; else if (tiers[i] == "}") --depth;
        else if (depth == 0 && tiers[i] != "=") tier = atoi(tiers[i].c_str());
        else if (depth == 1 && tiers[i] == "previously_unlocked" && i + 2 < tiers.size()) needs[tier] = atoi(tiers[i + 2].c_str());
    }
    std::lock_guard<std::mutex> l(g_repMx);
    g_tech.swap(all); g_tierNeeds.swap(needs);
    Log("Tecnologías: %zu leídas del juego.", g_tech.size());
}

// The name on the card, as the ruler sees it, with the English one that AI models know.
static std::string TechName(const std::string& key) {
    std::string own = Loc(key), en = LocEnName(key);
    if (own.empty() || own.find('$') != std::string::npos || own == en) return en;
    return own + " [" + en + "]";
}
static int TechsOf(const std::string& area, int tier) {
    int n = 0;
    for (auto& k : g_ts.known) { auto it = g_tech.find(k); if (it != g_tech.end() && it->second.area == area && it->second.tier == tier) ++n; }
    return n;
}
// How many technologies of the tier below are still missing to open `tier` in this area.
static int TierGap(const std::string& area, int tier) {
    int gap = 0;
    for (int t = 1; t <= tier; ++t) { auto n = g_tierNeeds.find(t); if (n != g_tierNeeds.end()) gap = std::max(gap, t == tier || gap ? n->second - TechsOf(area, t - 1) : 0); }
    return std::max(0, gap);
}

// What is missing to reach `key`, in order, itself included. Of several ways, the shortest one open to this empire.
static bool TechWay(const std::string& key, std::vector<std::string>& way, int depth = 0) {
    if (g_ts.known.count(key) || std::find(way.begin(), way.end(), key) != way.end()) return true;
    if (g_ts.offered.count(key)) { way.push_back(key); return true; }   // debris and events offer cards out of turn
    auto it = g_tech.find(key);
    if (it == g_tech.end() || g_ts.blocked.count(key) || depth > 24) return false;
    for (auto& any : it->second.needs) {
        std::vector<std::string> best; bool found = false;
        for (auto& one : any) {
            std::vector<std::string> w = way;
            if (TechWay(one, w, depth + 1) && (!found || w.size() < best.size())) { best = w; found = true; }
        }
        if (!found) return false;
        way = best;
    }
    way.push_back(key); return true;
}

static std::string TechStatus(const std::string& key, const std::vector<std::string>& now) {
    if (std::find(now.begin(), now.end(), key) != now.end()) return "being researched";
    if (g_ts.offered.count(key)) return "ON OFFER NOW";
    const Tech& t = g_tech[key];
    if (t.never) return "never drawn: only from events, debris or special projects";
    int gap = TierGap(t.area, t.tier);
    if (gap) return t.area + " tier " + std::to_string(t.tier) + " still closed, " + std::to_string(gap) + " more of tier " + std::to_string(t.tier - 1) + " needed";
    return t.area + " tier " + std::to_string(t.tier) + ", tier already open" + (t.rare ? ", rare card" : "");
}

static std::string TechLine(const std::string& key, const std::vector<std::string>& now) {
    std::vector<std::string> way;
    if (!TechWay(key, way)) return TechName(key) + ": not open to our kind of empire";
    if (way.empty()) return TechName(key) + ": already researched";
    std::string r = TechName(key) + " (" + TechStatus(key, now) + ")";
    if (way.size() > 1) {
        std::vector<std::string> v;
        for (size_t i = 0; i + 1 < way.size(); ++i) v.push_back(TechName(way[i]) + " (" + TechStatus(way[i], now) + ")");
        r += "; first, in this order: " + Join(v, " > ");
    }
    return r;
}

// Does the question name it? Plural endings are left out ("acorazado" / "Acorazados").
static size_t NamedIn(const std::string& q, const std::string& name) {
    std::string n = Lower(name);
    if (n.find('$') != std::string::npos) return 0;
    if (n.size() > 6 && n.back() == 's') n.pop_back();
    return n.size() >= 5 && q.find(n) != std::string::npos ? n.size() : 0;
}

static std::string RenderResearch(const std::vector<std::string>& now, const std::string& q) {
    if (g_tech.empty()) return "";
    std::string r;
    for (const char* area : { "physics", "society", "engineering" }) {
        std::vector<std::string> cur, cards;
        for (auto& k : now) if (g_tech.count(k) && g_tech[k].area == area) cur.push_back(TechName(k));
        for (auto& k : g_ts.offered) if (g_tech.count(k) && g_tech[k].area == area && std::find(now.begin(), now.end(), k) == now.end())
            cards.push_back(TechName(k) + " (tier " + std::to_string(g_tech[k].tier) + (g_tech[k].rare ? ", rare)" : ")") + (g_tech[k].dangerous ? " (DANGEROUS)" : ""));
        r += std::string("- ") + area + ": researching " + (cur.empty() ? "NOTHING, the area is idle and the ruler must choose a card" : Join(cur));
        if (!cards.empty()) r += "; other cards on offer now: " + Join(cards);
        if (g_ts.full) {
            int open = 1; while (open < 5 && !TierGap(area, open + 1)) ++open;
            r += "; open up to tier " + std::to_string(open);
            if (open < 5) r += " (tier " + std::to_string(open + 1) + " after " + std::to_string(TierGap(area, open + 1)) + " more of tier " + std::to_string(open) + ")";
        }
        r += "\n";
    }
    if (!g_ts.full) return "RESEARCH:\n" + r;
    // The next step of each long road, so that advice can aim at it.
    static const std::vector<std::pair<const char*, std::vector<const char*>>> roads = {
        { "bigger ships", { "tech_destroyers", "tech_cruisers", "tech_battleships", "tech_titans" } },
        { "bigger living ships", { "tech_weavers", "tech_harbingers", "tech_stingers" } },
        { "stronger starbases", { "tech_starbase_2", "tech_starbase_3", "tech_starbase_4", "tech_starbase_5" } },
        { "more naval capacity", { "tech_doctrine_navy_size_1", "tech_doctrine_navy_size_2", "tech_doctrine_navy_size_3", "tech_doctrine_navy_size_4" } },
        { "armour", { "tech_ship_armor_2", "tech_ship_armor_3", "tech_ship_armor_4", "tech_ship_armor_5" } },
        { "shields", { "tech_shields_1", "tech_shields_2", "tech_shields_3", "tech_shields_4", "tech_shields_5" } },
        { "energy weapons", { "tech_lasers_2", "tech_lasers_3", "tech_lasers_4", "tech_lasers_5" } },
        { "kinetic weapons", { "tech_mass_drivers_2", "tech_mass_drivers_3", "tech_mass_drivers_4", "tech_mass_drivers_5" } },
        { "more alloys", { "tech_alloys_1", "tech_alloys_2" } },
        { "more minerals", { "tech_mineral_purification_1", "tech_mineral_purification_2" } },
        { "better laboratories", { "tech_basic_science_lab_1", "tech_basic_science_lab_2", "tech_basic_science_lab_3" } },
        { "settling and improving worlds", { "tech_colonization_1", "tech_colonization_2", "tech_colonization_3", "tech_colonization_4", "tech_colonization_5" } },
        { "better colony capitals", { "tech_colonial_centralization" } },
        { "a third civic", { "tech_galactic_administration" } },
        { "robot workers", { "tech_robotic_workers", "tech_droid_workers", "tech_synthetic_workers" } },
        { "changing species' genes", { "tech_gene_tailoring" } },
        { "psionics", { "tech_psionic_theory" } },
        { "implants", { "tech_integrated_cybernetics" } },
        { "federations", { "tech_federation_code" } },
        { "terraforming", { "tech_terrestrial_sculpting", "tech_ecological_adaptation" } },
        { "one more card per draw", { "tech_self_aware_logic" } },
        { "habitats", { "tech_habitat_1" } },
        { "travel", { "tech_hyper_drive_2", "tech_hyper_drive_3", "tech_gateway_activation", "tech_jump_drive_1" } },
        { "megastructures", { "tech_mega_engineering" } },
    };
    std::set<std::string> told;
    std::string named;
    if (!q.empty()) {
        std::vector<std::pair<size_t, std::string>> hit;
        for (auto& t : g_tech) if (!t.second.repeatable) if (size_t n = std::max(NamedIn(q, Loc(t.first)), NamedIn(q, LocEn(t.first)))) hit.push_back({ n, t.first });
        std::sort(hit.begin(), hit.end(), [](auto& a, auto& b) { return a.first > b.first; });
        for (size_t i = 0; i < hit.size() && i < 4; ++i) { named += "- " + TechLine(hit[i].second, now) + "\n"; told.insert(hit[i].second); }
    }
    r += std::string("Researched so far: ") + std::to_string(g_ts.known.size()) + " technologies.\n";
    if (!named.empty()) r += "THE RULER NAMES these technologies; what is missing for each:\n" + named;
    r += "Next step on each road:\n";
    for (auto& road : roads) for (auto k : road.second) {
        if (g_ts.known.count(k) || g_ts.blocked.count(k) || !g_tech.count(k)) { if (g_ts.blocked.count(k)) break; continue; }
        std::vector<std::string> way;
        if (!told.count(k) && TechWay(k, way) && way.size() <= 7) r += std::string("- ") + road.first + ": " + TechLine(k, now) + "\n";
        break;
    }
    return "RESEARCH (names as the ruler sees them [English]):\n" + r;
}

static bool TechReportLine(const std::string& kind, const std::string& a) {
    if (kind == "rep_topt") { g_ts.offered.insert(a); return true; }
    if (kind == "rep_tbegin") { g_ts.building.clear(); g_ts.buildingBlocked.clear(); return true; }
    if (kind == "rep_tknown") { g_ts.building.insert(a); return true; }
    if (kind == "rep_tnever") { g_ts.buildingBlocked.insert(a); return true; }
    if (kind == "rep_tend") { g_ts.known.swap(g_ts.building); g_ts.blocked.swap(g_ts.buildingBlocked); g_ts.full = true; return true; }
    return false;
}
