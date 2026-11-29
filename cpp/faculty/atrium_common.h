// LabWatch - shared helpers for the C++ student agent and faculty console.
// Plain Win32 + Winsock, C++11. Works with MinGW (Code::Blocks / Dev-C++) and MSVC.
#pragma once

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#define _WINSOCK_DEPRECATED_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shellapi.h>
#include <string>
#include <vector>
#include <map>
#include <deque>
#include <set>
#include <utility>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <ctime>

#ifdef _MSC_VER
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "comctl32.lib")
#endif

namespace lw {

const int TCP_PORT = 50510;   // faculty console listens here
const int UDP_PORT = 50511;   // faculty console announces itself here

// ---------------------------------------------------------------- strings
inline std::string to_utf8(const std::wstring& w) {
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), NULL, 0, NULL, NULL);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, NULL, NULL);
    return s;
}

inline std::wstring from_utf8(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

inline std::string lower(std::string s) {
    for (size_t i = 0; i < s.size(); ++i)
        if (s[i] >= 'A' && s[i] <= 'Z') s[i] = (char)(s[i] - 'A' + 'a');
    return s;
}

inline std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (unsigned char)s[a] <= ' ') ++a;
    while (b > a && (unsigned char)s[b - 1] <= ' ') --b;
    return s.substr(a, b - a);
}

inline std::string cut(const std::string& s, size_t n) { return s.size() > n ? s.substr(0, n) : s; }

inline bool ends_with(const std::string& s, const std::string& suf) {
    return s.size() >= suf.size() && s.compare(s.size() - suf.size(), suf.size(), suf) == 0;
}

// ---------------------------------------------------------------- time
inline double unix_now() {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    return (double)(u.QuadPart - 116444736000000000ULL) / 1e7;
}

inline std::string fmt_time(double ts, const char* fmt) {
    time_t t = (time_t)ts;
    struct tm* lt = localtime(&t);
    if (!lt) return "";
    char b[64];
    strftime(b, sizeof b, fmt, lt);
    return b;
}

// ---------------------------------------------------------------- JSON (flat objects only)
inline std::string json_escape(const std::string& s) {
    std::string o;
    o.reserve(s.size() + 8);
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = (unsigned char)s[i];
        switch (c) {
            case '"':  o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
                else o += (char)c;
        }
    }
    return o;
}

class JsonOut {
public:
    JsonOut& str(const char* k, const std::string& v) {
        key(k); s_ += '"'; s_ += json_escape(v); s_ += '"'; return *this;
    }
    JsonOut& num(const char* k, double v) {
        char b[64]; snprintf(b, sizeof b, "%.3f", v); key(k); s_ += b; return *this;
    }
    JsonOut& integer(const char* k, long long v) { key(k); s_ += std::to_string(v); return *this; }
    JsonOut& boolean(const char* k, bool v) { key(k); s_ += v ? "true" : "false"; return *this; }
    std::string line() const { return "{" + s_ + "}\n"; }
private:
    void key(const char* k) {
        if (!s_.empty()) s_ += ',';
        s_ += '"'; s_ += k; s_ += "\":";
    }
    std::string s_;
};

typedef std::map<std::string, std::string> JsonObj;

inline void put_utf8(std::string& o, unsigned cp) {
    if (cp < 0x80) o += (char)cp;
    else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) {
        o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F));
        o += (char)(0x80 | (cp & 0x3F));
    } else {
        o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 0x3F));
        o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F));
    }
}

// Parses {"k": "v", "n": 1, "b": true}. Strings are unescaped; other values kept as raw text.
inline bool json_parse_flat(const std::string& s, JsonObj& out) {
    size_t i = 0, n = s.size();
    struct P {
        const std::string& s; size_t& i; size_t n;
        void ws() { while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i; }
        bool str(std::string& r) {
            if (i >= n || s[i] != '"') return false;
            ++i;
            while (i < n) {
                char c = s[i++];
                if (c == '"') return true;
                if (c != '\\') { r += c; continue; }
                if (i >= n) return false;
                char e = s[i++];
                switch (e) {
                    case 'n': r += '\n'; break;
                    case 't': r += '\t'; break;
                    case 'r': r += '\r'; break;
                    case 'b': r += '\b'; break;
                    case 'f': r += '\f'; break;
                    case 'u': {
                        if (i + 4 > n) return false;
                        unsigned cp = (unsigned)strtoul(s.substr(i, 4).c_str(), NULL, 16);
                        i += 4;
                        if (cp >= 0xD800 && cp < 0xDC00 && i + 6 <= n && s[i] == '\\' && s[i + 1] == 'u') {
                            unsigned lo = (unsigned)strtoul(s.substr(i + 2, 4).c_str(), NULL, 16);
                            if (lo >= 0xDC00 && lo < 0xE000) { cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); i += 6; }
                        }
                        put_utf8(r, cp);
                        break;
                    }
                    default: r += e;
                }
            }
            return false;
        }
    } p = { s, i, n };

    p.ws();
    if (i >= n || s[i] != '{') return false;
    ++i;
    p.ws();
    if (i < n && s[i] == '}') return true;
    while (i < n) {
        p.ws();
        std::string k, v;
        if (!p.str(k)) return false;
        p.ws();
        if (i >= n || s[i] != ':') return false;
        ++i;
        p.ws();
        if (i < n && s[i] == '"') {
            if (!p.str(v)) return false;
        } else if (i < n && (s[i] == '{' || s[i] == '[')) {      // nested value: keep raw text
            size_t st = i; int depth = 0; bool instr = false;
            for (; i < n; ++i) {
                char c = s[i];
                if (instr) { if (c == '\\') ++i; else if (c == '"') instr = false; }
                else if (c == '"') instr = true;
                else if (c == '{' || c == '[') ++depth;
                else if ((c == '}' || c == ']') && --depth == 0) { ++i; break; }
            }
            v = s.substr(st, i - st);
        } else {
            size_t st = i;
            while (i < n && s[i] != ',' && s[i] != '}') ++i;
            v = trim(s.substr(st, i - st));
        }
        out[k] = v;
        p.ws();
        if (i < n && s[i] == ',') { ++i; continue; }
        return i < n && s[i] == '}';
    }
    return false;
}

inline std::string jget(const JsonObj& o, const char* k) {
    JsonObj::const_iterator it = o.find(k);
    return it == o.end() ? std::string() : it->second;
}

inline bool jtrue(const JsonObj& o, const char* k) {
    std::string v = jget(o, k);
    return !v.empty() && v != "false" && v != "0" && v != "null";
}

// ---------------------------------------------------------------- threads
class Mutex {
public:
    Mutex() { InitializeCriticalSection(&cs_); }
    ~Mutex() { DeleteCriticalSection(&cs_); }
    void lock() { EnterCriticalSection(&cs_); }
    void unlock() { LeaveCriticalSection(&cs_); }
private:
    CRITICAL_SECTION cs_;
    Mutex(const Mutex&);
    Mutex& operator=(const Mutex&);
};

class Guard {
public:
    explicit Guard(Mutex& m) : m_(m) { m_.lock(); }
    ~Guard() { m_.unlock(); }
private:
    Mutex& m_;
};

template <class F> DWORD WINAPI thread_tramp(LPVOID a) {
    F* f = static_cast<F*>(a);
    (*f)();
    delete f;
    return 0;
}

// Runs any callable (function or lambda) on a new Win32 thread.
template <class F> void spawn(F f) {
    HANDLE h = CreateThread(NULL, 0, &thread_tramp<F>, new F(f), 0, NULL);
    if (h) CloseHandle(h);
}

// ---------------------------------------------------------------- processes / files
// Runs a console program without a window and returns its output.
inline std::string run_capture(const std::wstring& cmd, DWORD timeout_ms = 15000) {
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE rd = NULL, wr = NULL;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return "";
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si;
    ZeroMemory(&si, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = wr;
    si.hStdError = wr;
    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof pi);
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    BOOL ok = CreateProcessW(NULL, &buf[0], NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    CloseHandle(wr);
    std::string out;
    if (ok) {
        char b[8192];
        DWORD got = 0;
        while (ReadFile(rd, b, sizeof b, &got, NULL) && got > 0) out.append(b, got);
        WaitForSingleObject(pi.hProcess, timeout_ms);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    CloseHandle(rd);
    return out;
}

inline std::wstring app_dir() {
    wchar_t p[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(NULL, p, MAX_PATH * 2);
    std::wstring s(p, n);
    size_t k = s.find_last_of(L"\\/");
    return k == std::wstring::npos ? L"." : s.substr(0, k);
}

// ---------------------------------------------------------------- sockets
inline bool send_all(SOCKET s, const std::string& d) {
    size_t off = 0;
    while (off < d.size()) {
        int r = send(s, d.data() + off, (int)(d.size() - off), 0);
        if (r <= 0) return false;
        off += (size_t)r;
    }
    return true;
}

inline std::vector<std::string> local_ips() {
    std::set<std::string> ips;
    char host[256];
    if (gethostname(host, sizeof host) == 0) {
        addrinfo hints;
        ZeroMemory(&hints, sizeof hints);
        hints.ai_family = AF_INET;
        addrinfo* res = NULL;
        if (getaddrinfo(host, NULL, &hints, &res) == 0) {
            for (addrinfo* p = res; p; p = p->ai_next)
                ips.insert(inet_ntoa(((sockaddr_in*)p->ai_addr)->sin_addr));
            freeaddrinfo(res);
        }
    }
    // The LAN-facing address. A UDP "connect" sends no packet.
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s != INVALID_SOCKET) {
        sockaddr_in a;
        ZeroMemory(&a, sizeof a);
        a.sin_family = AF_INET;
        a.sin_port = htons(1);
        a.sin_addr.s_addr = inet_addr("10.255.255.255");
        if (connect(s, (sockaddr*)&a, sizeof a) == 0) {
            sockaddr_in me; int len = sizeof me;
            if (getsockname(s, (sockaddr*)&me, &len) == 0) ips.insert(inet_ntoa(me.sin_addr));
        }
        closesocket(s);
    }
    std::vector<std::string> out;
    for (std::set<std::string>::iterator it = ips.begin(); it != ips.end(); ++it)
        if (it->compare(0, 4, "127.") != 0 && it->compare(0, 8, "169.254.") != 0 && *it != "0.0.0.0")
            out.push_back(*it);
    return out;
}

inline HFONT make_font(int px, bool bold = false) {
    return CreateFontW(-px, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
}

}  // namespace lw
