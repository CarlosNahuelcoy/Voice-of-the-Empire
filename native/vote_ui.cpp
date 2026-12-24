// The adviser window, seen from the DLL. The window itself is another program, vote_overlay.exe
// (next to version.dll), which shows the HTML page in vote_ui\. This file starts it, keeps a named
// pipe open with it and turns the Ui_* calls of the brain into JSON lines for the page; lines from
// the page become calls to the brain's callbacks (UiCallbacks).
//
// Page -> DLL lines: a command and its fields separated by tabs, each field URI-encoded (app.js).
#include "vote_common.h"
#include <mutex>
#include <thread>
#include <atomic>
#include <sstream>
#include <algorithm>

static HANDLE g_pipe = INVALID_HANDLE_VALUE;   // DLL -> window (the window answers on <name>_up)
static std::mutex g_writeMx;
static std::atomic<bool> g_started{ false }, g_connected{ false }, g_visible{ false }, g_pageReady{ false };
static std::atomic<ULONGLONG> g_hiddenAt{ 0 }, g_shownAt{ 0 };
static std::atomic<ULONGLONG> g_wantAt{ 0 };   // when it was asked to appear, until it does (0: nothing pending)
static std::atomic<bool> g_wasReady{ false };
static std::atomic<int> g_generation{ 0 };
static PROCESS_INFORMATION g_proc{};
static std::mutex g_procMx;
static const DWORD kNoWebView = 11;            // exit code: Windows does not have WebView2
static UiCallbacks g_cb;
static std::wstring g_pipeName;
static std::vector<std::string> g_pending;   // lines sent before the page was ready

static std::string J(const std::string& s) { return "\"" + JsonEscape(s) + "\""; }

static void Send(const std::string& json) {
    std::lock_guard<std::mutex> l(g_writeMx);
    if (!g_connected || !g_pageReady) {
        // Keep only what matters for the next display; the brain resends the rest when showing.
        if (g_pending.size() >= 400) g_pending.erase(g_pending.begin(), g_pending.begin() + 200);
        g_pending.push_back(json);
        return;
    }
    std::string s = json + "\n";
    DWORD w = 0;
    if (!WriteFile(g_pipe, s.data(), (DWORD)s.size(), &w, nullptr)) g_connected = false;
}

static std::string UriDecode(const std::string& s) {
    std::string o; o.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) { o += (char)strtol(s.substr(i + 1, 2).c_str(), nullptr, 16); i += 2; }
        else o += s[i];
    }
    return o;
}

static void OnLine(const std::string& line) {
    std::vector<std::string> f;
    { std::string cur; for (char c : line) { if (c == '\t') { f.push_back(UriDecode(cur)); cur.clear(); } else if (c != '\r') cur += c; } f.push_back(UriDecode(cur)); }
    const std::string& cmd = f[0];
    auto at = [&](size_t i) { return i < f.size() ? f[i] : std::string(); };
    if (cmd == "ready") {
        std::vector<std::string> q;
        { std::lock_guard<std::mutex> l(g_writeMx); g_pageReady = true; q.swap(g_pending); }
        ++g_generation; g_wasReady = true;
        Log("Ventana del consejero lista.");
        // Asked to appear meanwhile: it is filled and shown anew, since part of what was sent may have been lost.
        if (g_wantAt) { g_wantAt = GetTickCount64(); if (g_cb.onReopen) g_cb.onReopen(); }
        else for (auto& j : q) Send(j);
        return;
    }
    if (cmd == "shown") { g_visible = true; g_wantAt = 0; g_shownAt = GetTickCount64(); Log("Ventana del consejero abierta."); return; }
    if (cmd == "hidden") { g_visible = false; if (at(1).empty()) g_hiddenAt = GetTickCount64(); Log("Ventana del consejero cerrada%s.", GameWindow() && IsIconic(GameWindow()) ? " (juego minimizado)" : ""); return; }
    // The brain may take a while (it calls the AI): run it away from the pipe reader.
    std::thread([f, cmd] {
        auto at = [&](size_t i) { return i < f.size() ? f[i] : std::string(); };
        static std::mutex lookMx;   // appearance clicks are applied in the order they were made
        std::unique_lock<std::mutex> lk(lookMx, std::defer_lock);
        if (cmd == "look" || cmd == "gender" || cmd == "species" || cmd == "speciesName" || cmd == "undo") lk.lock();
        if (cmd == "send" && g_cb.onSend) { std::string t = Trim(at(1)); if (!t.empty()) g_cb.onSend(t, atoi(at(2).c_str())); return; }
        if (cmd == "clear" && g_cb.onClear) { g_cb.onClear(at(1) == "1"); return; }
        if (cmd == "saveAdviser" && g_cb.onSaveAdviser) { g_cb.onSaveAdviser(AdviserForm{ at(1), atoi(at(2).c_str()), at(3) }); return; }
        if (cmd == "saveSettings" && g_cb.onSaveSettings) {
            SettingsForm s; s.provider = at(1); s.model = Trim(at(2)); s.key = Trim(at(3)); s.url = Trim(at(4));
            s.proactive = at(5) == "1"; s.idle = atoi(at(6).c_str()); s.test = at(7) == "1"; s.chance = atoi(at(8).c_str()); s.off = at(9); s.vision = at(10); s.sound = at(11);
            g_cb.onSaveSettings(s); return;
        }
        if (cmd == "saveMemory" && g_cb.onSaveMemory) { g_cb.onSaveMemory(at(1), at(2)); return; }
        if (cmd == "look" && g_cb.onLook) { g_cb.onLook(at(1)); return; }
        if (cmd == "gender" && g_cb.onGender) { g_cb.onGender(at(1)); return; }
        if (cmd == "species" && g_cb.onSpecies) { g_cb.onSpecies(at(1)); return; }
        if (cmd == "speciesName" && g_cb.onSpeciesName) { g_cb.onSpeciesName(at(1)); return; }
        if (cmd == "undo" && g_cb.onUndo) { g_cb.onUndo(); return; }
    }).detach();
    if (cmd == "log") Log("Ventana: %s", at(1).c_str());
}

static HANDLE Launch() {   // the process, or null
    std::wstring exe = GameDir() + L"\\vote_overlay.exe";
    if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) { Log("Falta vote_overlay.exe junto al juego."); return nullptr; }
    std::wstring cmd = L"\"" + exe + L"\" \"" + g_pipeName + L"\" " + std::to_wstring((long long)(INT_PTR)GameWindow()) + L" \"" + VoteRoot() + L"\"";
    STARTUPINFOW si{ sizeof si };
    std::lock_guard<std::mutex> l(g_procMx);
    if (g_proc.hProcess) { CloseHandle(g_proc.hProcess); CloseHandle(g_proc.hThread); g_proc = {}; }
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, GameDir().c_str(), &si, &g_proc)) {
        Log("No se pudo iniciar vote_overlay.exe (error %lu).", GetLastError()); return nullptr;
    }
    HANDLE own = nullptr;
    DuplicateHandle(GetCurrentProcess(), g_proc.hProcess, GetCurrentProcess(), &own, 0, FALSE, DUPLICATE_SAME_ACCESS);
    return own;
}

// Connects both pipes. If the program ends before connecting, someone has to call, or the wait would never end.
static bool Connect(HANDLE p, HANDLE u, const std::wstring& down, const std::wstring& up, HANDLE proc) {
    std::atomic<bool> done{ false };
    std::thread guard([&] {
        while (!done && WaitForSingleObject(proc, 100) == WAIT_TIMEOUT) {}
        while (!done) {
            HANDLE h = CreateFileW(down.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
            h = CreateFileW(up.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
            Sleep(50);
        }
    });
    auto one = [](HANDLE h) { return ConnectNamedPipe(h, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED; };
    bool ok = one(p) && one(u);
    done = true; guard.join();
    return ok;
}

// Keeps the program running and the pipe connected for as long as the game lives. It never gives up: the game
// opens a loading window first and its real one about a second after closing it, and in between there is none.
static void PipeThread() {
    g_pipeName = L"\\\\.\\pipe\\vote_ui_" + std::to_wstring(GetCurrentProcessId());
    // Two one-way pipes: a blocking read and a write on the same pipe wait for each other.
    std::wstring down = g_pipeName + L"_down", upName = g_pipeName + L"_up";
    DWORD pause = 0;
    for (bool first = true; ; first = false) {
        for (DWORD t = GetTickCount(); GetTickCount() - t < pause && !g_wantAt; ) Sleep(100);
        while (!GameWindow() || !IsWindow(GameWindow())) Sleep(100);
        if (!first) Log("Se vuelve a iniciar la ventana del consejero.");
        pause = pause ? (std::min)(pause * 2, (DWORD)15000) : 1000;   // back to nothing once the page is ready
        g_wasReady = false;
        HANDLE p = CreateNamedPipeW(down.c_str(), PIPE_ACCESS_OUTBOUND, PIPE_TYPE_BYTE | PIPE_WAIT, 1, 1 << 16, 1 << 16, 0, nullptr);
        HANDLE u = CreateNamedPipeW(upName.c_str(), PIPE_ACCESS_INBOUND, PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT, 1, 1 << 16, 1 << 16, 0, nullptr);
        DWORD err = GetLastError();
        HANDLE proc = nullptr;
        if (p == INVALID_HANDLE_VALUE || u == INVALID_HANDLE_VALUE) Log("No se pudo crear el canal de la ventana (error %lu).", err);
        else proc = Launch();
        if (proc && Connect(p, u, down, upName, proc)) {
            { std::lock_guard<std::mutex> l(g_writeMx); g_pipe = p; g_connected = true; }
            std::string buf; char tmp[8192]; DWORD n = 0;
            while (ReadFile(u, tmp, sizeof tmp, &n, nullptr) && n) {
                buf.append(tmp, n);
                size_t pos;
                while ((pos = buf.find('\n')) != std::string::npos) { std::string line = buf.substr(0, pos); buf.erase(0, pos + 1); if (!line.empty()) OnLine(line); }
            }
            { std::lock_guard<std::mutex> l(g_writeMx); g_connected = false; g_pageReady = false; g_pipe = INVALID_HANDLE_VALUE; }
        }
        g_visible = false;
        if (p != INVALID_HANDLE_VALUE) CloseHandle(p);
        if (u != INVALID_HANDLE_VALUE) CloseHandle(u);
        DWORD code = 0;
        if (proc) {
            if (WaitForSingleObject(proc, 3000) == WAIT_TIMEOUT) { TerminateProcess(proc, 9); WaitForSingleObject(proc, 1000); }   // our own program
            GetExitCodeProcess(proc, &code); CloseHandle(proc);
        }
        Log("La ventana del consejero se cerró (código %lu).", code);
        if (g_wasReady) pause = 0;
        if (code == kNoWebView || !proc) {   // starting it again would only repeat the message: wait for the next click
            g_wantAt = 0; Log("No se puede mostrar la ventana; se reintentará con el próximo clic en el botón.");
            while (!g_wantAt) Sleep(200);
        }
    }
}

// The player asked for the window and it has not appeared: whatever the reason, start the program again.
static void WatchThread() {
    for (int tries = 0; ; Sleep(200)) {
        ULONGLONG want = g_wantAt, now = GetTickCount64();
        if (!want) { tries = 0; continue; }
        if (now < want + (g_pageReady ? 3000 : 25000)) continue;
        std::lock_guard<std::mutex> l(g_procMx);
        if (++tries > 3) { g_wantAt = 0; Log("La ventana del consejero sigue sin aparecer; se deja hasta el próximo clic."); continue; }
        Log("La ventana del consejero no responde: se reinicia (intento %d).", tries);
        g_wantAt = now;
        if (g_proc.hProcess) TerminateProcess(g_proc.hProcess, 9);   // our own program; PipeThread starts it again
    }
}

void Ui_Start() { if (!g_started.exchange(true)) { std::thread(PipeThread).detach(); std::thread(WatchThread).detach(); } }
void Ui_SetCallbacks(const UiCallbacks& cb) { g_cb = cb; }
bool Ui_Visible() { return g_visible; }
ULONGLONG Ui_HiddenAt() { return g_hiddenAt; }
int Ui_Generation() { return g_generation; }

static void AllowForeground() { if (g_procMx.try_lock()) { DWORD id = g_proc.dwProcessId; g_procMx.unlock(); if (id) AllowSetForegroundWindow(id); } }

// Called in the game's thread. The window takes the keyboard back by itself (vote_overlay.cpp); this lets it.
void Ui_KeepOpen() {
    if (!g_visible || GetTickCount64() - g_shownAt > 600) return;
    AllowForeground();
    KeepGameShown();
}

void Ui_Show(int page) {
    Ui_Start();
    AllowForeground();
    KeepGameShown();
    g_wantAt = GetTickCount64();
    if (!g_connected || !g_pageReady) Log("La ventana del consejero aún no está lista: aparecerá en cuanto lo esté.");
    Send("{\"t\":\"show\",\"page\":" + std::to_string(page) + "}");
}
void Ui_Hide() { g_wantAt = 0; Send("{\"t\":\"hide\"}"); }
void Ui_SetLabels(const std::string& you) {
    Send("{\"t\":\"init\",\"lang\":" + J(GameLanguage()) + ",\"you\":" + J(you) + "}");
}
void Ui_SetChat(const std::vector<std::pair<int, std::string>>& entries) {
    std::string j = "{\"t\":\"chat\",\"items\":[";
    for (size_t i = 0; i < entries.size(); ++i) j += (i ? ",[" : "[") + std::to_string(entries[i].first) + "," + J(entries[i].second) + "]";
    Send(j + "]}");
}
void Ui_AddChat(int kind, const std::string& text) { Send("{\"t\":\"add\",\"k\":" + std::to_string(kind) + ",\"text\":" + J(text) + "}"); }
void Ui_ReplaceLastChat(int kind, const std::string& text) { Send("{\"t\":\"replace\",\"k\":" + std::to_string(kind) + ",\"text\":" + J(text) + "}"); }
void Ui_SetAdviser(const AdviserView& a, bool refill) {
    Send("{\"t\":\"adviser\",\"name\":" + J(a.name) + ",\"info\":" + J(a.info) + ",\"prompt\":" + J(a.prompt) +
         ",\"persona\":" + std::to_string(a.persona) + ",\"refill\":" + (refill ? "true" : "false") + "}");
}
void Ui_SetSettings(const SettingsView& s) {
    Send("{\"t\":\"settings\",\"provider\":" + J(s.provider) + ",\"model\":" + J(s.model) + ",\"url\":" + J(s.url) +
         ",\"summary\":" + J(s.summary) + ",\"proactive\":" + (s.proactive ? "true" : "false") + ",\"idle\":" + std::to_string(s.idle) +
         ",\"chance\":" + std::to_string(s.chance) + ",\"off\":" + J(s.off) + ",\"vision\":" + (s.seeAlways ? "\"always\"" : "\"ask\"") + ",\"sound\":" + (s.sound ? "true" : "false") + "}");
}
void Ui_SetMemory(const std::string& goals, const std::string& notes, bool refill) {
    Send("{\"t\":\"memory\",\"goals\":" + J(goals) + ",\"notes\":" + J(notes) + ",\"refill\":" + (refill ? "true" : "false") + "}");
}
void Ui_SetStatus(int page, const std::string& text) { Send("{\"t\":\"status\",\"page\":" + std::to_string(page) + ",\"text\":" + J(text) + "}"); }
void Ui_SetGallery(const std::vector<std::pair<std::string, std::vector<std::string>>>& cats) {
    std::string j = "{\"t\":\"gallery\",\"cats\":[";
    for (size_t i = 0; i < cats.size(); ++i) {
        j += (i ? "," : "") + std::string("{\"name\":") + J(cats[i].first) + ",\"keys\":[";
        for (size_t k = 0; k < cats[i].second.size(); ++k) j += (k ? "," : "") + J(cats[i].second[k]);
        j += "]}";
    }
    Send(j + "]}");
}
void Ui_SetLook(const std::string& portrait, const std::string& gender, const std::string& own, const std::string& automatic) {
    Send("{\"t\":\"look\",\"portrait\":" + J(portrait) + ",\"gender\":" + J(gender) + ",\"species\":" + J(own) + ",\"auto\":" + J(automatic) + "}");
}
