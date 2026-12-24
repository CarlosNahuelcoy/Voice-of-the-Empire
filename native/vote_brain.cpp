// El "cerebro" del consejero: recibe las líneas VOTE;... que escribe el mod en game.log, mantiene
// la identidad del imperio, el historial y la personalidad, llama al LLM y devuelve la respuesta a
// la ventana del consejero (vote_ui.cpp + vote_overlay.exe).
#include "vote_common.h"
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
        {"english", "English"}, {"spanish", "Spanish"}, {"french", "French"}, {"german", "German"},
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
    std::vector<std::string> flags, trads, perks, techs, projects, edicts, subjects, feds;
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

// The briefing for the prompt. 'question' (lower case) selects what gets full detail.
static std::string RenderReport(const std::string& question) {
    std::lock_guard<std::mutex> l(g_repMx);
    const EmpireReport& R = g_rep;
    if (R.empty()) return "";
    const std::string& q = question;
    std::string r;
    auto& C = R.country;
    r += "EMPIRE: capital " + Kv(C, "capital") + "; " + Num(Kv(C, "pops")) + " pops; " + Num(Kv(C, "systems")) + " systems; sprawl " +
         Num(Kv(C, "sprawl")) + "; fleet power " + Num(Kv(C, "fleet_power"));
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
        r += "Policies: " + Join(v, "; ") + ".\n";
    }
    if (!R.trads.empty()) r += "Tradition trees: " + Names(R.trads) + ".\n";
    if (!R.perks.empty()) r += "Ascension perks: " + Names(R.perks) + ".\n";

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
            { "neighbour", "neighbour" }, { "closed_borders", "THEIR BORDERS ARE CLOSED to us" }, { "fallen_empire", "FALLEN EMPIRE" }, { "awakened_fallen_empire", "AWAKENED FALLEN EMPIRE" } };
        std::vector<std::string> others;
        r += "KNOWN EMPIRES (attitude to us; their strength next to ours, only as far as our intel on them reaches):\n";
        for (auto& ct : contacts) {
            bool full = Mentioned(q, ct.name), matters = full || !ct.notes.empty();
            if (!matters) { others.push_back(ct.name); continue; }
            std::vector<std::string> n;
            for (auto& x : ct.notes) { auto it = f.find(x); n.push_back(it == f.end() ? x : it->second); }
            std::string line = "- " + ct.name + " (" + Kv(ct.kv, "government") + (full ? ", " + Kv(ct.kv, "species") : "") + "): " + Kv(ct.kv, "attitude");
            std::vector<std::string> pow;
            for (auto& x : { std::make_pair("pow_all", "overall "), std::make_pair("pow_fleet", "fleet "), std::make_pair("pow_economy", "economy "), std::make_pair("pow_technology", "technology ") })
                if (!Kv(ct.kv, x.first).empty()) pow.push_back(x.second + Kv(ct.kv, x.first));
            line += pow.empty() ? "; strength UNKNOWN (not enough intel)" : "; " + Join(pow) + (pow.size() < 4 ? ", the rest UNKNOWN (not enough intel)" : "");
            if (!n.empty()) line += "; " + Join(n);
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

static std::string GameRules() {
    const bool machine = Has(g_id.flags, "machine") || g_id.authority == "auth_machine_intelligence";
    const bool hive = Has(g_id.flags, "hive") || g_id.authority == "auth_hive_mind", gestalt = machine || hive;
    std::string p = "CURRENT RULES (they outrank what you remember of Stellaris, which has changed a lot; recommend buildings, edicts and perks by these names, and anything not named here only as 'if the game offers it'):\n";
    // worlds
    if (!gestalt)
        p += "Worlds. Housing: {district_city} (about a thousand places) or {building_luxury_residence} (1500 places and also 1500 amenities). Amenities: {job_entertainer} jobs from {building_holo_theatres} (each gives about 2500, so one is usually enough); they give no housing. "
             "Crime is born of unhappy pops: first amenities, housing and jobs, then {job_enforcer} jobs from {building_precinct_house}. Low stability (below 50 it cuts output, far below it brings revolt) comes from those same shortages: name the one the briefing shows. ";
    else if (machine)
        p += "Worlds. We are machines: our pops eat no food, use no consumer goods and have no happiness, so a zero there is right and needs nothing; never advise food, consumer goods, entertainers, Holo-Theatres or Luxury Residences. Our pops live on energy. Housing alone: {district_nexus} (about a thousand places). Housing and amenities at once (1500 of each): {building_drone_storage}. Amenities also from {job_maintenance_drone} jobs. "
             "What others call crime is deviancy: cure it with amenities and {building_sentinel_posts}. Our pops are not born, they are assembled by replicators: {building_machine_assembly_plant} and the {zone_machine_replication} specialisation, plus free housing and energy to keep them; food, births or half-empty worlds play no part. Unity: {zone_unity} and {building_uplink_node}. ";
    else
        p += "Worlds. We are a hive: our drones need food but no consumer goods and have no happiness; never advise consumer goods, entertainers, Holo-Theatres or Luxury Residences. Housing alone: {district_hive} (about a thousand places). Housing and amenities at once (1500 of each): {building_hive_warren}. Amenities also from {job_maintenance_drone} jobs. Unity: {zone_unity} and {building_hive_node}. What others call crime is deviancy: cure it with amenities and {building_sentinel_posts}. More drones: free housing, food and {building_spawning_pool}. "
             "Pops of other species do not become part of the hive by themselves: by default they are purged, displaced or kept as livestock, as their species rights say; keeping them as drones needs the genetic road that opens with the perk {ap_engineered_evolution}. ";
    p += "Housing, amenities and jobs are counted pop by pop: a shortfall of a few dozen in a world of thousands is minor, say so. "
         "Unemployed pops: give them jobs with new districts or buildings, or resettle them (costs energy) to a world with free jobs AND free housing. Free jobs are the opposite problem, a lack of pops: there, more workplaces produce nothing. "
         "";
    p += machine ? "\n" : "Pops grow fastest on worlds that are about half full and have room (housing and undeveloped districts); full worlds hardly grow; more colonies means more growth.\n";
    // production
    p += "Production. Energy: {district_generator}. Minerals: {district_mining}. ";
    if (!machine) p += "Food: {district_farming}. ";
    p += "Mining stations over deposits, built by construction ships, also give energy and minerals. Alloys: the {zone_foundry} specialisation of the city districts and {building_foundry_1}; they use up minerals, so never call minerals plentiful when they are falling. ";
    if (!gestalt) p += "Consumer goods: {zone_factory} and {building_factory_1}, also from minerals. Unity: {zone_unity} and {building_bureaucratic_1}. ";
    p += "Rare resources (motes, gases, crystals): once their technology is done, {building_chemical_plant}, {building_refinery} and {building_crystal_plant} make industrial workers produce them, or mine deposits, or buy them. "
         "Districts and buildings cost minerals, never energy; energy pays upkeep, resettlement and terraforming. Production buildings only pay where there are workers for them. A world does best devoted to one thing, with the matching designation.\n";
    // trade
    p += "Trade is a resource and it is the CURRENCY OF THE MARKET: everything there, energy included, is bought and sold for {trade}, never for energy. When a resource is running out, the quick remedy is to sell from the largest reserve, better one that is growing (if it is falling, say so), never scarce alloys, and buy it with the trade, watching that trade does not run dry; prices rise the more we buy. "
         "Trade also pays the supply of fleets that are not docked (dear in hostile space) and of worlds that use more than they make. More trade: ";
    p += gestalt ? "maintenance drones and {building_maintenance_depot}" : "{job_trader} jobs from {building_commercial_zone} and the {zone_trade} specialisation";
    p += ", {sm_trading_hub} modules on starbases, and selling on the market. If it is negative: dock idle fleets at a starbase of ours and raise it before it runs out, for then output and weapons suffer.\n";
    // size, influence, unity
    p += "Empire size: there is NO administrative capacity and no building raises one. Above 100 it only makes technologies, traditions and edicts dearer (about a fifth for every hundred): normal in a growing empire, no reason to stop. Colonies weigh most, then systems, districts and pops. It is eased by the traditions {tradition_expansion}, {tradition_domination}" + std::string(gestalt ? "" : ", {tradition_harmony}") + " and {tradition_statecraft} and by the perks {ap_imperial_prerogative} and {ap_interstellar_dominion}.\n"
         "Influence: a slow income that grows by declaring rivals (in the window of an empire) and by power projection, that is, a navy close to its capacity. It pays for outposts, claims, diplomatic pacts and some great works, NOT for edicts, policies or leaders. It stops at 1000: when full, spend it on outposts and claims.\n"
         "Edicts: they last until we cancel them and are paid in UNITY, at the start and every month; the edict fund covers a part. Each appears when its technology or tradition is ours. For output: {edict_capacity_subsidies} (energy), {edict_mining_subsidies}, " + std::string(machine ? "" : "{edict_farming_subsidies}, ") + "{edict_forge_subsidies} (alloys)" + (gestalt ? "" : ", {edict_industrial_subsidies} (consumer goods)") + "; each of these ALSO costs trade every month, so with falling trade say so.\n";
    {
        std::lock_guard<std::mutex> l(g_repMx);
        auto has = [](const std::vector<std::string>& v, const std::string& k) { for (auto& x : v) if (x.find(k) != std::string::npos) return true; return false; };
        struct Item { const char* key; const char* use; int kind; };   // kind: 0 anyone, 1 not gestalt, 2 gestalt, 3 machine
        static const Item trees[] = {
            { "expansion", "faster colonies, cheaper outposts, more districts, smaller empire size", 0 }, { "prosperity", "more output from stations and jobs, cheaper buildings", 0 },
            { "discovery", "exploration, research stations, one more card per draw", 0 }, { "supremacy", "naval capacity, cheaper and faster fleets, more fire", 0 },
            { "domination", "workers, slaves, crime, empire size", 0 }, { "unyielding", "starbases and defence", 0 }, { "diplomacy", "federations, pacts at half the influence, envoy", 0 },
            { "mercantile", "trade", 1 }, { "harmony", "cheaper pops, stability", 1 }, { "synchronicity", "cheaper pops, stability", 2 }, { "logistics", "trade", 2 }, { "versatility", "assembly of pops, amenities", 3 },
            { "politics", "weight in the galactic community, envoy", 0 }, { "subterfuge", "espionage", 0 }, { "statecraft", "council, edict fund", 0 }, { "adaptability", "housing, districts, resettlement", 0 }, { "aptitude", "leaders", 0 } };
        std::vector<std::string> v;
        for (auto& t : trees) if (!has(g_rep.trads, std::string("tr_") + t.key) && (t.kind == 0 || (t.kind == 1 && !gestalt) || (t.kind == 2 && gestalt) || (t.kind == 3 && machine))) v.push_back(std::string("{tradition_") + t.key + "} (" + t.use + ")");
        p += "Traditions and ascension perks: unity buys traditions, one after another, in the trees we have opened (seven at most); no research opens them or speeds them up. Finishing a tree gives ONE ascension perk: perks are not bought, so with no finished tree there is none to choose. It is wiser, though not compulsory, to finish an open tree before opening another. Trees not opened yet: " + Join(v, "; ") + ".\n";
        static const Item perks[] = {
            { "ap_technological_ascendancy", "faster research, more rare technologies; good first choice", 0 }, { "ap_one_vision", "unity", 0 }, { "ap_interstellar_dominion", "cheaper outposts and claims; for early expansion or conquest", 0 },
            { "ap_mastery_of_nature", "more districts", 0 }, { "ap_executive_vigor", "edict fund", 0 }, { "ap_transcendent_learning", "leaders", 0 }, { "ap_imperial_prerogative", "smaller empire size with many colonies", 0 }, { "ap_nihilistic_acquisition", "raiding fleets carry off pops of other empires; needs an authoritarian, xenophobe or gestalt empire", 0 },
            { "ap_shared_destiny", "for those with subjects", 0 }, { "ap_grasp_the_void", "five more starbases; after one perk", 0 }, { "ap_galactic_force_projection", "a big jump in naval capacity and influence; after two perks", 0 }, { "ap_arcology_project", "city worlds; after one perk and its housing technology", 0 },
            { "ap_master_builders", "megastructures; after two perks", 0 }, { "ap_colossus", "planet-killing ship; after three perks", 0 }, { "ap_galactic_contender", "against fallen empires; after three perks", 0 }, { "ap_defender_of_the_galaxy", "against the end-game crisis; after three perks", 0 },
            { "ap_galactic_wonders", "Dyson Sphere, Ring World; needs {tech_mega_engineering} and one megastructure built", 0 } };
        v.clear();
        for (auto& t : perks) if (!has(g_rep.perks, t.key)) v.push_back(std::string("{") + t.key + "} (" + t.use + ")");
        p += "Perks still to take: " + Join(v, "; ") + ". Recommend one or two that serve the ruler's goal, and only those whose condition we meet.\n";
    }
    // space
    p += "Colonies: a science ship surveys the system, a construction ship builds an outpost there (alloys and influence), and then colonising is ordered from the window of the planet to be colonised or from the expansion planner (alloys). The world must suit our species: high habitability first. An outpost never turns into a colony. "
         "Other empires are met by exploring with science ships; first contact is then investigated by an envoy.\n"
         "Fleets: warships come from starbases with {sm_shipyard} modules and cost alloys. Being over naval capacity does NOT forbid building ships: it makes their upkeep dearer. More capacity: {sm_anchorage} modules on starbases, {job_soldier} jobs from {building_stronghold}, the {tradition_supremacy} traditions, technologies. "
         "Ships already built are refitted to a new design with the upgrade order at a shipyard; they need not be replaced. A good design mixes shields and armour, and weapons against both; pick the best component unlocked of each. "
         "Outposts are upgraded to starbases with alloys; how many we may have is limited (three plus one for every ten systems, and more by traditions). Modules: shipyard, anchorage, trade hub, or guns and hangars at a border choke point.\n"
         "War: to attack we need a reason. Claims on their systems (bought with influence) let us keep them; subjugation makes them our vassal. The policy {policy_war_philosophy} decides it: with {no_wars} we can neither attack nor claim, only defend. Assault armies are recruited on our worlds, with minerals, from the armies tab, and go aboard their transports by themselves when sent to space; shipyards do not build them. Escort them, they are unarmed. "
         "A war ends in the war window, not through envoys: propose a status quo (each side keeps only the systems it occupies AND has claimed; worlds of ours held without a claim on them come back to us, and we need no claims on what is ours), surrender (the enemy gets what it went to war for), or press them to surrender. The more war exhaustion they have and the more we hold, the likelier they accept; at full exhaustion a side can be forced into the status quo after some two years. Lost ships raise ours.\n"
         "Allies: in KNOWN EMPIRES look for those who guarantee us, are protective, friendly or cordial, or are enemies of our enemy. Defensive pacts, federations and becoming a subject can only be signed while BOTH are at peace, so in the middle of a war they are no help: prepare them before. Whoever guarantees us or has a pact with us comes by itself when we are attacked. Already at war, what is left is defending behind starbases, the market, the status quo, and signing those pacts as soon as there is peace. When the ruler asks whom to turn to, answer with empires, not with our leaders. "
         "Federations: founding one needs the tradition {tr_diplomacy_the_federation} (or the technology {tech_federation_code}), good relations and trust with the guest, and neither at war; it is offered from their window. Weight in the galactic community comes from our economy, technology and fleet, from the skill of the official sent as delegate, and from the {tradition_politics} traditions.\n";
    if (!gestalt) p += "Slaves: they need the slavery policy allowed and another species, by conquest, raiding ({ap_nihilistic_acquisition}) or the slave market. Robots: {tech_robotic_workers}, then {building_robot_assembly_plant}.\n";
    p += "Great works: a construction ship builds them, with alloys and unity. {dyson_swarm_3} (energy) and {orbital_arc_furnace_4} (minerals and alloys) come early; the others need {tech_mega_engineering} and their own technology, and often a perk: {think_tank_3} (research), {mega_shipyard_3} (ships), {strategic_coordination_center_3} (naval capacity), {spy_orb_4} (sees the whole galaxy).\n"
         "End of the match: unless the ruler turned it off, it is decided at the victory year (2500 by default) by SCORE, which adds up economy, technology, pops, worlds, systems, fleet, subjects, federation, relics, megastructures and crisis ships destroyed; it cannot be won while a galactic crisis lasts.\n"
         "End-game crisis: it may come from about the end-game year of this match (2400 by default) on. To be ready: naval capacity full of the largest ships, thousands of alloys in store, strong starbases at the entrances, repeatable technologies of weapons and defences, allies.\n";
    return Named(p);
}

static std::string BuildSystemPrompt(const std::string& question = "") {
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
         "Research: nobody can order a technology. In each area (physics, society, engineering) a few cards are offered at random, and the ruler picks one of them; when it is finished new ones are drawn. "
         "A card can only be drawn if the technologies it needs are done and its tier is open. So never say 'have this scientist research X'. Look at RESEARCH in the briefing: name the card on offer that serves the goal best and say why; "
         "if the wanted technology is not on offer, tell which ones lead to it, which of them to take whenever they show up, and which area to push. Cards passed over come up less often in the next draw; quick cheap cards renew the draw sooner. To open a tier, any technology of the tier below in the same area counts, even one with nothing to do with the goal: if no card on offer leads to it, pick the most useful one of that tier and explain that it still brings us closer. An idle area is wasted research: point it out. "
         "Say in general terms 'we should lean towards engineering, to reach the cruisers' rather than promise a date. Use the names of the cards exactly as the ruler sees them (the ones outside the brackets).\n"
         "People: commanders lead fleets and armies, officials mostly govern worlds and sectors, scientists run science ships, assist research and dig sites. Leaders do not build ships, produce resources or research a given subject: ships come from the shipyards of our starbases and cost alloys, "
         "alloys come from the foundries of our worlds and use up minerals, naval capacity grows with anchorages, fortresses and technologies. "
         "Only those in the list of Leaders are in our service: anyone else in your memory has died or left, do not give them tasks.\n"
         "Envoys: they are the ones who build spy networks, improve or harm relations and handle first contact. They are a small group apart from the Leaders (most empires have two): no leader can be made an envoy, and spies are not recruited. "
         "The ruler sends them from the window of each empire we have contact with. You do not know how many are free: tell the ruler to look, and if all are busy one must be called back. More of them come from the Politics, Diplomacy and Subterfuge traditions, the Embassy Complex building of the capital, the Diplomatic Corps civic, the Shared Destiny ascension perk and the xenophile ethic. In a federation and in the galactic community we are represented by an official from the Leaders, not by an envoy.\n"
         "Words: unity is a resource (for traditions and ambitions), not the population nor a world, even if a world of ours has the same name; make clear which one you mean. Pops are counted one by one: a few hundred are a small group, and a world has thousands.\n"
         "Other empires: to learn the strength of another empire, assign an envoy to build a spy network in it, sign treaties with it, or improve its trust in us; science ships do not reveal it. Where the briefing says that a strength is UNKNOWN, neither you nor the ruler can know it for certain now: say so if it matters, do not repeat comparisons you made earlier as if they were facts, and judge only by what has been seen (battles, worlds lost), making clear that it is a guess.";
    p += "\n" + GameRules();
    if (rep.find("\nWAR: ") != std::string::npos)
        p += "\nWar: fleets alone do not take back a world; first beat the enemy ships and the starbase of that system, then land assault armies from transports. "
             "If the game says there is no route, a system on the way has its borders closed to us (ask that empire to open them or go round), is unexplored, or is held by the enemy, whose FTL inhibitors stop our ships there until it is taken. "
             "Before you advise an attack, compare the strengths and check in the briefing that the place can be reached; against a stronger enemy prefer defending behind a good starbase, gathering all fleets, wearing them out, finding allies or seeking peace, and say so plainly.";
    p += "\n";
    p += "\nReply in the language of the ruler's LAST message, even if the names in the briefing are in another one (an English question gets an English answer); if that is unclear, or when you speak on your own initiative, use " + LanguageName(GameLanguage()) +
         ". Be concrete and useful for playing: give actionable recommendations based on the data. Keep it short: at most 2 short paragraphs and about 600 characters, unless the ruler asks for a plan or detail (then up to about 1200). No markdown. Every game term goes in the language of the reply: no stray English words such as envoy, perk, pops, ruler, briefing or stock in an answer in another language" + std::string(GameLanguage() == "spanish" ? " (in Spanish: enviado, ventaja de ascensión, habitantes, usted, informe, reserva)" : "") + ". "
         "Finish every sentence. The situation and briefing above are the present moment. Figures change all the time, so numbers in earlier messages were "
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
         "YOUR VOICE: the tone, nature and personality described at the beginning must be noticeable in every answer, so that someone who reads two sentences knows who is speaking; a flat, neutral report is a failure. The facts and the advice stay plain and exact.";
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
    msgs.push_back({ "system", BuildSystemPrompt(text) });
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
        msgs.push_back({ "system", BuildSystemPrompt() });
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
    t += ". " + Tr("Game screen: ", "Pantalla del juego: ") + (Lower(IniGet(L"llm", L"vision", "ask")) == "always" ? Tr("with each message", "con cada mensaje") : Tr("only when you show it", "solo cuando se la enseñes"));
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
