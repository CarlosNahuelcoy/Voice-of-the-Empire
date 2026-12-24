#include "vote_common.h"
#include <cstdio>
#include <cctype>
#include <cerrno>
#include <share.h>

std::string Narrow(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring Widen(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}

// The folder is often inside OneDrive: it, or an antivirus, may hold a file for an instant. _wfopen_s would
// fail as soon as anybody else has the file open, even just for reading.
FILE* OpenShared(const std::wstring& path, const wchar_t* mode, int waitMs) {
    for (int waited = 0; ; waited += 20) {
        FILE* f = _wfsopen(path.c_str(), mode, _SH_DENYNO);
        if (f || errno == ENOENT || waited >= waitMs) return f;
        Sleep(20);
    }
}

std::string ReadFileUtf8(const std::wstring& path) {
    std::string s; FILE* f = OpenShared(path, L"rb", 500);
    if (!f) return s;
    char buf[65536]; size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) s.append(buf, n);
    fclose(f);
    if (s.size() >= 3 && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) s.erase(0, 3);
    return s;
}

bool WriteFileUtf8(const std::wstring& path, const std::string& data) {
    std::wstring tmp = path + L".tmp";
    FILE* f = nullptr;
    if (_wfopen_s(&f, tmp.c_str(), L"wb") != 0 || !f) return false;
    fwrite(data.data(), 1, data.size(), f);
    fclose(f);
    for (int i = 0; i < 25; ++i) { if (MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) return true; Sleep(20); }
    return false;
}

std::string Trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (unsigned char)s[a] <= ' ') ++a;
    while (b > a && (unsigned char)s[b - 1] <= ' ') --b;
    return s.substr(a, b - a);
}

std::string Lower(const std::string& in) {
    std::wstring w = Widen(in);
    CharLowerBuffW(w.data(), (DWORD)w.size());
    // quitar tildes para comparar
    for (auto& c : w) {
        switch (c) {
        case L'á': case L'à': case L'ä': c = L'a'; break;
        case L'é': case L'è': case L'ë': c = L'e'; break;
        case L'í': case L'ì': case L'ï': c = L'i'; break;
        case L'ó': case L'ò': case L'ö': c = L'o'; break;
        case L'ú': case L'ù': case L'ü': c = L'u'; break;
        }
    }
    return Narrow(w);
}

std::vector<std::string> Split(const std::string& s, char sep) {
    std::vector<std::string> out; std::string cur;
    for (char c : s) { if (c == sep) { out.push_back(cur); cur.clear(); } else cur += c; }
    out.push_back(cur);
    return out;
}

static std::wstring IniPath() { return VoteRoot() + L"\\config.ini"; }

std::string IniGet(const wchar_t* section, const wchar_t* key, const char* def) {
    wchar_t buf[4096];
    GetPrivateProfileStringW(section, key, Widen(def).c_str(), buf, 4096, IniPath().c_str());
    return Trim(Narrow(buf));
}

void IniSet(const wchar_t* section, const wchar_t* key, const std::string& value) {
    WritePrivateProfileStringW(section, key, Widen(value).c_str(), IniPath().c_str());
}
