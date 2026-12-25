// vote_overlay.exe: the adviser window of Voice of the Empire.
//
// version.dll (inside the game) starts this program when the game starts and talks to it through a
// named pipe. It is a separate process on purpose: moving the keyboard between the game and a
// window of another program is an ordinary task switch, which the game handles well (a window
// inside the game's own process left the game ignoring clicks afterwards).
//
// The window has no frame and shows HTML (folder vote_ui next to this file) in WebView2, the Edge
// engine that comes with Windows. This program only carries messages:
//   pipe -> page : one JSON object per line, passed to the page as it is;
//   page -> pipe : one text line per message (tab separated, see app.js).
// A few page messages are handled here: drag (move the window), hide, ready.
//
// Usage: vote_overlay.exe <pipe name> <game window handle> <user data folder>
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <shellapi.h>
#include <shlobj.h>
#include <wrl.h>
#include <string>
#include <thread>
#include <mutex>
#include <deque>
#include <cstdio>
#include <cstdarg>
#include <objidl.h>
#include <gdiplus.h>
#include "third_party/webview2/WebView2.h"
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "third_party/webview2/WebView2LoaderStatic.lib")

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

static HWND g_wnd = nullptr, g_game = nullptr;
static HANDLE g_pipe = INVALID_HANDLE_VALUE, g_up = INVALID_HANDLE_VALUE;   // DLL -> us, us -> DLL
static std::mutex g_writeMx, g_inMx;
static std::deque<std::wstring> g_in;          // JSON from the DLL waiting for the page
static ComPtr<ICoreWebView2Controller> g_ctl;
static ComPtr<ICoreWebView2> g_web;
static bool g_pageReady = false, g_shown = false;
static ULONGLONG g_shownAt = 0;
static const int kNoWebView = 11;              // exit code the DLL knows
static std::wstring g_dataDir, g_uiDir;
enum : UINT { UM_PIPE = WM_APP + 1, UM_PIPE_CLOSED, UM_SHOT };
enum : UINT_PTR { T_GAME = 1, T_FOCUS, T_PHOTO, T_KEY };

static std::string Utf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0'); WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
static std::wstring Wide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0'); MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

static void Trace(const char* fmt, ...) {
    char msg[512]; va_list a; va_start(a, fmt); vsnprintf(msg, sizeof msg, fmt, a); va_end(a);
    std::wstring f = g_dataDir + L"\\..\\overlay.log";
    FILE* fp = _wfopen(f.c_str(), L"a");
    if (fp) { SYSTEMTIME t; GetLocalTime(&t); fprintf(fp, "[%02d:%02d:%02d.%03d] %s\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, msg); fclose(fp); }
}

static void ToDll(const std::wstring& line) {
    std::lock_guard<std::mutex> l(g_writeMx);
    if (g_up == INVALID_HANDLE_VALUE) return;
    std::string s = Utf8(line) + "\n";
    DWORD w = 0; WriteFile(g_up, s.data(), (DWORD)s.size(), &w, nullptr);
}

// ------------------------------------------------------------------ placement
// Centred on the game, 1040 x 680 "CSS pixels" scaled to the monitor, never larger than the game.
static void PlaceOverGame() {
    RECT gr{};
    if (!g_game || !IsWindow(g_game) || !GetWindowRect(g_game, &gr)) {
        HMONITOR m = MonitorFromWindow(g_wnd, MONITOR_DEFAULTTOPRIMARY); MONITORINFO mi{ sizeof mi }; GetMonitorInfoW(m, &mi); gr = mi.rcWork;
    }
    UINT dpi = GetDpiForWindow(g_wnd); if (!dpi) dpi = 96;
    double s = dpi / 96.0;
    int gw = gr.right - gr.left, gh = gr.bottom - gr.top;
    int w = std::min((int)(1040 * s), gw - 40), h = std::min((int)(680 * s), gh - 40);
    SetWindowPos(g_wnd, HWND_TOPMOST, gr.left + (gw - w) / 2, gr.top + (gh - h) / 2, w, h, SWP_NOACTIVATE);
}

static void Show() {
    PlaceOverGame();
#ifdef VOTE_TEST_NOFOCUS
    ShowWindow(g_wnd, SW_SHOWNA);
#else
    ShowWindow(g_wnd, SW_SHOW);
    SetForegroundWindow(g_wnd);
#endif
    if (g_ctl) { g_ctl->put_IsVisible(TRUE); g_ctl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC); }
    if (!g_shown) { g_shownAt = GetTickCount64(); SetTimer(g_wnd, T_KEY, 40, nullptr); }
    g_shown = true;
    ToDll(L"shown");   // always: the DLL waits for this answer
}

static void Hide(bool giveBackToGame) {
    if (!g_shown) return;
    g_shown = false; KillTimer(g_wnd, T_KEY);
    ShowWindow(g_wnd, SW_HIDE);
    if (giveBackToGame && g_game && IsWindow(g_game)) SetForegroundWindow(g_game);
    ToDll(giveBackToGame ? L"hidden\tx" : L"hidden");   // x: closed from the window itself, not by a click on the game
}

// ------------------------------------------------------------------ picture of the game screen
// Taken when the player presses "My screen" (or sends a message, if the settings say that the adviser always
// sees the screen), and only of the game's window: it is kept in
// screen.jpg until the message is sent (the DLL reads it and deletes it) or the player removes it.
static std::wstring ShotPath() { return g_dataDir.substr(0, g_dataDir.find_last_of(L'\\')) + L"\\screen.jpg"; }

// Is there something in the picture? A game that does not let itself be drawn comes out plain black.
static bool HasPicture(HDC dc, int w, int h) {
    COLORREF first = GetPixel(dc, w / 2, h / 2); int other = 0;
    for (int y = 0; y < 24; ++y) for (int x = 0; x < 24; ++x) {
        COLORREF c = GetPixel(dc, (x * 2 + 1) * w / 48, (y * 2 + 1) * h / 48);
        if (c != first && (GetRValue(c) > 12 || GetGValue(c) > 12 || GetBValue(c) > 12)) ++other;
    }
    return other > 5;
}

static bool SaveJpeg(Gdiplus::Bitmap& b, IStream* st, ULONG quality) {
    static const CLSID jpeg = { 0x557cf401, 0x1a04, 0x11d3, { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
    Gdiplus::EncoderParameters ep; ep.Count = 1;
    ep.Parameter[0].Guid = Gdiplus::EncoderQuality; ep.Parameter[0].Type = Gdiplus::EncoderParameterValueTypeLong;
    ep.Parameter[0].NumberOfValues = 1; ep.Parameter[0].Value = &quality;
    return b.Save(st, &jpeg, &ep) == Gdiplus::Ok;
}

static std::string Bytes(IStream* st) {
    STATSTG s{}; st->Stat(&s, STATFLAG_NONAME);
    std::string o((size_t)s.cbSize.QuadPart, '\0'); LARGE_INTEGER z{}; st->Seek(z, STREAM_SEEK_SET, nullptr);
    ULONG n = 0; st->Read(o.data(), (ULONG)o.size(), &n); o.resize(n); return o;
}

// The picture, its longest side at most `side` pixels, as JPEG.
static std::string Shrunk(Gdiplus::Bitmap& src, int side, ULONG quality) {
    int w = (int)src.GetWidth(), h = (int)src.GetHeight();
    double k = std::min(1.0, (double)side / std::max(w, h));
    int nw = std::max(1, (int)(w * k)), nh = std::max(1, (int)(h * k));
    Gdiplus::Bitmap fit(nw, nh, PixelFormat24bppRGB);
    { Gdiplus::Graphics g(&fit); g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic); g.DrawImage(&src, 0, 0, nw, nh); }
    ComPtr<IStream> st;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &st)) || !SaveJpeg(fit, st.Get(), quality)) return {};
    return Bytes(st.Get());
}

static std::wstring Base64(const std::string& in) {
    static const wchar_t* t = L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::wstring o;
    for (size_t i = 0; i < in.size(); i += 3) {
        unsigned v = (unsigned char)in[i] << 16 | (i + 1 < in.size() ? (unsigned char)in[i + 1] << 8 : 0) | (i + 2 < in.size() ? (unsigned char)in[i + 2] : 0);
        o += t[v >> 18]; o += t[v >> 12 & 63]; o += i + 1 < in.size() ? t[v >> 6 & 63] : L'='; o += i + 2 < in.size() ? t[v & 63] : L'=';
    }
    return o;
}

// On the window's thread. Answers the page with {"t":"shot"} and a small copy to show, or none.
static void TakeShot() {
    std::string big, thumb; const char* how = "no";
    RECT r{};
    if (g_game && IsWindow(g_game) && GetClientRect(g_game, &r) && r.right > 100 && r.bottom > 100) {
        int w = r.right, h = r.bottom;
        HDC scr = GetDC(nullptr), dc = CreateCompatibleDC(scr);
        HBITMAP bmp = CreateCompatibleBitmap(scr, w, h); HGDIOBJ old = SelectObject(dc, bmp);
        // The game's own picture, without the windows on top of it...
        bool ok = PrintWindow(g_game, dc, PW_CLIENTONLY | 2 /* PW_RENDERFULLCONTENT */) && HasPicture(dc, w, h);
        if (ok) how = "ventana";
        else {   // ...or, if it cannot be had, what the monitor shows there, leaving this window out.
            DWORD before = 0; GetWindowDisplayAffinity(g_wnd, &before);
            BOOL out = SetWindowDisplayAffinity(g_wnd, 0x11 /* WDA_EXCLUDEFROMCAPTURE */);
            if (!out) ShowWindow(g_wnd, SW_HIDE);
            Sleep(120);
            POINT p{ 0, 0 }; ClientToScreen(g_game, &p);
            ok = BitBlt(dc, 0, 0, w, h, scr, p.x, p.y, SRCCOPY) && HasPicture(dc, w, h);
            if (out) SetWindowDisplayAffinity(g_wnd, before);
            else { ShowWindow(g_wnd, SW_SHOW); SetForegroundWindow(g_wnd); }
            if (ok) how = "monitor";
        }
        SelectObject(dc, old);
        if (ok) {
            Gdiplus::Bitmap src(bmp, nullptr);
            big = Shrunk(src, 1568, 82); thumb = Shrunk(src, 320, 75);
        }
        DeleteObject(bmp); DeleteDC(dc); ReleaseDC(nullptr, scr);
    }
    bool saved = false;
    if (!big.empty()) { FILE* f = nullptr; if (_wfopen_s(&f, ShotPath().c_str(), L"wb") == 0 && f) { saved = fwrite(big.data(), 1, big.size(), f) == big.size(); fclose(f); } }
    Trace("Captura del juego: %s (%ld x %ld, %zu bytes)", saved ? how : "no", r.right, r.bottom, big.size());
    std::wstring j = saved ? L"{\"t\":\"shot\",\"img\":\"data:image/jpeg;base64," + Base64(thumb) + L"\"}" : L"{\"t\":\"shot\",\"img\":\"\"}";
    if (g_web) g_web->PostWebMessageAsJson(j.c_str());
}

// ------------------------------------------------------------------ F12: a photo for the player
// While this window has the keyboard, Steam does not get its screenshot key, and its picture would show the game
// without this window anyway. So F12 saves here what is on the screen over the game, this window included, in
// Pictures\Voice of the Empire. It is for the player only: it is not sent anywhere.
static std::wstring PhotoDir() {
    std::wstring d; PWSTR p = nullptr;
#ifndef VOTE_TEST_DOCS
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &p)) && p) d = std::wstring(p) + L"\\Voice of the Empire";
#endif
    CoTaskMemFree(p);
    if (d.empty()) d = g_dataDir.substr(0, g_dataDir.find_last_of(L'\\')) + L"\\photos";
    CreateDirectoryW(d.c_str(), nullptr);
    return d;
}

static void ToPage(const std::wstring& json) { if (g_web) g_web->PostWebMessageAsJson(json.c_str()); }

// The page first puts away its last notice, so that it does not come out in the photo.
// The key may come by several ways (Steam and other overlays keep it for themselves in some of them): one press, one photo.
static void AskPhoto(const char* from) {
    static ULONGLONG last = 0; ULONGLONG now = GetTickCount64();
    if (last && now - last < 500) return;
    last = now; Trace("Foto pedida (%s).", from);
    ToPage(L"{\"t\":\"photo\",\"s\":\"start\"}"); SetTimer(g_wnd, T_PHOTO, 90, nullptr);
}

static void TakePhoto() {
    static const CLSID png = { 0x557cf406, 0x1a04, 0x11d3, { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
    bool saved = false; const char* how = "monitor"; int w = 0, h = 0;
    RECT r{}, me{}; POINT p{ 0, 0 };
    if (g_game && IsWindow(g_game) && GetClientRect(g_game, &r) && ClientToScreen(g_game, &p) && r.right > 100 && r.bottom > 100) {
        w = r.right; h = r.bottom; GetWindowRect(g_wnd, &me); OffsetRect(&me, -p.x, -p.y);
        HDC scr = GetDC(nullptr), dc = CreateCompatibleDC(scr);
        HBITMAP bmp = CreateCompatibleBitmap(scr, w, h); HGDIOBJ old = SelectObject(dc, bmp);
        bool ok = BitBlt(dc, 0, 0, w, h, scr, p.x, p.y, SRCCOPY) != 0;
        int lit = 0;   // is the game there, around this window? Otherwise both are asked for their own picture
        for (int y = 0; ok && y < 24; ++y) for (int x = 0; x < 24; ++x) {
            POINT q{ (x * 2 + 1) * w / 48, (y * 2 + 1) * h / 48 };
            if (PtInRect(&me, q)) continue;
            COLORREF c = GetPixel(dc, q.x, q.y); if (GetRValue(c) > 12 || GetGValue(c) > 12 || GetBValue(c) > 12) ++lit;
        }
        if (lit <= 5) {
            how = "ventanas";
            ok = PrintWindow(g_game, dc, PW_CLIENTONLY | 2 /* PW_RENDERFULLCONTENT */) != 0;
            int mw = me.right - me.left, mh = me.bottom - me.top;
            HDC dc2 = CreateCompatibleDC(scr); HBITMAP bmp2 = CreateCompatibleBitmap(scr, mw, mh); HGDIOBJ old2 = SelectObject(dc2, bmp2);
            if (ok && g_shown && PrintWindow(g_wnd, dc2, 2)) BitBlt(dc, me.left, me.top, mw, mh, dc2, 0, 0, SRCCOPY);
            SelectObject(dc2, old2); DeleteObject(bmp2); DeleteDC(dc2);
        }
        SelectObject(dc, old);
        if (ok) {
            SYSTEMTIME t; GetLocalTime(&t); wchar_t name[80];
            swprintf_s(name, L"%04d-%02d-%02d %02d.%02d.%02d.%03d.png", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
            Gdiplus::Bitmap src(bmp, nullptr);
            saved = src.Save((PhotoDir() + L"\\" + name).c_str(), &png) == Gdiplus::Ok;
        }
        DeleteObject(bmp); DeleteDC(dc); ReleaseDC(nullptr, scr);
    }
    Trace("Foto con F12: %s (%d x %d)", saved ? how : "no", w, h);
    ToPage(saved ? L"{\"t\":\"photo\",\"s\":\"ok\"}" : L"{\"t\":\"photo\",\"s\":\"no\"}");
}

// ------------------------------------------------------------------ messages from the DLL
static void Deliver() {
    if (!g_web || !g_pageReady) return;
    std::deque<std::wstring> q;
    { std::lock_guard<std::mutex> l(g_inMx); q.swap(g_in); }
    for (auto& j : q) {
        // Window commands are handled here; everything goes to the page as well.
        if (j.find(L"\"t\":\"show\"") != std::wstring::npos) Show();
        else if (j.find(L"\"t\":\"hide\"") != std::wstring::npos) Hide(false);
        g_web->PostWebMessageAsJson(j.c_str());
    }
}

static void PipeReader() {
    std::string buf; char tmp[8192]; DWORD n = 0;
    while (ReadFile(g_pipe, tmp, sizeof tmp, &n, nullptr) && n) {
        buf.append(tmp, n);
        size_t p;
        while ((p = buf.find('\n')) != std::string::npos) {
            std::string line = buf.substr(0, p); buf.erase(0, p + 1);
            if (line.empty()) continue;
            { std::lock_guard<std::mutex> l(g_inMx); g_in.push_back(Wide(line)); }
            PostMessageW(g_wnd, UM_PIPE, 0, 0);
        }
    }
    PostMessageW(g_wnd, UM_PIPE_CLOSED, 0, 0);
}

// ------------------------------------------------------------------ WebView2
static void StartWebView() {
    CreateCoreWebView2EnvironmentWithOptions(nullptr, g_dataDir.c_str(), nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>([](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
            Trace("Entorno WebView2: 0x%08lx", (unsigned long)hr);
            if (FAILED(hr) || !env) {
                MessageBoxW(nullptr, L"Voice of the Empire needs Microsoft Edge WebView2 Runtime.\nhttps://go.microsoft.com/fwlink/p/?LinkId=2124703",
                            L"Voice of the Empire", MB_ICONWARNING);
                PostQuitMessage(kNoWebView); return S_OK;
            }
            env->CreateCoreWebView2Controller(g_wnd, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                [](HRESULT hr2, ICoreWebView2Controller* ctl) -> HRESULT {
                    Trace("Controlador WebView2: 0x%08lx", (unsigned long)hr2);
                    if (FAILED(hr2) || !ctl) { PostQuitMessage(1); return S_OK; }
                    g_ctl = ctl; g_ctl->get_CoreWebView2(&g_web);
                    ComPtr<ICoreWebView2Controller2> c2;
                    if (SUCCEEDED(g_ctl.As(&c2))) { COREWEBVIEW2_COLOR bg{ 255, 6, 16, 22 }; c2->put_DefaultBackgroundColor(bg); }
                    ComPtr<ICoreWebView2Settings> st; g_web->get_Settings(&st);
                    st->put_AreDefaultContextMenusEnabled(FALSE);
                    st->put_IsZoomControlEnabled(FALSE);
                    st->put_IsStatusBarEnabled(FALSE);
#ifndef VOTE_DEVTOOLS
                    st->put_AreDevToolsEnabled(FALSE);
#endif
                    ComPtr<ICoreWebView2_3> w3;
                    if (SUCCEEDED(g_web.As(&w3)))
                        w3->SetVirtualHostNameToFolderMapping(L"vote.ui", g_uiDir.c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY_CORS);
                    // Links open in the user's browser, never inside the window.
                    g_web->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
                        [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* a) -> HRESULT {
                            LPWSTR uri = nullptr; a->get_Uri(&uri);
                            if (uri) { if (wcsncmp(uri, L"https://", 8) == 0) ShellExecuteW(nullptr, L"open", uri, nullptr, nullptr, SW_SHOWNORMAL); CoTaskMemFree(uri); }
                            a->put_Handled(TRUE); return S_OK;
                        }).Get(), nullptr);
                    g_web->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>(
                        [](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* a) -> HRESULT {
                            LPWSTR s = nullptr;
                            if (FAILED(a->TryGetWebMessageAsString(&s)) || !s) return S_OK;
                            std::wstring m = s; CoTaskMemFree(s);
                            if (m == L"drag") { ReleaseCapture(); SendMessageW(g_wnd, WM_NCLBUTTONDOWN, HTCAPTION, 0); return S_OK; }
                            if (m == L"hide") { Hide(true); return S_OK; }
                            if (m == L"shot") { PostMessageW(g_wnd, UM_SHOT, 0, 0); return S_OK; }
                            if (m == L"photo") { AskPhoto("boton"); return S_OK; }
                            if (m == L"photos") { ShellExecuteW(nullptr, L"open", PhotoDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL); return S_OK; }
                            if (m == L"noshot") { DeleteFileW(ShotPath().c_str()); return S_OK; }
                            if (m.compare(0, 4, L"log\t") == 0) Trace("Página: %ls", m.c_str() + 4);
                            if (m == L"ready") { g_pageReady = true; ToDll(L"ready"); Deliver(); return S_OK; }
                            ToDll(m);
                            return S_OK;
                        }).Get(), nullptr);
                    g_ctl->add_AcceleratorKeyPressed(Callback<ICoreWebView2AcceleratorKeyPressedEventHandler>(
                        [](ICoreWebView2Controller*, ICoreWebView2AcceleratorKeyPressedEventArgs* a) -> HRESULT {
                            UINT key = 0; COREWEBVIEW2_KEY_EVENT_KIND kind{}; COREWEBVIEW2_PHYSICAL_KEY_STATUS ks{};
                            a->get_VirtualKey(&key); a->get_KeyEventKind(&kind); a->get_PhysicalKeyStatus(&ks);
                            if (key != VK_F12) return S_OK;
                            a->put_Handled(TRUE);
                            if (kind == COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN && !ks.WasKeyDown) AskPhoto("tecla");
                            return S_OK;
                        }).Get(), nullptr);
                    g_web->add_NavigationCompleted(Callback<ICoreWebView2NavigationCompletedEventHandler>(
                        [](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* a) -> HRESULT {
                            BOOL ok = FALSE; a->get_IsSuccess(&ok); COREWEBVIEW2_WEB_ERROR_STATUS st{}; a->get_WebErrorStatus(&st);
                            Trace("Página cargada: %s (estado %d)", ok ? "sí" : "no", (int)st); return S_OK;
                        }).Get(), nullptr);
                    RECT r; GetClientRect(g_wnd, &r); g_ctl->put_Bounds(r);
                    Trace("Carpeta de la página: %ls", g_uiDir.c_str());
                    g_web->Navigate(L"https://vote.ui/index.html");
                    return S_OK;
                }).Get());
            return S_OK;
        }).Get());
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_SIZE: if (g_ctl) { RECT r; GetClientRect(h, &r); g_ctl->put_Bounds(r); } return 0;
    case WM_ACTIVATE:
        // A click on the game (or Alt+Tab) puts the window away; the adviser button brings it back.
        if (LOWORD(w) == WA_INACTIVE && g_shown) {
            HWND to = (HWND)l;
            DWORD pid = 0; if (to) GetWindowThreadProcessId(to, &pid);
            if (pid == GetCurrentProcessId()) return 0;
            // A second click just after the one that opened it is impatience: take the keyboard back once.
            if (g_shownAt && GetTickCount64() - g_shownAt < 500) { g_shownAt = 0; SetTimer(h, T_FOCUS, 120, nullptr); }
            else Hide(false);
        }
        return 0;
    case WM_KEYDOWN: if (w == VK_F12 && !(l & (1 << 30))) AskPhoto("ventana"); return 0;   // the page usually has the keyboard
    case WM_TIMER:
        if (w == T_KEY) {   // is F12 down? Asked only while this window is open and in front
            static bool was = false; bool down = g_shown && GetForegroundWindow() == h && (GetAsyncKeyState(VK_F12) & 0x8000);
            if (down && !was) AskPhoto("teclado");
            was = down; return 0;
        }
        if (w == T_PHOTO) { KillTimer(h, T_PHOTO); TakePhoto(); return 0; }
        if (w == T_FOCUS) {
            KillTimer(h, T_FOCUS);
            if (!g_shown || GetForegroundWindow() == h) return 0;
            SetForegroundWindow(h);
            if (GetForegroundWindow() != h) Hide(false);
            else if (g_ctl) g_ctl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
            return 0;
        }
        if (!g_game || !IsWindow(g_game)) PostQuitMessage(0);   // the game has closed
        else if (g_shown && IsIconic(g_game)) Hide(false);
        return 0;
    case UM_PIPE: Deliver(); return 0;
    case UM_SHOT: TakeShot(); return 0;
    case UM_PIPE_CLOSED: PostQuitMessage(0); return 0;
    case WM_CLOSE: Hide(true); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int) {
    int argc = 0; LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc < 4) return 2;
    std::wstring pipeName = argv[1];
    g_game = (HWND)(INT_PTR)_wcstoi64(argv[2], nullptr, 10);
    g_dataDir = std::wstring(argv[3]) + L"\\webview";
    wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring dir = exe; dir = dir.substr(0, dir.find_last_of(L"\\/"));
    g_uiDir = dir + L"\\vote_ui";
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ULONG_PTR gdip = 0; Gdiplus::GdiplusStartupInput gsi; Gdiplus::GdiplusStartup(&gdip, &gsi, nullptr);
    DeleteFileW(ShotPath().c_str());   // nothing is left over from another session

    // Two one-way pipes: a blocking read and a write on the same pipe wait for each other.
    std::wstring down = pipeName + L"_down", up = pipeName + L"_up";
    for (int i = 0; i < 50 && g_pipe == INVALID_HANDLE_VALUE; ++i) {
        g_pipe = CreateFileW(down.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (g_pipe == INVALID_HANDLE_VALUE) WaitNamedPipeW(down.c_str(), 200);
    }
    for (int i = 0; i < 50 && g_up == INVALID_HANDLE_VALUE; ++i) {
        g_up = CreateFileW(up.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (g_up == INVALID_HANDLE_VALUE) WaitNamedPipeW(up.c_str(), 200);
    }
    if (g_up == INVALID_HANDLE_VALUE) { CloseHandle(g_pipe); g_pipe = INVALID_HANDLE_VALUE; }
    Trace("Inicio. Canal: %s", g_pipe == INVALID_HANDLE_VALUE ? "no" : "sí");
    if (g_pipe == INVALID_HANDLE_VALUE) return 3;

    WNDCLASSEXW wc{ sizeof wc };
    wc.lpfnWndProc = WndProc; wc.hInstance = inst; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(RGB(6, 16, 22));
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.lpszClassName = L"VoiceOfTheEmpireOverlay";
    RegisterClassExW(&wc);
    g_wnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, wc.lpszClassName, L"Voice of the Empire", WS_POPUP | WS_CLIPCHILDREN,
                            0, 0, 1040, 680, nullptr, nullptr, inst, nullptr);
    SetTimer(g_wnd, T_GAME, 1000, nullptr);
    StartWebView();
    std::thread(PipeReader).detach();
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    if (g_ctl) g_ctl->Close();
    g_ctl.Reset(); g_web.Reset();
    Trace("Fin (código %d).", (int)msg.wParam);
    ExitProcess((UINT)msg.wParam);   // at once: a thread is still waiting for the pipe
}
