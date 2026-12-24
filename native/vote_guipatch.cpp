// Makes the adviser's button live with mods that replace the bottom bar (UI Overhaul Dynamic and others).
//
// The game keeps one definition of the bar: that of the file whose name sorts last. When an active mod brings
// its own bar, ours (interface/main_bottom.gui) is thrown away and the button with it. So, when the game starts
// and before it reads its interface, this looks for the bar that wins among the active mods, adds our button to
// a copy of it and leaves the copy in our own mod, under a name that sorts after all of them. Nothing of the
// other mod is touched or shipped, and the copy follows its updates. Without such a mod the copy is deleted.

#include "vote_common.h"
#include <algorithm>
#include <cstring>

static const wchar_t* kCopyName = L"\u03A9\u03A9_vote_main_bottom.gui";

// End of the block whose "{" is at `open` (position of its "}"), skipping comments and quoted text.
static size_t BlockEnd(const std::string& s, size_t open) {
    int depth = 0;
    for (size_t i = open; i < s.size(); ++i) {
        char c = s[i];
        if (c == '#') { while (i < s.size() && s[i] != '\n') ++i; }
        else if (c == '"') { ++i; while (i < s.size() && s[i] != '"' && s[i] != '\n') ++i; }
        else if (c == '{') ++depth;
        else if (c == '}' && --depth == 0) return i;
    }
    return std::string::npos;
}

// The containerWindowType called `name`, searched from `from` to `to`: its first letter and its last "}".
static bool FindContainer(const std::string& s, const char* name, size_t from, size_t to, size_t& start, size_t& end) {
    static const char kType[] = "containerwindowtype";
    std::string low = s;   // only A-Z, so that the positions stay the same
    for (char& c : low) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    for (size_t i = from; i < to; ++i) {
        if (s[i] == '#') { while (i < to && s[i] != '\n') ++i; continue; }
        if (low.compare(i, sizeof kType - 1, kType) != 0) continue;
        size_t open = s.find('{', i);
        if (open == std::string::npos || open >= to) return false;
        size_t close = BlockEnd(s, open);
        if (close == std::string::npos || close >= to) return false;
        size_t p = s.find_first_not_of(" \t\r\n", open + 1);          // its name comes first
        while (p != std::string::npos && s[p] == '#') p = s.find_first_not_of(" \t\r\n", s.find('\n', p));
        if (p != std::string::npos && low.compare(p, 4, "name") == 0) {
            size_t eq = s.find_first_not_of(" \t", p + 4);
            size_t v = eq != std::string::npos && s[eq] == '=' ? s.find_first_not_of(" \t\"", eq + 1) : std::string::npos;
            size_t n = strlen(name);
            if (v != std::string::npos && low.compare(v, n, name) == 0 && !isalnum((unsigned char)s[v + n]) && s[v + n] != '_') { start = i; end = close; return true; }
        }
        i = open;   // look inside it too
    }
    return false;
}

static std::string Buttons(int x, int y, const char* orientation) {
    auto at = [&](int dx, int dy) { return "position = { x = " + std::to_string(x + dx) + " y = " + std::to_string(y + dy) + " } orientation = " + orientation + "\n"; };
    return std::string("\n\t\t\t### Voice of the Empire\n") +
        "\t\t\teffectbuttonType = {\n\t\t\t\tname = \"vote_open_adviser\"\n\t\t\t\tquadTextureSprite = \"GFX_button_60_29\"\n\t\t\t\t" + at(0, 0) +
        "\t\t\t\tpdx_tooltip = \"vote_open_tooltip\"\n\t\t\t\tpdx_tooltip_anchor_orientation = lower_left\n\t\t\t\teffect = vote_open_adviser_effect\n\t\t\t\tclicksound = confirm_click\n\t\t\t}\n"
        "\t\t\ticonType = {\n\t\t\t\tname = \"vote_adviser_icon\"\n\t\t\t\tspriteType = \"GFX_vote_adviser_icon\"\n\t\t\t\t" + at(15, 10) + "\t\t\t\talwaysTransparent = yes\n\t\t\t}\n"
        "\t\t\teffectbuttonType = {\n\t\t\t\tname = \"vote_adviser_badge\"\n\t\t\t\tspriteType = \"GFX_vote_adviser_badge\"\n\t\t\t\t" + at(46, -7) +
        "\t\t\t\tpdx_tooltip = \"vote_badge_tooltip\"\n\t\t\t\teffect = vote_open_adviser_badge_effect\n\t\t\t\tclicksound = confirm_click\n\t\t\t}\n\t\t";
}

// The bar of `gui` with our button, as a file of its own. Empty if the file does not have the expected shape.
std::string GuiPatch_AddButton(const std::string& gui) {
    size_t a, b, ta, tb;
    if (!FindContainer(gui, "maingui_bottombar", 0, gui.size(), a, b)) return "";
    std::string bar = gui.substr(a, b - a + 1);
    if (bar.find("vote_open_adviser") != std::string::npos) return "";
    if (FindContainer(bar, "toolbar", 1, bar.size(), ta, tb)) {
        // UI Overhaul Dynamic: its button row is full, but the row of map filters above it has room at the
        // right, over the menu button. In other bars, the place it has in the game's own one.
        bool uiod = bar.find("bottombar_mapicons_wide", ta) < tb;
        bar.insert(tb, uiod ? Buttons(255, -45, "upper_left") : Buttons(-419, -45, "lower_right"));
    } else bar.insert(bar.size() - 1, Buttons(-419, -45, "lower_right"));
    std::string vars;   // the file's own @variables that the bar may use
    std::string outside = gui.substr(0, a) + "\n" + gui.substr(b + 1);
    for (auto& line : Split(outside, '\n')) { std::string t = Trim(line); if (!t.empty() && t[0] == '@') vars += "\t" + t + "\n"; }
    return "# Written by Voice of the Empire each time the game starts: the bottom bar of another active mod plus the\n"
           "# adviser's button. Do not edit it; it is deleted when that mod is turned off.\nguiTypes = {\n" + vars + "\t" + bar + "\n}\n";
}

static void ListGui(const std::wstring& dir, const std::wstring& rel, std::vector<std::wstring>& out) {
    WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((dir + L"\\" + rel + L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        std::wstring n = fd.cFileName;
        if (n == L"." || n == L"..") continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ListGui(dir, rel + n + L"\\", out);
        else if (n.size() > 4 && _wcsicmp(n.c_str() + n.size() - 4, L".gui") == 0) out.push_back(rel + n);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

void GuiPatch_Run() {
    // Active mods, in loading order.
    struct Mod { std::string name; std::wstring dir; };
    std::vector<Mod> mods; std::wstring own;
    std::string json = ReadFileUtf8(StellarisUserDir() + L"\\dlc_load.json");
    size_t p = json.find("\"enabled_mods\""), stop = p == std::string::npos ? p : json.find(']', p);
    if (stop == std::string::npos) return;
    p = json.find('[', p);
    while ((p = json.find('"', p + 1)) < stop) {
        size_t q = json.find('"', p + 1); if (q == std::string::npos) break;
        std::string desc = ReadFileUtf8(StellarisUserDir() + L"\\" + Widen(json.substr(p + 1, q - p - 1)));
        p = q;
        auto value = [&](const char* key) -> std::string {
            for (auto& line : Split(desc, '\n')) {
                std::string t = Trim(line); size_t n = strlen(key);
                if (t.compare(0, n, key) != 0) continue;
                size_t e = t.find_first_not_of(" \t", n), o = t.find('"', n), c = t.rfind('"');
                if (e != std::string::npos && t[e] == '=' && o != std::string::npos && c > o) return t.substr(o + 1, c - o - 1);
            }
            return "";
        };
        std::wstring dir = Widen(value("path"));
        if (dir.empty()) continue;
        if (dir.size() < 2 || (dir[1] != L':' && dir[0] != L'\\' && dir[0] != L'/')) dir = StellarisUserDir() + L"\\" + dir;
        std::replace(dir.begin(), dir.end(), L'/', L'\\');
        if (GetFileAttributesW((dir + L"\\interface\\vote_icons.gfx").c_str()) != INVALID_FILE_ATTRIBUTES) own = dir;
        else mods.push_back({ value("name"), dir });
    }
    if (own.empty()) return;

    std::string best, bestKey, bestMod;
    for (auto& m : mods) {
        std::vector<std::wstring> files; ListGui(m.dir + L"\\interface", L"", files);
        for (auto& f : files) {
            std::string text = ReadFileUtf8(m.dir + L"\\interface\\" + f), key = Lower(Narrow(f));
            size_t a, b;
            if (text.find("maingui_bottombar\"") == std::string::npos || !FindContainer(text, "maingui_bottombar", 0, text.size(), a, b)) continue;
            if (key >= bestKey) { best = text; bestKey = key; bestMod = m.name; }   // the same file in two mods: the later one
        }
    }
    std::wstring copy = own + L"\\interface\\" + kCopyName;
    if (best.empty()) {
        if (DeleteFileW(copy.c_str())) Log("Barra inferior: ningún mod la cambia ya; copia borrada.");
        return;
    }
    std::string out = GuiPatch_AddButton(best);
    if (out.empty()) { DeleteFileW(copy.c_str()); Log("Barra inferior de '%s' (%s): no se pudo añadir el botón.", bestMod.c_str(), bestKey.c_str()); return; }
    bool same = ReadFileUtf8(copy) == out;
    bool ok = same || WriteFileUtf8(copy, out);
    Log("Barra inferior de '%s' (%s): %s.", bestMod.c_str(), bestKey.c_str(), same ? "el botón ya estaba añadido" : ok ? "botón añadido" : "no se pudo escribir la copia");
}
