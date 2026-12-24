// Cliente LLM: chat compatible con OpenAI (Player2, OpenRouter, OpenAI, Gemini, Groq, Ollama, URL
// propia) con WinHTTP. Configuración en voice_of_the_empire/config.ini, sección [llm].
#include "vote_common.h"
#include <mutex>
#include <thread>
#include <winhttp.h>
#include <shellapi.h>
#include <cstdio>
#include <algorithm>
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "shell32.lib")

// ------------------------------------------------------------------ JSON mínimo
std::string JsonEscape(const std::string& s) {
    std::string o; o.reserve(s.size() + 16);
    for (unsigned char c : s) {
        switch (c) {
        case '"': o += "\\\""; break;
        case '\\': o += "\\\\"; break;
        case '\n': o += "\\n"; break;
        case '\r': break;
        case '\t': o += "\\t"; break;
        default:
            if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
            else o += (char)c;
        }
    }
    return o;
}

std::string Base64(const std::string& in) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o; o.reserve(in.size() * 4 / 3 + 4);
    for (size_t i = 0; i < in.size(); i += 3) {
        unsigned v = (unsigned char)in[i] << 16 | (i + 1 < in.size() ? (unsigned char)in[i + 1] << 8 : 0) | (i + 2 < in.size() ? (unsigned char)in[i + 2] : 0);
        o += t[v >> 18]; o += t[v >> 12 & 63]; o += i + 1 < in.size() ? t[v >> 6 & 63] : '='; o += i + 2 < in.size() ? t[v & 63] : '=';
    }
    return o;
}

struct JVal {
    enum T { Null, Bool, Num, Str, Arr, Obj } t = Null;
    std::string s; double n = 0; bool b = false;
    std::vector<JVal> a; std::vector<std::pair<std::string, JVal>> o;
    const JVal* get(const char* k) const { if (t != Obj) return nullptr; for (auto& p : o) if (p.first == k) return &p.second; return nullptr; }
    const JVal* at(size_t i) const { return (t == Arr && i < a.size()) ? &a[i] : nullptr; }
};

struct JParser {
    const std::string& s; size_t i = 0; bool bad = false;
    explicit JParser(const std::string& str) : s(str) {}
    void ws() { while (i < s.size() && (s[i] == ' ' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t')) ++i; }
    static void put(std::string& o, unsigned cp) {
        if (cp < 0x80) o += (char)cp;
        else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
        else { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 0x3F)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
    }
    std::string str() {
        std::string o; ++i;
        while (i < s.size() && s[i] != '"') {
            if (s[i] == '\\' && i + 1 < s.size()) {
                char e = s[++i];
                if (e == 'n') o += '\n'; else if (e == 't') o += '\t'; else if (e == 'r') {}
                else if (e == 'u' && i + 4 < s.size()) {
                    unsigned cp = strtoul(s.substr(i + 1, 4).c_str(), nullptr, 16); i += 4;
                    if (cp >= 0xD800 && cp < 0xDC00 && i + 6 < s.size() && s[i + 1] == '\\' && s[i + 2] == 'u') {
                        unsigned lo = strtoul(s.substr(i + 3, 4).c_str(), nullptr, 16); i += 6;
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    put(o, cp);
                } else o += e;
                ++i;
            } else o += s[i++];
        }
        ++i; return o;
    }
    JVal val(int depth = 0) {
        JVal v; ws();
        if (i >= s.size() || depth > 64) { bad = true; return v; }
        char c = s[i];
        if (c == '{') {
            v.t = JVal::Obj; ++i; ws();
            if (i < s.size() && s[i] == '}') { ++i; return v; }
            while (i < s.size()) {
                ws(); if (s[i] != '"') { bad = true; return v; }
                std::string k = str(); ws(); if (i < s.size() && s[i] == ':') ++i;
                v.o.emplace_back(k, val(depth + 1)); ws();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == '}') { ++i; break; }
                bad = true; break;
            }
        } else if (c == '[') {
            v.t = JVal::Arr; ++i; ws();
            if (i < s.size() && s[i] == ']') { ++i; return v; }
            while (i < s.size()) {
                v.a.push_back(val(depth + 1)); ws();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == ']') { ++i; break; }
                bad = true; break;
            }
        } else if (c == '"') { v.t = JVal::Str; v.s = str(); }
        else if (c == 't' || c == 'f') { v.t = JVal::Bool; v.b = c == 't'; i += v.b ? 4 : 5; }
        else if (c == 'n') { i += 4; }
        else { v.t = JVal::Num; char* end = nullptr; v.n = strtod(s.c_str() + i, &end); i = end - s.c_str(); }
        return v;
    }
};

// ------------------------------------------------------------------ HTTP
struct HttpResult { int status = 0; std::string body, error, host; DWORD code = 0; };

static HttpResult Http(const std::string& method, const std::string& url, const std::string& body,
                       const std::vector<std::string>& headers, int timeoutMs = 90000) {
    HttpResult r;
    std::wstring wurl = Widen(url);
    URL_COMPONENTS uc{ sizeof uc };
    wchar_t host[256], path[2048];
    uc.lpszHostName = host; uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path; uc.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) { r.code = 12005; r.error = "bad url"; return r; }
    r.host = Narrow(host);
    HINTERNET ses = WinHttpOpen(L"VoiceOfTheEmpire/" VOTE_BRIDGE_VERSION, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    if (!ses) { r.code = GetLastError(); r.error = "WinHttpOpen"; return r; }
    WinHttpSetTimeouts(ses, 10000, 10000, timeoutMs, timeoutMs);
    HINTERNET con = WinHttpConnect(ses, host, uc.nPort, 0);
    HINTERNET req = con ? WinHttpOpenRequest(con, Widen(method).c_str(), path, nullptr, WINHTTP_NO_REFERER,
                                             WINHTTP_DEFAULT_ACCEPT_TYPES, uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : nullptr;
    if (!req) { r.code = GetLastError(); r.error = "connect"; if (con) WinHttpCloseHandle(con); WinHttpCloseHandle(ses); return r; }
    std::wstring hdr;
    for (auto& h : headers) hdr += Widen(h) + L"\r\n";
    BOOL ok = WinHttpSendRequest(req, hdr.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : hdr.c_str(), (DWORD)-1L,
                                 body.empty() ? WINHTTP_NO_REQUEST_DATA : (LPVOID)body.data(), (DWORD)body.size(), (DWORD)body.size(), 0)
              && WinHttpReceiveResponse(req, nullptr);
    if (!ok) {
        r.code = GetLastError();
        r.error = "network error " + std::to_string(r.code);
    } else {
        DWORD st = 0, sz = sizeof st;
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &st, &sz, nullptr);
        r.status = (int)st;
        for (;;) {
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(req, &avail) || avail == 0) break;
            std::string chunk(avail, '\0'); DWORD got = 0;
            if (!WinHttpReadData(req, chunk.data(), avail, &got) || got == 0) break;
            r.body.append(chunk.data(), got);
        }
    }
    WinHttpCloseHandle(req); WinHttpCloseHandle(con); WinHttpCloseHandle(ses);
    return r;
}

// ------------------------------------------------------------------ proveedores
struct Provider { std::string name, url, model; bool needsKey = true, player2 = false, echo = false; };

// Settings are stored per provider ([llm] model_openrouter=..., api_key_gemini=...) so switching
// provider does not lose the others. The old shared keys (model, api_key, base_url) still work.
std::string Llm_Setting(const char* what, const std::string& provider) {
    std::string v = IniGet(L"llm", Widen(std::string(what) + "_" + Lower(provider)).c_str(), "");
    return v.empty() ? IniGet(L"llm", Widen(what).c_str(), "") : v;
}
std::string Llm_DefaultModel(const std::string& provider) {
    std::string p = Lower(provider);
    if (p == "openrouter") return "google/gemini-2.5-flash-lite";
    if (p == "openai") return "gpt-5.4-nano";
    if (p == "gemini") return "gemini-2.5-flash-lite";
    if (p == "groq") return "llama-3.1-8b-instant";
    if (p == "ollama") return "llama3.2";
    return "";
}

static Provider CurrentProvider() {
    std::string p = Lower(IniGet(L"llm", L"provider", "player2"));
    Provider v; v.name = p;
    if (p == "player2") { v.url = "https://api.player2.game/v1"; v.player2 = true; v.needsKey = false; }
    else if (p == "openrouter") { v.url = "https://openrouter.ai/api/v1"; v.model = "google/gemini-2.5-flash-lite"; }
    else if (p == "openai") { v.url = "https://api.openai.com/v1"; v.model = "gpt-5.4-nano"; }
    else if (p == "gemini") { v.url = "https://generativelanguage.googleapis.com/v1beta/openai"; v.model = "gemini-2.5-flash-lite"; }
    else if (p == "groq") { v.url = "https://api.groq.com/openai/v1"; v.model = "llama-3.1-8b-instant"; }
    else if (p == "ollama") { v.url = "http://127.0.0.1:11434/v1"; v.model = "llama3.2"; v.needsKey = false; }
    else if (p == "eco" || p == "echo") { v.echo = true; v.needsKey = false; }
    else { v.url = Llm_Setting("base_url", p); v.needsKey = false; }
    std::string url = Llm_Setting("base_url", p);
    if (!url.empty() && p != "player2") v.url = url;
    while (!v.url.empty() && v.url.back() == '/') v.url.pop_back();
    if (v.url.size() > 17 && v.url.compare(v.url.size() - 17, 17, "/chat/completions") == 0) v.url.resize(v.url.size() - 17);
    std::string model = Llm_Setting("model", p);
    if (!model.empty()) v.model = model;
    return v;
}

std::string Llm_Describe() {
    Provider p = CurrentProvider();
    return p.name + (p.model.empty() ? "" : " / " + p.model);
}

// ------------------------------------------------------------------ error messages
// Every failure becomes a sentence the player can act on, in English or Spanish.
static std::string Pretty(const std::string& p) {
    static const std::map<std::string, std::string> n = { {"player2","Player2"}, {"openrouter","OpenRouter"}, {"openai","OpenAI"},
        {"gemini","Gemini"}, {"groq","Groq"}, {"ollama","Ollama"}, {"custom","the custom server"} };
    auto it = n.find(Lower(p)); return it == n.end() ? p : it->second;
}
static bool IsLocalHost(const std::string& h) { return h == "127.0.0.1" || h == "localhost" || h == "::1" || h == "[::1]"; }

static std::string NetworkError(const HttpResult& r, const std::string& provider) {
    std::string who = Pretty(provider), host = r.host.empty() ? who : r.host;
    switch (r.code) {
    case 12005: case 12006:
        return Tr("The server URL is not valid. Check it in Settings (e.g. http://127.0.0.1:1234/v1).", "La URL del servidor no es válida. Revísala en Ajustes (p. ej. http://127.0.0.1:1234/v1).");
    case 12007:
        return Tr("Could not find the server ", "No se encuentra el servidor ") + host +
               Tr(". Check your internet connection (or the URL in Settings).", ". Revisa tu conexión a internet (o la URL en Ajustes).");
    case 12029: case 12030: case 12031:
        if (Lower(provider) == "ollama") return Tr("Ollama is not running on this PC. Start Ollama (and download a model with: ollama pull llama3.2), then try again.", "Ollama no está funcionando en este PC. Abre Ollama (y descarga un modelo con: ollama pull llama3.2) y vuelve a intentarlo.");
        if (IsLocalHost(r.host)) return Tr("Nothing is answering at ", "Nada responde en ") + host + Tr(". Is your local AI server running?", ". ¿Está funcionando tu servidor de IA local?");
        return Tr("Could not connect to ", "No se pudo conectar con ") + host + Tr(". Check your internet connection, firewall or proxy.", ". Revisa tu conexión a internet, el cortafuegos o el proxy.");
    case 12002:
        return who + Tr(" took too long to answer. Try again, or choose a faster model in Settings.", " tardó demasiado en responder. Vuelve a intentarlo o elige un modelo más rápido en Ajustes.");
    case 12175: case 12157: case 12044: case 12045: case 12037: case 12038:
        return Tr("The secure connection to ", "Falló la conexión segura con ") + host + Tr(" failed (certificate). Check the date and time of your PC, or your antivirus.", " (certificado). Revisa la fecha y hora del PC o tu antivirus.");
    }
    return Tr("Network error ", "Error de red ") + std::to_string(r.code) + Tr(" talking to ", " al hablar con ") + host + ".";
}

// The provider's own explanation, if the body has one (OpenAI style, Gemini array style, plain).
static std::string ProviderMessage(const JVal& v, const std::string& body) {
    const JVal* root = &v;
    if (v.t == JVal::Arr && v.at(0)) root = v.at(0);
    std::string msg;
    if (auto e = root->get("error")) {
        if (auto m = e->get("message")) msg = m->s; else if (e->t == JVal::Str) msg = e->s;
    } else if (auto m = root->get("message")) msg = m->s;
    else if (auto d = root->get("detail")) msg = d->s;
    if (msg.empty() && body.find('{') == std::string::npos) msg = body;
    msg = Trim(msg);
    if (msg.size() > 180) msg = msg.substr(0, 177) + "...";
    return msg;
}

static std::string HttpError(int st, const std::string& provider, const std::string& model, const std::string& detail) {
    std::string who = Pretty(provider), m;
    bool p2 = Lower(provider) == "player2";
    switch (st) {
    case 400: m = who + Tr(" rejected the request", " rechazó la petición") + (detail.empty() ? "." : ": " + detail); break;
    case 401: m = p2 ? Tr("Your Player2 session is no longer valid. Send your message again to sign in once more.", "Tu sesión de Player2 ya no es válida. Vuelve a enviar el mensaje para iniciar sesión de nuevo.")
                     : who + Tr(" did not accept the API key. Check it in Settings (paste it again, without spaces).", " no aceptó la clave API. Revísala en Ajustes (pégala otra vez, sin espacios)."); break;
    case 402: m = p2 ? Tr("You have no Player2 credit left. Check your account at player2.game.", "No te queda crédito en Player2. Revisa tu cuenta en player2.game.")
                     : Tr("Your ", "Tu cuenta de ") + who + Tr(" account has no credit left.", " no tiene crédito."); break;
    case 403: m = who + Tr(" denied access", " denegó el acceso") + (detail.empty() ? "" : ": " + detail) +
                  Tr(". The key may lack permission for this model, or the service is not available in your region.", ". Puede que la clave no tenga permiso para este modelo o que el servicio no esté disponible en tu región."); break;
    case 404: m = model.empty() ? Tr("The server answered 404: the URL seems wrong. Check it in Settings.", "El servidor respondió 404: la URL parece incorrecta. Revísala en Ajustes.")
                                : who + Tr(" does not know the model '", " no conoce el modelo '") + model + Tr("'. Check its exact name in Settings, or leave it empty to use the default.", "'. Revisa su nombre exacto en Ajustes o déjalo vacío para usar el predeterminado."); break;
    case 408: case 504: m = who + Tr(" took too long to answer. Try again.", " tardó demasiado en responder. Vuelve a intentarlo."); break;
    case 413: m = Tr("The conversation is too long for this model. Press Clear in the conversation tab and try again.", "La conversación es demasiado larga para este modelo. Pulsa Borrar en la pestaña Conversación y vuelve a intentarlo."); break;
    case 429: m = who + Tr(" says there are too many requests or your quota is used up. Wait a minute, or check your plan.", " indica demasiadas peticiones o que se agotó tu cuota. Espera un minuto o revisa tu plan."); break;
    case 500: case 502: case 503: case 529: m = who + Tr(" is having problems right now (HTTP ", " tiene problemas en este momento (HTTP ") + std::to_string(st) + Tr("). Try again later.", "). Vuelve a intentarlo más tarde."); break;
    default: m = who + Tr(" answered with an error (HTTP ", " respondió con un error (HTTP ") + std::to_string(st) + ")" + (detail.empty() ? "." : ": " + detail);
    }
    if (st != 400 && st != 403 && !detail.empty() && st != 0 && m.find(detail) == std::string::npos && st != 401)
        m += Tr(" Details: ", " Detalle: ") + detail;
    return m;
}

// Player2 game ID of Voice of the Empire (public identifier, not a secret). config.ini can override it.
static const char* kPlayer2GameId = "01a29a16-83ea-7bcc-864a-42862d52dca0";
static std::string Player2GameId() {
    std::string id = IniGet(L"player2", L"client_id", "");
    return id.empty() ? kPlayer2GameId : id;
}

// --- Player2: clave guardada > app de escritorio (localhost:4315) > código en el navegador
static std::string ReadP2Key(const HttpResult& r) {
    if (r.status != 200) return "";
    JParser jp(r.body); JVal v = jp.val();
    if (auto k = v.get("p2Key")) return k->s;
    if (auto k = v.get("p2_key")) return k->s;
    if (auto k = v.get("access_token")) return k->s;
    return "";
}

// Devuelve la clave o "" y un mensaje en 'note' (p. ej. el código a introducir en la web).
static std::string Player2Key(std::string& note, const std::function<void(const std::string&)>& tell) {
    std::string key = IniGet(L"player2", L"key", "");
    if (!key.empty()) return key;
    std::string cid = Player2GameId();
    if (cid.empty()) {
        note = Tr("The Player2 game ID is missing. Reinstall the mod or choose another provider in Settings.", "Falta el identificador de juego de Player2. Reinstala el mod o elige otro proveedor en Ajustes.");
        return "";
    }
    std::vector<std::string> h = { "Content-Type: application/json", "player2-game-key: " + cid };
    HttpResult local = Http("POST", "http://localhost:4315/v1/login/web/" + cid, "{}", h, 5000);
    key = ReadP2Key(local);
    if (!key.empty()) { IniSet(L"player2", L"key", key); Log("Player2: sesión desde la app de escritorio."); return key; }
    HttpResult dn = Http("POST", "https://api.player2.game/v1/login/device/new", "{\"client_id\":\"" + JsonEscape(cid) + "\"}", h, 15000);
    if (dn.status == 0) { note = NetworkError(dn, "player2"); return ""; }
    if (dn.status != 200) { JParser ej(dn.body); JVal ev = ej.val(); note = Tr("Player2 could not start the sign-in. ", "Player2 no pudo iniciar el inicio de sesión. ") + HttpError(dn.status, "player2", "", ProviderMessage(ev, dn.body)); return ""; }
    JParser jp(dn.body); JVal v = jp.val();
    auto gs = [&](const char* a, const char* b) { const JVal* x = v.get(a); if (!x) x = v.get(b); return x ? x->s : std::string(); };
    std::string device = gs("deviceCode", "device_code"), user = gs("userCode", "user_code");
    std::string url = gs("verificationUriComplete", "verification_uri_complete");
    if (url.empty()) url = gs("verificationUri", "verification_uri");
    if (url.empty()) url = "https://player2.game";
    int interval = 5; if (auto x = v.get("interval")) interval = (int)x->n > 0 ? (int)x->n : 5;
    int expires = 600; if (auto x = v.get("expiresIn")) expires = (int)x->n > 30 ? (int)x->n : 600;
    if (device.empty()) { note = Tr("Player2 did not provide a code.", "Player2 no entregó un código."); return ""; }
    ShellExecuteW(nullptr, L"open", Widen(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    tell(Tr("To connect to Player2 I opened your browser. Sign in and approve Voice of the Empire. Code: ", "Para conectar con Player2 he abierto tu navegador. Inicia sesión y aprueba Voice of the Empire. Código: ") + user);
    std::string body = "{\"client_id\":\"" + JsonEscape(cid) + "\",\"device_code\":\"" + JsonEscape(device) +
                       "\",\"grant_type\":\"urn:ietf:params:oauth:grant-type:device_code\"}";
    for (int waited = 0; waited < expires; waited += interval) {
        Sleep(interval * 1000);
        HttpResult t = Http("POST", "https://api.player2.game/v1/login/device/token", body, h, 15000);
        key = ReadP2Key(t);
        if (!key.empty()) { IniSet(L"player2", L"key", key); Log("Player2: sesión iniciada en el navegador."); return key; }
        if (t.body.find("access_denied") != std::string::npos) { note = Tr("Access denied by Player2.", "Acceso denegado en Player2."); return ""; }
        if (t.body.find("expired_token") != std::string::npos) break;
    }
    note = Tr("The Player2 sign-in code expired before it was approved. Send your message again to get a new one.", "El código de inicio de sesión de Player2 caducó antes de aprobarlo. Vuelve a enviar el mensaje para obtener uno nuevo.");
    return "";
}

static std::function<void(const std::string&)> g_tell = [](const std::string&) {};
void Llm_SetNotifier(std::function<void(const std::string&)> f) { g_tell = std::move(f); }

// Ollama through its own API (/api/chat), not the OpenAI-compatible one: only this one lets us ask
// for a bigger context window (num_ctx). Ollama's default is small (2048-4096 tokens depending on
// the version) and it silently drops the start of a longer prompt, which is where the adviser's
// personality and briefing are.
static std::string StripThinking(std::string t) {
    for (;;) {
        size_t a = t.find("<think>");
        if (a == std::string::npos) break;
        size_t b = t.find("</think>", a);
        t.erase(a, b == std::string::npos ? std::string::npos : b + 8 - a);
    }
    return t;
}

// Does the text end as a finished sentence does? (closing marks and quotes, any language)
static bool EndsSentence(const std::string& t) {
    static const char* ends[] = { ".", "!", "?", "\"", "'", ")", "]", "*", ":", "…", "»", "”", "’", "。", "！", "？", "」", "』" };
    for (auto e : ends) { size_t n = strlen(e); if (t.size() >= n && t.compare(t.size() - n, n, e) == 0) return true; }
    return false;
}

// Drops an unfinished last sentence, if something is left before it.
static std::string CutToSentence(const std::string& t) {
    if (EndsSentence(t)) return t;
    static const char* ends[] = { ". ", "! ", "? ", ".\n", "!\n", "?\n", "…", "。", "！", "？" };
    size_t cut = 0;
    for (auto e : ends) { size_t p = t.rfind(e); if (p != std::string::npos) cut = std::max(cut, p + (((unsigned char)e[0] < 0x80) ? 1 : strlen(e))); }
    return cut > 0 ? t.substr(0, cut) : t + "…";
}

static LlmResult OllamaChat(const Provider& p, const std::vector<ChatMessage>& messages, const std::string& temp,
                            const std::string& maxTok, size_t estTokens, bool prose) {
    LlmResult res;
    std::string base = p.url;
    while (!base.empty() && base.back() == '/') base.pop_back();
    if (base.size() >= 3 && Lower(base.substr(base.size() - 3)) == "/v1") base.resize(base.size() - 3);
    int ctx = atoi(IniGet(L"llm", L"ollama_num_ctx", "0").c_str());
    if (ctx <= 0) {
        int cap = std::max(4096, atoi(IniGet(L"llm", L"ollama_max_ctx", "32768").c_str()));
        ctx = 8192;
        while (ctx < (int)estTokens + 4000 && ctx < cap) ctx *= 2;
        if (ctx > cap) ctx = cap;
    }
    if ((int)estTokens + 1000 > ctx)
        Log("Ollama: la consulta (~%zu tokens) puede no caber en el contexto de %d; el modelo perdería el principio.", estTokens, ctx);
    std::string body = "{";
    if (!p.model.empty()) body += "\"model\":\"" + JsonEscape(p.model) + "\",";
    body += "\"stream\":false,\"options\":{\"num_ctx\":" + std::to_string(ctx) + ",\"temperature\":" + temp;
    if (!maxTok.empty()) body += ",\"num_predict\":" + maxTok;
    body += "},\"messages\":[";
    for (size_t i = 0; i < messages.size(); ++i) {
        if (i) body += ",";
        body += "{\"role\":\"" + messages[i].role + "\",\"content\":\"" + JsonEscape(messages[i].content) + "\"";
        if (!messages[i].image.empty()) body += ",\"images\":[\"" + messages[i].image + "\"]";
        body += "}";
    }
    body += "]}";
    HttpResult r = Http("POST", base + "/api/chat", body, { "Content-Type: application/json" }, 300000);
    res.status = r.status;
    if (r.status == 0) { res.error = NetworkError(r, p.name); return res; }
    JParser jp(r.body); JVal v = jp.val();
    if (r.status < 200 || r.status >= 300 || v.get("error")) {
        std::string detail = ProviderMessage(v, r.body);
        Log("ollama HTTP %d: %s", r.status, detail.c_str());
        int st = Lower(detail).find("not found") != std::string::npos ? 404 : r.status;
        res.error = HttpError(st, p.name, p.model, detail);
        return res;
    }
    const JVal* m = v.get("message");
    const JVal* content = m ? m->get("content") : nullptr;
    if (auto n = v.get("prompt_eval_count")) Log("Ollama leyó %.0f tokens de entrada (contexto %d).", n->n, ctx);
    std::string text = content && content->t == JVal::Str ? Trim(StripThinking(content->s)) : "";
    if (text.empty()) {
        Log("ollama: respuesta vacía. Inicio: %s", r.body.substr(0, 300).c_str());
        res.error = Tr("Ollama returned an empty answer. Try again, or pick another model in Settings.", "Ollama devolvió una respuesta vacía. Vuelve a intentarlo o elige otro modelo en Ajustes.");
        return res;
    }
    res.ok = true; res.text = prose ? CutToSentence(text) : text;
    return res;
}

static LlmResult Chat(const std::vector<ChatMessage>& messages, bool prose);

// Player2 asks the games that use it for a sign of life every minute. It starts with the first question of the
// session, stops while another provider is chosen, and carries nothing but the game's id and the player's session.
static void Player2Alive() {
    static std::once_flag once;
    std::call_once(once, [] {
        std::thread([] {
            for (bool told = false;; Sleep(60000)) {
                Provider p = CurrentProvider(); std::string key = IniGet(L"player2", L"key", "");
                if (!p.player2 || key.empty()) continue;
                HttpResult r = Http("GET", p.url + "/health", "", { "Accept: application/json", "player2-game-key: " + Player2GameId(), "Authorization: Bearer " + key }, 10000);
                if (!told) Log("Player2: señal de actividad cada minuto (HTTP %d).", r.status);
                told = true;
            }
        }).detach();
    });
}

// With a picture, a model without vision answers with an error (each provider its own): the question
// is then asked again without it, and the caller is told.
LlmResult Llm_Chat(const std::vector<ChatMessage>& messages, bool prose) {
    LlmResult r = Chat(messages, prose);
    bool picture = false;
    for (auto& m : messages) picture = picture || !m.image.empty();
    int s = r.status;
    if (r.ok || !picture || !(s == 400 || s == 404 || s == 413 || s == 415 || s == 422 || s == 500 || s == 501)) return r;
    Log("El modelo no aceptó la imagen (HTTP %d); se repite sin ella.", s);
    std::vector<ChatMessage> plain = messages;
    for (auto& m : plain) if (!m.image.empty()) { m.image.clear(); m.content += "\n(In the end the screen could not be shown to you: answer from your notes, and say you could not see it.)"; }
    LlmResult again = Chat(plain, prose);
    again.imageIgnored = again.ok;
    return again;
}

static LlmResult Chat(const std::vector<ChatMessage>& messages, bool prose) {
    LlmResult res;
    Provider p = CurrentProvider();
    if (p.echo) {
        std::string last = messages.empty() ? "" : messages.back().content;
        res.ok = true;
        res.text = Tr("(Echo mode: no AI provider is set up. Choose one in Settings.) You said: ", "(Modo eco: no hay ningún proveedor de IA. Elige uno en Ajustes.) Has dicho: ") + last;
        return res;
    }
    std::vector<std::string> headers = { "Content-Type: application/json", "Accept: application/json" };
    if (p.player2) {
        std::string note;
        std::string key = Player2Key(note, g_tell);
        if (key.empty()) { res.error = note; return res; }
        headers.push_back("player2-game-key: " + Player2GameId());
        headers.push_back("Authorization: Bearer " + key);
        Player2Alive();
    } else {
        std::string key = Llm_Setting("api_key", p.name);
        if (p.needsKey && key.empty()) { res.error = Tr("No API key for ", "No hay clave API para ") + p.name + Tr(". Open Settings in the adviser window and paste it.", ". Abre Ajustes en la ventana del consejero y pégala."); return res; }
        if (!key.empty()) headers.push_back("Authorization: Bearer " + key);
        if (p.name == "openrouter") headers.push_back("X-Title: Voice of the Empire");
    }
    if (p.url.empty()) { res.error = Tr("No server URL for the custom provider. Open Settings and type it.", "No hay URL de servidor para el proveedor personalizado. Abre Ajustes y escríbela."); return res; }
    // Thinking models spend part of this limit before writing, so a small one cuts the answer short or
    // leaves it empty. The old "max_tokens" key (700, written by versions up to 0.9) is ignored.
    std::string maxTok = IniGet(L"llm", L"answer_tokens", "");
    if (maxTok.empty()) maxTok = "4000";
    std::string temp = IniGet(L"llm", L"temperature", "0.8");
    size_t chars = 0;
    for (auto& m : messages) chars += m.content.size();
    size_t estTokens = chars / 3 + 1;   // rough: game data has many short words and numbers
    Log("Consulta a %s: %zu caracteres (~%zu tokens estimados).", Pretty(p.name).c_str(), chars, estTokens);
    if (p.name == "ollama") return OllamaChat(p, messages, temp, maxTok, estTokens, prose);
    auto makeBody = [&](bool withLimit) {
        std::string body = "{";
        if (!p.model.empty()) body += "\"model\":\"" + JsonEscape(p.model) + "\",";
        if (withLimit && !maxTok.empty()) body += "\"max_tokens\":" + maxTok + ",";
        body += "\"temperature\":" + temp + ",\"stream\":false,\"messages\":[";
        for (size_t i = 0; i < messages.size(); ++i) {
            if (i) body += ",";
            const std::string text = "\"" + JsonEscape(messages[i].content) + "\"";
            body += "{\"role\":\"" + messages[i].role + "\",\"content\":";
            if (messages[i].image.empty()) body += text;
            else body += "[{\"type\":\"text\",\"text\":" + text + "},{\"type\":\"image_url\",\"image_url\":{\"url\":\"data:image/jpeg;base64," + messages[i].image + "\"}}]";
            body += "}";
        }
        return body + "]}";
    };
    bool withLimit = true;
    int tries = 0;
    std::string best;   // a cut answer, in case the retry is no better
retry:
    HttpResult r = Http("POST", p.url + "/chat/completions", makeBody(withLimit), headers);
    res.status = r.status;
    if (!best.empty() && (r.status < 200 || r.status >= 300)) { res.ok = true; res.text = CutToSentence(best); return res; }
    if (r.status == 0) { res.error = NetworkError(r, p.name); return res; }
    if ((r.status == 400 || r.status == 422) && withLimit) {   // some models refuse max_tokens, or a value this high
        Log("%s rechazó la petición con límite de respuesta (HTTP %d); se repite sin él.", p.name.c_str(), r.status);
        withLimit = false; goto retry;
    }
    if (r.status == 401 && p.player2) IniSet(L"player2", L"key", "");   // next message signs in again
    JParser jp(r.body); JVal v = jp.val();
    if (r.status < 200 || r.status >= 300) {
        std::string detail = ProviderMessage(v, r.body);
        Log("%s HTTP %d: %s", p.name.c_str(), r.status, detail.c_str());
        res.error = HttpError(r.status, p.name, p.model, detail);
        return res;
    }
    if (v.t != JVal::Obj) {
        res.error = Pretty(p.name) + Tr(" sent an answer that is not valid JSON. Is the URL an OpenAI-compatible endpoint (ending in /v1)?", " envió una respuesta que no es JSON válido. ¿La URL es un servidor compatible con OpenAI (acabada en /v1)?");
        return res;
    }
    if (v.get("error")) { res.error = HttpError(0, p.name, p.model, ProviderMessage(v, r.body)); return res; }
    const JVal* c = v.get("choices");
    const JVal* first = c ? c->at(0) : nullptr;
    const JVal* m = first ? first->get("message") : nullptr;
    const JVal* content = m ? m->get("content") : nullptr;
    const JVal* finish = first ? first->get("finish_reason") : nullptr;
    if (finish && finish->t == JVal::Str && (finish->s == "content_filter" || finish->s == "safety")) {
        res.error = Pretty(p.name) + Tr(" blocked the answer with its content filter. Try rephrasing your question.", " bloqueó la respuesta con su filtro de contenido. Prueba a formular la pregunta de otra forma.");
        return res;
    }
    std::string text = content && content->t == JVal::Str ? Trim(StripThinking(content->s)) : "";
    std::string why = finish && finish->t == JVal::Str ? finish->s : "?";
    if (text.empty() && !best.empty()) text = best;
    if (text.empty()) {
        Log("%s: respuesta vacía (finish_reason %s). Inicio: %s", p.name.c_str(), why.c_str(), r.body.substr(0, 300).c_str());
        if (withLimit && !maxTok.empty()) { withLimit = false; Log("Se repite sin límite de tokens."); goto retry; }
        res.error = Pretty(p.name) + Tr(" returned an empty answer. Try again, or pick another model in Settings.", " devolvió una respuesta vacía. Vuelve a intentarlo o elige otro modelo en Ajustes.");
        return res;
    }
    if (auto u = v.get("usage")) {
        auto pt = u->get("prompt_tokens"), ct = u->get("completion_tokens");
        Log("%s: %.0f tokens de entrada, %.0f de respuesta (fin: %s).", Pretty(p.name).c_str(), pt ? pt->n : 0, ct ? ct->n : 0, why.c_str());
    }
    if (why == "length" || (prose && !EndsSentence(text))) {
        if (text.size() > best.size()) best = text;
        if (tries++ == 0) {
            Log("Respuesta cortada (fin: %s, %zu caracteres); se pide de nuevo.", why.c_str(), text.size());
            maxTok = "16000";
            goto retry;
        }
        text = CutToSentence(best);
    }
    res.ok = true; res.text = text;
    return res;
}
