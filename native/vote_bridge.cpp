// Voice of the Empire - puente nativo para Stellaris.
//
// Se distribuye como "version.dll" en la carpeta del juego. Windows la carga al iniciar stellaris.exe
// (busca primero en la carpeta del ejecutable) y reenvía todas las funciones de la version.dll del
// sistema, así que el juego funciona igual que sin ella.
//
// Qué hace dentro de stellaris.exe (en ningún otro proceso):
//   1. Localiza el comando de consola "effect" buscando su texto de ayuda ("execute effect") en la
//      tabla de comandos del ejecutable. No usa direcciones fijas: si un parche cambia el diseño,
//      lo detecta, lo anota en el log y se queda inactiva sin tocar nada.
//   2. Lee logs/game.log a medida que crece: el mod escribe ahí líneas "VOTE;..." (ventana abierta,
//      Enviar, estado del imperio...) y el cerebro (vote_brain.cpp) las atiende.
//   3. Ejecuta efectos en el hilo de la ventana del juego, igual que "effect ..." en la consola, para
//      mostrar respuestas y aplicar cambios. También acepta scripts en voice_of_the_empire/bridge/inbox.
//
// No modifica el ejecutable, no escribe partidas y no instala ganchos de teclado.

#include "vote_common.h"
#include <deque>
#include <algorithm>
#include <mutex>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cstdarg>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "user32.lib")

// ------------------------------------------------------------------ reenvío de version.dll
static HMODULE g_sysVersion = nullptr;
static FARPROC SysProc(const char* name) {
    if (!g_sysVersion) {
        wchar_t path[MAX_PATH];
        UINT n = GetSystemDirectoryW(path, MAX_PATH);
        if (n == 0 || n > MAX_PATH - 16) return nullptr;
        wcscat_s(path, L"\\version.dll");
        g_sysVersion = LoadLibraryW(path);
        if (!g_sysVersion) return nullptr;
    }
    return GetProcAddress(g_sysVersion, name);
}
#define FWD(ret, name, params, args)                                              \
    extern "C" ret WINAPI p_##name params {                                       \
        using F = ret(WINAPI*) params;                                            \
        static F real_ = nullptr;                                                 \
        if (!real_) real_ = reinterpret_cast<F>(SysProc(#name));                  \
        if (!real_) { SetLastError(ERROR_PROC_NOT_FOUND); return (ret)0; }        \
        return real_ args;                                                        \
    }
FWD(BOOL, GetFileVersionInfoA, (LPCSTR a, DWORD b, DWORD c, LPVOID d), (a, b, c, d))
FWD(BOOL, GetFileVersionInfoW, (LPCWSTR a, DWORD b, DWORD c, LPVOID d), (a, b, c, d))
FWD(BOOL, GetFileVersionInfoExA, (DWORD a, LPCSTR b, DWORD c, DWORD d, LPVOID e), (a, b, c, d, e))
FWD(BOOL, GetFileVersionInfoExW, (DWORD a, LPCWSTR b, DWORD c, DWORD d, LPVOID e), (a, b, c, d, e))
FWD(DWORD, GetFileVersionInfoSizeA, (LPCSTR a, LPDWORD b), (a, b))
FWD(DWORD, GetFileVersionInfoSizeW, (LPCWSTR a, LPDWORD b), (a, b))
FWD(DWORD, GetFileVersionInfoSizeExA, (DWORD a, LPCSTR b, LPDWORD c), (a, b, c))
FWD(DWORD, GetFileVersionInfoSizeExW, (DWORD a, LPCWSTR b, LPDWORD c), (a, b, c))
FWD(DWORD, VerFindFileA, (DWORD a, LPCSTR b, LPCSTR c, LPCSTR d, LPSTR e, PUINT f, LPSTR g, PUINT h), (a, b, c, d, e, f, g, h))
FWD(DWORD, VerFindFileW, (DWORD a, LPCWSTR b, LPCWSTR c, LPCWSTR d, LPWSTR e, PUINT f, LPWSTR g, PUINT h), (a, b, c, d, e, f, g, h))
FWD(DWORD, VerInstallFileA, (DWORD a, LPCSTR b, LPCSTR c, LPCSTR d, LPCSTR e, LPCSTR f, LPSTR g, PUINT h), (a, b, c, d, e, f, g, h))
FWD(DWORD, VerInstallFileW, (DWORD a, LPCWSTR b, LPCWSTR c, LPCWSTR d, LPCWSTR e, LPCWSTR f, LPWSTR g, PUINT h), (a, b, c, d, e, f, g, h))
FWD(DWORD, VerLanguageNameA, (DWORD a, LPSTR b, DWORD c), (a, b, c))
FWD(DWORD, VerLanguageNameW, (DWORD a, LPWSTR b, DWORD c), (a, b, c))
FWD(BOOL, VerQueryValueA, (LPCVOID a, LPCSTR b, LPVOID* c, PUINT d), (a, b, c, d))
FWD(BOOL, VerQueryValueW, (LPCVOID a, LPCWSTR b, LPVOID* c, PUINT d), (a, b, c, d))
// Sin documentar: en x64 los argumentos enteros viajan en registros/pila, así que se reenvían seis.
FWD(INT_PTR, GetFileVersionInfoByHandle, (INT_PTR a, INT_PTR b, INT_PTR c, INT_PTR d, INT_PTR e, INT_PTR f), (a, b, c, d, e, f))

// ------------------------------------------------------------------ utilidades
static std::wstring g_root;      // .../Stellaris/voice_of_the_empire
static std::wstring g_userDir;   // .../Paradox Interactive/Stellaris
static std::wstring g_gameDir;   // carpeta de stellaris.exe
static std::wstring g_inbox, g_outbox, g_logPath;
static std::mutex g_logMutex;

const std::wstring& VoteRoot() { return g_root; }
const std::wstring& StellarisUserDir() { return g_userDir; }
const std::wstring& GameDir() { return g_gameDir; }

void Log(const char* fmt, ...) {
    if (g_logPath.empty()) return;
    char msg[4096];
    va_list ap; va_start(ap, fmt); vsnprintf(msg, sizeof msg, fmt, ap); va_end(ap);
    SYSTEMTIME t; GetLocalTime(&t);
    std::lock_guard<std::mutex> lock(g_logMutex);
    static std::string pending;   // what could not be written yet: it goes with the next line
    char when[32]; snprintf(when, sizeof when, "[%02d:%02d:%02d.%03d] ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    if (pending.size() < 100000) pending += std::string(when) + msg + "\r\n";
    if (FILE* f = OpenShared(g_logPath, L"ab", 0)) { fwrite(pending.data(), 1, pending.size(), f); fclose(f); pending.clear(); }
}

static const char* kDefaultConfig =
    "; Voice of the Empire - adviser settings\r\n"
    "; provider: player2, ollama, openrouter, openai, gemini, groq, custom, or echo (no LLM, for testing)\r\n"
    "[llm]\r\n"
    "provider=player2\r\n"
    "model=\r\n"
    "api_key=\r\n"
    "; base_url is only needed for custom (any OpenAI-compatible server)\r\n"
    "base_url=\r\n"
    "; answer_tokens: most tokens per answer, including what the model thinks (empty = automatic)\r\n"
    "answer_tokens=\r\n"
    "temperature=0.8\r\n"
    "; vision: ask = it sees the game screen only when you press My screen; always = with each message you send\r\n"
    "vision=ask\r\n"
    "\r\n"
    "[player2]\r\n"
    "client_id=\r\n"
    "key=\r\n"
    "\r\n"
    "; The adviser speaks up on its own: after idle_minutes of rest (and min_months of game time), it rolls the\r\n"
    "; dice each game month with this chance (percent; 100 = always, at regular intervals). enabled=0 turns it off.\r\n"
    "; off: subjects it keeps quiet about, separated by commas: war, economy, diplomacy, science, home, misc\r\n"
    "[proactive]\r\n"
    "enabled=1\r\n"
    "idle_minutes=15\r\n"
    "min_months=6\r\n"
    "chance=10\r\n"
    "off=\r\n"
    "\r\n"
    "[adviser]\r\n"
    "portrait=\r\n";

// The player's Documents folder, read from the registry: this runs while Windows is still loading the DLL,
// when the shell functions that give it must not be called.
static std::wstring DocumentsDir() {
#ifdef VOTE_TEST_DOCS
    wchar_t t[MAX_PATH]; if (GetEnvironmentVariableW(L"VOTE_TEST_DOCS", t, MAX_PATH)) return t;
#endif
    wchar_t buf[1024]; DWORD size = sizeof buf;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders", L"Personal",
                     RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND, nullptr, buf, &size) == ERROR_SUCCESS && buf[0]) {
        wchar_t full[1024]; DWORD n = ExpandEnvironmentStringsW(buf, full, 1024);
        if (n > 1 && n <= 1024) return full;
    }
    wchar_t home[MAX_PATH];
    return GetEnvironmentVariableW(L"USERPROFILE", home, MAX_PATH) ? std::wstring(home) + L"\\Documents" : L"";
}

static void MakeDirs(const std::wstring& path) {
    for (size_t p = path.find(L'\\', 3); ; p = path.find(L'\\', p + 1)) {
        CreateDirectoryW(path.substr(0, p).c_str(), nullptr);
        if (p == std::wstring::npos) break;
    }
}

static bool InitPaths() {
    std::wstring docs = DocumentsDir();
    if (docs.size() < 3) return false;
    g_userDir = docs + L"\\Paradox Interactive\\Stellaris";
    g_root = g_userDir + L"\\voice_of_the_empire";
    wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH);
    g_gameDir = exe; g_gameDir = g_gameDir.substr(0, g_gameDir.find_last_of(L'\\'));
    std::wstring bridge = g_root + L"\\bridge";
    g_inbox = bridge + L"\\inbox";
    g_outbox = bridge + L"\\outbox";
    MakeDirs(g_inbox);
    MakeDirs(g_outbox);
    g_logPath = g_root + L"\\bridge.log";
    // Un log por sesión de juego.
    DeleteFileW((g_logPath + L".old").c_str());
    MoveFileW(g_logPath.c_str(), (g_logPath + L".old").c_str());
    std::wstring cfg = g_root + L"\\config.ini";
    if (GetFileAttributesW(cfg.c_str()) == INVALID_FILE_ATTRIBUTES) WriteFileUtf8(cfg, kDefaultConfig);
    return true;
}

static bool HostIsStellaris() {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    const wchar_t* base = wcsrchr(path, L'\\');
    base = base ? base + 1 : path;
    return _wcsicmp(base, L"stellaris.exe") == 0;
}

// ------------------------------------------------------------------ localizar el comando "effect"
struct Section { uint8_t* start; size_t size; };
static bool FindSection(HMODULE mod, const char* name, Section& out) {
    auto base = reinterpret_cast<uint8_t*>(mod);
    auto dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    auto nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    auto sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
        if (strncmp(reinterpret_cast<const char*>(sec->Name), name, 8) == 0) {
            out.start = base + sec->VirtualAddress;
            out.size = sec->Misc.VirtualSize;
            return true;
        }
    }
    return false;
}

// Resultado de un comando de consola. El juego escribe aquí un bool de éxito y un mensaje; se
// reserva de sobra y no se libera (unos cientos de bytes por orden).
struct alignas(16) CmdResult { uint8_t raw[0x400]; };
// Argumentos: el manejador lee el puntero a los elementos en +8 y el número en +0x14. Cada
// elemento mide 0x30 bytes y lleva un std::string de MSVC en +0x10.
struct MsvcString { union { char buf[16]; char* ptr; }; size_t size; size_t cap; };
struct CmdArg { uint8_t head[0x10]; MsvcString str; };
static_assert(sizeof(CmdArg) == 0x30, "CmdArg");
struct CmdArgs { void* unk0; CmdArg* items; int32_t unk10; int32_t count; uint8_t tail[0x40]; };
using CmdHandler = CmdResult* (__fastcall*)(CmdResult*, CmdArgs*);

static CmdHandler g_effect = nullptr;

static CmdHandler LocateCommand(const char* helpText) {
    HMODULE exe = GetModuleHandleW(nullptr);
    Section rdata{}, data{}, text{};
    if (!FindSection(exe, ".rdata", rdata) || !FindSection(exe, ".data", data) || !FindSection(exe, ".text", text)) {
        Log("No se encontraron las secciones del ejecutable.");
        return nullptr;
    }
    size_t len = strlen(helpText) + 1;  // con el \0 final
    std::vector<uint8_t*> strings;
    for (size_t i = 1; i + len <= rdata.size; ++i) {
        if (rdata.start[i - 1] == 0 && memcmp(rdata.start + i, helpText, len) == 0) strings.push_back(rdata.start + i);
    }
    if (strings.empty()) { Log("Texto '%s' no encontrado.", helpText); return nullptr; }
    for (uint8_t* s : strings) {
        uint64_t want = reinterpret_cast<uint64_t>(s);
        for (size_t off = 0; off + 16 <= data.size; off += 8) {
            if (*reinterpret_cast<uint64_t*>(data.start + off) != want) continue;
            uint64_t fn = *reinterpret_cast<uint64_t*>(data.start + off + 8);
            auto p = reinterpret_cast<uint8_t*>(fn);
            if (p >= text.start && p < text.start + text.size) {
                Log("Comando '%s' en +0x%llX (tabla +0x%llX).", helpText,
                    (unsigned long long)(p - reinterpret_cast<uint8_t*>(exe)),
                    (unsigned long long)(data.start + off - reinterpret_cast<uint8_t*>(exe)));
                return reinterpret_cast<CmdHandler>(p);
            }
        }
    }
    Log("La tabla de comandos no tiene el diseño esperado para '%s'. Puente desactivado.", helpText);
    return nullptr;
}

// ------------------------------------------------------------------ ejecución en el hilo de la ventana
struct Job { std::wstring name; std::string script; bool fromFile = true; };
static std::mutex g_jobsMutex;
static std::deque<Job> g_jobs;
static HWND g_hwnd = nullptr;
static WNDPROC g_origProc = nullptr;
static const UINT WM_VOTE_RUN = WM_APP + 0x5A1;
static volatile LONG g_busy = 0;

static void WriteResult(const std::wstring& name, const std::string& body) {
    std::wstring tmp = g_outbox + L"\\" + name + L".tmp";
    std::wstring dst = g_outbox + L"\\" + name + L".result";
    FILE* f = nullptr;
    if (_wfopen_s(&f, tmp.c_str(), L"wb") == 0 && f) {
        fwrite(body.data(), 1, body.size(), f);
        fclose(f);
        MoveFileExW(tmp.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING);
    }
}

// Llamada protegida, sin objetos C++ en el marco (requisito de __try).
static int GuardedCall(CmdResult* result, CmdArgs* args) {
    __try {
        g_effect(result, args);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return (int)GetExceptionCode();
    }
    return 0;
}

static int CallEffect(const std::string& script, bool& ok, std::string& message) {
    CmdArg arg{};
    MsvcString& s = arg.str;
    std::string copy = script;  // vive durante toda la llamada
    s.size = copy.size();
    if (copy.size() < 16) { memcpy(s.buf, copy.c_str(), copy.size() + 1); s.cap = 15; }
    else { s.ptr = copy.data(); s.cap = copy.size(); }
    CmdArgs args{};
    args.items = &arg;
    args.count = 1;
    static CmdResult result;  // estática: el juego puede dejar cadenas dentro; se reutiliza
    memset(&result, 0, sizeof result);
    int exc = GuardedCall(&result, &args);
    if (exc) return exc;
    ok = result.raw[0] != 0;
    // Mensaje: objeto cadena en +8 con su std::string de MSVC en +0x18 del resultado.
    auto msg = reinterpret_cast<MsvcString*>(result.raw + 0x18);
    if (msg->size > 0 && msg->size < 4096) {
        const char* p = msg->cap > 15 ? msg->ptr : msg->buf;
        if (p && !IsBadReadPtr(p, msg->size)) message.assign(p, msg->size);
    }
    return 0;
}

static void RunPendingJobs() {
    for (;;) {
        Job job;
        {
            std::lock_guard<std::mutex> lock(g_jobsMutex);
            if (g_jobs.empty()) break;
            job = std::move(g_jobs.front());
            g_jobs.pop_front();
        }
        bool ok = false; std::string message;
        int exc = CallEffect(job.script, ok, message);
        char head[128];
        if (exc) snprintf(head, sizeof head, "ok=0\nexception=0x%08X\n", (unsigned)exc);
        else snprintf(head, sizeof head, "ok=%d\n", ok ? 1 : 0);
        std::string body = head;
        if (!message.empty()) body += "message=" + message + "\n";
        if (job.fromFile) WriteResult(job.name, body);
        Log("Orden %s -> %s%s", Narrow(job.name).c_str(), exc ? "EXCEPCIÓN" : (ok ? "ok" : "rechazada"),
            message.empty() ? "" : (" (" + message + ")").c_str());
    }
    InterlockedExchange(&g_busy, 0);
}

// The game's window library (SDL) minimizes the game when a full-screen window loses the keyboard, and it has to
// lose it so that the player can type in the adviser window. SDL reads this setting from the environment each
// time, so it is changed only while the adviser window is taking the keyboard: Alt+Tab keeps working as always.
static const char* kMinimizeHint = "SDL_VIDEO_MINIMIZE_ON_FOCUS_LOSS";
static volatile LONG g_keepShown = 0;
static char g_oldHint[32]; static bool g_hadHint = false;

void KeepGameShown() {
    if (InterlockedExchange(&g_keepShown, 1)) return;
    DWORD n = GetEnvironmentVariableA(kMinimizeHint, g_oldHint, sizeof g_oldHint);
    g_hadHint = n > 0 && n < sizeof g_oldHint;
    SetEnvironmentVariableA(kMinimizeHint, "0");
}
static void GameIsBack() {
    if (InterlockedExchange(&g_keepShown, 0)) SetEnvironmentVariableA(kMinimizeHint, g_hadHint ? g_oldHint : nullptr);
}

static LRESULT CALLBACK HookProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_VOTE_RUN) { RunPendingJobs(); return 0; }
    WNDPROC orig = g_origProc;
    if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK || msg == WM_LBUTTONUP) {
        RECT c; GetClientRect(h, &c);
        int x = (short)LOWORD(l), y = (short)HIWORD(l);
        if (msg == WM_LBUTTONUP) Click_Up(x, y, c.right, c.bottom, GetTickCount64());
        else { Click_Down(x, y, c.right, c.bottom, Ui_Visible(), Ui_HiddenAt(), GetTickCount64()); Ui_KeepOpen(); }
    }
    LRESULT r = orig ? CallWindowProcW(orig, h, msg, w, l) : DefWindowProcW(h, msg, w, l);
    if (msg == WM_SETFOCUS) GameIsBack();
    return r;
}

static BOOL CALLBACK FindGameWindow(HWND h, LPARAM out) {
    DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId() || !IsWindowVisible(h) || GetWindow(h, GW_OWNER)) return TRUE;
    RECT r; GetWindowRect(h, &r);
    if (r.right - r.left < 400 || r.bottom - r.top < 300) return TRUE;
    *reinterpret_cast<HWND*>(out) = h;
    return FALSE;
}

// ------------------------------------------------------------------ API para el cerebro
// Pulsa con el ratón el botón "Enviar" de la ventana de chat sin mover el cursor del jugador.
// La ventana del chat (974x700) aparece centrada; "Enviar" es la primera opción y su centro queda a
// (+256, +84) del centro de la zona de juego, multiplicado por la escala de interfaz (gui_scale).
double GuiScale() {
    std::string s = ReadFileUtf8(g_userDir + L"\\settings.txt");
    size_t p = s.find("gui_scale=");
    double v = p == std::string::npos ? 1.0 : atof(s.c_str() + p + 10);
    return v > 0.3 && v < 4 ? v : 1.0;
}

void ClickSendButton() {
    if (!g_hwnd) return;
    RECT rc; GetClientRect(g_hwnd, &rc);
    double sc = GuiScale();
    int dx = atoi(IniGet(L"ui", L"send_offset_x", "256").c_str());
    int dy = atoi(IniGet(L"ui", L"send_offset_y", "84").c_str());
    int x = (rc.right - rc.left) / 2 + (int)(dx * sc);
    int y = (rc.bottom - rc.top) / 2 + (int)(dy * sc);
    POINT cur; GetCursorPos(&cur); ScreenToClient(g_hwnd, &cur);
    Log("Enter: clic en Enviar (%d,%d), ventana %ldx%ld, escala %.2f.", x, y, rc.right, rc.bottom, sc);
    PostMessageW(g_hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(x, y));
    Sleep(40);
    PostMessageW(g_hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
    Sleep(40);
    PostMessageW(g_hwnd, WM_LBUTTONUP, 0, MAKELPARAM(x, y));
    Sleep(40);
    PostMessageW(g_hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(cur.x, cur.y));
}

void ClickGuiPoint(int dx, int dy) {
    if (!g_hwnd) return;
    RECT rc; GetClientRect(g_hwnd, &rc);
    double sc = GuiScale();
    int x = (rc.right - rc.left) / 2 + (int)(dx * sc);
    int y = (rc.bottom - rc.top) / 2 + (int)(dy * sc);
    POINT cur; GetCursorPos(&cur); ScreenToClient(g_hwnd, &cur);
    PostMessageW(g_hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(x, y));
    Sleep(30);
    PostMessageW(g_hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
    Sleep(30);
    PostMessageW(g_hwnd, WM_LBUTTONUP, 0, MAKELPARAM(x, y));
    Sleep(30);
    PostMessageW(g_hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(cur.x, cur.y));
}

void PostBackspaces(int n) {
    if (!g_hwnd) return;
    UINT scan = MapVirtualKeyW(VK_BACK, MAPVK_VK_TO_VSC);
    LPARAM down = 1 | ((LPARAM)scan << 16);
    LPARAM up = down | (1LL << 30) | (1LL << 31);
    for (int i = 0; i < n && i < 700; ++i) {
        PostMessageW(g_hwnd, WM_KEYDOWN, VK_BACK, down);
        PostMessageW(g_hwnd, WM_KEYUP, VK_BACK, up);
        if (i % 20 == 19) Sleep(5);
    }
}

void PostGameKey(UINT vk, UINT scan) {
    if (!g_hwnd) return;
    LPARAM down = 1 | ((LPARAM)scan << 16);
    LPARAM up = down | (1LL << 30) | (1LL << 31);
    PostMessageW(g_hwnd, WM_KEYDOWN, vk, down);
    PostMessageW(g_hwnd, WM_KEYUP, vk, up);
}

HWND GameWindow() { return g_hwnd; }

bool BridgeReady() { return g_effect && g_hwnd && IsWindow(g_hwnd); }

bool RunEffect(const std::string& script, const char* tag) {
    if (!g_effect) { Log("RunEffect(%s) sin puente.", tag); return false; }
    // hidden_effect: no description of the effect is built or shown anywhere.
    std::string s = "hidden_effect = { " + script + " }";
    for (char& c : s) if (c == '\r' || c == '\n' || c == '\t') c = ' ';
    {
        std::lock_guard<std::mutex> lock(g_jobsMutex);
        g_jobs.push_back({ Widen(tag), s, false });
    }
    // Si la ventana aún no está enlazada, el bucle principal lo lanzará al enlazarla.
    if (g_hwnd && InterlockedExchange(&g_busy, 1) == 0) PostMessageW(g_hwnd, WM_VOTE_RUN, 0, 0);
    return true;
}

// ------------------------------------------------------------------ lector de game.log
// El juego vacía game.log al iniciar y luego solo añade. Se lee desde la última posición; si el
// archivo encoge, se empieza de nuevo.
static std::wstring g_gameLog;
static long long g_logPos = -1;
static std::string g_partial;

static void PollGameLog() {
    HANDLE h = CreateFileW(g_gameLog.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER size{}; GetFileSizeEx(h, &size);
    if (g_logPos < 0) g_logPos = size.QuadPart;           // al arrancar: solo lo nuevo
    if (size.QuadPart < g_logPos) { g_logPos = 0; g_partial.clear(); }
    if (size.QuadPart > g_logPos) {
        LARGE_INTEGER pos; pos.QuadPart = g_logPos;
        SetFilePointerEx(h, pos, nullptr, FILE_BEGIN);
        long long want = std::min<long long>(size.QuadPart - g_logPos, 1 << 20);
        std::string buf((size_t)want, '\0'); DWORD got = 0;
        if (ReadFile(h, buf.data(), (DWORD)want, &got, nullptr) && got > 0) {
            g_logPos += got;
            g_partial.append(buf.data(), got);
            size_t start = 0, nl;
            while ((nl = g_partial.find('\n', start)) != std::string::npos) {
                std::string line = g_partial.substr(start, nl - start);
                start = nl + 1;
                size_t v = line.find("VOTE;");
                if (v == std::string::npos) continue;
                line = line.substr(v);
                while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
                Brain_OnLogLine(line);
            }
            g_partial.erase(0, start);
            if (g_partial.size() > 65536) g_partial.clear();
        }
    }
    CloseHandle(h);
}

static DWORD WINAPI BridgeThread(LPVOID) {
    g_effect = LocateCommand("execute effect");
    g_gameLog = g_userDir + L"\\logs\\game.log";
    Brain_Start();
    if (!g_effect) {
        WriteResult(L"_status", "bridge=" VOTE_BRIDGE_VERSION "\nready=0\nreason=layout\n");
        return 0;
    }
    // La primera ventana del juego puede ser la de carga, que se cierra después: si la ventana
    // enganchada desaparece, se busca la siguiente. El puente solo trabaja con una ventana enganchada.
    DWORD lastInbox = 0;
    for (;;) {
        Sleep(100);
        PollGameLog();
        if (Click_Lost(GetTickCount64())) Brain_OnLogLine("VOTE;open_lost");
        if (!g_hwnd || !IsWindow(g_hwnd)) {
            if (g_hwnd) Log("La ventana enganchada se cerró; buscando la ventana del juego.");
            g_hwnd = nullptr; g_origProc = nullptr; InterlockedExchange(&g_busy, 0);
            WriteResult(L"_status", "bridge=" VOTE_BRIDGE_VERSION "\nready=0\nreason=window\n");
            HWND found = nullptr;
            EnumWindows(FindGameWindow, reinterpret_cast<LPARAM>(&found));
            if (!found) continue;
            // El procedimiento original se guarda ANTES de sustituirlo: el primer mensaje puede llegar
            // al gancho en cuanto SetWindowLongPtrW vuelve.
            g_origProc = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(found, GWLP_WNDPROC));
            if (!g_origProc || !SetWindowLongPtrW(found, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(HookProc))) {
                Log("No se pudo enlazar la ventana (error %lu).", GetLastError()); Sleep(2000); continue;
            }
            g_hwnd = found;
            wchar_t title[128] = L""; GetWindowTextW(found, title, 128);
            Log("Ventana enlazada: '%s'.", Narrow(title).c_str());
            WriteResult(L"_status", "bridge=" VOTE_BRIDGE_VERSION "\nready=1\n");
            Log("Puente listo.");
            { std::lock_guard<std::mutex> lock(g_jobsMutex); if (!g_jobs.empty()) { InterlockedExchange(&g_busy, 1); PostMessageW(g_hwnd, WM_VOTE_RUN, 0, 0); } }
            continue;
        }
        if (g_busy) continue;
        if (GetTickCount() - lastInbox < 250) continue;
        lastInbox = GetTickCount();
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((g_inbox + L"\\*.txt").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        std::vector<std::wstring> names;
        do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) names.push_back(fd.cFileName); } while (FindNextFileW(h, &fd));
        FindClose(h);
        if (names.empty()) continue;
        std::sort(names.begin(), names.end());
        size_t queued = 0;
        for (auto& n : names) {
            std::wstring full = g_inbox + L"\\" + n;
            std::string script = ReadFileUtf8(full);
            if (!DeleteFileW(full.c_str())) continue;  // aún se está escribiendo: siguiente vuelta
            std::wstring stem = n.substr(0, n.size() - 4);
            if (script.empty() || script.size() > 60000) { WriteResult(stem, "ok=0\nmessage=vacío o demasiado largo\n"); continue; }
            for (char& c : script) if (c == '\r' || c == '\n' || c == '\t') c = ' ';
            std::lock_guard<std::mutex> lock(g_jobsMutex);
            g_jobs.push_back({ stem, script, true });
            ++queued;
        }
        if (queued) {
            InterlockedExchange(&g_busy, 1);
            PostMessageW(g_hwnd, WM_VOTE_RUN, 0, 0);
        }
    }
    return 0;
}

// ------------------------------------------------------------------ start
// The DLL is loaded before the game has built its own objects, and each new thread runs, as it is born, code of
// the game that needs them (its memory manager). A thread created here would crash the game whenever it won that
// race. So ours is created when the game opens its first window, from the game's main thread; a timer of that
// same thread does it if no window gives the signal.
static HHOOK g_startHook = nullptr;
static UINT_PTR g_startTimer = 0;
static volatile LONG g_started = 0;

static void StartBridge() {
    if (InterlockedExchange(&g_started, 1)) return;
    if (g_startHook) UnhookWindowsHookEx(g_startHook);
    if (g_startTimer) KillTimer(nullptr, g_startTimer);
    HANDLE t = CreateThread(nullptr, 0, BridgeThread, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
}

static LRESULT CALLBACK StartHook(int code, WPARAM w, LPARAM l) {
    LRESULT r = CallNextHookEx(nullptr, code, w, l);
    if (code == HCBT_CREATEWND && !g_started) {
        // Only the game's own windows: other DLLs may open theirs before the game is ready.
        auto c = reinterpret_cast<CBT_CREATEWNDW*>(l);
        if (c && c->lpcs && c->lpcs->hInstance == GetModuleHandleW(nullptr)) StartBridge();
    }
    return r;
}
static void CALLBACK StartTimer(HWND, UINT, UINT_PTR, DWORD) { StartBridge(); }

BOOL APIENTRY DllMain(HMODULE mod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(mod);
        if (HostIsStellaris()) {
            bool ok = false;
            try {
                ok = InitPaths();
                if (ok) {
                    Log("Voice of the Empire bridge %s cargado en stellaris.exe (pid %lu).", VOTE_BRIDGE_VERSION, GetCurrentProcessId());
                    GuiPatch_Run();   // now: the game reads its interface soon after
                }
            } catch (...) {}
            if (ok) {
                g_startHook = SetWindowsHookExW(WH_CBT, StartHook, nullptr, GetCurrentThreadId());
                g_startTimer = SetTimer(nullptr, 0, 3000, StartTimer);
            }
        }
    }
    return TRUE;
}
