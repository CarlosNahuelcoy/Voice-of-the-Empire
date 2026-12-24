// Lee la localización del juego (localisation/<idioma>/*.yml) para traducir claves como
// origin_lost_colony -> "Colonia perdida" y su descripción.
#include "vote_common.h"
#include <unordered_map>
#include <mutex>

static std::unordered_map<std::string, std::string> g_loc;     // the game's language (what the player reads)
static std::unordered_map<std::string, std::string> g_locEn;   // English, for the adviser's prompt
static std::mutex g_locMutex;
static bool g_loaded = false;

static void LoadDir(const std::wstring& dir, std::unordered_map<std::string, std::string>& into) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        std::wstring name = fd.cFileName;
        if (name == L"." || name == L"..") continue;
        std::wstring full = dir + L"\\" + name;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { LoadDir(full, into); continue; }
        if (name.size() < 4 || _wcsicmp(name.c_str() + name.size() - 4, L".yml") != 0) continue;
        std::string text = ReadFileUtf8(full);
        size_t pos = 0;
        while (pos < text.size()) {
            size_t eol = text.find('\n', pos);
            if (eol == std::string::npos) eol = text.size();
            std::string line = text.substr(pos, eol - pos);
            pos = eol + 1;
            size_t a = line.find_first_not_of(" \t");
            if (a == std::string::npos || line[a] == '#') continue;
            size_t colon = line.find(':', a);
            size_t q1 = line.find('"', colon == std::string::npos ? a : colon);
            size_t q2 = line.rfind('"');
            if (colon == std::string::npos || q1 == std::string::npos || q2 <= q1) continue;
            std::string key = line.substr(a, colon - a);
            if (key.find(' ') != std::string::npos) continue;
            into[key] = line.substr(q1 + 1, q2 - q1 - 1);
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

std::string GameLanguage() {
    std::string s = ReadFileUtf8(StellarisUserDir() + L"\\settings.txt");
    size_t p = s.find("language=\"l_");
    if (p == std::string::npos) return "english";
    p += 12;
    size_t e = s.find('"', p);
    return e == std::string::npos ? "english" : s.substr(p, e - p);
}

void Loc_Load(const std::string& language) {
    std::lock_guard<std::mutex> lock(g_locMutex);
    if (g_loaded) return;
    LoadDir(GameDir() + L"\\localisation\\english", g_locEn);
    if (language == "english") g_loc = g_locEn;
    else LoadDir(GameDir() + L"\\localisation\\" + Widen(language), g_loc);
    if (g_loc.size() < 1000) g_loc = g_locEn;
    g_loaded = true;
    Log("Localización '%s': %zu textos (inglés: %zu).", language.c_str(), g_loc.size(), g_locEn.size());
}

// Quita marcas de formato del juego: §X ... §!, $VAR$, £icon£, [comandos]
static std::string Clean(const std::string& in) {
    std::string out;
    for (size_t i = 0; i < in.size(); ++i) {
        unsigned char c = (unsigned char)in[i];
        if (c == 0xC2 && i + 1 < in.size() && (unsigned char)in[i + 1] == 0xA7) { i += 2; continue; }  // §X
        if (c == 0xC2 && i + 1 < in.size() && (unsigned char)in[i + 1] == 0xA3) {                   // £icon£
            size_t e = in.find("\xC2\xA3", i + 2); i = (e == std::string::npos) ? in.size() : e + 1; continue;
        }
        if (in[i] == '\\' && i + 1 < in.size() && in[i + 1] == 'n') { out += ' '; ++i; continue; }
        out += in[i];
    }
    return out;
}

static std::string Lookup(const std::unordered_map<std::string, std::string>& table, const std::string& key) {
    std::lock_guard<std::mutex> lock(g_locMutex);
    auto it = table.find(key);
    if (it == table.end()) return "";
    std::string v = it->second;
    // referencias $otra_clave$
    for (int guard = 0; guard < 4; ++guard) {
        size_t a = v.find('$');
        if (a == std::string::npos) break;
        size_t b = v.find('$', a + 1);
        if (b == std::string::npos) break;
        auto r = table.find(v.substr(a + 1, b - a - 1));
        v.replace(a, b - a + 1, r == table.end() ? "" : r->second);
    }
    return Clean(v);
}

std::string Loc(const std::string& key) { return Lookup(g_loc, key); }

std::string LocEn(const std::string& key) {
    std::string v = Lookup(g_locEn, key);
    return v.empty() ? Loc(key) : v;
}

// English name of a game key, trying the usual prefixes; the key itself, tidied, if none exists.
std::string LocEnName(const std::string& key, const char* prefix) {
    std::string v;
    if (prefix && *prefix) v = LocEn(std::string(prefix) + key);
    if (v.empty()) v = LocEn(key);
    if (!v.empty()) return v;
    std::string t = key;
    for (char& c : t) if (c == '_') c = ' ';
    return t;
}

std::string LocOr(const std::string& key) {
    std::string v = Loc(key);
    return v.empty() ? key : v;
}

std::string Tr(const char* en, const char* es) {
    static int spanish = -1;   // se lee una vez por sesión
    if (spanish < 0) spanish = GameLanguage() == "spanish" ? 1 : 0;
    return spanish ? es : en;
}
