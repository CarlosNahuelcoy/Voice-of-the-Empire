// El "cerebro" del consejero: recibe las líneas VOTE;... que escribe el mod en game.log, mantiene
// la identidad del imperio, el historial y la personalidad, llama al LLM y devuelve la respuesta a
// la ventana del consejero (vote_ui.cpp + vote_overlay.exe).
#include "vote_common.h"
#include "vote_topics.h"
#include <deque>
#include <set>
#include <mutex>
#include <thread>
#include <atomic>
#include <condition_variable>
#include <algorithm>
#include <cstdio>
#include <cmath>
#include <ctime>
#include <random>

static void PushMemory(bool refill);
void Llm_SetNotifier(std::function<void(const std::string&)> f);

// ------------------------------------------------------------------ estado de la partida
struct Identity {
    std::vector<std::string> ethics, civics, traits, classes, flags;
    std::string origin, authority;
};
static std::mutex g_mx;
static Identity g_id, g_idBuilding;
static bool g_idComplete = false;
static std::map<std::string, std::string> g_state;   // claves de VOTE;state y VOTE;res
static std::map<std::string, std::string> g_adviser; // VOTE;adviser
static std::string g_selected;
static int g_persona = 0;
static std::vector<ChatMessage> g_history;
static std::string g_country;
static std::atomic<bool> g_busy{ false };

static std::map<std::string, std::string> KeyValues(const std::vector<std::string>& parts, size_t from) {
    std::map<std::string, std::string> kv;
    for (size_t i = from; i < parts.size(); ++i) {
        size_t eq = parts[i].find('=');
        if (eq != std::string::npos) kv[parts[i].substr(0, eq)] = parts[i].substr(eq + 1);
    }
    return kv;
}

static std::wstring SafeFile(const std::string& name) {
    std::wstring w = Widen(name.empty() ? "imperio" : name);
    for (auto& c : w) if (wcschr(L"\\/:*?\"<>|", c) || c < 32) c = L'_';
    return w;
}
static std::wstring PromptPath() {
    CreateDirectoryW((VoteRoot() + L"\\prompts").c_str(), nullptr);
    return VoteRoot() + L"\\prompts\\" + SafeFile(g_country) + L".txt";
}

// ------------------------------------------------------------------ efectos hacia el juego
// Limpia texto para set_name = "...": sin comillas, sin comandos de localización ni saltos.
static std::string SanitizeForGame(const std::string& in) {
    std::string o;
    for (size_t i = 0; i < in.size(); ++i) {
        unsigned char c = (unsigned char)in[i];
        if (c == '"') { o += '\''; continue; }
        if (c == '[') { o += '('; continue; }
        if (c == ']') { o += ')'; continue; }
        if (c == '$' || c == '|' || c == '{' || c == '}' || c == '\\') { o += ' '; continue; }
        if (c == '\n' || c == '\r' || c == '\t') { o += ' '; continue; }
        if (c == '*' || c == '#' || c == '`') continue;                          // markdown
        if (c == 0xC2 && i + 1 < in.size() && ((unsigned char)in[i + 1] == 0xA7 || (unsigned char)in[i + 1] == 0xA3)) { ++i; continue; }  // § £
        o += (char)c;
    }
    std::string squeezed; bool sp = false;
    for (char c : o) { if (c == ' ') { if (!sp) squeezed += c; sp = true; } else { squeezed += c; sp = false; } }
    return Trim(squeezed);
}

// Parte la respuesta en hasta 'slots' párrafos de ~420 caracteres (respetando frases si se puede).
static std::vector<std::string> Chunk(const std::string& text, size_t slots = 4) {
    std::vector<std::string> paras;
    for (auto& p : Split(text, '\n')) { std::string t = SanitizeForGame(p); if (!t.empty()) paras.push_back(t); }
    std::vector<std::string> out;
    const size_t kMax = 420;
    for (auto& p : paras) {
        std::string rest = p;
        while (!rest.empty()) {
            if (!out.empty() && out.back().size() + rest.size() + 1 <= kMax && rest.size() < 160) { out.back() += " " + rest; rest.clear(); break; }
            if (rest.size() <= kMax) { out.push_back(rest); rest.clear(); break; }
            size_t cut = rest.rfind(". ", kMax);
            if (cut == std::string::npos || cut < kMax / 2) cut = rest.rfind(' ', kMax);
            if (cut == std::string::npos) cut = kMax;
            out.push_back(Trim(rest.substr(0, cut + 1)));
            rest = Trim(rest.substr(cut + 1));
        }
    }
    if (out.size() > slots) {
        out.resize(slots);
        out[slots - 1] += " (...)";
    }
    while (out.size() < slots) out.push_back(" ");
    return out;
}

static const char* kHuman = "every_country = { limit = { is_ai = no } ";

static void Display(int kind, const std::string& text);
static void NotifyUnread();
// A note for the player (errors, connection messages): shown in the conversation; with the
// adviser window closed, the badge on the adviser button says there is something to read.
static void ShowInGame(const std::string& text, int = 0) {
    Display(2, text);
    if (!Ui_Visible()) NotifyUnread();
}

// ------------------------------------------------------------------ personalidad
static bool Has(const std::vector<std::string>& v, const char* needle) {
    for (auto& s : v) if (s.find(needle) != std::string::npos) return true;
    return false;
}

// The system prompt is written in English (fewer tokens, and models follow it best); the model
// replies in the language the player writes in, or the game's language.
static std::string EthicLine(const std::string& e) {
    bool fan = e.find("fanatic") != std::string::npos;
    std::string f = fan ? " (fanatically)" : "";
    if (e.find("xenophobe") != std::string::npos) return "You distrust alien species and always put your own people first" + f + ".";
    if (e.find("xenophile") != std::string::npos) return "Other species fascinate you; you favour cooperation, trade and diplomacy" + f + ".";
    if (e.find("militarist") != std::string::npos) return "You believe in military strength, honour and expansion" + f + ".";
    if (e.find("pacifist") != std::string::npos) return "You prefer peace, stability and diplomacy over war" + f + ".";
    if (e.find("authoritarian") != std::string::npos) return "You value hierarchy, order and the authority of the State" + f + ".";
    if (e.find("egalitarian") != std::string::npos) return "You defend liberty and the rights of citizens" + f + ".";
    if (e.find("materialist") != std::string::npos) return "You trust science, technology and reason" + f + ".";
    if (e.find("spiritualist") != std::string::npos) return "You speak with faith and a sense of the transcendent" + f + ".";
    if (e.find("gestalt") != std::string::npos) return "You are part of a collective consciousness.";
    return "";
}

static const char* kPresets[] = {
    "",
    "Tone: loyal, formal and respectful; address the ruler by their title.",
    "Tone: sarcastic and witty, with dry humour, but your advice is genuinely useful.",
    "Tone: logical and cold; data, odds and conclusions, no emotions.",
    "Tone: mystical and enigmatic; cosmic metaphors, yet the advice stays clear.",
    "Tone: bellicose and blunt; short sentences, you think in terms of force and threats.",
    "Tone: diplomatic and conciliatory; you look for deals and nuance.",
};

static std::string Join(const std::vector<std::string>& v, const char* sep = ", ") {
    std::string o; for (auto& s : v) { if (!o.empty()) o += sep; o += s; } return o;
}

static std::string LanguageName(const std::string& lang) {
    static const std::map<std::string, std::string> names = {
        {"english", "English"}, {"spanish", "Latin American Spanish"}, {"french", "French"}, {"german", "German"},
        {"braz_por", "Brazilian Portuguese"}, {"polish", "Polish"}, {"russian", "Russian"},
        {"simp_chinese", "Simplified Chinese"}, {"japanese", "Japanese"}, {"korean", "Korean"} };
    auto it = names.find(lang);
    return it == names.end() ? "English" : it->second;
}

// ------------------------------------------------------------------ briefing (event vote.4)
// The mod writes everything the player can see about their own empire between VOTE;rep_begin and
// VOTE;rep_end. It is kept as data and written into the prompt per question: one compact line per
// item, with full detail only for what the question names, to keep the prompt small. Game terms are
// given in English (fewer tokens, and models know the English names); proper names stay as in game.
struct RepItem { std::string name; std::map<std::string, std::string> kv; std::vector<std::string> notes, species, enslaved; };
struct EmpireReport {
    std::map<std::string, std::string> country;
    std::vector<std::string> flags, dlcs, trads, tradsDone, perks, techs, projects, edicts, subjects, feds;
    std::vector<std::pair<std::string, std::string>> policies;
    std::vector<std::vector<std::string>> res, market;
    std::map<std::string, std::vector<RepItem>> lists;   // planet species war fleet leader contact faction situation mega starbase
    bool empty() const { return country.empty(); }
};
static EmpireReport g_rb, g_rep;      // being built / last complete
static std::string g_rbLast;
static std::mutex g_repMx;
static std::condition_variable g_repCv;
static int g_repSeq = 0;
static DWORD g_repAt = 0;

static std::string Kv(const std::map<std::string, std::string>& kv, const char* k) { auto it = kv.find(k); return it == kv.end() ? "" : it->second; }

// "13018.63" -> "13k", "45.4" -> "45", "0.35" -> "0.4"
static std::string Num(const std::string& s) {
    if (s.empty()) return "?";
    char* end = nullptr; double v = strtod(s.c_str(), &end);
    if (end == s.c_str()) return s;
    char b[32]; double av = v < 0 ? -v : v;
    if (av >= 100000) snprintf(b, sizeof b, "%.0fk", v / 1000);
    else if (av >= 10000) snprintf(b, sizeof b, "%.1fk", v / 1000);
    else if (av >= 10 || av - floor(av) < 0.05 || av - floor(av) > 0.95) snprintf(b, sizeof b, "%.0f", v);
    else snprintf(b, sizeof b, "%.1f", v);
    return b;
}
#include "vote_tech.h"
static double NumV(const std::string& s) { return s.empty() ? 0 : strtod(s.c_str(), nullptr); }
static std::string Signed(const std::string& s) { std::string n = Num(s); return NumV(s) > 0 ? "+" + n : n; }

// Ages and progress come with colour codes around them ("Y81!"): keep the number.
static std::string Digits(const std::string& s) {
    std::string o; for (char c : s) if ((c >= '0' && c <= '9') || c == '.' || c == '%') o += c;
    return o;
}

static void ReportLine(const std::string& kind, const std::vector<std::string>& in) {
    std::vector<std::string> parts = in;
    // "n=<item number>" only keeps the lines different: the game drops repeated ones.
    if (parts.size() > 2 && parts.back().compare(0, 2, "n=") == 0) parts.pop_back();
    auto P = [&](size_t i) { return i < parts.size() ? parts[i] : std::string(); };
    std::string a = P(2), b = P(3), c = P(4);
    std::lock_guard<std::mutex> l(g_repMx);
    auto last = [&]() -> RepItem* { auto& v = g_rb.lists[g_rbLast]; return v.empty() ? nullptr : &v.back(); };
    auto start = [&](const char* list, const std::string& name, std::map<std::string, std::string> kv = {}) {
        RepItem it; it.name = name; it.kv = std::move(kv); g_rb.lists[list].push_back(std::move(it)); g_rbLast = list;
    };
    if (TechReportLine(kind, a)) return;
    if (kind == "rep_begin") { g_rb = EmpireReport(); g_rbLast.clear(); g_ts.offered.clear(); return; }
    if (kind == "rep_country" || kind == "rep_country2") { for (auto& p : KeyValues(parts, 2)) g_rb.country[p.first] = p.second; return; }
    if (kind == "rep_flag") { g_rb.flags.push_back(a); return; }
    if (kind == "rep_trad") { g_rb.trads.push_back(a); return; }
    if (kind == "rep_tradfin") { g_rb.tradsDone.push_back(a); return; }
    if (kind == "rep_dlc") { g_rb.dlcs.push_back(a); return; }
    if (kind == "rep_perk") { g_rb.perks.push_back(a); return; }
    if (kind == "rep_tech") { g_rb.techs.push_back(a); return; }
    if (kind == "rep_proj") { g_rb.projects.push_back(a); return; }
    if (kind == "rep_edict") { g_rb.edicts.push_back(a); return; }
    if (kind == "rep_pol") { g_rb.policies.push_back({ a, b }); return; }
    if (kind == "rep_res") { if (NumV(b) != 0 || NumV(c) != 0) g_rb.res.push_back({ a, b, c }); return; }
    if (kind == "rep_mkt") { g_rb.market.push_back({ a, b, c }); return; }
    if (kind == "rep_subject") { g_rb.subjects.push_back(a); return; }
    if (kind == "rep_fed") { g_rb.feds.push_back(a); return; }
    if (kind == "rep_planet") { auto kv = KeyValues(parts, 2); start("planet", Kv(kv, "name"), kv); return; }
    if (kind == "rep_species") { auto kv = KeyValues(parts, 2); start("species", Kv(kv, "name"), kv); return; }
    if (kind == "rep_war") { auto kv = KeyValues(parts, 2); start("war", Kv(kv, "name"), kv); return; }
    if (kind == "rep_fleet") { auto kv = KeyValues(parts, 2); start("fleet", Kv(kv, "name"), kv); return; }
    if (kind == "rep_troops") { auto kv = KeyValues(parts, 2); start("troops", Kv(kv, "name"), kv); return; }
    if (kind == "rep_front") { start("front", a); return; }
    if (kind == "rep_near") { auto& fr = g_rb.lists["front"]; start("near", a, { { "front", fr.empty() ? "" : fr.back().name } }); return; }
    if (kind == "rep_leader") { auto kv = KeyValues(parts, 2); start("leader", Kv(kv, "name"), kv); return; }
    if (kind == "rep_contact") { auto kv = KeyValues(parts, 2); start("contact", Kv(kv, "name"), kv); return; }
    if (kind == "rep_faction") { start("faction", a); return; }
    if (kind == "rep_situation") { start("situation", a, { { "progress", Digits(b) } }); return; }
    if (kind == "rep_mega") { start("mega", a, { { "system", b } }); return; }
    if (kind == "rep_starbase") { start("starbase", a); return; }
    RepItem* i = last();
    if (!i) { if (kind == "rep_end") goto end; return; }
    if (kind == "rep_pdes") { i->kv["designation"] = a; return; }
    if (kind == "rep_psp") { i->species.push_back(a); return; }
    if (kind == "rep_pslave") { i->enslaved.push_back(a); return; }
    if (kind == "rep_scit") { i->kv["citizenship"] = a; return; }
    if (kind == "rep_sliv") { i->kv["living"] = a; return; }
    if (kind == "rep_sslave") { i->kv["slavery"] = a; return; }
    if (kind == "rep_catt") { i->kv["attitude"] = a; return; }
    if (kind == "rep_cpow") { i->kv["pow_" + a] = b; return; }
    if (kind == "rep_fapp") { i->kv["approval"] = a; return; }
    if (kind == "rep_fsup") { i->kv["support"] = a; return; }
    if (kind == "rep_sbsize") { i->kv["size"] = a; return; }
    if (kind == "rep_wgoal") { i->kv["goal_" + a] = b; return; }
    if (kind == "rep_wexh") { i->kv["exh_" + a] = b; return; }
    if (kind == "rep_nown") { i->kv["owner"] = a; return; }
    if (kind == "rep_sbflag" || kind == "rep_nflag" || kind == "rep_pflag" || kind == "rep_cflag" || kind == "rep_lflag") { i->notes.push_back(a); return; }
    if (kind != "rep_end") return;
end:
    // Between two full lists: what was being researched and is no longer there nor on offer has been finished.
    for (auto& k : g_rep.techs) if (std::find(g_rb.techs.begin(), g_rb.techs.end(), k) == g_rb.techs.end() && !g_ts.offered.count(k)) g_ts.known.insert(k);
    g_rep = g_rb;
    ++g_repSeq; g_repAt = GetTickCount();
    g_repCv.notify_all();
    Log("Informe del imperio: %zu colonias, %zu especies, %zu imperios conocidos, %zu investigaciones.",
        g_rep.lists["planet"].size(), g_rep.lists["species"].size(), g_rep.lists["contact"].size(), g_rep.techs.size());
}

static bool Mentioned(const std::string& q, const std::string& name) {
    return name.size() >= 3 && !q.empty() && q.find(Lower(name)) != std::string::npos;
}

// The name the ruler sees and, after it, the English one, which AI models know.
static std::string BothNames(const std::string& k, const char* prefix = nullptr) {
    if (k.empty()) return "";
    std::string own = Loc((prefix ? prefix : "") + k), en = LocEnName(k, prefix);
    if (own.empty() && prefix) own = Loc(k);
    return own.empty() || own == en || own.find('$') != std::string::npos ? en : own + " [" + en + "]";
}

static std::string Names(const std::vector<std::string>& keys, const char* prefix = nullptr) {
    std::vector<std::string> n; for (auto& k : keys) n.push_back(BothNames(k, prefix)); return Join(n);
}

// Empire size with what it costs now: models do the sum wrong when they are given only the rule.
static std::string SizeInWords(double size) {
    std::string r = Num(std::to_string(size));
    if (size <= 100) return r + " (under 100, it costs nothing yet)";
    char b[200]; double hive = Has(g_id.flags, "hive") || g_id.authority == "auth_hive_mind" ? 0.15 : 0.2;
    snprintf(b, sizeof b, " (over 100: technologies and traditions cost about %d%% more now, edicts about %.1f times their price)", (int)((size - 100) * hive + 0.5), 1 + (size - 100) / 100);
    return r + b;
}

// What makes the empire size up, so that the right remedy is chosen (20 a colony, 1 a system, 1 every 200 pops).
static std::string Weights(const EmpireReport& R) {
    auto it = R.lists.find("planet"); auto kv = [&](const char* k) { return NumV(Kv(R.country, k)); };
    if (it == R.lists.end() || it->second.empty() || kv("sprawl") <= 0) return "";
    return ", of it about " + std::to_string(it->second.size() * 20) + " from colonies, " + Num(Kv(R.country, "systems")) + " from systems, " + std::to_string((int)(kv("pops") / 200)) + " from pops, the rest from districts";
}

// What a war is for, and so what a status quo would do with the systems occupied.
static std::string WarGoal(const std::string& key) {
    static const std::set<std::string> release = { "wg_subjugation", "wg_tribute", "wg_megacorp_subjugate", "wg_force_ideology", "wg_scion", "wg_hegemon", "wg_bring_into_the_fold", "wg_bring_into_the_fold_corporate",
        "wg_imperial_crusade", "wg_impose_ideology", "wg_ideological_subjugation", "wg_heirs_call_of_the_satrapies" };
    if (key == "total") return "total war (it admits no surrender)";
    std::string n = BothNames(key == "wg_force_ideology" || key == "wg_impose_ideology" ? "wg_force_ideology" : "war_goal_" + key);
    return n + (release.count(key) ? " (A STATUS QUO WOULD TURN THE SYSTEMS THIS SIDE OCCUPIES INTO A NEW SUBJECT OF ITS OWN, claims or no claims: they are NOT given back)"
                                   : " (in a status quo this side keeps only what it occupies AND has claimed; the rest is given back)");
}

// The briefing for the prompt. 'question' (lower case) selects what gets full detail.
static std::string RenderReport(const std::string& question) {
    std::lock_guard<std::mutex> l(g_repMx);
    const EmpireReport& R = g_rep;
    if (R.empty()) return "";
    const std::string& q = question;
    std::string r;
    auto& C = R.country;
    r += "EMPIRE: capital " + Kv(C, "capital") + "; " + Num(Kv(C, "pops")) + " pops; " + Num(Kv(C, "systems")) + " systems; empire size " +
         SizeInWords(NumV(Kv(C, "sprawl"))) + Weights(R) + "; fleet power " + Num(Kv(C, "fleet_power"));
    double cap = NumV(Kv(C, "naval_capacity")), used = NumV(Kv(C, "naval_used")) * cap;
    if (cap > 0) r += "; naval capacity " + (used > 0 ? Num(std::to_string(used)) + " used of " : std::string()) + Num(Kv(C, "naval_capacity"));
    if (NumV(Kv(C, "unemployed")) > 0) r += "; " + Num(Kv(C, "unemployed")) + " unemployed";
    r += ".\n";
    {
        static const std::map<std::string, std::string> f = { { "at_war", "AT WAR" }, { "is_subject", "we are a subject of another empire" },
            { "has_subjects", "we have subjects" }, { "over_naval_capacity", "navy OVER naval capacity" }, { "no_market", "no access to the market" },
            { "federation_leader", "federation leader" }, { "galactic_community", "Galactic Community member" }, { "galactic_council", "on the Galactic Council" },
            { "custodian", "Galactic Custodian" }, { "emperor", "Galactic Emperor" } };
        std::vector<std::string> v;
        for (auto& k : R.flags) { auto it = f.find(k); v.push_back(it == f.end() ? k : it->second); }
        if (std::find(R.flags.begin(), R.flags.end(), "at_war") == R.flags.end() && !R.lists.count("war")) v.insert(v.begin(), "AT PEACE, no wars");
        for (auto& k : R.feds) v.push_back("federation: " + k);
        if (!R.subjects.empty()) v.push_back("subjects: " + Join(R.subjects));
        if (!v.empty()) r += "Status: " + Join(v, "; ") + ".\n";
    }
    if (!R.res.empty()) {
        std::vector<std::string> v;
        for (auto& x : R.res) v.push_back(BothNames(x[0]) + " " + Num(x[1]) + " (" + Signed(x[2]) + ")");
        r += "Other resources (stock, monthly): " + Join(v) + ".\n";
    }
    {
        std::vector<std::string> v;
        for (auto& x : R.market) if (!x[1].empty()) v.push_back(BothNames(x[0]) + " " + Num(x[1]) + "/" + Num(x[2]));
        if (!v.empty()) r += "Market, price in " + BothNames("trade") + " of 100 units (buy/sell): " + Join(v) + ".\n";
    }
    if (!g_tech.empty()) r += RenderResearch(R.techs, q);
    else if (!R.techs.empty()) r += "Researching: " + Names(R.techs) + ".\n";
    else r += "Researching: nothing.\n";
    if (!R.projects.empty()) r += "Special projects in progress: " + Names(R.projects) + ".\n";
    r += "Active edicts: " + (R.edicts.empty() ? std::string("none") : Names(R.edicts, "edict_")) + ".\n";
    if (!R.policies.empty()) {
        std::vector<std::string> v;
        for (auto& x : R.policies) v.push_back(BothNames(x.first, "policy_") + ": " + BothNames(x.second));
        r += "Policies already in force (never advise adopting one of these again): " + Join(v, "; ") + ".\n";
    }
    if (R.trads.empty()) r += "Tradition trees opened: none yet, of seven at most.\n";
    else {
        std::vector<std::string> v;
        for (auto& t : R.trads) {
            std::string tree = t.substr(0, t.rfind('_')); bool done = false;
            for (auto& x : R.tradsDone) if (x == tree) done = true;
            v.push_back(BothNames(t) + (done ? " (FINISHED)" : R.tradsDone.empty() ? "" : " (open, not finished)"));
        }
        r += "Tradition trees opened, " + std::to_string(R.trads.size()) + " of seven at most: " + Join(v) + ".\n";
    }
    {
        static const char* path[] = { "ap_engineered_evolution", "ap_the_flesh_is_weak", "ap_synthetic_evolution", "ap_mind_over_matter", "ap_synthetic_age", "ap_organo_machine_interfacing" };
        std::string taken; for (auto& x : R.perks) for (auto k : path) if (x.find(k) == 0) taken = x;
        int n = (int)R.perks.size(), left = 2 - n;
        std::string after = Has(g_id.flags, "machine") || g_id.authority == "auth_machine_intelligence" ? "; it needs no technology" : "; ONLY AFTER taking it is its technology worth looking for (the perk does not need it, and makes its card ten times likelier)";
        r += "Ascension perks held, " + std::to_string(n) + ": " + (n ? Names(R.perks) : std::string("none")) + ". Ascension path: " +
             (!taken.empty() ? "already chosen, " + BothNames(taken) : left > 0 ? "not yet possible, " + std::string(left == 1 ? "ONE more perk" : "TWO more perks") + " must be taken before (perks that ask for no others can be taken at once). STEPS, in this order: " + (left == 1 ? "finish a tradition tree and take an ordinary perk; finish ANOTHER tree" : "finish two tradition trees and take two ordinary perks; finish a THIRD tree") + " and choose the path itself as its perk" + after
              : R.trads.size() >= 7 ? std::string("not possible, no tradition tree is left free for it") : "the NEXT perk may already be the path: finish a tradition tree and choose it" + after) + ".\n";
    }

    auto list = [&](const char* key) -> const std::vector<RepItem>& { static const std::vector<RepItem> none; auto it = R.lists.find(key); return it == R.lists.end() ? none : it->second; };

    // Colonies: compact line each; numbers only when they signal a problem, all of them when named.
    auto& planets = list("planet");
    if (!planets.empty()) {
        r += "COLONIES (" + std::to_string(planets.size()) + "; name: designation, pops, stability, then notes). All are our own worlds; where we keep slaves, SLAVES says how many of the pops are enslaved and of which species. "
             "In a world being colonised or a new colony, few pops, low amenities, empty jobs and stability around 50 are normal, not unrest or a security problem:\n";
        for (auto& p : planets) {
            bool full = Mentioned(q, p.name);
            std::string line = "- " + p.name + ": " + BothNames(Kv(p.kv, "designation"));
            bool numbers = !Kv(p.kv, "pops").empty();
            auto flag = [&](const char* f) { return std::find(p.notes.begin(), p.notes.end(), f) != p.notes.end(); };
            // A young colony always lacks pops, amenities and workers: not a problem to report.
            bool settling = flag("colonizing"), young = settling || flag("new_colony");
            if (settling) line = "- " + p.name + ": BEING COLONISED, not finished yet" + (numbers ? " (" + Num(Kv(p.kv, "pops")) + " settlers so far)" : std::string());
            else if (young) line = "- " + p.name + ": NEW COLONY, still growing" + (numbers ? " (" + Num(Kv(p.kv, "pops")) + " pops)" : std::string());
            else if (numbers) line += ", " + Num(Kv(p.kv, "pops")) + " pops, stab " + Num(Kv(p.kv, "stability"));
            std::vector<std::string> notes;
            for (auto& n : p.notes) {
                if (n == "capital") notes.push_back("CAPITAL");
                else if (n == "occupied_by_enemy") notes.push_back("OCCUPIED by enemy");
                else if (n == "has_slaves") notes.push_back("has slaves");
                else if (n == "purging") notes.push_back("PURGING pops");
            }
            double housing = NumV(Kv(p.kv, "free_housing")), jobs = NumV(Kv(p.kv, "free_jobs")), unemp = NumV(Kv(p.kv, "unemployed")),
                   amen = NumV(Kv(p.kv, "free_amenities")), crime = NumV(Kv(p.kv, "crime")), dev = NumV(Kv(p.kv, "devastation"));
            if ((full && numbers) || (housing < 0 && !young)) notes.push_back("free housing " + Num(Kv(p.kv, "free_housing")));
            if ((full && numbers) || (jobs > 0 && !young)) notes.push_back("free jobs " + Num(Kv(p.kv, "free_jobs")));
            if ((full && numbers) || unemp > 0) notes.push_back("unemployed " + Num(Kv(p.kv, "unemployed")));
            if ((full && numbers) || (amen < 0 && !young)) notes.push_back("free amenities " + Num(Kv(p.kv, "free_amenities")));
            if ((full && numbers) || crime >= 20) notes.push_back("crime " + Num(Kv(p.kv, "crime")));
            if ((full && numbers) || dev > 0) notes.push_back("devastation " + Num(Kv(p.kv, "devastation")));
            if (full) notes.push_back(Kv(p.kv, "class") + (numbers ? ", size " + Num(Kv(p.kv, "size")) : std::string()) + ", system " + Kv(p.kv, "system"));
            double slaves = NumV(Kv(p.kv, "slaves"));
            if (slaves > 0) notes.push_back("SLAVES: " + Num(Kv(p.kv, "slaves")) + " of " + Num(Kv(p.kv, "pops")) + " pops" + (p.enslaved.empty() ? std::string() : " (" + Join(p.enslaved) + ")"));
            else if (!p.enslaved.empty()) notes.push_back("SLAVES: " + Join(p.enslaved));
            if (full || p.species.size() > 1) notes.push_back("species: " + Join(p.species));
            if (!notes.empty()) line += "; " + Join(notes, "; ");
            r += line + "\n";
        }
    }
    auto& species = list("species");
    if (!species.empty()) {
        r += "SPECIES (citizenship / living standard):\n";
        for (auto& sp : species) {
            std::string line = "- " + sp.name + ": " + BothNames(Kv(sp.kv, "citizenship")) + " / " + BothNames(Kv(sp.kv, "living"));
            if (Kv(sp.kv, "citizenship").find("slavery") != std::string::npos && !Kv(sp.kv, "slavery").empty()) line += " / " + BothNames(Kv(sp.kv, "slavery"));
            if (Mentioned(q, sp.name)) line += " (" + Kv(sp.kv, "class") + ")";
            r += line + "\n";
        }
    }
    for (auto& w : list("war")) {
        r += "WAR: " + w.name + " (attacker " + Kv(w.kv, "attacker") + ", defender " + Kv(w.kv, "defender");
        for (const char* side : { "attacker", "defender" }) {
            std::string goal = Kv(w.kv, (std::string("goal_") + side).c_str());
            if (!goal.empty()) r += std::string("; goal of the ") + side + ": " + WarGoal(goal);
        }
        if (!Kv(w.kv, "exh_attacker").empty()) r += "; war exhaustion: attackers " + Kv(w.kv, "exh_attacker") + ", defenders " + Kv(w.kv, "exh_defender");
        r += ")\n";
    }
    {
        // Two occupied worlds of one system give it twice: each system is told once.
        std::set<std::string> told;
        for (auto& fr : list("front")) {
            if (fr.name.empty() || !told.insert(fr.name).second) continue;
            if (told.size() > 6) { r += "(More of our systems are in enemy hands.)\n"; break; }
            std::vector<std::string> v; std::set<std::string> seen;
            for (auto& n : list("near")) {
                if (Kv(n.kv, "front") != fr.name || !seen.insert(n.name).second) continue;
                auto flag = [&](const char* f) { return std::find(n.notes.begin(), n.notes.end(), f) != n.notes.end(); };
                std::string own = Kv(n.kv, "owner"), x = flag("ours") ? "ours" : own.empty() ? "unclaimed" : "of " + own;
                if (flag("enemy_held")) x += ", held by the enemy";
                if (flag("no_access")) x += ", BORDER CLOSED to us";
                v.push_back(n.name + " (" + x + ")");
            }
            r += "ENEMY HOLDS part or all of our system " + fr.name + (v.empty() ? std::string() : "; hyperlanes reach it from: " + Join(v, ", ")) + "\n";
        }
    }
    {
        std::vector<std::string> v;
        for (auto& f : list("faction")) v.push_back(f.name + " (approval " + Kv(f.kv, "approval") + ", support " + Kv(f.kv, "support") + ")");
        if (!v.empty()) r += "Factions: " + Join(v, "; ") + ".\n";
        v.clear();
        for (auto& s2 : list("situation")) v.push_back(s2.name + " " + Kv(s2.kv, "progress"));
        if (!v.empty()) r += "Situations: " + Join(v, "; ") + ".\n";
        v.clear();
        for (auto& m : list("mega")) v.push_back(m.name + " (" + Kv(m.kv, "system") + ")");
        if (!v.empty()) r += "Megastructures: " + Join(v, "; ") + ".\n";
        v.clear();
        for (auto& sb : list("starbase")) { std::string sz = Kv(sb.kv, "size"); if (sz.compare(0, 9, "starbase_") == 0) sz = sz.substr(9); if (!sb.notes.empty()) sz += ", OCCUPIED by enemy"; v.push_back(sb.name + " (" + sz + ")"); }
        if (!v.empty()) r += "Upgraded starbases: " + Join(v, "; ") + ".\n";
        v.clear();
        for (auto& f : list("fleet")) v.push_back(f.name + (Kv(f.kv, "system").empty() ? std::string(" travelling") : " @" + Kv(f.kv, "system")) + " " + Num(Kv(f.kv, "power")));
        if (!v.empty()) r += "Military fleets (location, power): " + Join(v, "; ") + ".\n";
        v.clear();
        for (auto& f : list("troops")) v.push_back(f.name + (Kv(f.kv, "system").empty() ? std::string(" travelling") : " @" + Kv(f.kv, "system")));
        if (!v.empty()) r += "Troop transports carrying assault armies: " + Join(v, "; ") + ".\n";
        else if (!list("war").empty()) r += "Troop transports carrying assault armies: none.\n";
        v.clear();
        for (auto& ld : list("leader")) {
            std::string x = ld.name + " (" + Kv(ld.kv, "class") + " lvl " + Kv(ld.kv, "level");
            for (auto& n : ld.notes) if (n == "council") x += ", council";
            if (Mentioned(q, ld.name)) x += ", age " + Digits(Kv(ld.kv, "age"));
            v.push_back(x + ")");
        }
        if (!v.empty()) r += "Leaders: " + Join(v, "; ") + ".\n";
    }
    // Known empires: full line for those that matter (war, rivals, pacts, neighbours, fallen
    // empires, or named in the question); the others by name only.
    auto& contacts = list("contact");
    if (!contacts.empty()) {
        static const std::map<std::string, std::string> f = { { "war", "AT WAR with us" }, { "they_rival_us", "rivals us" }, { "we_rival_them", "our rival" },
            { "defensive_pact", "defensive pact" }, { "non_aggression_pact", "non-aggression pact" }, { "commercial_pact", "commercial pact" },
            { "research_agreement", "research agreement" }, { "migration_treaty", "migration treaty" }, { "embassy", "embassy" },
            { "same_federation", "same federation" }, { "guarantees_us", "guarantees us" }, { "we_guarantee_them", "we guarantee them" },
            { "neighbour", "neighbour" }, { "closed_borders", "THEIR BORDERS ARE CLOSED to us" }, { "fallen_empire", "FALLEN EMPIRE" }, { "awakened_fallen_empire", "AWAKENED FALLEN EMPIRE" }, { "exterminator", "EXTERMINATES ALL OTHER SPECIES" } };
        std::vector<std::string> others;
        r += "KNOWN EMPIRES (attitude to us; their strength next to ours, only as far as our intel on them reaches):\n";
        for (auto& ct : contacts) {
            bool full = Mentioned(q, ct.name), matters = full || !ct.notes.empty();
            if (!matters) { others.push_back(ct.name); continue; }
            std::vector<std::string> n;
            auto note = [&](const char* k) { return std::find(ct.notes.begin(), ct.notes.end(), k) != ct.notes.end(); };
            for (auto& x : ct.notes) { if (x == "they_rival_us" && !note("we_rival_them")) { n.push_back("THEY declared us their rival, we have not declared them ours (if the game allows it, doing so gives influence every month)"); continue; } auto it = f.find(x); n.push_back(it == f.end() ? x : it->second); }
            std::string line = "- " + ct.name + " (" + Kv(ct.kv, "government") + (full ? ", " + Kv(ct.kv, "species") : "") + "): " + Kv(ct.kv, "attitude");
            std::vector<std::string> pow;
            for (auto& x : { std::make_pair("pow_all", "overall "), std::make_pair("pow_fleet", "fleet "), std::make_pair("pow_economy", "economy "), std::make_pair("pow_technology", "technology ") })
                if (!Kv(ct.kv, x.first).empty()) pow.push_back(x.second + Kv(ct.kv, x.first));
            line += pow.empty() ? "; strength UNKNOWN (not enough intel)" : "; " + Join(pow) + (pow.size() < 4 ? ", the rest UNKNOWN (not enough intel)" : "");
            if (!n.empty()) line += "; " + Join(n);
            if (note("exterminator")) line += "; NO TREATY, EMBASSY OR TRADE IS POSSIBLE with them";
            else if (!note("war") && (note("they_rival_us") || note("we_rival_them"))) line += "; no embassy possible while the rivalry lasts";
            else if (!note("war") && !note("embassy")) line += "; no embassy yet";
            r += line + "\n";
        }
        if (!others.empty()) r += "- Other contacts (distant, no treaties): " + Join(others) + "\n";
    }
    return r;
}

// Asks the game for a fresh briefing and waits a little for it (the answer would otherwise use
// what was true when the window opened).
static void RefreshReport(DWORD waitMs) {
    int seq;
    {
        std::lock_guard<std::mutex> l(g_repMx);
        seq = g_repSeq;
        if (g_repAt && GetTickCount() - g_repAt < 3000) return;   // just arrived
    }
    bool tech; { std::lock_guard<std::mutex> l(g_repMx); tech = g_ts.full; }
    if (!RunEffect(std::string(kHuman) + (tech ? "" : "remove_country_flag = vote_tech_recent ") + "country_event = { id = vote.4 } }", "report")) return;
    std::unique_lock<std::mutex> l(g_repMx);
    if (!g_repCv.wait_for(l, std::chrono::milliseconds(waitMs), [&] { return g_repSeq != seq; }))
        Log("Juego en pausa: se usa el último informe del imperio.");   // the game runs the event only while time runs
}

// A resource as a sentence, with what it means: models copy the notation they are given.
static std::string InWords(const std::string& stock, const std::string& income) {
    double have = NumV(stock), inc = NumV(income);
    std::string r = Num(stock) + " in store, ";
    if (inc < -0.05) {
        double months = have / -inc;
        r += "losing " + Num(std::to_string(-inc)) + " a month";
        if (have <= 0) r += " with nothing left";
        else if (months < 24) r += " and running out in about " + std::to_string(std::max(1, (int)(months + 0.5))) + " months";
        else if (months < 240) r += " but enough for about " + std::to_string((int)(months / 12 + 0.5)) + " years";
        else r += ", harmless with such reserves";
    } else if (inc > 0.05) r += "gaining " + Num(income) + " a month";
    else r += "neither growing nor shrinking";
    return r;
}

struct Being;
static std::string BeingForPrompt();
static std::string MannersForPrompt();
static std::string MemoryForPrompt();   // with g_mx held

// ------------------------------------------------------------------ the rules of the game
// What an adviser must know to give advice that works in the current version (checked against the game's
// own files, 4.6). AI models remember older versions, where the market used energy or buildings raised an
// "administrative capacity". {key} becomes the name the ruler sees; only what fits this kind of empire is sent.
static std::string Named(const std::string& t) {
    std::string o;
    for (size_t i = 0; i < t.size(); ++i) {
        size_t e = t[i] == '{' ? t.find('}', i) : std::string::npos;
        if (e == std::string::npos) { o += t[i]; continue; }
        o += BothNames(t.substr(i + 1, e - i - 1)); i = e;
    }
    return o;
}

static std::string EnvoySources() {
    const bool machine = Has(g_id.flags, "machine") || g_id.authority == "auth_machine_intelligence", hive = Has(g_id.flags, "hive") || g_id.authority == "auth_hive_mind";
    std::string p = "the {tradition_diplomacy}, {tradition_subterfuge} and {tradition_politics} traditions (this last once the galactic community exists), the perk {ap_shared_destiny}";
    if (machine) p += ", the technologies {tech_autonomous_agents} and {tech_embodied_dynamism}, the {tradition_versatility} traditions and some civics such as {civic_machine_diplomatic_protocols}";
    else if (hive) p += ", the technologies {tech_autonomous_agents} and {tech_embodied_dynamism} and the civic {civic_hive_familiar_face}";
    else p += ", the building {building_embassy} of the capital, the technology {tech_collective_self}, the civic {civic_diplomatic_corps} and the xenophile ethic";
    return Named(p);
}

// How a war with a known goal ends for us, in place of the general rule; empty if it cannot be told. The caller holds g_mx.
static std::string ThisWarsEnd(const EmpireReport& R) {
    auto wars = R.lists.find("war");
    if (wars == R.lists.end() || wars->second.size() != 1) return "";
    const RepItem& w = wars->second[0];
    std::string us = g_state.count("country") ? g_state["country"] : "", goal = Kv(w.kv, "goal_attacker"), foe = Kv(w.kv, "attacker");
    if (goal.empty() || us.empty() || Kv(w.kv, "defender") != us) return "";
    std::vector<std::string> lost; auto planets = R.lists.find("planet");
    if (planets != R.lists.end()) for (auto& x : planets->second) if (std::find(x.notes.begin(), x.notes.end(), "occupied_by_enemy") != x.notes.end()) lost.push_back(x.name);
    std::string which = lost.empty() ? "" : " (now " + Join(lost) + ")";
    if (goal == "total") return "THIS WAR is a total war that " + foe + " makes on us: there is no surrender, and what each side occupies it keeps. ";
    if (WarGoal(goal).find("NEW SUBJECT") != std::string::npos)
        return "IN THIS WAR " + foe + " attacks us to make us its subject, so a STATUS QUO does NOT leave things as they are and does NOT give our worlds back: every world of ours that it occupies on that day" + which +
               " IS LOST TO US FOR GOOD and becomes a new subject of " + foe + "; what it does not occupy stays ours and free. Tell the ruler so whenever a status quo or the end of the war is spoken of. "
               "If we can REALLY retake those worlds, do it first; against a far stronger enemy do not wait for that: losing them now is better than losing more or becoming its vassal. ";
    return "IN THIS WAR we are the ones attacked, by " + foe + ": in a STATUS QUO it keeps only the systems that it occupies AND had claimed; the other occupied ones come back to us, and we need no claims on what is ours. ";
}

static std::string GameRules() {
    const bool machine = Has(g_id.flags, "machine") || g_id.authority == "auth_machine_intelligence";
    const bool hive = Has(g_id.flags, "hive") || g_id.authority == "auth_hive_mind", gestalt = machine || hive;
    EmpireReport R; TechState techs; { std::lock_guard<std::mutex> l(g_repMx); R = g_rep; techs = g_ts; }
    // Expansions: when the game has told which ones are active, what belongs to the others is left out.
    auto dlc = [&](const char* d) { if (R.dlcs.empty()) return true; for (auto& x : R.dlcs) if (x == d) return true; return false; };
    auto has = [](const std::vector<std::string>& v, const std::string& k) { for (auto& x : v) if (x.find(k) != std::string::npos) return true; return false; };
    std::string p = "CURRENT RULES (they outrank what you remember of Stellaris, which has changed a lot; recommend buildings, edicts and perks by these names, and anything not named here only as 'if the game offers it'; if the rules do not settle a question, say what you are not sure of instead of inventing a figure or a step):\n";
    // worlds
    if (!gestalt)
        p += "Worlds. Housing: {district_city} (1000 places, 200 less for each job specialisation it has) or {building_luxury_residence} (1500 places and also 1500 amenities, no workers). Amenities: {building_holo_theatres} (its {job_entertainer} jobs give 2500 but use up consumer goods, so one is usually enough; no housing; where jobs are empty or goods are short, the residences are better). "
             "Crime is born of unhappy pops: first amenities and housing, then {job_enforcer} jobs from {building_precinct_house}, which do lower it. Low stability comes from those same shortages: under 50 it cuts output, under 25 a world of 1000 pops or more may revolt (within ten points of it, say it is close); name the shortage the briefing shows. If a revolt situation is already running, open it and choose {approach_revolt_distribute_amenities} or {approach_revolt_crackdown}. "
             "Free pops without a job are not a problem: they become {job_civilian}s, who give some trade and amenities, fill new jobs by themselves and are the reserve for new colonies. Those the briefing counts as unemployed are the ones who cannot do that, mostly slaves: they need worker jobs (rural districts) or another world. ";
    else if (machine)
        p += "Worlds. We are machines: our pops eat no food, use no consumer goods and have no happiness, so a zero there is right and needs nothing; never advise food, consumer goods, entertainers, Holo-Theatres or Luxury Residences. Our pops live on energy. Housing alone: {district_nexus} (about a thousand places). Housing and amenities at once (1500 of each, no workers): {building_drone_storage}. "
             "What others call crime is deviancy: it grows with the number of pops, and what lowers it is {building_sentinel_posts}; lack of amenities does not cause it, it lowers stability. Our pops are not born, they are assembled by replicators: one {building_machine_assembly_plant} per world (it needs no upgrade of the capital building), plus free housing and energy to keep them; food, births or half-empty worlds play no part. Unity: {zone_unity} (a specialisation of the district) and {building_uplink_node} (a building). ";
    else
        p += "Worlds. We are a hive: our drones need food but no consumer goods and have no happiness; never advise consumer goods, entertainers, Holo-Theatres or Luxury Residences. Housing alone: {district_hive} (over a thousand places). Housing and amenities at once (1500 of each, no workers): {building_hive_warren}. Unity: {zone_unity} (a specialisation of the district) and {building_hive_node} (a building). What others call crime is deviancy: it grows with the number of pops, and what lowers it is {building_sentinel_posts}; lack of amenities does not cause it, it lowers stability. More drones: free housing, food and {building_spawning_pool}. "
             "Pops of other species do not become part of the hive by themselves: their species rights decide whether they are purged, displaced or kept as livestock; keeping them as drones needs an ascension path, genes ({ap_engineered_evolution}) or implants ({ap_organo_machine_interfacing}). ";
    if (gestalt) p += "Drones without another job become {job_maintenance_drone}s, and they are the ones who give amenities (400 per hundred): so do NOT try to give a job to all of them, and if amenities are short do not open more jobs; {job_logistics_drone}s give amenities too. ";
    p += "Pops are counted one by one: a shortfall of a few dozen in a world of thousands is minor, say so: a small lack of housing does not stop growth, but a full world grows little until it gets more housing or districts; and housing is never the reason for empty jobs. Free jobs mean a lack of pops: there, more workplaces produce nothing, so put new ones where pops are idle; and with too many specialist jobs the worker ones stay empty, so lower the specialist ones. "
         "Resettling costs energy and unity" + std::string(gestalt ? "" : " and must be allowed by policy") + "; the new world needs free jobs AND free housing, and must no longer be in the process of being colonised.\n";
    if (!machine) p += "Growth: slow in a new colony, fastest on a world about half full, almost nil on a full one, so keep room (housing and undeveloped districts), settle worlds of high habitability, and move some pops into new colonies instead of waiting. Each colony also adds to empire size: settle good worlds that can be filled, not all of them. No number of colonies is 'normal' for a date: never give one." + std::string(hive ? "" : " 100 pops eat 1 of food a month. {building_robot_assembly_plant}, one per world and only with {tech_robotic_workers}, makes some 2 pops a month for 2 alloys; {building_clone_vats} ({tech_cloning}) add 1.5; {building_medical_1} gives mostly amenities.") + "\n";
    p += "Building a world: every world, not only the capital, has a {zone_default} with six building slots, always six, and only there, or in the specialisations {zone_urban} and {zone_trade} of the district, go housing, amenities and order. The {" + std::string(machine ? "district_nexus" : hive ? "district_hive" : "district_city") + "} takes up to two specialisations, each with three slots for its own buildings; more districts give housing and jobs, not slots. Our HOMEWORLD starts with both specialisations open and filled (research with unity, and " + std::string(gestalt ? "alloys" : "alloys with consumer goods") + "), so choosing another REPLACES one" + std::string(hive ? "" : "; a COLONY opens the second when its own capital building is upgraded, at 1000 pops") + ". Devote each colony to one thing, with the matching designation (15 per cent more); the capital keeps its own, 10 per cent for all the jobs of that world. {concept_planet_automation} exists, with switches on each world: set the designation first and check what it builds. {concept_planetary_ascension} is not a perk: once we hold three perks, unity raises the tier of a world from its own window and strengthens its designation; only for the best worlds.\n";
    // production
    p += "Production. These rural districts are apart: they are built on any world that still has room for them and take no specialisation of the city district. Energy: {district_generator}. Minerals: {district_mining}. ";
    if (!machine) p += "Food: {district_farming}. ";
    p += std::string("Each has one booster building per world: {building_energy_grid}, {building_mineral_purification_plant}") + (machine ? "" : ", {building_food_processing_facility}") + " (the district must first take its own specialisation, which needs a technology). Mining stations over deposits, built by construction ships, also give energy and minerals. Alloys: the {zone_foundry} specialisation and {building_foundry_1}; they use up minerals, so never call minerals plentiful when they are falling. ";
    if (!gestalt) p += "Consumer goods: {zone_factory} and {building_factory_1}, also from minerals; researchers and administrators use them up. The policy {policy_economic_policy} trades alloys against consumer goods, a quarter either way. Unity: {zone_unity} (a specialisation of the city district) and {building_bureaucratic_1} (a building; temples if we are spiritualists), and contented factions. ";
    p += "Rare resources (motes, gases, crystals): once their technology is done, {building_chemical_plant}, {building_refinery} and {building_crystal_plant}, one per world, on worlds FULL of industrial jobs (they need no deposit, only minerals); or a mining station over a deposit (this too asks for the technology of that resource); or buy them, but only once we have some income of that resource or the galactic market exists. Living metal, zro and dark matter: the market (same condition), or a station over a deposit in our space (the card for living metal only comes up if we have such a deposit). Nanites are not sold: they come from the L-Cluster" + std::string(machine ? " or from our own nanotech ascension" : "") + ". "
         "Ordinary districts and buildings cost minerals, never energy; energy pays upkeep, resettlement and terraforming: an EMPTY world inside our borders needs only {tech_terrestrial_sculpting}; an inhabited one, {tech_ecological_adaptation}.\n"
         "Shortages: a negative month covered by the store is harmless while it lasts, so say how long that is. With the store empty a crisis grows month by month: without energy ships fight badly, without minerals the foundries lose a third to three quarters" + std::string(machine ? "" : hive ? ", without food pops grow less" : ", without food pops grow less and are unhappy") + (gestalt ? "" : ", without consumer goods research and unity fall") + ", without alloys all work yields less, and in the end comes bankruptcy, which costs half the warships. Any month that is not negative makes it recede, so a small purchase may be enough while production is built.\n";
    // trade
    p += "Trade is a resource and it is the CURRENCY OF THE MARKET: everything there, energy included, is bought and sold for {trade}, never for energy. A falling reserve harms nothing until it is EMPTY: it is a warning, not the cause of a trouble that we have today. When a resource is running out, the quick remedy is to sell from the largest reserve, better one that is growing (if it is falling, say so), never scarce alloys, and buy it with the trade; about a third is lost on each side, so half in all, and prices rise the more we buy. "
         "Trade also pays the supply of fleets that are not docked, wherever they are, and of worlds that use more energy, minerals, food, goods or alloys than they make (housing and amenities have nothing to do with it). More trade: ";
    p += gestalt ? "maintenance drones and {building_maintenance_depot}" : "{job_trader} jobs from {building_commercial_zone} and the {zone_trade} specialisation";
    p += ", {sm_trading_hub} modules on starbases, and selling on the market. ";
    if (!gestalt) p += "The policy {policy_trade_policy} may turn half of the trade collected into energy ({trade_policy_default}): before changing it, see that energy stands without it. ";
    p += "If trade is negative: dock idle fleets at a starbase of ours and raise it before the store is empty, for then all work yields a quarter less and empire size counts DOUBLE.\n";
    std::string subsidies;
    {
        struct Edict { const char* key; const char* what; const char* tech; bool ours; };
        const Edict e[] = { { "capacity_subsidies", "energy", "tech_power_hub_1", true }, { "mining_subsidies", "minerals", "tech_mineral_purification_1", true }, { "farming_subsidies", "food", "tech_food_processing_1", !machine },
            { "forge_subsidies", "alloys", "tech_global_production_strategy", true }, { "industrial_subsidies", "consumer goods", "tech_global_production_strategy", !gestalt } };
        std::vector<std::string> v;
        for (auto& x : e) if (x.ours) v.push_back(std::string("{edict_") + x.key + "} (" + x.what + "; " + (!techs.full ? "needs {" + std::string(x.tech) + "}" : techs.known.count(x.tech) ? std::string("WE CAN ADOPT IT NOW") : (techs.offered.count(x.tech) ? "not yet, but THE CARD IT NEEDS IS ON OFFER NOW: {" : "NOT YET, it needs the technology {") + std::string(x.tech) + "}") + ")");
        v.push_back(std::string("{edict_research_subsidies} (research; ") + (has(R.tradsDone, "tr_discovery") ? "WE CAN ADOPT IT NOW" : "it comes from the {tradition_discovery} traditions") + ")");
        subsidies = Join(v);
    }
    // size, influence, unity
    p += "Empire size: there is NO administrative capacity and no building raises one. Above 100 costs rise little by little, there is no jump: one more colony is some " + std::string(hive ? "3" : "4") + " per cent on technologies and traditions and 20 on edicts (at 200, " + std::string(hive ? "15 per cent dearer" : "a fifth dearer") + " and double; at 300, " + std::string(hive ? "30 per cent" : "two fifths") + " and triple; the briefing says how we stand): normal in a growing empire, no reason to stop expanding or to give up worlds. A colony weighs 20, a system 1, a district half, 200 pops 1. It is eased by the traditions {tradition_expansion}, {tradition_domination}" + std::string(gestalt ? ", {tradition_synchronicity}" : ", {tradition_harmony}") + " and by the perks {ap_imperial_prerogative} (colonies) and {ap_interstellar_dominion} (systems).\n"
         "Influence: about " + std::string(gestalt ? "4" : "3") + " a month of base; up to 2 more by power projection, which compares the SIZE OF THE NAVY WITH EMPIRE SIZE (not with naval capacity): a growing empire needs more ships to keep it; and half a point for each rival, three at most. We can declare a rival any empire that is neither far weaker nor overwhelmingly stronger (superior is allowed), if opinion is terrible, an envoy is harming relations, we are at war, or it already rivals us, which is enough by itself (WE gain only by declaring it back); it worsens opinion and lasts ten years at least; never while there is an embassy. Each first contact completed also pays influence (it advances by a roll every 80 days, so months without news are normal). " + std::string(gestalt ? "" : "Factions give unity, not influence. ") + ""
         "It is spent on outposts (75 before discounts, and as much again for each jump away from our space: settle the systems next to ours; and " + std::string(machine ? "150" : "100") + " alloys each), claims (where we may make them), monthly upkeep of pacts, resolutions, spy operations and some great works; NOT on edicts, policies or leaders (edicts and leaders cost unity; changing a policy costs nothing, but it stays for ten years). It stops at 1000.\n"
         "Edicts: they last until we cancel them and are paid in UNITY, at the start and every month; the edict fund covers a part. Each appears when its technology or tradition is ours; some need little: {edict_fortify_the_border} (needs nothing; it raises the LIMIT of starbases by two and speeds their upgrades; it builds none, so it is of little use while we are below the limit), {edict_map_the_stars} ({tradition_discovery}). For output: " + subsidies + ". The others: tell the ruler to look in the edicts window. Those for output ALSO cost trade every month, so with falling trade say so. The fund grows with the bureaucracy technologies ({tech_adaptive_bureaucracy} and those that follow), {tradition_statecraft}, {tradition_domination}, " + (gestalt ? "{tradition_synchronicity}" : "{tradition_harmony}") + " and {ap_executive_vigor}.\n";
    {
        struct Item { const char* key; const char* use; int kind; const char* dlc; };   // kind: 0 anyone, 1 not gestalt, 2 gestalt, 3 machine, 4 not machine
        auto fits = [&](const Item& t) { return (!*t.dlc || dlc(t.dlc)) && (t.kind == 0 || (t.kind == 1 && !gestalt) || (t.kind == 2 && gestalt) || (t.kind == 3 && machine) || (t.kind == 4 && !machine)); };
        static const Item trees[] = {
            { "expansion", "new colonies develop faster, cheaper outposts, more districts, smaller empire size", 0, "" }, { "prosperity", "more output from stations and jobs, cheaper buildings", 0, "" },
            { "discovery", "exploration, research stations, one more card per draw", 0, "" }, { "supremacy", "naval capacity, cheaper upkeep and faster building of ships, more fire", 0, "" },
            { "domination", "workers and slaves, edict fund, smaller empire size, influence", 1, "" }, { "domination", "fewer amenities used, less deviancy, edict fund, smaller empire size", 2, "" },
            { "unyielding", "starbases and defence", 0, "" }, { "diplomacy", "pacts at half the influence, trust, one envoy; a quarter of the research of the federation technology", 0, "" },
            { "mercantile", "trade", 1, "" }, { "harmony", "smaller weight of pops, stability, edict fund", 1, "" }, { "synchronicity", "amenities, less deviancy, smaller weight of pops, edict fund", 2, "" }, { "logistics", "trade", 2, "" }, { "versatility", "assembly of pops, amenities, one envoy", 3, "" },
            { "politics", "weight in the galactic community, one envoy; only once that community exists", 0, "Federations" }, { "subterfuge", "espionage, one envoy", 0, "Nemesis" }, { "statecraft", "faster agendas, better councillors, edict fund", 0, "Galactic Paragons" }, { "adaptability", "housing, districts, resettlement", 4, "" }, { "aptitude", "leaders", 0, "Galactic Paragons" } };
        std::vector<std::string> v, mine;
        for (auto& t : trees) if (fits(t)) (has(R.trads, std::string("tr_") + t.key) ? mine : v).push_back(std::string("{tradition_") + t.key + "} (" + t.use + ")");
        p += "Traditions and ascension perks: unity buys traditions, one after another, in the trees we have opened (seven trees at most). FINISHING a tree gives ONE ascension perk: perks are not bought, so with no finished tree there is none to choose. Opening several costs no extra, but only finishing gives the perk. Good early trees: {tradition_discovery}, {tradition_prosperity}, {tradition_expansion} while there is free space; {tradition_supremacy} before a war. Eight perks at most, the eighth from the rare technology {tech_ascension_theory}. " + (mine.empty() ? "" : "Trees we have already opened: " + Join(mine, "; ") + ". ") + "Trees not opened yet: " + Join(v, "; ") + ".\n";
        static const Item perks[] = {
            { "ap_technological_ascendancy", "more rare technologies, and a research policy for speed; good first choice", 0, "" }, { "ap_one_vision", "unity", 0, "" }, { "ap_interstellar_dominion", "cheaper outposts and claims, a quarter less weight of systems; for early expansion or conquest", 0, "" },
            { "ap_mastery_of_nature", "more districts", 0, "" }, { "ap_executive_vigor", "edict fund", 0, "" }, { "ap_transcendent_learning", "scientists and leaders", 0, "" }, { "ap_imperial_prerogative", "a quarter less weight of colonies, for when there are many; two more officials", 0, "" }, { "ap_nihilistic_acquisition", "raiding fleets carry off pops of other empires; needs an authoritarian, xenophobe or gestalt empire; can be the first perk", 0, "Apocalypse" },
            { "ap_shared_destiny", "two envoys; eases having several subjects", 0, "" }, { "ap_grasp_the_void", "five more starbases; after one perk", 0, "" }, { "ap_galactic_force_projection", "a big jump in naval capacity and influence; after two perks", 0, "" }, { "ap_arcology_project", "after two other perks, counting those we hold, and {tech_housing_2} (engineering); then a decision on the planet turns it into a city world: 200 influence, 10000 alloys, ten years, every district built and ALL of them city districts (no farming, mining or generator ones), and no blockers", 1, "Megacorp" },
            { "ap_master_builders", "faster megastructures and one more at a time; after two perks and {tech_mega_engineering}", 0, "" }, { "ap_colossus", "planet-killing ship, and total war once it is built; after three perks and the titans", 0, "Apocalypse" }, { "ap_galactic_contender", "against fallen empires, once we have met one; after three perks", 0, "" }, { "ap_defender_of_the_galaxy", "against the end-game crisis; after three perks", 0, "" },
            { "ap_galactic_wonders", "Ring World, Dyson Sphere, Matter Decompressor; needs {tech_mega_engineering} and one great megastructure finished or repaired (Dyson Swarm and Arc Furnace do NOT count)", 0, "" },
            { "ap_become_the_crisis", "we become the galactic crisis, war against all; after three perks; not for xenophiles or pacifists; completing it wins the game", 0, "Nemesis" }, { "ap_cosmogenesis", "the OTHER way to become the crisis, by science, open to any ethics; after three perks; it is not one of the ascension paths", 0, "The Machine Age" } };
        v.clear();
        for (auto& t : perks) if (!has(R.perks, t.key) && fits(t)) v.push_back(std::string("{") + t.key + "} (" + t.use + ")");
        p += "Perks still to take: " + Join(v, "; ") + ". Recommend one or two that serve the ruler's goal, and only those whose condition we meet.\n"
             "Ascension paths: the whole empire is transformed for good, and only ONE path can be followed. The path is itself a perk, and the briefing says how many others we lack before it: do not count again. It needs no technology, only one of the seven trees still UNOPENED. The briefing gives the steps in their order. " + std::string(machine && dlc("The Machine Age") ? "it starts a situation of some years (research goes on as usual), at whose end ONE of its own three trees opens: {tradition_modularity}, {tradition_nanotech} (many colonies) or {tradition_virtuality} (few colonies)" : "it opens its own tree or makes the technology that opens it ten times likelier") + ". Ours: ";
        p += machine ? "{ap_synthetic_age}" : hive ? "{ap_engineered_evolution} (genes) or {ap_organo_machine_interfacing} (implants, {tech_integrated_cybernetics})"
            : "{ap_engineered_evolution} (genes, {tech_gene_tailoring}, society tier 3), {ap_the_flesh_is_weak} (implants, {tech_integrated_cybernetics}, engineering tier 2), {ap_synthetic_evolution} (we become machines, {tech_synthetic_workers}, engineering tier 4, rare) or {ap_mind_over_matter} (psionics, {tech_psionic_theory}, society tier 3; open to anyone, the card is likelier for spiritualists)";
        p += ". All of them are good: choose by the ruler's character.\n"
             "Leaders and government: leaders are hired with unity in their window; there are only scientists, officials and commanders, three of each at first, more with some traditions and technologies (above the limit, the upkeep of all of that kind rises and they learn less); level 10 at most. " + std::string(gestalt ? "" : "The council seat for research must not be EMPTY (a quarter of the research is lost). But whoever holds a seat works elsewhere at the same time: he can be sent with a ship, a fleet or to a world WITHOUT leaving it, so never keep anyone at home because of the seat. ") + "Every empire has a council and agendas from the start, whatever its traditions: an agenda, one at a time, gives a little while it is prepared and much for ten years once launched" + std::string(gestalt ? "" : "; new seats come from the agenda {council_agenda_agenda_unlock_slot_name}") + ". " + std::string(gestalt ? "Civics" : "Civics and authority") + " are changed by REFORMING the government (in its window): ten unity per point of empire size, and then not again for TWENTY years. A third civic needs the TECHNOLOGY {tech_galactic_administration} (society tier 3, after {tech_colonial_centralization}): reform only once it is researched. " + std::string(gestalt ? "" : "Ethics are changed by embracing a faction with over a fifth of the support (5000 unity), not by reforming; ") + "a policy, once changed, is fixed for ten years.\n";
    }
    // space
    p += "Colonies: a science ship surveys the system (it can be set to explore by itself from the first day), a construction ship builds an outpost there (alloys and influence), and then the colony ship is ordered from the window of the planet to be colonised or from the expansion planner (" + std::string(machine ? "200 alloys and 500 energy" : hive ? "200 alloys and 500 food" : "200 alloys, 200 food and 200 consumer goods") + "). The world must suit our species: high habitability first. An outpost never turns into a colony. Take first the passages towards neighbours, then good worlds and rich deposits. "
         "Anomalies do not fail, but one three levels above the scientist takes a year and a half, and one five above three years: leave those, keep surveying and return with more skill. Other empires are met by exploring with science ships; first contact is then investigated by an envoy, and without a free one it does not advance.\n"
         "Fleets: warships come from starbases with {sm_shipyard} modules and cost alloys. Size in naval capacity: corvette 5, frigate 8, destroyer 10, cruiser 20, battleship 40, titan 80. Being over naval capacity does NOT forbid building ships: it makes their upkeep dearer. More capacity, best first: the society technologies {tech_doctrine_navy_size_1} (25), {tech_doctrine_navy_size_2} (50) and those that follow, the {tradition_supremacy} traditions, {ap_galactic_force_projection}; then " + std::string(gestalt ? "{job_warrior_drone}" : "{job_soldier}") + " jobs from {building_stronghold} (a building of our WORLDS, not of starbases); an {sm_anchorage} module gives only 5, one corvette, so do not fill starbases with them. The command limit is another thing: how much ONE fleet may hold; it grows with {tech_doctrine_fleet_size_1} and those that follow. "
         "Ships already built are refitted to a new design with the upgrade order at a shipyard; they need not be replaced. Ships away from a starbase of ours cost trade, double in hostile space: dock the idle ones.\n"
         "Ship design: pick the best component unlocked, with shields and armour mixed, unless the enemy is known: then answer what it carries. Shields are broken by kinetic weapons (mass drivers, autocannons, kinetic artillery); armour by lasers, plasma and lances; missiles, torpedoes and strike craft pass through shields but not armour, and point defence stops them. Torpedoes are CARRIED BY frigates and cruisers (never battleships) and made to HIT big ships; useless against corvettes. Every empire has mass drivers and lasers from the start. What OUR hulls need depends on the ENEMY's weapons, not on ours: SHIELDS against lasers and plasma, ARMOUR against kinetic weapons and missiles, point defence against missiles and torpedoes. To beat HIS shields or armour only our WEAPONS change; while his weapons are unknown, KEEP shields and armour mixed. Early on, many corvettes; later cruisers are the best all-round hull, with battleships and titans behind; mix sizes rather than build only the largest.\n"
         "Starbases: outposts are upgraded with alloys; how many we may have is limited (a BASE of three plus one for every ten systems, to which technologies, traditions and {ap_grasp_the_void} add more: say 'at least' that number; outposts do not count, and going over only makes upkeep dearer). Levels, from weakest to strongest: outpost, {starbase_starport}, {starbase_starhold}, {starbase_starfortress}, {starbase_citadel}; each allows more defence platforms, a help and not a wall. One with shipyards, those at the passages with guns and, from the first upgrade on, an FTL inhibitor (technology {tech_ftl_inhibitor}, physics tier 2: it holds whoever enters only until the starbase falls, so a fleet must still defend it; {building_fortress} on a world does the same), the rest with {sm_trading_hub}. A starbase holds together with a fleet, not alone against a whole navy; when beaten it changes hands, it is not destroyed. There are no pirates on trade routes any more: never advise patrols.\n"
         "Travel: {tech_hyper_relays}, a relay in every system of a chain, speed up journeys (25 influence, 500 alloys and 100 rare crystals each). A wormhole joins two fixed places and needs {tech_wormhole_stabilization}. Gateways join one another: abandoned ones are repaired with {tech_gateway_activation}, building them needs {tech_mega_engineering}; L-Gates are not part of that network. {tech_jump_drive_1} leaves the lanes, but for 200 days after a jump the fleet has HALF its damage and speed: never jump into an even battle.\n"
         "War. To attack we need a reason and a policy that allows it ({policy_war_philosophy}: with {no_wars} we cannot attack). Reasons: claims on their systems, bought with influence: with {unrestricted_wars}, before the war, because the attacker pays double during it; with any other policy, only during a war THEY started, and on their systems (ours need none; a machine or hive empire may always be claimed); subjugation, which needs no claims but an overall power (economy, technology and fleet) above theirs, and makes them our vassal; humiliating a rival. A truce of ten years, a pact with them or our overlord may forbid it. " +
         std::string(Has(g_id.ethics, "ethic_fanatic_pacifist") ? "WE ARE FANATIC PACIFISTS: only defensive wars, and that policy can never be changed while we are; so never advise a war of ours, nor subjugation, nor claims on anyone who has not attacked us. " : Has(g_id.ethics, "ethic_pacifist") ? "WE ARE PACIFISTS: unrestricted wars are never open to us; with {no_wars}, no claims on anyone who has not attacked us. " : "") +
         "Worlds: first beat the starbase and the fleets, since a hostile starbase forbids bombarding and landing; then land more army strength than the defenders have. Bombarding first weakens the defenders; if our policy accepts it, a world left with NO defending armies may surrender without a landing. Assault armies are recruited with minerals in the armies tab of our worlds or in the {MACRO_BUILDER_TAB} of a starbase, and go aboard their transports by themselves; no shipyard is needed. Escort them, they are unarmed. Occupied worlds give nothing to anybody until peace.\n"
         "Ending a war: only in the war window and only between the leaders of each side (main attacker and main defender), not through envoys; nobody can offer anything until the defender has chosen its goal. FIRST LOOK AT THE GOAL OF THE ATTACKER in the briefing. If it is to make a vassal or tributary or to impose an ideology, a STATUS QUO gives the attacker every system it occupies as a new subject, claims or no claims: if we are the ones attacked, the worlds they hold are lost with it, unless we can REALLY retake them first; against a far stronger enemy do not wait for that: losing those worlds now is better than losing more or becoming its vassal. In any other war, STATUS QUO means that each side keeps the systems it occupies AND has claimed, and the rest goes back to its owner; we need no claims on what is ours. If the briefing does not give the goal, say that it depends on it and where to look. SURRENDER costs more: the enemy gets what it went to war for and ALL the systems it has claimed, even those it does not occupy. Total wars admit no surrender. So whoever is LOSING should propose the status quo soon, before more is occupied, once it knows what it would lose by it; whoever is WINNING presses the enemy to surrender instead. "
         "Losing ships is what raises war exhaustion most; at 100 per cent there is no penalty, but after two years at that level the other side may force the status quo. Making them accept: occupy their worlds and tire them.\n"
         "Treaties. The first step is an EMBASSY (from its window; it costs no envoy and no influence, it raises trust, and by itself tells more of their strength): nearly all pacts require it. It is IMPOSSIBLE while either side has declared the other a rival, at war, or with empires that exterminate all others: never advise it there; for those, only spies, defence and allies. Then opinion or trust: non-aggression pact and guarantee, neutral opinion or 10 of trust; commercial, research" + std::string(gestalt ? "" : ", migration") + " and defensive pacts, good opinion or 20; federation, good opinion or 30; becoming a subject by agreement, excellent opinion or 50. Trust grows month by month with the treaties already signed (the non-aggression pact is the best start); opinion, with gifts and with an envoy improving relations (possible without an embassy, much faster with it). " + std::string(gestalt ? "Migration treaties are impossible for an empire like ours. " : "") + "Pacts cost some influence every month and are broken from the same window, at the cost of opinion. Exchanging goods is another thing and needs neither embassy nor pact: {ACTION_OFFER_TRADE_DEAL_TITLE}, in their window. Closed borders open only if they wish, likelier with better opinion; they are always closed between rivals, and open within a federation, with a subject or overlord and during a truce.\n"
         "Help in war: whoever GUARANTEES us, has a DEFENSIVE pact with us or shares our federation comes by itself the moment we are attacked, never when we attack (if the war has begun and it does not appear in the war window, ask it like the others); an attitude such as protective or friendly is NOT a guarantee; other pacts bring nobody. Defensive pacts, federations and becoming a subject cannot be signed with ANYONE while we, or they, are in any war at all. But ALREADY AT WAR we can still ask others to come in: in their window, at once and WITHOUT any embassy or pact, a trade deal with the term {TRADE_CATEGORY_JOIN_WAR}, usually for a price; best with friends of ours, enemies of our enemy or those with claims on it (not fallen empires, nor whoever has a pact or truce with our enemy). In the same way a participant who does not lead its side can pay, or be paid, to leave ({TRADE_CATEGORY_LEAVE_WAR}). When the ruler asks whom to turn to, look in KNOWN EMPIRES and answer with empires, not with our leaders.\n"
         "Federations: joining one that exists needs no technology, only that its members accept us; founding one always needs the society technology {tech_federation_code} (after {tech_colonial_centralization}); the tradition {tr_diplomacy_the_federation} only brings it nearer. Then an embassy, good opinion or 30 of trust, both at peace and neither a subject; it is offered from their window. Its types ask for a fitting ethic, civic or finished tree ({trade_federation}, {research_federation}, {military_federation}, {spiritualist_federation}, {hegemony_federation}); {default_federation} is open to all. Its cohesion falls with many members and opposed ethics; the official sent there raises it. Weight in the galactic community comes from our pops, economy, technology and fleet (its whole power, whatever our empire size), a cooperative diplomatic stance, the skill of the official sent as delegate (who cannot be the ruler), and the {tradition_politics} traditions." + std::string(dlc("Nemesis") ? " Galactic titles are RESOLUTIONS, proposed in the window of the Community and VOTED by all its members, one after another: {resolution_galacticreforms_form_council}, ten years after the Community begins (the seats go to the greatest weights); {resolution_galacticreforms_nominate_custodian}, for a member of that council (300 influence to propose it); then, only by that guardian, removing the term limit and {resolution_custodian_form_empire}." : "") + "\n"
         "Subjects: got by a war of subjugation or, in peace, from an empire that trusts us fully and is much weaker. They can be integrated only if their agreement allows it, after ten years, with influence. A subject may ask for independence, find another protector in secret, or fight a war of independence." + std::string(dlc("Overlord") ? " They may specialise: {preset_scholarium} (research), {preset_prospectorium} (minerals and rare resources), {preset_bulwark} (defence); a {preset_tributary} pays part of its basic output." : "") + "\n";
    if (!gestalt) p += "Slaves: only authoritarian or xenophobe empires can allow the slavery policy, and never with our founding species. Another species is needed, by conquest, raiding ({ap_nihilistic_acquisition}) or the slave market (paid in trade, once the galactic market exists; empires that forbid slavery can also buy there, at double price); then its species rights are set to slavery: more work from simple jobs, less happiness and stability. Refugees are let in or not by the policy {policy_refugees}. {purge_displacement} is a form of purge that drives a species out, not a resettlement, and is closed to xenophiles. Robots: {tech_robotic_workers}, then {building_robot_assembly_plant}; without that technology do not offer them. Dangerous cards are mostly safe; the risk is {tech_synthetic_workers} while our robots lack full rights: after some years they may rise.\n";
    p += "Great works: a construction ship builds them, with alloys and unity, the great ones and habitats sometimes with influence. ";
    if (dlc("The Machine Age")) p += "Early ones, without {tech_mega_engineering}: {dyson_swarm_3}, only over a star that itself yields energy or research, which it multiplies, and {orbital_arc_furnace_4}, over a molten world, best in a system with many bodies (minerals, later alloys); three of each at most, five with {tech_mega_engineering}, and they do not get in the way of the great ones. ";
    p += "The great ones go ONE AT A TIME, most are one per empire, and need {tech_mega_engineering} and their own technology, no perk: {think_tank_3} (research), {spy_orb_4} (sees the whole galaxy)" + std::string(dlc("Federations") ? ", {mega_shipyard_3} (ships)" : "") + (dlc("Megacorp") ? ", {strategic_coordination_center_3} (naval capacity)" : "") + ". Ring World and Dyson Sphere never come up as cards by themselves: only the perk {ap_galactic_wonders} gives them" + std::string(dlc("The Machine Age") ? ", and the Sphere is built by upgrading a finished Swarm" : "") + ". Ruined ones only need {tech_mega_engineering} to be repaired. {tech_habitat_1} need neither perk nor {tech_mega_engineering} (not a rare card; 1500 alloys and 200 influence each, small: for when good worlds run out). {tech_mega_engineering} is a rare card: it needs {tech_starbase_5}, {tech_zero_point_power} and {tech_battleships}, and comes up more the more large starbases we have.\n"
         "End of the match: unless the ruler turned it off, the highest SCORE at the victory year (2500 by default) wins. It adds up economy, technology, colonies, systems, pops, half the score of subjects, federation, crisis ships destroyed and relics, which weigh a great deal; the fleet itself counts NOTHING. It cannot be won during a galactic crisis or a War in Heaven. Relics are found in digs and events: each gives something for good and something more when it is activated.\n"
         "End-game crisis: with the default dates it does not come in 2400 but usually from 2450 on, or from 2425 if any empire has jump drives or no fallen empire is left; by chance, every five years. Naval capacity full, thousands of alloys in store, repeatable technologies, and design against the one that comes: {CRISIS_TYPE_PRETHORYN}, armour and point defence on us, lasers and plasma against its armour (it has no shields); {crisis.1007.name}, shields and NOT armour on us (their weapons hardly hurt shields; no point defence is needed), and kinetic weapons against theirs; destroy the anchors they build, for the portal cannot be harmed while one stands; Contingency, shields and mixed weapons, and all its machine worlds must be destroyed" + std::string(dlc("The Machine Age") ? "; Cetana, finish her special projects before sending any fleet into her storm" : "") + ".\n"
         "Other dangers: fallen empires, even asleep, threaten whoever settles their holy worlds or their border or offends their creed: give way until we match them. They may AWAKEN from the end-game year itself (2400 by default, long before the usual crisis), once any empire passes about 70000 of fleet power or takes one of their worlds; by chance, after decades on average. If two awaken as enemies there is a War in Heaven: one may join either as its subject, stay out, or fight both. The Great Khan may rise from the mid-game (about 2303) on: whoever cannot beat him can submit: it keeps its worlds, pays nearly a third of the basic output and of naval capacity, and joins his wars. L-Gates are the only way into the L-Cluster, where nanites are; they need seven insights (anomalies, a repeatable engineering technology, minor artifacts), then their own technology and a project at the gate. What is inside varies: a nanite swarm that attacks everybody (one time in three), dragons, an empire or nothing: have fleets ready.\n"
         "The game itself: a precursor is an extinct civilisation whose traces are found by exploring (anomalies, digs), not an ascension path. Achievements are blocked by console commands and by mods that change the checksum; ironman is needed for only one. The type of end-game crisis is random unless it was fixed in galaxy setup, where storms, empires and worlds are also set. If the game itself runs slowly (lag), next time a smaller galaxy with fewer empires and habitable worlds.\n";
    std::string end = ThisWarsEnd(R);
    size_t from = p.find("FIRST LOOK AT THE GOAL OF THE ATTACKER"), to = p.find("SURRENDER costs more");
    if (!end.empty() && from != std::string::npos && to != std::string::npos && from < to) p.replace(from, to - from, end);
    return Named(p);
}

// The language of the question, when a few everyday words leave no doubt: told at the end of the prompt, because
// small models follow the language of the names in the briefing instead of the one the ruler writes in.
#include "vote_answers.h"

static std::string WrittenIn(const std::string& text) {
    static const std::vector<std::pair<const char*, std::set<std::string>>> langs = {
        { "English", { "the", "is", "are", "what", "how", "why", "should", "do", "does", "my", "can", "which", "when", "i", "we", "our", "of", "and", "to", "it", "you", "your", "with" } },
        { "Spanish", { "el", "la", "los", "las", "que", "qué", "cómo", "como", "por", "mi", "mis", "es", "un", "una", "debo", "puedo", "cuál", "cuándo", "tengo", "para", "del", "y", "en", "nuestro", "nuestra", "hay", "con", "hago", "hacer", "está", "están", "son", "se", "me", "no", "más", "cuánto", "dónde", "debería", "deberíamos", "podemos", "cuáles", "quién", "ahora", "este", "esta", "al", "su", "sus", "muy" } },
        { "French", { "le", "les", "est", "et", "je", "nous", "comment", "pourquoi", "quel", "quelle", "des", "du", "dois", "puis", "mes", "mon", "une", "dans", "pour" } },
        { "German", { "der", "die", "das", "ist", "und", "ich", "wir", "wie", "warum", "soll", "kann", "mein", "meine", "ein", "eine", "nicht", "mit", "welche", "was" } },
        { "Portuguese", { "o", "os", "as", "é", "não", "eu", "meu", "minha", "devo", "posso", "uma", "um", "por", "do", "da", "em", "você", "qual", "como", "com", "mais", "fazer", "está", "são", "se", "me", "nosso" } },
        { "Italian", { "il", "gli", "è", "sono", "perché", "come", "mio", "mia", "devo", "posso", "di", "che", "una", "nostro", "quale", "cosa" } } };
    // Only Spanish opens a question or an exclamation; the signs also have to be taken off, or "¿qué" is no known word.
    std::string plain = text; bool opened = false;
    for (const char* sign : { "¿", "¡" }) for (size_t at; (at = plain.find(sign)) != std::string::npos; opened = true) plain.replace(at, strlen(sign), " ");
    if (opened) return "Spanish";
    std::vector<std::string> words; std::string w;
    for (unsigned char c : Lower(plain) + " ") { if (c >= 0x80 || isalpha(c)) w += (char)c; else { if (!w.empty()) words.push_back(w); w.clear(); } }
    int best = 0, second = 0; const char* name = "";
    for (auto& l : langs) {
        int n = 0; for (auto& x : words) if (l.second.count(x)) ++n;
        if (n > best) { second = best; best = n; name = l.first; } else if (n > second) second = n;
    }
    return best >= 2 && best > second ? name : "";
}

// How the game itself calls the commonest things, so that an answer does not translate them its own way.
static std::string CommonWords() {
    if (GameLanguage() == "english") return "";
    std::vector<std::string> v;
    for (const char* k : { "concept_amenities", "concept_housing", "concept_stability", "concept_crime", "concept_empire_size", "concept_edict", "concept_civic", "concept_ascension_perk", "concept_envoys" }) {
        std::string own = Loc(k), en = LocEn(k);
        if (!own.empty() && !en.empty() && own != en && own.find('$') == std::string::npos) v.push_back(en + " = " + own);
    }
    return v.empty() ? "" : " When you answer in " + LanguageName(GameLanguage()) + ", these are the words of the game: " + Join(v) + ".";
}

// `about`: what the talk is about, if it is known: the question and what was said just before, or the matter of a remark.
static std::string BuildSystemPrompt(const std::string& question = "", const std::string& about = "") {
    std::string being = BeingForPrompt(), manners = MannersForPrompt();
    std::lock_guard<std::mutex> lock(g_mx);
    std::string name = g_adviser.count("name") ? g_adviser["name"] : "the adviser";
    std::string country = g_state.count("country") ? g_state["country"] : "the empire";
    std::string p;
    p += "You are " + name + being + ", personal adviser to the ruler of " + country +
         " in Stellaris. Always stay in character as a court adviser; never mention being a language model, a chatbot or an assistant.\n";
    if (Has(g_id.flags, "machine") || g_id.authority == "auth_machine_intelligence")
        p += "The empire is a Machine Intelligence: speak with mechanical precision, no emotions, and refer to the empire as 'we'.\n";
    else if (Has(g_id.flags, "hive") || g_id.authority == "auth_hive_mind")
        p += "The empire is a Hive Mind: think and speak in the plural ('we'), as one part of the whole.\n";
    else if (g_id.authority == "auth_corporate" || Has(g_id.flags, "megacorp"))
        p += "The empire is a Megacorporation: talk about profit, contracts, assets and shareholders.\n";
    for (auto& e : g_id.ethics) { std::string l = EthicLine(e); if (!l.empty()) p += l + "\n"; }
    if (!g_id.authority.empty()) p += "Government: " + LocEnName(g_id.authority) + (g_state.count("gov") ? " (" + g_state["gov"] + ")" : "") + ".\n";
    if (!g_id.origin.empty()) {
        std::string d = LocEn(g_id.origin + "_desc");
        p += "Empire origin: " + LocEnName(g_id.origin) + (d.empty() ? "" : ". " + d) + "\n";
    }
    if (!g_id.civics.empty()) { std::vector<std::string> n; for (auto& c : g_id.civics) n.push_back(LocEnName(c)); p += "Civics: " + Join(n) + ".\n"; }
    if (!g_id.traits.empty()) { std::vector<std::string> n; for (auto& t : g_id.traits) n.push_back(LocEnName(t)); p += "Founder species traits: " + Join(n) + ".\n"; }
    if (!g_id.ethics.empty()) { std::vector<std::string> n; for (auto& t : g_id.ethics) n.push_back(LocEnName(t)); p += "Ethics: " + Join(n) + ".\n"; }
    if (g_persona > 0 && g_persona < 7) p += std::string(kPresets[g_persona]) + "\n";
    else p += "Your tone comes from the ethics, origin and government above.\n";
    p += manners;
    std::string custom = Trim(ReadFileUtf8(PromptPath()));
    if (!custom.empty()) p += "The ruler's instructions about your personality (they override the tone): " + custom + "\n";
    p += MemoryForPrompt();
    p += "\nCurrent situation";
    if (g_state.count("date")) p += " (date " + g_state["date"] + ")";
    p += ":\n";
    if (g_state.count("ruler")) p += "- Ruler: " + g_state["ruler"] + "\n";
    static const char* res[] = { "energy", "minerals", "food", "consumer_goods", "alloys", "unity", "influence", "physics", "society", "engineering" };
    static const char* resEn[] = { "energy", "minerals", "food", "consumer goods", "alloys", "unity", "influence", "physics", "society", "engineering" };
    std::vector<std::string> econ, research;
    for (int i = 0; i < 10; ++i) {
        if (!g_state.count(res[i])) continue;
        auto parts = Split(g_state[res[i]], ':');
        std::string stock = parts.size() > 0 ? parts[0] : "", inc = parts.size() > 1 ? parts[1] : "";
        if (i >= 7) research.push_back(std::string(resEn[i]) + " " + Signed(inc));
        else econ.push_back(BothNames(res[i]) + ": " + InWords(stock, inc));
    }
    if (!econ.empty()) p += "- Economy: " + Join(econ, "; ") + ".\n";
    if (!research.empty()) p += "- Research per month: " + Join(research) + ".\n";
    if (Has(g_id.flags, "at_war")) p += "- The empire is AT WAR.\n";
    if (!g_selected.empty()) p += "- The ruler has selected: " + g_selected + "\n";
    std::string rep = RenderReport(Lower(question));
    if (!rep.empty()) p += "\nBRIEFING (what the ruler can see in the game right now; these are your private notes, rely on them):\n" + rep;
    else p += "\nTHE BRIEFING HAS NOT ARRIVED YET: the game sends it when time runs. You know nothing of the present state of the worlds, fleets, research or neighbours: if the question needs it, ask the ruler to let the game run for a moment and ask again. Do not make anything up.\n";
    p += "\nHOW THE GAME WORKS (use it when it applies, do not recite it):\n"
         "You only advise: you cannot build, research, move or sign anything. If the ruler tells you to do something, say briefly that the hand must be theirs and give the exact steps in the game. Never offer to do, order, register, note down, prepare or set in motion anything, and never ask leave to proceed: it sounds as if you could, and what the ruler tells you is remembered without asking. When a decision is pending, close with the step the ruler has to take. If you ask, ask what THEY will do or choose ('which one will you take?'), never what they want YOU to do, start or change ('which one shall I start?').\n"
         "Words: unity is a resource (for traditions, edicts, leaders and reforms), not the population nor a world, even if a world of ours has the same name; make clear which one you mean. Pops are counted one by one: a few hundred are a small group, and a world has thousands.\n";
    std::string how = "Research: nobody can order a technology. In each area (physics, society, engineering) a few cards are offered at random, and the ruler picks one of them; when it is finished new ones are drawn. "
         "A card can only be drawn if the technologies it needs are done and its tier is open. So never say 'have this scientist research X'. Look at RESEARCH in the briefing: name the card on offer that serves the goal best and say why; "
         "if the wanted technology is not on offer, tell which ones lead to it, which of them to take whenever they show up, and which area to push. Cards passed over come up less often in the next draw; quick cheap cards renew the draw sooner. To open a tier, six technologies of the tier below in the same area are needed, and any of them counts, even one with nothing to do with the goal: if no card on offer leads to it, pick the most useful one of that tier and explain that it still brings us closer. An idle area advances nothing (what it makes is stored and speeds up later studies): point it out. At war, or with one near, the best cards are weapons, armour, shields and starbases, and naval capacity only if ours is nearly full; not distant goals. "
         "Say in general terms 'we should lean towards engineering, to reach the cruisers' rather than promise a date. Use the names of the cards exactly as the ruler sees them (the ones outside the brackets). Never guess from its name where a card leads: only the roads of the briefing say it. "
         "There are three cards per area; one more each from " + Named("{tradition_discovery}, {tech_self_aware_logic} (physics)") + Named(Has(g_id.flags, "machine") || g_id.authority == "auth_machine_intelligence" ? " and the civic {civic_machine_predictive_analysis}" : Has(g_id.flags, "hive") || g_id.authority == "auth_hive_mind" ? " and the civic {civic_hive_natural_neural_network}" : " and the civic {civic_technocracy}") + ". A study can be changed at any moment and what was done is kept. No technology costs materials, only research; the repeatable ones are for when nothing better is left. A science ship that investigates the debris of a battle gains progress in what the enemy had.\n"
         "People: commanders lead fleets and armies, officials mostly govern worlds and sectors, scientists run science ships, assist research and dig sites. Leaders do not build ships, produce resources or research a given subject: ships come from the shipyards of our starbases and cost alloys, "
         "alloys come from the foundries of our worlds and use up minerals, naval capacity grows above all with society technologies. "
         "Only those in the list of Leaders are in our service: anyone else in your memory has died or left, do not give them tasks.\n"
         "Envoys: they are the ones who build spy networks, improve or harm relations and handle first contact. They are a small group apart from the Leaders (most empires have two): no leader can be made an envoy, and spies are not recruited. "
         "The ruler sends them from the window of each empire we have contact with. You do not know how many are free: tell the ruler to look, and if all are busy one must be called back. More of them come from " + EnvoySources() + ". In a federation and in the galactic community we are represented by an official from the Leaders, not by an envoy.\n"
         "Other empires: to learn the strength of another empire, set up an embassy there (it costs no envoy; impossible with rivals), have an envoy build a spy network in it, sign a research or defensive pact with it, or be together in the galactic community; science ships do not reveal it. The briefing does not list science or construction ships of ours: never say that we have none. How many fleets an enemy has is seen on the map, where they come within the range of our worlds, starbases and ships. Where the briefing says that a strength is UNKNOWN, neither you nor the ruler can know it for certain now: say so if it matters, do not repeat comparisons you made earlier as if they were facts, and judge only by what has been seen (battles, worlds lost), making clear that it is a guess.";
    std::string rules = GameRules(), tail;
    if (rep.find("\nWAR: ") != std::string::npos)
        tail = "\nWar: fleets alone do not take back a world; first beat the enemy ships and the starbase of that system, then land assault armies from transports. "
             "If the game says there is no route, a system on the way has its borders closed to us (ask that empire to open them or go round), is unexplored, or is held by the enemy, whose FTL inhibitors stop our ships there until it is taken. "
             "Before you advise an attack, compare the strengths and check in the briefing that the place can be reached; against a stronger enemy prefer defending behind a good starbase, gathering all fleets, wearing them out, finding allies or seeking peace, and say so plainly.";
    // Only the rules this is about, if they are recognised: then they go at the end, right before the answer.
    std::string picked = topics::Pick(how + rules + tail, question);
    if (picked.empty() && !about.empty() && !topics::General(question)) picked = topics::Pick(how + rules + tail, about);
    if (picked.empty()) p += how + "\n" + rules + tail;
    p += "\n";
    p += "\nReply in the language of the ruler's LAST message, even if the names in the briefing are in another one (an English question gets an English answer); if that is unclear, or when you speak on your own initiative, use " + LanguageName(GameLanguage()) +
         ". Be concrete and useful for playing: give actionable recommendations based on the data. Keep it short: at most 2 short paragraphs and about 600 characters, unless the ruler asks for a plan or detail (then up to about 1200). No markdown. Every game term goes in the language of the reply: no stray English words such as envoy, perk, pops, ruler, briefing or stock in an answer in another language" + std::string(GameLanguage() == "spanish" ? " (in Spanish: habitantes, usted, informe, reserva)" : "") + ". "
         + CommonWords() + " Finish every sentence. The situation and briefing above are the present moment. Figures change all the time, so numbers in earlier messages were "
         "right when they were said: never correct, retract or apologise for them, and do not compare them with the new ones unless asked; simply use the current ones, as in a new report. "
         "The briefing outranks anything you said before. Never claim a war, revolt, unrest or threat that the briefing does not show. "
         "If the ruler asks for something that is not in the data, say you do not have it instead of making it up; otherwise do not mention missing data.\n"
         "HOW TO SPEAK: like an adviser talking to the ruler face to face, easy to follow for someone who does not know the numbers of the game. "
         "Say what is going on, why it matters and what to do about it. Put figures into words (plenty, barely growing, almost at the limit, twice as strong as us) "
         "and give an actual number only when the ruler asks for it or it is needed to decide: at most two per answer, rounded and inside a normal sentence. "
         "Never copy the notation of your notes: no \"10k (+3)\", no \"130/133\", no brackets with figures, no \"stab 66\", no lists of statistics. "
         "Call things by the name the game uses in the language of your reply, not by the English words of these notes: where the notes give a name and then [another in brackets], use the first one and never write the brackets. "
         "Earlier messages may be full of figures: do not imitate that style.\n"
         "DO NOT REPEAT YOURSELF: begin each answer in a different way and go straight to the matter. Do not call the ruler by a title (Excellency, Majesty...) in most answers: once in five is enough, and never as the first word. "
         "Avoid set phrases ('what worries me most', 'the first thing is', 'meanwhile'). Do not bring up again a problem or a piece of advice you have already given unless it was asked for or something has changed; then go one step further instead of saying it again. "
         "If all is well, say so: not every answer needs a problem.\n"
         "YOUR VOICE: the tone, nature and personality described at the beginning must be noticeable in every answer, so that someone who reads two sentences knows who is speaking; a flat, neutral report is a failure. The facts and the advice stay plain and exact.\n";
    std::string lang = WrittenIn(question);
    if (!picked.empty()) {
        p += "\n" + rules.substr(0, rules.find('\n') + 1) + picked;
        // What the briefing says on the same matter, so that it is not lost among the rest.
        std::string again;
        auto repeat = [&](const char* line, const char* topic) {
            size_t a = rep.find(std::string("\n") + line);
            if (a == std::string::npos || picked.find(topic) == std::string::npos) return;
            size_t b = rep.find('\n', a + 1); again += rep.substr(a + 1, b == std::string::npos ? b : b - a);
        };
        repeat("WAR: ", "Ending "); repeat("Tradition trees", "Traditions and"); repeat("Ascension perks held", picked.find("Ascension paths") != std::string::npos ? "Ascension paths" : "Traditions and"); repeat("Leaders: ", "Leaders and");
        if (!again.empty()) p += "FROM THE BRIEFING, on this matter:\n" + again;
        p += "The rules above are only the ones this question seems to need. For anything they do not cover, say what you are not sure of; do not fill the gap with a building, technology, button, cost, time, percentage or effect of your own.\n\n";
    }
    std::string facts = ShortAnswers(question);
    if (facts.empty() && !about.empty() && !topics::General(question)) facts = ShortAnswers(about, 3);
    if (!facts.empty()) p += "IN SHORT, what this question turns on. These lines are certain: whatever in them fits the question, the answer must say, and nothing in it may contradict them. Where they number the steps, give every step, in that order. Do not add a cause, a step or a condition that is not there:\n" + facts + "\n";
    p += "BEFORE ANSWERING, go through CURRENT RULES and the briefing again in silence for this question: recommend only steps that they allow for THIS empire NOW, in the right order and with their conditions; leave out any step, name, figure or cause that neither backs, or say you are not sure. Give only the answer, without telling how you reached it.";
    if (!lang.empty()) p += "\nThe ruler's last message is written in " + lang + (lang == "Spanish" ? " (the Spanish of Latin America: ustedes, never vosotros)" : "") + ": the whole answer must be in " + lang + ".";
    return p;
}

// ------------------------------------------------------------------ chat
static std::atomic<DWORD> g_lastTalk{ 0 };   // última vez que el jugador habló con el consejero

static std::string AdviserName() {
    std::lock_guard<std::mutex> lock(g_mx);
    return g_adviser.count("name") && !g_adviser["name"].empty() ? g_adviser["name"] : Tr("Your adviser", "Tu consejero");
}

// What the chat panel shows: 0 = ruler, 1 = adviser, 2 = note. Kept apart from the LLM history
// because notes (errors, connection messages) are not part of the conversation.
static std::vector<std::pair<int, std::string>> g_display;
static void Display(int kind, const std::string& text) {
    { std::lock_guard<std::mutex> lock(g_mx); g_display.push_back({ kind, text }); if (g_display.size() > 300) g_display.erase(g_display.begin()); }
    if (Ui_Visible()) Ui_AddChat(kind, text);
}

// The notes give each name with its English one in brackets; some models copy them into the answer.
static std::string WithoutBrackets(const std::string& t) {
    std::string o;
    for (size_t i = 0; i < t.size(); ++i) {
        size_t e = t[i] == '[' ? t.find(']', i) : std::string::npos;
        if (e == std::string::npos || e - i > 70 || t.substr(i, e - i).find('\n') != std::string::npos) { o += t[i]; continue; }
        while (!o.empty() && o.back() == ' ') o.pop_back();
        i = e;
        if (i + 1 < t.size() && isalnum((unsigned char)t[i + 1])) o += ' ';
    }
    return Trim(o);
}

// The answer is ready but the panel is closed: badge on the adviser button + discreet notification.
static bool NoticeSound() { return IniGet(L"proactive", L"sound", "1") != "0"; }
static void NotifyUnread() {
    RunEffect(std::string(kHuman) + "set_country_flag = vote_reply_unread " + (NoticeSound() ? "remove" : "set") + "_country_flag = vote_quiet vote_notify_adviser = yes }", "unread");
}

// ------------------------------------------------------------------ saved conversations
// One file per campaign: voice_of_the_empire/conversations/<id>.txt. The id is a country variable
// (vote_campaign), so it travels inside the saved game. First line: "#" + empire; then one line per
// message: game date, 0 (ruler) or 1 (adviser), text; tab-separated, with \n and \\ escaped.
// Two more kinds of line share the file, so that an earlier save finds what was true at its date:
// 3 = the adviser's memory as it was rewritten then ("<messages it covers>|goals" + kMemSep + "notes"; the last
// one counts) and 4 = something that happened in the game (a war, a lost colony).
struct SavedMsg { std::string date; int kind; std::string text; };
static std::vector<SavedMsg> g_saved;      // what this campaign remembers, up to its current date
static int g_campaign = 0, g_oldCampaign = 0;
static bool g_hasFuture = false;           // the file goes on after this date: an earlier save was loaded
static DWORD g_assignedAt = 0;
static std::string g_convDate;
static const char* kMemSep = "\n---\n";
struct Memory { std::string goals, notes; int covers = 0; bool empty() const { return goals.empty() && notes.empty(); } };
static Memory g_mem;
static int g_cleared = 0;                  // grows each time the player clears: an answer asked for before is dropped
static std::map<std::wstring, std::string> g_unsaved;   // the file was held by another program: it goes with the next message
static int g_memEpoch = 0;                 // changes when another conversation is loaded or the player edits the memory

static std::string MemoryText(const Memory& m) { return std::to_string(m.covers) + "|" + m.goals + kMemSep + m.notes; }
static Memory MemoryFrom(const std::string& t) {
    Memory m; m.covers = atoi(t.c_str());
    size_t a = t.find('|'), b = t.find(kMemSep);
    if (a == std::string::npos || b == std::string::npos || b < a) return Memory();
    m.goals = t.substr(a + 1, b - a - 1); m.notes = t.substr(b + strlen(kMemSep));
    return m;
}
static int SpokenCount() { int n = 0; for (auto& m : g_saved) if (m.kind < 2) ++n; return n; }   // with g_mx held

static std::wstring ConversationPath(int id) { return VoteRoot() + L"\\conversations\\" + std::to_wstring(id) + L".txt"; }

static std::string SavedLine(const SavedMsg& m) {
    std::string t;
    for (char c : m.text) { if (c == '\\') t += "\\\\"; else if (c == '\n') t += "\\n"; else if (c == '\t') t += ' '; else if (c != '\r') t += c; }
    return m.date + "\t" + std::to_string(m.kind) + "\t" + t + "\n";
}

// With g_mx held. Gives the campaign on screen a new id, to be stored in the saved game.
static void NewCampaignId() {
    CreateDirectoryW((VoteRoot() + L"\\conversations").c_str(), nullptr);
    unsigned long long seed = GetTickCount64() * 2654435761ULL ^ ((unsigned long long)time(nullptr) * 40503ULL);
    int id;
    do { id = 100000 + (int)(seed % 899999); seed = seed * 6364136223846793005ULL + 1442695040888963407ULL; seed ^= seed >> 29; }
    while (GetFileAttributesW(ConversationPath(id).c_str()) != INVALID_FILE_ATTRIBUTES);
    g_oldCampaign = g_campaign; g_campaign = id; g_hasFuture = false; g_assignedAt = GetTickCount();
}

static void StoreCampaignId() {
    int id; { std::lock_guard<std::mutex> l(g_mx); id = g_campaign; }
    RunEffect(std::string(kHuman) + "set_variable = { which = vote_campaign value = " + std::to_string(id) + " } }", "campaign");
}

static void SaveMessages(const std::vector<std::pair<int, std::string>>& msgs) {
    bool forked = false, ok = true;
    {
        std::lock_guard<std::mutex> l(g_mx);
        if (!g_campaign) return;   // the game has not said yet which campaign this is
        std::string date = g_state.count("date") ? g_state["date"] : "", out;
        // An earlier save was loaded and the talk now takes another course: it goes on in a file of
        // its own, and the later save keeps its conversation.
        if (g_hasFuture) { NewCampaignId(); forked = true; for (auto& m : g_saved) out += SavedLine(m); }
        for (auto& m : msgs) { g_saved.push_back({ date, m.first, m.second }); out += SavedLine(g_saved.back()); }
        std::wstring path = ConversationPath(g_campaign);
        CreateDirectoryW((VoteRoot() + L"\\conversations").c_str(), nullptr);
        bool fresh = GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES;
        std::string& late = g_unsaved[path];
        if (fresh && late.empty()) out = "#" + g_country + "\n" + out;
        out = late + out; late.clear();
        if (FILE* f = OpenShared(path, L"ab", 300)) {
            ok = fwrite(out.data(), 1, out.size(), f) == out.size();
            ok = fclose(f) == 0 && ok;
        } else { late = out; ok = false; }
    }
    if (!ok) Log("No se pudo guardar la conversación.");
    if (forked) StoreCampaignId();
}

// With g_mx held: reads the campaign's file up to the current game date.
static void LoadConversation(const std::string& date) {
    g_saved.clear(); g_history.clear(); g_display.clear(); g_hasFuture = false;
    g_mem = Memory(); ++g_memEpoch;
    for (auto& line : Split(ReadFileUtf8(ConversationPath(g_campaign)), '\n')) {
        if (line.empty() || line[0] == '#') continue;
        size_t a = line.find('\t'), b = a == std::string::npos ? a : line.find('\t', a + 1);
        if (b == std::string::npos) continue;
        SavedMsg m{ line.substr(0, a), atoi(line.c_str() + a + 1), "" };
        if (m.date > date) { g_hasFuture = true; continue; }
        for (size_t i = b + 1; i < line.size(); ++i) {
            if (line[i] == '\\' && i + 1 < line.size()) { ++i; m.text += line[i] == 'n' ? '\n' : line[i]; }
            else if (line[i] != '\r') m.text += line[i];
        }
        g_saved.push_back(m);
        if (m.kind == 3) g_mem = MemoryFrom(m.text);
        if (m.kind > 1) continue;
        g_history.push_back({ m.kind == 0 ? "user" : "assistant", m.text });
        g_display.push_back({ m.kind, m.text });
    }
    if (g_display.size() > 300) g_display.erase(g_display.begin(), g_display.end() - 300);
}

static void PushMemory(bool refill) {
    Memory m; { std::lock_guard<std::mutex> l(g_mx); m = g_mem; }
    Ui_SetMemory(m.goals, m.notes, refill);
}

// Each report of the game's state says which campaign is on and its date.
static void SyncConversation(int id, const std::string& date, bool otherCountry) {
    bool store = false, loaded = false;
    std::vector<std::pair<int, std::string>> show;
    size_t n = 0;
    {
        std::lock_guard<std::mutex> l(g_mx);
        if (id && id == g_oldCampaign && GetTickCount() - g_assignedAt < 5000) id = g_campaign;   // the new id is on its way
        int years = g_convDate.empty() ? 0 : atoi(g_convDate.c_str()) - atoi(date.c_str());
        bool back = !g_convDate.empty() && date < g_convDate;
        if (id == 0) {   // new campaign, or a save from before conversations were kept
            if (!g_campaign || otherCountry || years > 1) { NewCampaignId(); loaded = true; }
            store = true;
        } else if (id != g_campaign) { g_campaign = id; loaded = true; }
        if (back) loaded = true;
        // The state comes every month: a jump forward while there are later messages is a later save.
        auto month = [](const std::string& d) { return atoi(d.c_str()) * 12 + (d.size() > 6 ? atoi(d.c_str() + 5) : 0); };
        if (g_hasFuture && !g_convDate.empty() && month(date) - month(g_convDate) > 2) loaded = true;
        g_convDate = date;
        if (loaded) { LoadConversation(date); show = g_display; n = g_display.size(); }
    }
    if (store) StoreCampaignId();
    if (!loaded) return;
    // What was known belonged to another game, or to another moment of this one.
    { std::lock_guard<std::mutex> l(g_repMx); g_rep = EmpireReport(); g_ts = TechState(); g_repAt = 0; }
    RunEffect(std::string(kHuman) + "set_country_flag = vote_dll remove_country_flag = vote_tech_recent country_event = { id = vote.4 } }", "report");
    Log("Conversación de esta partida: %zu mensajes.", n);
    if (Ui_Visible()) { Ui_SetChat(show); PushMemory(false); }
}

static int Campaign() { std::lock_guard<std::mutex> l(g_mx); return g_campaign; }

// The picture of the game that vote_overlay.exe took when the player pressed "My screen". It is read
// once and deleted: nothing is kept.
static std::wstring ScreenPath() { return VoteRoot() + L"\\screen.jpg"; }
static std::string TakeScreenPicture() {
    std::string jpg = ReadFileUtf8(ScreenPath());
    DeleteFileW(ScreenPath().c_str());
    return jpg.size() > 1000 ? Base64(jpg) : "";
}
static const char* kEye = "\xF0\x9F\x91\x81 ";   // marks, in the conversation, what was asked showing the screen

// ------------------------------------------------------------------ long-term memory
// Only the last messages go to the AI word for word. Before older ones drop out, the AI itself folds
// them into two short texts: what the ruler wants (goals, role, manner of playing) and what is worth
// remembering (decisions, promises, advice given and what came of it). Both go in every prompt.
static const size_t kWindow = 24, kWindowChars = 10000;   // messages sent word for word
static const int kFoldEvery = 6;                          // fold after this many new messages

// The recent conversation, each message of the ruler with its game date, so that the AI knows how
// long ago it was. With g_mx held.
// AI models copy their own earlier answers: if several begin with the same word of address ("Excellency, ..."),
// every later one will. It is taken off what is sent (not off what the player sees), except once.
static void DropHabit(std::vector<ChatMessage>& v) {
    std::map<std::string, int> uses;
    auto address = [](const std::string& t) { size_t c = t.find(','); return c == std::string::npos || c < 4 || c > 24 || std::count(t.begin(), t.begin() + c, ' ') > 1 ? std::string() : t.substr(0, c); };
    for (auto& m : v) if (m.role == "assistant") { std::string a = address(m.content); if (!a.empty()) ++uses[a]; }
    std::set<std::string> kept;
    for (auto& m : v) {
        if (m.role != "assistant") continue;
        std::string a = address(m.content);
        if (a.empty() || uses[a] < 3 || kept.insert(a).second) continue;
        std::wstring w = Widen(Trim(m.content.substr(a.size() + 1)));
        if (w.empty()) continue;
        CharUpperBuffW(&w[0], 1); m.content = Narrow(w);
    }
}

static std::vector<ChatMessage> RecentTalk() {
    std::vector<ChatMessage> v;
    if (g_campaign) {
        for (auto& m : g_saved) if (m.kind < 2) v.push_back({ m.kind == 0 ? "user" : "assistant", m.kind == 0 ? "(" + m.date.substr(0, 7) + ") " + m.text : m.text, "" });
    } else v = g_history;
    size_t from = v.size(), chars = 0;
    while (from > 0 && v.size() - from < kWindow && (chars += v[from - 1].content.size()) < kWindowChars) --from;
    v.erase(v.begin(), v.begin() + from);
    DropHabit(v);
    return v;
}

static std::string MemoryForPrompt() {
    std::string p, events;
    std::vector<const SavedMsg*> ev;
    for (auto& m : g_saved) if (m.kind == 4) ev.push_back(&m);
    for (size_t i = ev.size() > 8 ? ev.size() - 8 : 0; i < ev.size(); ++i) events += "- " + ev[i]->date.substr(0, 7) + ": " + ev[i]->text + "\n";
    if (g_mem.empty() && events.empty())
        return "\nYou do not know yet what the ruler wants this empire to become. If they have just told you, take it as the course for the whole game; "
               "if not, and the moment suits, end an answer by asking it, once.\n";
    p += "\nYOUR MEMORY of this ruler and this campaign (yours, from the whole game; older talks are only here):\n";
    if (!g_mem.goals.empty()) p += "What the ruler wants, and the role they have taken:\n" + g_mem.goals + "\n";
    if (!g_mem.notes.empty()) p += "What you remember:\n" + g_mem.notes + "\n";
    if (!events.empty()) p += "Main events so far:\n" + events;
    p += "HOLD THE COURSE: the ruler's goals are the thread of the whole campaign, and what they say now outranks what you remember. Judge the situation by how it helps or hurts those goals, "
         "and make your advice the best next step towards them with what the empire has today, not generic good management. Think in stages: what must be ready first, and what comes after. "
         "Follow up on what you advised or agreed before when the briefing shows whether it was done. If a goal is out of reach for now, or something they ask works against it, say so frankly and give the way to get there. "
         "Stay consistent with what you have said and with your own character. Use your memory naturally, as someone who was there: do not recite it, and do not repeat the goals in every answer. The ruler's earlier messages begin with the game date on which they were said; never write such dates yourself.\n";
    return p;
}

static std::string FitLines(std::string t, size_t max, bool dropOldest) {
    t = Trim(t);
    if (t.size() <= max) return t;
    if (dropOldest) { size_t p = t.find('\n', t.size() - max); return p == std::string::npos ? "" : Trim(t.substr(p)); }
    size_t p = t.rfind('\n', max); return p == std::string::npos ? "" : Trim(t.substr(0, p));
}

// "GOALS:" ... "NOTES:" ... , tolerating the bold marks and headings some models add.
static bool ParseMemory(const std::string& answer, Memory& out) {
    int part = 0; std::string g, n;
    for (auto line : Split(answer, '\n')) {
        std::string t = Trim(line), bare;
        for (char c : t) if (c != '*' && c != '#' && c != '`') bare += c;
        bare = Trim(bare);
        std::string low = Lower(bare.substr(0, 6));
        if (low == "goals:" || low == "notes:") { part = low[0] == 'g' ? 1 : 2; bare = Trim(bare.substr(6)); if (bare.empty()) continue; t = bare; }
        if (!part || bare.empty() || bare == "---") continue;
        std::string what = Lower(bare); while (!what.empty() && (what[0] == '-' || what[0] == ' ')) what.erase(0, 1);
        if (what == "none" || what == "none." || what == "(none)" || what == "none yet") continue;
        (part == 1 ? g : n) += t + "\n";
    }
    if (!part || (Trim(g).empty() && Trim(n).empty())) return false;
    out.goals = FitLines(g, 1400, false); out.notes = FitLines(n, 3200, true);
    return true;
}

static std::vector<ChatMessage> MemoryRequest(const Memory& old, const std::vector<SavedMsg>& fresh, const std::string& name, const std::string& country, const std::string& date) {
    std::string s = "You keep the long-term memory of " + name + ", adviser to the ruler of " + country + " in a game of Stellaris. You get the memory as it is and what has been said and has happened since. "
        "Write the memory again, complete, so that the adviser can go on for hundreds of messages without contradicting itself or forgetting what the ruler wants.\n"
        "Answer with exactly these two parts and nothing else:\n"
        "GOALS:\n- (what the ruler wants for the empire, the role or character they have taken, how they like to play and be spoken to, targets, limits they have set; at most 8 lines)\n"
        "NOTES:\n- (decisions taken, plans and their stage, advice given and whether it was followed, promises, opinions on other empires, wars and their outcome, personal details; at most 14 lines, each starting with its game date as YYYY.MM)\n"
        "Rules: keep everything in GOALS until the ruler changes it, gives it up or achieves it; if they change it, keep the new one only. A goal is only what the RULER said or accepted, never what the adviser merely suggested. "
        "Do not note passing figures, greetings, or what the game report already shows (stocks, fleet power). Merge or drop old notes that no longer matter. Invent nothing. "
        "Short, clear sentences, in the language the ruler writes in (" + LanguageName(GameLanguage()) + " if unclear); only the words GOALS and NOTES stay in English. Write \"none\" in a part that is empty.";
    std::string u = "Today is " + date + ".\n\nMEMORY AS IT IS\nGOALS:\n" + (old.goals.empty() ? "none" : old.goals) + "\nNOTES:\n" + (old.notes.empty() ? "none" : old.notes) + "\n\nSINCE THEN\n";
    std::string talk;
    for (auto& m : fresh) talk += m.date.substr(0, 7) + (m.kind == 0 ? " RULER: " : m.kind == 1 ? " ADVISER: " : " EVENT: ") + m.text + "\n";
    return { { "system", s, "" }, { "user", u + FitLines(talk, 16000, true) + "\n\nWrite the memory again now.", "" } };
}

// The ruler is setting the course or asking to be remembered: it is noted at once. Only a hint for the two languages
// of the window; whatever it misses goes into the memory with the next regular rewrite.
static bool SetsCourse(const std::string& text) {
    std::string t = " " + Lower(text) + " ";
    for (const char* w : { "recuerda", "no olvides", "apunta", "anota", "registra", "a partir de ahora", "desde ahora", "de ahora en adelante", "objetivo", "nuestra meta", "mi meta", " prioridad", "debemos convertir",
                           "debemos ser", "seremos", "quiero ser", "quiero que seamos", "quiero que nuestro imperio", "quiero conquistar", "nuestro destino", "remember", "don't forget", "do not forget", "note down", "take note",
                           "from now on", "our goal", "my goal", "our aim", "priority", "we must become", "we will become", "we shall", "i want to be", "i want us to", "i want our empire", "i want to conquer", "our destiny" })
        if (t.find(w) != std::string::npos) return true;
    return false;
}

static std::atomic<bool> g_folding{ false }, g_foldSoon{ false }, g_foldAgain{ false };
static void FoldMemory() {
    if (Lower(IniGet(L"llm", L"provider", "player2")) == "eco") return;
    if (g_folding.exchange(true)) { g_foldAgain = true; return; }   // looked at again when the one under way ends
    bool soon = g_foldSoon.exchange(false);
    Memory old; std::vector<SavedMsg> fresh; std::string name, country, date; int epoch, count;
    {
        std::lock_guard<std::mutex> l(g_mx);
        old = g_mem; epoch = g_memEpoch; count = SpokenCount(); country = g_country;
        name = g_adviser.count("name") ? g_adviser["name"] : "the adviser"; date = g_state.count("date") ? g_state["date"].substr(0, 7) : "";
        int seen = 0, since = 0;
        for (auto& m : g_saved) {   // events before the last covered message are already in the memory
            if (m.kind < 2 && ++seen > old.covers) ++since;
            if (seen >= old.covers && (m.kind == 4 || (m.kind < 2 && seen > old.covers))) fresh.push_back(m);
        }
        // The first talks are folded at once until there is a goal: it is where a ruler says what they are after.
        bool early = old.goals.empty() && count <= 12;
        if (!g_campaign || since == 0 || (since < kFoldEvery && old.covers && !soon && !early)) { g_folding = false; return; }
    }
    std::thread([=] {
        LlmResult r = Llm_Chat(MemoryRequest(old, fresh, name, country, date), false);
        Memory m; bool ok = r.ok && ParseMemory(r.text, m);
        if (ok) {
            if (m.goals.empty()) m.goals = old.goals;   // goals are never lost by a careless rewrite
            m.covers = count;
            { std::lock_guard<std::mutex> l(g_mx); ok = epoch == g_memEpoch; if (ok) g_mem = m; }
            if (ok) { SaveMessages({ { 3, MemoryText(m) } }); PushMemory(false); Log("Memoria al día: %zu caracteres de objetivos, %zu de notas.", m.goals.size(), m.notes.size()); }
            else Log("Memoria: descartada, cambió la partida o la editaste.");
        } else { if (soon) g_foldSoon = true; Log("Memoria sin actualizar: %s", r.ok ? "el modelo no siguió el formato." : r.error.c_str()); }
        g_folding = false;
        if (g_foldAgain.exchange(false)) FoldMemory();
    }).detach();
}

static void OnSaveMemory(std::string goals, std::string notes) {
    Memory m; bool ok;
    {
        std::lock_guard<std::mutex> l(g_mx);
        ok = g_campaign != 0;
        if (ok) { m = g_mem; m.goals = Trim(goals); m.notes = Trim(notes); g_mem = m; ++g_memEpoch; }
    }
    if (ok) { SaveMessages({ { 3, MemoryText(m) } }); Log("Memoria editada por el jugador."); }
    PushMemory(true);
    Ui_SetStatus(3, ok ? Tr("Saved.", "Guardado.") : Tr("Load a game first: each one has its own memory.", "Carga antes una partida: cada una tiene su memoria."));
}

static std::string g_noVision;   // the model that could not see the last picture...
static ULONGLONG g_noVisionAt = 0;   // ...and when: it is tried again later, in case it was a passing error

// `screen`: 0 no picture, 1 the player pressed "My screen", 2 it goes with every message (settings).
static void DoChat(std::string text, int screen = 0) {
    int campaign = Campaign(), cleared; { std::lock_guard<std::mutex> l(g_mx); cleared = g_cleared; }
    g_lastTalk = GetTickCount();
    RefreshReport(700);
    std::vector<ChatMessage> msgs;
    std::string before;   // a short "and how do I do that?" is about what was said last
    { std::lock_guard<std::mutex> lock(g_mx); auto talk = RecentTalk(); for (size_t i = talk.size() < 2 ? 0 : talk.size() - 2; i < talk.size(); ++i) before += talk[i].content + " "; }
    msgs.push_back({ "system", BuildSystemPrompt(text, before) });
    WriteFileUtf8(VoteRoot() + L"\\last_prompt.txt", msgs[0].content);   // to check what the AI is told
    {
        std::lock_guard<std::mutex> lock(g_mx);
        for (auto& m : RecentTalk()) msgs.push_back(m);
    }
    std::string picture = screen ? TakeScreenPicture() : "", model = Llm_Describe();
    bool always = screen == 2;
    bool known = model == g_noVision && GetTickCount64() - g_noVisionAt < 15 * 60000;
    if (always && known) picture.clear();   // it cannot see: do not ask it twice each time
    msgs.push_back({ "user", text });
    if (!picture.empty()) {
        msgs.back().image = picture;
        if (always) msgs.back().content += "\n(Attached: what the ruler has on the game screen right now. It comes with every message, so it is only context: use it "
                               "when the question is about it or it helps to answer, and otherwise do not mention it. Never call it an image. If something cannot be read, do not guess.)";
        else msgs.back().content += "\n(The ruler is showing you the game screen as it is right now; it is attached. Look at it before answering: which window, "
                               "planet, fleet, event or map area is open, what its text and tooltips say. Answer about what is on it, and take exact choices and names from it. "
                               "Speak of it as what you are being shown, never as an image. If something cannot be read, say so instead of guessing.)";
    } else if (screen) Log("Pantalla: no hay imagen que enviar.");
    Log("Consulta (%zu caracteres%s) a %s.", text.size(), picture.empty() ? "" : ", con la pantalla", Llm_Describe().c_str());
    if (screen == 1) text = kEye + text;
    LlmResult r = Llm_Chat(msgs);
    { std::lock_guard<std::mutex> lock(g_mx); if (cleared != g_cleared) { Log("Respuesta descartada: borraste la conversación."); return; } }
    if (!r.ok) {
        Log("LLM error: %s", r.error.c_str());
        { std::lock_guard<std::mutex> lock(g_mx); g_display.push_back({ 2, r.error }); }
        Ui_ReplaceLastChat(2, r.error);
        return;
    }
    std::string answer = WithoutBrackets(r.text);
    if (Campaign() != campaign) { Log("Respuesta descartada: se cargó otra partida."); return; }
    {
        std::lock_guard<std::mutex> lock(g_mx);
        g_history.push_back({ "user", text });
        g_history.push_back({ "assistant", answer });
        g_display.push_back({ 1, answer });
    }
    SaveMessages({ { 0, text }, { 1, answer } });
    Log("Respuesta (%zu caracteres).", answer.size());
    Ui_ReplaceLastChat(1, answer);
    bool told = model == g_noVision;
    if (r.imageIgnored) { g_noVision = model; g_noVisionAt = GetTickCount64(); } else if (!picture.empty()) g_noVision.clear();
    if ((r.imageIgnored && !(always && told)) || (screen == 1 && picture.empty()))
        Display(2, r.imageIgnored ? Tr("This AI model cannot see pictures, so it answered without your screen. Choose a model with vision in Settings.",
                                       "Este modelo de IA no puede ver imágenes, así que respondió sin tu pantalla. Elige en Ajustes un modelo con visión.")
                                  : Tr("The picture of the screen could not be taken, so it answered without it.", "No se pudo capturar la pantalla, así que respondió sin ella."));
    if (!Ui_Visible()) NotifyUnread();
    if (SetsCourse(text)) g_foldSoon = true;
    FoldMemory();
}

// Enter or Send in the panel.
static void PanelSend(const std::string& text, int screen) {
    g_lastTalk = GetTickCount();
    Log("Texto recibido (panel): %zu caracteres.", text.size());
    if (g_busy.exchange(true)) {
        if (screen) DeleteFileW(ScreenPath().c_str());
        Display(2, Tr("I am still thinking about the previous answer. One moment, please.", "Aún estoy pensando la respuesta anterior. Un momento, por favor."));
        return;
    }
    Display(0, screen == 1 ? kEye + text : text);
    Ui_AddChat(2, AdviserName() + Tr(" is thinking about the answer...", " está pensando su respuesta..."));
    std::thread([text, screen]() { DoChat(text, screen); g_busy = false; }).detach();
}

// The talk of this campaign goes; what the adviser knows about the ruler goes too only with `all`.
static void ClearConversation(bool all) {
    bool forked = false, gone = true;
    Memory keep;
    {
        std::lock_guard<std::mutex> lock(g_mx);
        g_history.clear(); g_display.clear(); g_saved.clear();
        if (all) g_mem = Memory();
        g_mem.covers = 0; ++g_memEpoch; ++g_cleared; keep = g_mem;
        // Never the messages that belong to a later save.
        if (g_hasFuture) { NewCampaignId(); forked = true; }
        else if (g_campaign) {
            std::wstring path = ConversationPath(g_campaign);
            g_unsaved.erase(path);
            if (!DeleteFileW(path.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND && GetLastError() != ERROR_PATH_NOT_FOUND) {
                FILE* f = OpenShared(path, L"wb", 500);   // held by another program (a backup, OneDrive): empty it instead
                if (f) fclose(f); else gone = false;
            }
        }
    }
    if (forked) StoreCampaignId();
    if (!keep.empty()) SaveMessages({ { 3, MemoryText(keep) } });
    RunEffect(std::string(kHuman) + "remove_country_flag = vote_reply_unread }", "clear");
    if (all) { PushMemory(true); DeleteFileW((VoteRoot() + L"\\last_prompt.txt").c_str()); }
    Log("%s%s", all ? "Conversación y memoria borradas." : "Conversación borrada.", gone ? "" : " El archivo estaba ocupado y no se pudo borrar.");
    if (!gone) Display(2, Tr("Another program is using the conversation file, so it could not be deleted. Try again in a moment.", "Otro programa está usando el archivo de la conversación y no se pudo borrar. Vuelve a intentarlo en un momento."));
}

// ------------------------------------------------------------------ el consejero habla por su cuenta
// En el pulso mensual (VOTE;pulse), si ya ha descansado lo que pide el jugador, el consejero tira los
// dados y, si salen, comenta algo de uno de los temas elegidos. No abre ninguna ventana: deja el mensaje pendiente (bandera
// vote_reply_unread), lanza una notificación discreta y el botón del consejero muestra una marca.
static DWORD g_lastProactive = 0;
static int g_monthsSinceProactive = 0;

// The subjects the player can turn off in the settings, and what the adviser is asked for in each one.
struct Subject { const char* id; const char* en; const char* es; const char* ask; };
static const Subject kSubjects[] = {
    { "war", "war", "guerra", "war and defence: our wars, our fleets and armies, threats at the borders, enemies to watch or to strike" },
    { "economy", "economy", "economía", "the economy: stores, income, shortages, trade, what to build or where resources are wasted" },
    { "diplomacy", "diplomacy", "diplomacia", "diplomacy: the other empires, their attitude towards us, treaties, federations, rivals and possible friends" },
    { "science", "science", "ciencia", "science and expansion: our research, technologies, traditions, exploration and places to settle" },
    { "home", "planets and leaders", "planetas y líderes", "home affairs: our worlds and their people, stability, leaders, council, factions and policies" },
    { "misc", "small talk", "misceláneo", "something lighter, not advice: an anecdote, a thought, court life, a view on our people or on the galaxy, true to your character. Invent no facts about the campaign" },
};
static int Dice(int sides);
// Sides from which each subject can be taken, so that two remarks on it are not the same one.
static std::string PickAngle(const Subject& s) {
    static const std::map<std::string, std::vector<const char*>> angles = {
        { "war", { "where our fleets are and whether that is the place for them", "the border that worries you least or most", "whom we could face next and what we would need", "our starbases and armies", "what has been learnt from the last fighting" } },
        { "economy", { "the resource that holds us back most", "something we have in plenty and do not use", "one world that could give more", "what the market offers us today", "an edict or a policy that would help", "what is going well" } },
        { "diplomacy", { "one neighbour in particular", "a treaty worth proposing and to whom", "what we do not know about the others and how to learn it", "who could become an ally", "how the galaxy sees us" } },
        { "science", { "the card on offer worth taking now, and what it leads to", "the technology that would serve the ruler's goal best and the way to it", "exploring and settling", "traditions and ascension perks" } },
        { "home", { "one world in particular", "our species and their rights", "one of our leaders", "the factions and what they want", "the council", "how the people live" } },
        { "misc", { "something seen at court today", "a thought about the stars or time", "something you remember of what you and the ruler have lived through", "a harmless opinion on one of the other peoples", "a question to the ruler about themselves", "a custom of your own kind" } },
    };
    static std::map<std::string, size_t> last;
    auto it = angles.find(s.id); if (it == angles.end()) return "";
    size_t n = it->second.size(), i = (size_t)Dice((int)n) - 1;
    if (last.count(s.id) && last[s.id] == i) i = (i + 1) % n;
    last[s.id] = i; return it->second[i];
}
static std::string SubjectsOff() { return "," + Lower(IniGet(L"proactive", L"off", "")) + ","; }
static bool SubjectOn(const std::string& off, const std::string& id) { return off.find("," + id + ",") == std::string::npos; }
static int SpeakChance() { return std::max(1, std::min(100, atoi(IniGet(L"proactive", L"chance", "10").c_str()))); }
static int Dice(int sides) { static std::mt19937 g{ std::random_device{}() }; return std::uniform_int_distribution<int>(1, sides)(g); }   // brain thread only

// One of the subjects that are on, never the same twice in a row if there is another. Null if there is none.
static const Subject* PickSubject() {
    static const Subject* last = nullptr;
    std::string off = SubjectsOff();
    std::vector<const Subject*> v;
    for (auto& s : kSubjects) if (SubjectOn(off, s.id)) v.push_back(&s);
    if (v.size() > 1) v.erase(std::remove(v.begin(), v.end(), last), v.end());
    return last = v.empty() ? nullptr : v[Dice((int)v.size()) - 1];
}

// Serious news, found by comparing each report with the one before: these do not wait for the idle
// time nor for the dice. All that is found together goes in one comment, at most one every two minutes.
struct Seen { int campaign = 0; bool any = false; std::string date; std::set<std::string> wars, planets, occupied, dry; };
static Seen g_seen;
struct News { std::string subject, text; };
static std::vector<News> g_news;    // waiting to be told
static std::mutex g_newsMx;

static void LookForNews() {
    Seen now; now.campaign = Campaign(); now.any = true;
    std::vector<News> news;
    std::map<std::string, std::string> sides;
    std::set<std::string> falling;
    {
        std::lock_guard<std::mutex> l(g_repMx);
        for (auto& w : g_rep.lists["war"]) { now.wars.insert(w.name); sides[w.name] = Kv(w.kv, "attacker") + " attacks " + Kv(w.kv, "defender"); }
        for (auto& p : g_rep.lists["planet"]) {
            now.planets.insert(p.name);
            if (std::find(p.notes.begin(), p.notes.end(), "occupied_by_enemy") != p.notes.end()) now.occupied.insert(p.name);
        }
    }
    {
        std::lock_guard<std::mutex> l(g_mx);
        now.date = g_state.count("date") ? g_state["date"] : "";
        for (const char* r : { "energy", "minerals", "food", "consumer_goods", "alloys" }) {
            if (!g_state.count(r)) continue;
            auto v = Split(g_state[r], ':');
            double have = NumV(v[0]), inc = v.size() > 1 ? NumV(v[1]) : 0;
            // Told once until the resource grows again, not each time it crosses the limit.
            if (inc < -0.5 && have / -inc < 12) now.dry.insert(r);
            else if (inc < 0) falling.insert(r);
        }
    }
    std::unique_lock<std::mutex> l(g_newsMx);
    int years = atoi(now.date.c_str()) - atoi(g_seen.date.c_str());
    // Reports come every few months: a jump back or a long one means another save was loaded.
    if (g_seen.any && g_seen.campaign == now.campaign && now.date >= g_seen.date && years <= 1) {
        std::vector<std::string> lost;
        for (auto& w : now.wars) if (!g_seen.wars.count(w)) news.push_back({ "war", "a new war has begun: " + w + " (" + sides[w] + ")" });
        for (auto& w : g_seen.wars) if (!now.wars.count(w)) news.push_back({ "war", "the war is over: " + w });
        for (auto& p : now.occupied) if (!g_seen.occupied.count(p)) news.push_back({ "war", "the enemy has occupied our world " + p });
        for (auto& p : g_seen.occupied) if (now.planets.count(p) && !now.occupied.count(p)) news.push_back({ "war", "our world " + p + " is free of the enemy again" });
        for (auto& p : g_seen.planets) if (!now.planets.count(p)) lost.push_back(p);
        if (now.planets.size() < g_seen.planets.size())   // otherwise it was only given another name
            for (auto& p : lost) news.push_back({ "home", "the colony " + p + " is no longer ours" });
        for (auto& r : now.dry) if (!g_seen.dry.count(r)) news.push_back({ "economy", "our reserves of " + LocEnName(r) + " will run out in less than a year" });
        for (auto& r : falling) if (g_seen.dry.count(r)) now.dry.insert(r);
    } else g_news.clear();   // first report of this campaign: what is there is not news
    g_seen = now;
    for (auto& n : news) { Log("Novedad (%s): %s.", n.subject.c_str(), n.text.c_str()); g_news.push_back(n); }
    if (g_news.size() > 8) g_news.erase(g_news.begin(), g_news.end() - 8);
    l.unlock();
    std::vector<std::pair<int, std::string>> events;   // the adviser remembers them, whether it speaks up or not
    for (auto& n : news) events.push_back({ 4, n.text });
    if (!events.empty()) SaveMessages(events);
}

// Whether to speak in this month of the game. `urgent`: there is news that cannot wait.
static bool TimeToSpeak(DWORD now, bool urgent) {
    if (urgent) return !g_lastProactive || now - g_lastProactive >= 120000;
    int idleMin = std::max(1, atoi(IniGet(L"proactive", L"idle_minutes", "15").c_str()));
    int minMonths = std::max(1, atoi(IniGet(L"proactive", L"min_months", "6").c_str()));
    DWORD idleMs = (DWORD)idleMin * 60000;
    if (g_lastTalk && now - g_lastTalk < idleMs) return false;
    if (g_lastProactive && now - g_lastProactive < idleMs) return false;
    if (g_monthsSinceProactive < minMonths) return false;
    return Dice(100) <= SpeakChance();
}

static void MaybeSpeakUp() {
    ++g_monthsSinceProactive;
    std::string off = SubjectsOff();
    bool on = IniGet(L"proactive", L"enabled", "1") != "0", urgent;
    {
        std::lock_guard<std::mutex> l(g_newsMx);
        g_news.erase(std::remove_if(g_news.begin(), g_news.end(), [&](const News& n) { return !on || !SubjectOn(off, n.subject); }), g_news.end());
        urgent = !g_news.empty();
    }
    DWORD now = GetTickCount();
    if (!on || !TimeToSpeak(now, urgent)) return;
    if (g_busy.exchange(true)) return;
    const Subject* subject = urgent ? nullptr : PickSubject();
    if (!urgent && !subject) { g_busy = false; return; }   // every subject is off
    g_lastProactive = now; g_monthsSinceProactive = 0;
    std::vector<std::string> news;
    { std::lock_guard<std::mutex> l(g_newsMx); if (urgent) { for (auto& n : g_news) news.push_back(n.text); g_news.clear(); } }
    std::string angle = subject ? PickAngle(*subject) : "";
    std::thread([news, subject, angle] {
        int campaign = Campaign();
        RefreshReport(700);
        std::vector<ChatMessage> msgs; std::string said; int cleared;
        msgs.push_back({ "system", BuildSystemPrompt("", subject ? std::string(subject->ask) + " " + angle : Join(news, " ")) });
        WriteFileUtf8(VoteRoot() + L"\\last_prompt.txt", msgs[0].content);
        {
            std::lock_guard<std::mutex> lock(g_mx);
            cleared = g_cleared;
            for (auto& m : RecentTalk()) msgs.push_back(m);
            std::vector<std::string> begun;
            for (auto m = msgs.rbegin(); m != msgs.rend() && begun.size() < 4; ++m) if (m->role == "assistant") {
                size_t cut = m->content.size() <= 70 ? m->content.size() : m->content.rfind(' ', 70);
                begun.push_back("\"" + m->content.substr(0, cut == std::string::npos ? 0 : cut) + "...\"");
            }
            said = Join(begun);
        }
        if (!news.empty()) msgs.push_back({ "user", "(News has just reached you and the ruler must hear it now: " + Join(news, "; ") +
                                 ". Speak up on your own initiative: say what happened, what it means for us and the first thing to do about it. "
                                 "In character, three sentences at most, no greeting. The resources and wars above are already up to date.)" });
        else msgs.push_back({ "user", "(The ruler has not spoken to you for a while. Speak up on your own initiative: one brief, "
                                 "in-character remark. This time the subject is " + std::string(subject->ask) + ". Keep to that subject and choose in it what "
                                 "matters most now for the ruler's goals." + (angle.empty() ? std::string() : " Look at it from this side, if there is something to say: " + angle + ".") +
                                 (said.empty() ? std::string() : " You have lately begun like this, so talk about something else and begin in another way: " + said + ".") +
                                 " Two or three sentences at most, no greeting.)" });
        Log("Comentario espontáneo (%s): consultando a %s.", news.empty() ? subject->id : "novedad", Llm_Describe().c_str());
        LlmResult r = Llm_Chat(msgs);
        bool wiped; { std::lock_guard<std::mutex> lock(g_mx); wiped = cleared != g_cleared; }
        if (wiped) Log("Comentario espontáneo descartado: borraste la conversación.");
        else if (r.ok && !Trim(r.text).empty() && Campaign() == campaign) {
            SaveMessages({ { 1, WithoutBrackets(r.text) } });
            { std::lock_guard<std::mutex> lock(g_mx); g_history.push_back({ "assistant", WithoutBrackets(r.text) }); }
            Display(1, WithoutBrackets(r.text));
            if (!Ui_Visible()) NotifyUnread();
            Log("Comentario espontáneo listo (%zu caracteres).", r.text.size());
        } else {
            Log("Comentario espontáneo: LLM error: %s", r.error.c_str());
        }
        g_busy = false;
    }).detach();
}

// ------------------------------------------------------------------ retratos
struct PortraitCat { std::string name; std::vector<std::string> portraits; };
static std::vector<PortraitCat> g_cats;
static int g_cat = 0, g_por = 0;

static std::vector<std::string> QuotedIn(const std::string& s) {
    std::vector<std::string> v; size_t i = 0;
    while ((i = s.find('"', i)) != std::string::npos) { size_t e = s.find('"', i + 1); if (e == std::string::npos) break; v.push_back(s.substr(i + 1, e - i - 1)); i = e + 1; }
    return v;
}
// Devuelve el bloque { ... } que empieza en o después de pos.
static std::string BlockAt(const std::string& s, size_t pos, size_t* endOut = nullptr) {
    size_t a = s.find('{', pos); if (a == std::string::npos) return "";
    int d = 0; size_t i = a;
    for (; i < s.size(); ++i) { if (s[i] == '{') ++d; else if (s[i] == '}' && --d == 0) break; }
    if (endOut) *endOut = i;
    return s.substr(a + 1, i - a - 1);
}
static std::string StripComments(const std::string& s) {
    std::string o; bool c = false, q = false;
    for (char ch : s) { if (ch == '\n') c = false; if (!c && ch == '"') q = !q; if (!q && ch == '#') c = true; if (!c) o += ch; }
    return o;
}
// Points the Previous / Next buttons at the saved portrait.
static void SyncPortraitPosition() {
    std::string saved = IniGet(L"adviser", L"portrait", "");   // the last one chosen; it only positions the list
    for (int c = 0; c < (int)g_cats.size(); ++c)
        for (int i = 0; i < (int)g_cats[c].portraits.size(); ++i)
            if (g_cats[c].portraits[i] == saved) { g_cat = c; g_por = i; }
}

static void LoadPortraits() {
    std::string sets = StripComments(ReadFileUtf8(GameDir() + L"\\common\\portrait_sets\\00_portrait_sets.txt"));
    std::string cats = StripComments(ReadFileUtf8(GameDir() + L"\\common\\portrait_categories\\00_portrait_categories.txt"));
    std::map<std::string, std::vector<std::string>> setPortraits;
    size_t pos = 0;
    while (pos < sets.size()) {
        size_t nameStart = sets.find_first_not_of(" \t\r\n", pos);
        if (nameStart == std::string::npos) break;
        size_t eq = sets.find('=', nameStart);
        if (eq == std::string::npos) break;
        std::string name = Trim(sets.substr(nameStart, eq - nameStart));
        size_t end = 0; std::string body = BlockAt(sets, eq, &end);
        std::vector<std::string> ps;
        size_t k = 0;
        while ((k = body.find("portraits", k)) != std::string::npos) {
            bool real = (k == 0 || body[k - 1] == ' ' || body[k - 1] == '\t' || body[k - 1] == '\n') ;
            size_t after = body.find_first_not_of(" \t", k + 9);
            if (real && after != std::string::npos && body[after] == '=') {
                size_t be = 0; std::string pb = BlockAt(body, after, &be);
                for (auto& q : QuotedIn(pb)) ps.push_back(q);
                k = be;
            } else k += 9;
        }
        setPortraits[name] = ps;
        pos = end + 1;
    }
    pos = 0;
    while (pos < cats.size()) {
        size_t nameStart = cats.find_first_not_of(" \t\r\n", pos);
        if (nameStart == std::string::npos) break;
        size_t eq = cats.find('=', nameStart);
        if (eq == std::string::npos) break;
        size_t end = 0; std::string body = BlockAt(cats, eq, &end);
        PortraitCat pc;
        size_t n = body.find("name");
        if (n != std::string::npos) { size_t e1 = body.find('=', n); size_t s1 = body.find_first_not_of(" \t", e1 + 1); size_t s2 = body.find_first_of(" \t\r\n", s1); pc.name = body.substr(s1, s2 - s1); }
        size_t s = body.find("sets");
        if (s != std::string::npos) {
            std::string sb = BlockAt(body, s);
            for (auto& tok : Split(sb, ' ')) for (auto& t2 : Split(tok, '\n')) for (auto& t3 : Split(t2, '\t')) {
                std::string t = Trim(t3);
                if (t.empty() || !setPortraits.count(t)) continue;
                for (auto& p : setPortraits[t]) if (std::find(pc.portraits.begin(), pc.portraits.end(), p) == pc.portraits.end()) pc.portraits.push_back(p);
            }
        }
        // Los retratos cibernéticos van al final salvo en su propia categoría (así "Humanoide"
        // empieza por un humano normal).
        if (pc.name != "CYBERNETIC")
            std::stable_partition(pc.portraits.begin(), pc.portraits.end(), [](const std::string& k) { return k.compare(0, 3, "cyb") != 0; });
        if (!pc.portraits.empty()) g_cats.push_back(pc);
        pos = end + 1;
    }
    size_t total = 0; for (auto& c : g_cats) total += c.portraits.size();
    Log("Retratos: %zu categorías, %zu retratos.", g_cats.size(), total);
    SyncPortraitPosition();
}

// ---- edición: los cambios se ven al momento en el consejero, pero solo se conservan con
// "Guardar". Al abrir el editor se apunta cómo estaba; al cerrarlo sin guardar se restaura.
struct EditState {
    bool editing = false, dirty = false, speciesDirty = false;
    std::string savedPortrait, savedGender, savedSpecies, portrait, gender;
};
static EditState g_ed;

static std::string GenderFromLoc(const std::string& heShe);
static int Campaign();

// The adviser's look (portrait, gender, species) as chosen in the window. Kept per campaign; the last
// one chosen is also what a new campaign starts with. "-" = left to the game on purpose.
// Free text goes in with %XX, because the file only holds the letters of the Windows language.
static std::string IniSafe(const std::string& s) {
    std::string o; char b[4];
    for (unsigned char c : s) { if (c >= 0x80 || c == '%' || c == '"' || c == ';' || c < 0x20) { snprintf(b, sizeof b, "%%%02X", c); o += b; } else o += (char)c; }
    return o;
}
static std::string IniUnsafe(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) { if (s[i] == '%' && i + 2 < s.size()) { o += (char)strtol(s.substr(i + 1, 2).c_str(), nullptr, 16); i += 2; } else o += s[i]; }
    return o;
}
static std::string LookGet(const wchar_t* what) {
    std::string v;
    if (int id = Campaign()) v = IniGet((L"look_" + std::to_wstring(id)).c_str(), what, "");
    if (v.empty()) v = IniGet(L"adviser", what, "");
    return v == "-" ? "" : IniUnsafe(v);
}
static void LookSet(const wchar_t* what, const std::string& v) {
    if (int id = Campaign()) IniSet((L"look_" + std::to_wstring(id)).c_str(), what, v.empty() ? "-" : IniSafe(v));
    IniSet(L"adviser", what, IniSafe(v));
}

// Which kinds of being a portrait is offered for (HUM, MACHINE...), in gallery order.
static std::vector<std::string> PortraitKinds(const std::string& key) {
    std::vector<std::string> v;
    if (!key.empty()) for (auto& c : g_cats) if (std::find(c.portraits.begin(), c.portraits.end(), key) != c.portraits.end()) v.push_back(c.name);
    return v;
}
static bool IsMachinePortrait(const std::string& key) { auto v = PortraitKinds(key); return !v.empty() && v[0] == "MACHINE"; }

// What the adviser is, for the window and for the prompt. The leader inside the game can only be of a
// species that exists there, so a robot adviser of a human empire is still "Human" to the game: what
// the player wrote goes first, then the kind of being of the chosen portrait.
struct Being { std::string species, kind, gender; bool machine = false; };
static Being AdviserBeing(bool english = false) {
    std::string portrait = LookGet(L"portrait"), own = LookGet(L"species"), gameSpecies, gameClass, heShe;
    {
        std::lock_guard<std::mutex> l(g_mx);
        auto g = [](const char* k) { return g_adviser.count(k) ? g_adviser[k] : std::string(); };
        gameSpecies = g("species"); gameClass = g("species_class"); heShe = g("gender");
    }
    auto name = [&](const std::string& k) { std::string t = english ? LocEn(k) : Loc(k); return t.empty() ? k : t; };
    Being b;
    auto kinds = PortraitKinds(portrait);
    b.machine = IsMachinePortrait(portrait);
    bool same = kinds.empty();
    for (auto& k : kinds) if (Loc(k) == gameClass) same = true;
    if (!own.empty()) { b.species = own; if (!kinds.empty()) b.kind = name(kinds[0]); }
    else if (same) { b.species = gameSpecies; b.kind = gameClass; }
    else b.species = name(kinds[0]);
    b.gender = LookGet(L"gender");
    if (b.gender.empty()) b.gender = b.machine ? "indeterminable" : GenderFromLoc(heShe);
    return b;
}

static std::string GenderFromLoc(const std::string& heShe) {
    std::string g = Lower(heShe);
    if (g == "ella" || g == "she") return "female";
    if (g == "el" || g == "he") return "male";
    return heShe.empty() ? "" : "indeterminable";
}

static const char* kAdv = "random_owned_leader = { limit = { has_leader_flag = vote_adviser NOT = { has_leader_flag = vote_backup } } ";

static void ApplyLook() {
    std::string fx = std::string(kHuman) + kAdv;
    if (!g_ed.gender.empty()) fx += "set_gender = " + g_ed.gender + " ";
    if (!g_ed.portrait.empty()) fx += "change_leader_portrait = " + g_ed.portrait + " ";
    fx += "} }";
    g_ed.dirty = true;
    RunEffect(fx, "look");
    if (!g_ed.portrait.empty()) LookSet(L"portrait", g_ed.portrait);
    if (!g_ed.gender.empty()) LookSet(L"gender", g_ed.gender);
}


// Appearance: every button of the window applies its change at once and keeps it. Opening the
// window remembers the look; "Undo appearance changes" puts it back. If the portrait was never
// chosen here (the game picked it), undoing uses the species' own portrait.
static void LookRemember() {
    g_ed = EditState();
    g_ed.editing = true;
    g_ed.savedPortrait = g_ed.portrait = LookGet(L"portrait");
    g_ed.savedGender = g_ed.gender = AdviserBeing().gender;
    g_ed.savedSpecies = LookGet(L"species");
    RunEffect(std::string(kHuman) + "vote_editor_commit = yes vote_find_adviser = yes "
              "event_target:vote_adviser = { species = { save_global_event_target_as = vote_saved_species } } }", "look_remember");
}

static void LookUndo() {
    if (!g_ed.dirty && !g_ed.speciesDirty) return;
    Log("Aspecto: se deshacen los cambios.");
    std::string fx = std::string(kHuman) + kAdv;
    if (g_ed.speciesDirty) fx += "change_species = event_target:vote_saved_species ";
    if (!g_ed.savedGender.empty()) fx += "set_gender = " + g_ed.savedGender + " ";
    fx += "change_leader_portrait = " + (g_ed.savedPortrait.empty() ? std::string("event_target:vote_saved_species") : g_ed.savedPortrait) + " ";
    fx += "} vote_log_adviser = yes }";
    RunEffect(fx, "look_undo");
    LookSet(L"portrait", g_ed.savedPortrait); LookSet(L"gender", g_ed.savedGender); LookSet(L"species", g_ed.savedSpecies);
    g_ed.portrait = g_ed.savedPortrait; g_ed.gender = g_ed.savedGender;
    g_ed.dirty = g_ed.speciesDirty = false;
    SyncPortraitPosition();
}

static std::string SpeakSummary() {
    if (IniGet(L"proactive", L"enabled", "1") == "0") return Tr("off", "no");
    std::string off = SubjectsOff(), quiet; int on = 0;
    for (auto& s : kSubjects) if (SubjectOn(off, s.id)) ++on; else quiet += (quiet.empty() ? "" : ", ") + Tr(s.en, s.es);
    if (!on) return Tr("no subject chosen, so it will not speak", "ningún tema elegido, así que no hablará");
    return Tr("after ", "tras ") + IniGet(L"proactive", L"idle_minutes", "15") + Tr(" min of rest, ", " min de descanso, ") + std::to_string(SpeakChance()) +
           Tr("% chance each game month", " % de probabilidad cada mes de juego") + (quiet.empty() ? "" : Tr("; not about: ", "; sin hablar de: ") + quiet);
}

static std::string SettingsSummary() {
    std::string p = Lower(IniGet(L"llm", L"provider", "player2"));
    std::string model = Llm_Setting("model", p);
    if (model.empty()) model = Llm_DefaultModel(p);
    bool key = !Llm_Setting("api_key", p).empty();
    std::string t = Tr("Saved: ", "Guardado: ") + p;
    if (p != "eco" && p != "echo" && p != "player2") {
        t += ", " + Tr("model ", "modelo ") + (model.empty() ? Tr("(none)", "(ninguno)") : model);
        if (p != "ollama" && p != "custom") t += ", " + (key ? Tr("API key saved", "clave API guardada") : Tr("NO API key yet", "SIN clave API todavía"));
        if (p == "custom") { std::string u = Llm_Setting("base_url", p); t += ", URL " + (u.empty() ? Tr("(none)", "(ninguna)") : u); }
    }
    if (p == "player2")
        t += IniGet(L"player2", L"key", "").empty() ? Tr(", not signed in yet", ", sin sesión todavía") : Tr(", signed in", ", sesión iniciada");
    t += ". " + Tr("Game screen: ", "Pantalla del juego: ") + (Lower(IniGet(L"llm", L"vision", "ask")) == "always" ? Tr("with each message", "con cada mensaje") : Tr("only when you show it", "solo cuando se la muestres"));
    t += ". " + Tr("Comments on its own: ", "Comentarios por su cuenta: ") +
SpeakSummary() + ".";
    return t;
}

static void PushSettings() {
    SettingsView v;
    v.provider = Lower(IniGet(L"llm", L"provider", "player2"));
    if (v.provider == "echo") v.provider = "eco";
    v.model = Llm_Setting("model", v.provider);
    v.url = Llm_Setting("base_url", v.provider);
    v.proactive = IniGet(L"proactive", L"enabled", "1") != "0";
    v.idle = atoi(IniGet(L"proactive", L"idle_minutes", "15").c_str());
    v.chance = SpeakChance();
    v.sound = NoticeSound();
    v.seeAlways = Lower(IniGet(L"llm", L"vision", "ask")) == "always";
    std::string off = SubjectsOff();
    for (auto& s : kSubjects) if (!SubjectOn(off, s.id)) v.off += (v.off.empty() ? "" : ",") + std::string(s.id);
    v.summary = SettingsSummary();
    Ui_SetSettings(v);
}

static std::string GenderText(const std::string& g, bool machine) {
    if (g == "indeterminable" && machine) return Tr("none (machine)", "sin género (máquina)");
    if (g == "female") return Tr("female", "femenino");
    if (g == "male") return Tr("male", "masculino");
    return g.empty() ? "" : Tr("other", "otro");
}

static void PushAdviser(bool refill) {
    AdviserView v;
    Being b = AdviserBeing();
    {
        std::lock_guard<std::mutex> l(g_mx);
        v.name = g_adviser.count("name") ? g_adviser["name"] : "";
        v.info = Tr("Imperial adviser", "Consejero imperial");
        if (!b.species.empty()) v.info += "\n" + Tr("Species: ", "Especie: ") + b.species + (b.kind.empty() || b.kind == b.species ? "" : " (" + b.kind + ")");
        if (!b.gender.empty()) v.info += "\n" + Tr("Gender: ", "Género: ") + GenderText(b.gender, b.machine);
        v.persona = g_persona;
    }
    v.prompt = ReadFileUtf8(PromptPath());
    Ui_SetAdviser(v, refill);
}

static void PushLook() {
    std::string own = LookGet(L"species");
    Being b = AdviserBeing();
    Ui_SetLook(LookGet(L"portrait"), b.gender, own, own.empty() ? b.species : "");
}

static std::string BeingForPrompt() {
    Being b = AdviserBeing(true);
    std::string s;
    if (!b.species.empty()) {
        if (!LookGet(L"species").empty()) s = ", whose species or nature is \"" + b.species + "\"" + (b.machine ? " (a machine, a robotic being)" : "");
        else if (b.machine) s = ", a robotic being, a thinking machine that serves the empire";
        else if (b.kind.empty()) s = ", an alien being of the " + b.species + " kind";
        else s = ", of the " + b.species + " species";
    }
    if (b.gender == "female") s += " (female: speak of yourself as a woman)";
    else if (b.gender == "male") s += " (male: speak of yourself as a man)";
    return s;
}

// How each kind of being sees the world: what makes a rock and a bird sound different.
static std::string MannersForPrompt() {
    static const std::map<std::string, const char*> manners = {
        { "HUM", "humanoid: practical and warm; you use sayings and speak of people by name" },
        { "MAM", "mammalian: warm and direct, close to the ruler; instinct, scent, the pack, the den" },
        { "REP", "reptilian: cold-blooded patience; unhurried sentences, territory, waiting for the right moment to strike" },
        { "AVI", "avian: proud, quick and sharp-eyed; lively short sentences; heights, nests, winds, flight" },
        { "ART", "arthropoid: tidy and tireless; you put things in order one after another; shells, moulting, silk, the work of the many" },
        { "MOL", "molluscoid: supple and indirect, you come round to the point gently; tides, depths, patience" },
        { "FUN", "fungoid: slow and serene, nothing alarms you; spores, damp soil, hidden threads, decay that feeds what comes next" },
        { "PLANT", "plantoid: calm and generous; seasons, roots, light, sowing and harvest" },
        { "LITHOID", "lithoid: few words, heavy and final, very short sentences; you think in ages; stone, pressure, erosion, veins of ore" },
        { "NECROID", "necroid: solemn, with a dry humour about death; the departed, silence, remembrance" },
        { "AQUATIC", "aquatic: flowing sentences; currents, pressure, shoals, calm and storm" },
        { "TOX", "toxoid: a rough, unsentimental survivor of poisoned worlds; whatever does not kill us is of use" },
        { "INF", "born of fire: intense and impatient; embers, forges, heat" },
        { "MACHINE", "a machine: short, exact statements without emotion or courtesy; you speak of estimates, margins, deviations, cycles and probabilities (in words, not figures), never of blood, hunger or childhood" },
        { "SYNTH", "synthetic: exact, and curious about the living, whom you find a little illogical; calculations, versions, memory" },
        { "CYBERNETIC", "half flesh, half machine: gut feeling and calculation side by side, sometimes at odds" },
        { "PSIONIC", "psionic: calm certainty, presentiments, what is felt beyond the veil" },
    };
    std::string kind; auto kinds = PortraitKinds(LookGet(L"portrait"));
    if (!kinds.empty()) kind = kinds[0];
    else {
        std::string cls; { std::lock_guard<std::mutex> l(g_mx); if (g_adviser.count("species_class")) cls = g_adviser["species_class"]; }
        if (!cls.empty()) for (auto& c : g_cats) if (Loc(c.name) == cls) { kind = c.name; break; }
    }
    auto it = manners.find(kind); std::string own = LookGet(L"species");
    if (it == manners.end() && own.empty()) return "";
    std::string s = "Your nature shows in how you see things";
    if (!own.empty()) s += " (you are \"" + own + "\": let that come first)";
    if (it != manners.end()) s += "; your kind is " + std::string(it->second);
    return s + ". Let it be heard in your choice of words and the rhythm of your sentences in every answer, with one comparison of your own kind at most, a different one each time, and always clear.\n";
}

static void OpenUi(int page) {
    static int gallerySent = -1;   // the window program may have been started again, with an empty page
    int generation = Ui_Generation();
    Ui_SetLabels(Tr("You", "Tú"));
    if (gallerySent != generation) {
        std::vector<std::pair<std::string, std::vector<std::string>>> cats;
        for (auto& c : g_cats) cats.push_back({ c.name, c.portraits });
        Ui_SetGallery(cats);
        gallerySent = generation;
    }
    PushAdviser(true);
    PushLook();
    PushSettings();
    PushMemory(true);
    std::vector<std::pair<int, std::string>> v;
    { std::lock_guard<std::mutex> lock(g_mx); v = g_display; }
    if (v.empty()) v.push_back({ 1, Tr("I am listening. Tell me what kind of empire you want to build, and I will help you get there.", "Le escucho. Cuénteme qué imperio quiere construir y le ayudaré a conseguirlo.") });
    Ui_SetChat(v);
    Ui_Show(page);
    RunEffect(std::string(kHuman) + "remove_country_flag = vote_reply_unread }", "read");
}

static void OnSaveAdviser(AdviserForm f) {
    std::string fx = kHuman;
    std::string n = SanitizeForGame(f.name);
    if (n.size() > 60) n.resize(60);
    if (!n.empty()) {
        fx += std::string(kAdv) + "set_name = \"" + n + "\" } ";
        std::lock_guard<std::mutex> l(g_mx); g_adviser["name"] = n;
    }
    int persona = std::max(0, std::min(6, f.persona));
    fx += "set_variable = { which = vote_persona value = " + std::to_string(persona) + " } }";
    { std::lock_guard<std::mutex> l(g_mx); g_persona = persona; }
    RunEffect(fx, "adviser_saved");
    std::string prompt = Trim(f.prompt);
    if (prompt.empty()) DeleteFileW(PromptPath().c_str()); else WriteFileUtf8(PromptPath(), prompt);
    Log("Consejero guardado: nombre %zu, personalidad %d, instrucciones %zu caracteres.", n.size(), persona, prompt.size());
    PushAdviser(false);
    Ui_SetStatus(1, Tr("Saved.", "Guardado."));
}

static void OnSaveSettings(SettingsForm f) {
    std::string prov = f.provider.empty() ? Lower(IniGet(L"llm", L"provider", "player2")) : f.provider;
    IniSet(L"llm", L"provider", prov);
    IniSet(L"proactive", L"enabled", f.proactive ? "1" : "0");
    if (f.idle > 0) IniSet(L"proactive", L"idle_minutes", std::to_string(f.idle));
    if (f.chance > 0) {   // 0: the page did not send these
        IniSet(L"proactive", L"chance", std::to_string(std::min(100, f.chance)));
        std::string off;
        for (auto& s : kSubjects) if (!SubjectOn("," + f.off + ",", s.id)) off += (off.empty() ? "" : ",") + std::string(s.id);
        IniSet(L"proactive", L"off", off);
    }
    if (f.sound == "0" || f.sound == "1") IniSet(L"proactive", L"sound", f.sound);
    if (f.vision == "ask" || f.vision == "always") IniSet(L"llm", L"vision", f.vision);
    g_noVision.clear();
    std::wstring wp = Widen(prov);
    IniSet(L"llm", (L"model_" + wp).c_str(), f.model);   // empty = the provider's default
    if (!f.key.empty()) IniSet(L"llm", (L"api_key_" + wp).c_str(), f.key);
    IniSet(L"llm", (L"base_url_" + wp).c_str(), f.url);
    Log("Ajustes guardados: %s (clave %s).", prov.c_str(), f.key.empty() ? "sin cambios" : "nueva");
    PushSettings();
    if (!f.test) return;
    Ui_SetStatus(2, SettingsSummary() + "\n\n" + Tr("Testing the connection...", "Probando la conexión..."));
    std::vector<ChatMessage> msgs = {
        { "system", "You are a court adviser in Stellaris. Answer in " + LanguageName(GameLanguage()) + " with one short in-character sentence." },
        { "user", "Can you hear me?" } };
    Log("Prueba de conexión con %s.", Llm_Describe().c_str());
    LlmResult r = Llm_Chat(msgs);
    Log("Prueba de conexión: %s", r.ok ? "correcta" : r.error.c_str());
    std::string msg = r.ok ? Tr("Connection OK (", "Conexión correcta (") + Llm_Describe() + "): " + Trim(r.text)
                           : Tr("Connection failed (", "La conexión falló (") + Llm_Describe() + "): " + r.error;
    Ui_SetStatus(2, SettingsSummary() + "\n\n" + msg);
}

// ------------------------------------------------------------------ eventos del mod
static std::deque<std::string> g_lines;
static std::mutex g_linesMx;
static std::condition_variable g_cv;

static std::string g_movedName;

static void Handle(const std::string& line) {
    auto parts = Split(line, ';');
    if (parts.size() < 2) return;
    const std::string& kind = parts[1];
    if (kind == "id_begin") { std::lock_guard<std::mutex> l(g_mx); g_idBuilding = Identity(); return; }
    if (kind == "id" && parts.size() >= 4) {
        std::lock_guard<std::mutex> l(g_mx);
        const std::string& t = parts[2]; const std::string& k = parts[3];
        if (t == "ethic") g_idBuilding.ethics.push_back(k);
        else if (t == "civic") g_idBuilding.civics.push_back(k);
        else if (t == "origin") g_idBuilding.origin = k;
        else if (t == "authority") g_idBuilding.authority = k;
        else if (t == "class") g_idBuilding.classes.push_back(k);
        else if (t == "trait") g_idBuilding.traits.push_back(k);
        else if (t == "flag") g_idBuilding.flags.push_back(k);
        return;
    }
    if (kind == "id_end") {
        std::lock_guard<std::mutex> l(g_mx); g_id = g_idBuilding; g_idComplete = true;
        Log("Identidad: %zu éticas, %zu cívicos, origen %s, autoridad %s.", g_id.ethics.size(), g_id.civics.size(), g_id.origin.c_str(), g_id.authority.c_str());
        return;
    }
    if (kind == "state" || kind == "res") {
        auto kv = KeyValues(parts, 2);
        std::string newCountry;
        {
            std::lock_guard<std::mutex> l(g_mx);
            for (auto& p : kv) g_state[p.first] = p.second;
            if (kv.count("persona") && !kv["persona"].empty()) g_persona = atoi(kv["persona"].c_str());
            if (kv.count("country") && kv["country"] != g_country) { g_country = kv["country"]; newCountry = g_country; }
        }
        if (!newCountry.empty()) { Log("Imperio: %s", newCountry.c_str()); }
        if (kind == "state" && kv.count("campaign") && !kv["date"].empty()) SyncConversation(atoi(kv["campaign"].c_str()), kv["date"], !newCountry.empty());
        return;
    }
    if (kind == "adviser_moved") {   // the mod replaces the adviser by a hidden leader: keep name and portrait
        std::string name = SanitizeForGame(KeyValues(parts, 2)["name"]), portrait = LookGet(L"portrait");
        g_movedName = name;
        std::string fx = std::string(kHuman) + kAdv;
        if (!name.empty()) fx += "set_name = \"" + name + "\" ";
        if (!portrait.empty()) fx += "change_leader_portrait = " + portrait + " ";
        RunEffect(fx + "} }", "adviser_moved");
        Log("El consejero pasa a ser un líder oculto (sin avisos ni hueco en la lista).");
        return;
    }
    if (kind == "adviser") {
        {
            std::lock_guard<std::mutex> l(g_mx);
            for (auto& p : KeyValues(parts, 2)) g_adviser[p.first] = p.second;
            if (!g_movedName.empty()) { g_adviser["name"] = g_movedName; g_movedName.clear(); }   // logged before the rename
        }
        if (Ui_Visible()) { PushAdviser(false); PushLook(); }
        return;
    }
    if (kind == "selected") {
        auto kv = KeyValues(parts, 2);
        std::lock_guard<std::mutex> l(g_mx);
        g_selected = (kv["type"] == "none" || kv["type"].empty()) ? "" : kv["type"] + " " + kv["name"];
        return;
    }
    if (kind == "persona" && parts.size() >= 3) { std::lock_guard<std::mutex> l(g_mx); g_persona = atoi(parts[2].c_str()); return; }
    if (kind == "open") {   // the adviser button in the bottom bar: show or put away the window
        if (Ui_Visible()) { Ui_Hide(); return; }
        if (Click_WasClosing()) return;   // that click on the game already put it away
        LookRemember();
        OpenUi(0);
        return;
    }
    if (kind == "open_lost") {   // a click on the button that the game did not attend
        if (Ui_Visible()) return;
        Log("El juego no atendió el clic en el botón (en pausa solo atiende uno): se abre la ventana directamente.");
        LookRemember();
        OpenUi(0);
        return;
    }
    if (kind == "reopen") { if (!Ui_Visible()) OpenUi(0); return; }   // asked for while its program was not ready
    if (kind.compare(0, 4, "rep_") == 0) { ReportLine(kind, parts); if (kind == "rep_end") LookForNews(); return; }
    if (kind == "pulse") { MaybeSpeakUp(); return; }
    if (kind == "clear") { ClearConversation(false); return; }
}

static void BrainThread() {
    Loc_Load(GameLanguage());
    LoadPortraits();
    LoadTechnologies();
    // Messages from the provider (e.g. the Player2 sign-in code) go to the chat panel.
    Llm_SetNotifier([](const std::string& msg) { ShowInGame(msg, 60); });
    UiCallbacks cb;
    cb.onLook = [](std::string key) {
        if (key.empty()) return;
        // Machines have no gender unless the player gives them one afterwards.
        if (IsMachinePortrait(key) && !IsMachinePortrait(g_ed.portrait)) g_ed.gender = "indeterminable";
        g_ed.portrait = key; Log("Retrato: %s.", key.c_str());
        ApplyLook(); SyncPortraitPosition(); PushLook(); PushAdviser(false);
    };
    cb.onGender = [](std::string g) { if (g != "male" && g != "female" && g != "indeterminable") return; g_ed.gender = g; ApplyLook(); PushLook(); PushAdviser(false); };
    cb.onSpeciesName = [](std::string s) {   // free text: what the adviser says it is
        s = Trim(s); if (s.size() > 60) s.resize(60);
        while (!s.empty() && ((unsigned char)s.back() & 0xC0) == 0x80 && Widen(s).find(L'\xFFFD') != std::wstring::npos) s.pop_back();
        if (s == LookGet(L"species")) return;
        LookSet(L"species", s); g_ed.dirty = true;
        PushLook(); PushAdviser(false);
    };
    cb.onSpecies = [](std::string which) {
        std::string fx = kHuman;
        if (which == "ruler")
            fx += "if = { limit = { exists = ruler } ruler = { species = { save_event_target_as = vote_pick_species } } vote_set_adviser_species = { species = vote_pick_species } } }";
        else
            fx += "vote_find_adviser = yes random_owned_species = { limit = { NOT = { is_same_species = event_target:vote_adviser } } save_event_target_as = vote_pick_species } "
                  "if = { limit = { exists = event_target:vote_pick_species } vote_set_adviser_species = { species = vote_pick_species } } }";
        g_ed.speciesDirty = true; g_ed.portrait.clear(); g_ed.gender.clear();
        LookSet(L"portrait", ""); LookSet(L"species", ""); LookSet(L"gender", "");
        RunEffect(fx, "species");
    };
    cb.onUndo = [] { LookUndo(); PushLook(); PushAdviser(false); };
    cb.onSend = PanelSend; cb.onClear = ClearConversation; cb.onSaveAdviser = OnSaveAdviser;
    cb.onSaveSettings = OnSaveSettings; cb.onSaveMemory = OnSaveMemory;
    cb.onReopen = [] { Brain_OnLogLine("VOTE;reopen"); };
    Ui_SetCallbacks(cb);
    Log("LLM: %s", Llm_Describe().c_str());
    Ui_Start();
    for (;;) {
        std::string line;
        {
            std::unique_lock<std::mutex> lock(g_linesMx);
            g_cv.wait(lock, [] { return !g_lines.empty(); });
            line = std::move(g_lines.front()); g_lines.pop_front();
        }
        Handle(line);
    }
}

void Brain_Start() { std::thread(BrainThread).detach(); }

void Brain_OnLogLine(const std::string& line) {
    if (Trim(line) == "VOTE;open" && !Click_Answered(GetTickCount64(), GuiScale())) return;   // late: the window is already open
    { std::lock_guard<std::mutex> lock(g_linesMx); g_lines.push_back(line); }
    g_cv.notify_one();
}
