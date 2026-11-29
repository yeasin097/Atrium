// Atrium Client - exam session agent (C++)
// Runs on each student lab PC. The student enters their ID; the agent then streams
// visited website domains and foreground window titles to the faculty console.
//
// Build (MinGW / Code::Blocks / Dev-C++):
//   g++ -std=c++11 -O2 -static -mwindows atrium_client.cpp   -o AtriumClient.exe  -lws2_32 -lshell32
// Build (Visual Studio Developer Prompt):
//   cl /EHsc /O2 atrium_client.cpp /link /SUBSYSTEM:WINDOWS
#include "atrium_common.h"

using namespace lw;

static const char* VERSION = "1.0-cpp";
static const DWORD DNS_POLL_MS = 2000;
static const DWORD WINDOW_POLL_MS = 1000;
static const DWORD HEARTBEAT_MS = 5000;
static const double REPORT_AGAIN_SEC = 60;
static const size_t MAX_QUEUE = 50000;

#define WM_APP_STATUS (WM_APP + 1)
#define WM_APP_FOUND  (WM_APP + 2)
#define IDC_ID      101
#define IDC_SERVER  102
#define IDC_START   103
#define IDC_STATUS  104
#define IDC_BANNER  105
#define TIMER_MINIMIZE 1

// ---------------------------------------------------------------- shared state
static Mutex g_qlock;
static std::deque<std::string> g_queue;     // JSON lines waiting to be sent
static HANDLE g_qevent = NULL;              // signalled when something is queued
static HANDLE g_sender_done = NULL;
static volatile LONG g_stop = 0;
static volatile LONG g_disc_stop = 0;
static HWND g_hwnd = NULL;
static std::string g_sid, g_host;
static int g_port = TCP_PORT;

static bool stopping() { return g_stop != 0; }

static void sleep_ms(DWORD ms) {
    for (DWORD t = 0; t < ms && !stopping(); t += 200) Sleep(200);
}

static void push(const std::string& line) {
    {
        Guard g(g_qlock);
        if (g_queue.size() < MAX_QUEUE) g_queue.push_back(line);
    }
    SetEvent(g_qevent);
}

static void post_status(const std::wstring& text, COLORREF color) {
    PostMessageW(g_hwnd, WM_APP_STATUS, (WPARAM)color, (LPARAM) new std::wstring(text));
}

// ---------------------------------------------------------------- websites (DNS)
static std::map<std::string, double> g_last_report;

static void report_domain(std::string name) {
    name = lower(trim(name));
    while (!name.empty() && name[name.size() - 1] == '.') name.erase(name.size() - 1);
    if (name.find('.') == std::string::npos || name.find(' ') != std::string::npos ||
        ends_with(name, ".arpa"))
        return;
    double t = unix_now();
    std::map<std::string, double>::iterator it = g_last_report.find(name);
    if (it != g_last_report.end() && t - it->second < REPORT_AGAIN_SEC) return;
    g_last_report[name] = t;
    push(JsonOut().str("type", "dns").str("domain", name).num("ts", t).line());
}

static const std::wstring DNS_LOG = L"Microsoft-Windows-DNS-Client/Operational";

// Extracts (EventRecordID, QueryName) pairs from `wevtutil qe ... /f:xml` output.
static std::vector<std::pair<long long, std::string> > parse_dns_events(const std::string& out) {
    std::vector<std::pair<long long, std::string> > res;
    size_t pos = 0;
    while ((pos = out.find("<Event ", pos)) != std::string::npos) {
        size_t end = out.find("<Event ", pos + 7);
        std::string chunk = out.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
        pos = end == std::string::npos ? out.size() : end;
        size_t a = chunk.find("<EventRecordID>");
        if (a == std::string::npos) continue;
        long long rid = strtoll(chunk.c_str() + a + 15, NULL, 10);
        std::string name;
        size_t q = chunk.find("Name='QueryName'>");
        if (q == std::string::npos) q = chunk.find("Name=\"QueryName\">");
        if (q != std::string::npos) {
            q += 17;
            size_t e = chunk.find('<', q);
            if (e != std::string::npos) name = chunk.substr(q, e - q);
        }
        res.push_back(std::make_pair(rid, name));
    }
    return res;
}

// Parses `ipconfig /displaydns`: each entry is a name followed by a line of dashes.
static std::set<std::string> read_dns_cache(const std::string& text) {
    std::vector<std::string> lines;
    size_t st = 0;
    while (st <= text.size()) {
        size_t e = text.find('\n', st);
        if (e == std::string::npos) e = text.size();
        lines.push_back(trim(text.substr(st, e - st)));
        st = e + 1;
    }
    std::set<std::string> names;
    for (size_t i = 0; i + 1 < lines.size(); ++i) {
        const std::string& nx = lines[i + 1];
        if (!lines[i].empty() && nx.size() >= 5 && nx.find_first_not_of('-') == std::string::npos) {
            std::string n = lower(lines[i]);
            if (n.find('.') != std::string::npos && n.find(' ') == std::string::npos) names.insert(n);
        }
    }
    return names;
}

static void dns_monitor() {
    // Method 1 (works for normal users): the DNS-Client event log, which an admin
    // switches on once per PC with client_setup.bat.
    std::string gl = run_capture(L"wevtutil gl " + DNS_LOG);
    if (gl.find("enabled: true") != std::string::npos) {
        std::vector<std::pair<long long, std::string> > ev =
            parse_dns_events(run_capture(L"wevtutil qe " + DNS_LOG + L" /c:1 /rd:true /f:xml"));
        long long last = ev.empty() ? 0 : ev[0].first;
        while (!stopping()) {
            std::wstring q = L"wevtutil qe " + DNS_LOG +
                L" \"/q:*[System[(EventID=3006) and (EventRecordID>" +
                from_utf8(std::to_string(last)) + L")]]\" /f:xml";
            ev = parse_dns_events(run_capture(q));
            for (size_t i = 0; i < ev.size(); ++i) {
                if (ev[i].first > last) last = ev[i].first;
                if (!ev[i].second.empty()) report_domain(ev[i].second);
            }
            sleep_ms(DNS_POLL_MS);
        }
        return;
    }
    // Method 2: the DNS cache (needs admin on newer Windows 11).
    run_capture(L"ipconfig /flushdns");
    std::string out = run_capture(L"ipconfig /displaydns");
    if (lower(out).find("elevation") != std::string::npos) {
        push(JsonOut().str("type", "notice")
             .str("text", "Website (DNS) logging is NOT enabled on this PC. Only window titles "
                          "are captured. Run client_setup.bat as administrator once on this PC to fix.")
             .num("ts", unix_now()).line());
        return;
    }
    std::set<std::string> prev = read_dns_cache(out);
    for (std::set<std::string>::iterator it = prev.begin(); it != prev.end(); ++it)
        g_last_report[*it] = unix_now();
    while (!stopping()) {
        std::set<std::string> cur = read_dns_cache(run_capture(L"ipconfig /displaydns"));
        for (std::set<std::string>::iterator it = cur.begin(); it != cur.end(); ++it)
            if (!prev.count(*it)) report_domain(*it);
        prev.swap(cur);
        sleep_ms(DNS_POLL_MS);
    }
}

// ---------------------------------------------------------------- windows
typedef BOOL(WINAPI* QueryImageNameFn)(HANDLE, DWORD, LPWSTR, PDWORD);

static void window_info(HWND h, std::wstring& title, std::wstring& proc) {
    static QueryImageNameFn query = (QueryImageNameFn)(void*)
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "QueryFullProcessImageNameW");
    int n = GetWindowTextLengthW(h);
    std::vector<wchar_t> buf(n + 2, 0);
    GetWindowTextW(h, &buf[0], n + 1);
    title = &buf[0];
    proc.clear();
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    HANDLE hp = OpenProcess(0x1000 /* PROCESS_QUERY_LIMITED_INFORMATION */, FALSE, pid);
    if (hp) {
        wchar_t path[1024];
        DWORD size = 1024;
        if (query && query(hp, 0, path, &size)) {
            std::wstring p(path, size);
            size_t k = p.find_last_of(L"\\/");
            proc = k == std::wstring::npos ? p : p.substr(k + 1);
        }
        CloseHandle(hp);
    }
}

static void send_window(const std::wstring& title, const std::wstring& proc, bool startup) {
    JsonOut j;
    j.str("type", "window").str("title", to_utf8(title)).str("proc", to_utf8(proc));
    if (startup) j.boolean("startup", true);
    push(j.num("ts", unix_now()).line());
}

static BOOL CALLBACK enum_windows_cb(HWND h, LPARAM) {
    if (IsWindowVisible(h) && GetWindowTextLengthW(h) > 0 && h != g_hwnd) {
        std::wstring t, p;
        window_info(h, t, p);
        if (t != L"Program Manager" && t != L"Settings" && t != L"Windows Input Experience")
            send_window(t, p, true);
    }
    return TRUE;
}

static void window_monitor() {
    EnumWindows(enum_windows_cb, 0);
    std::wstring last_t, last_p;
    while (!stopping()) {
        HWND h = GetForegroundWindow();
        if (h) {
            std::wstring t, p;
            window_info(h, t, p);
            if (!t.empty() && (t != last_t || p != last_p)) {
                last_t = t;
                last_p = p;
                send_window(t, p, false);
            }
        }
        sleep_ms(WINDOW_POLL_MS);
    }
}

// ---------------------------------------------------------------- network
static SOCKET connect_to(const std::string& host, int port, int timeout_ms) {
    addrinfo hints;
    ZeroMemory(&hints, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = NULL;
    if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0) return INVALID_SOCKET;
    SOCKET s = INVALID_SOCKET;
    for (addrinfo* p = res; p; p = p->ai_next) {
        s = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (s == INVALID_SOCKET) continue;
        u_long nb = 1;
        ioctlsocket(s, FIONBIO, &nb);
        connect(s, p->ai_addr, (int)p->ai_addrlen);
        fd_set w, e;
        FD_ZERO(&w); FD_SET(s, &w);
        FD_ZERO(&e); FD_SET(s, &e);
        timeval tv = { timeout_ms / 1000, (timeout_ms % 1000) * 1000 };
        if (select(0, NULL, &w, &e, &tv) > 0 && FD_ISSET(s, &w)) {
            nb = 0;
            ioctlsocket(s, FIONBIO, &nb);
            break;
        }
        closesocket(s);
        s = INVALID_SOCKET;
    }
    freeaddrinfo(res);
    return s;
}

static std::string env(const wchar_t* name) {
    wchar_t b[256];
    DWORD n = GetEnvironmentVariableW(name, b, 256);
    return n && n < 256 ? to_utf8(std::wstring(b, n)) : std::string();
}

static std::string hello_line() {
    wchar_t pc[256];
    DWORD n = 256;
    if (!GetComputerNameW(pc, &n)) n = 0;
    return JsonOut().str("type", "hello").str("id", g_sid).str("pc", to_utf8(std::wstring(pc, n)))
        .str("user", env(L"USERNAME")).str("ver", VERSION).num("ts", unix_now()).line();
}

static void sender() {
    std::deque<std::string> pending;
    const COLORREF ORANGE = RGB(200, 120, 0), RED = RGB(190, 0, 0), GREEN = RGB(0, 140, 0);
    while (!stopping()) {
        post_status(L"Connecting to session...", ORANGE);
        SOCKET s = connect_to(g_host, g_port, 5000);
        if (s == INVALID_SOCKET) {
            post_status(L"Cannot reach session - retrying...", RED);
            sleep_ms(3000);
            continue;
        }
        DWORD to = 15000;
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char*)&to, sizeof to);
        BOOL ka = TRUE;
        setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, (const char*)&ka, sizeof ka);
        bool ok = send_all(s, hello_line());
        if (ok) post_status(L"Connected to exam session", GREEN);
        DWORD last_hb = GetTickCount();
        bool first_hb = true;
        while (ok && !stopping()) {
            {
                Guard g(g_qlock);
                while (!g_queue.empty()) {
                    pending.push_back(g_queue.front());
                    g_queue.pop_front();
                }
            }
            while (pending.size() > MAX_QUEUE) pending.pop_front();
            while (ok && !pending.empty()) {
                if (send_all(s, pending.front())) pending.pop_front();
                else ok = false;
            }
            if (ok && (first_hb || GetTickCount() - last_hb >= HEARTBEAT_MS)) {
                ok = send_all(s, JsonOut().str("type", "hb").num("ts", unix_now()).line());
                last_hb = GetTickCount();
                first_hb = false;
            }
            if (ok) WaitForSingleObject(g_qevent, 1000);
        }
        if (stopping()) {
            if (ok) send_all(s, JsonOut().str("type", "bye").num("ts", unix_now()).line());
            shutdown(s, SD_SEND);
            closesocket(s);
            break;
        }
        closesocket(s);
        post_status(L"Connection lost - reconnecting...", RED);
        sleep_ms(3000);
    }
    SetEvent(g_sender_done);
}

// Listens for the faculty console's UDP announcement.
static void discover() {
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return;
    sockaddr_in a;
    ZeroMemory(&a, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(UDP_PORT);
    a.sin_addr.s_addr = INADDR_ANY;
    if (bind(s, (sockaddr*)&a, sizeof a) != 0) { closesocket(s); return; }
    DWORD to = 1000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&to, sizeof to);
    while (!g_disc_stop) {
        char buf[2048];
        sockaddr_in from;
        int fl = sizeof from;
        int r = recvfrom(s, buf, sizeof buf - 1, 0, (sockaddr*)&from, &fl);
        if (r <= 0) continue;
        buf[r] = 0;
        JsonObj o;
        if (json_parse_flat(buf, o) && jget(o, "svc") == "atrium") {
            std::string port = jget(o, "port");
            std::string addr = std::string(inet_ntoa(from.sin_addr)) + ":" + (port.empty() ? "50510" : port);
            std::string nm = jget(o, "name");
            if (nm.empty()) nm = inet_ntoa(from.sin_addr);
            PostMessageW(g_hwnd, WM_APP_FOUND, 0,
                         (LPARAM) new std::pair<std::wstring, std::string>(from_utf8(nm), addr));
        }
    }
    closesocket(s);
}

static bool parse_server(const std::string& text, std::string& host, int& port) {
    std::string t = trim(text);
    size_t k = t.rfind(':');
    host = trim(k == std::string::npos ? t : t.substr(0, k));
    port = k == std::string::npos ? TCP_PORT : atoi(t.c_str() + k + 1);
    return !host.empty() && port > 0 && port < 65536;
}

// ---------------------------------------------------------------- GUI
static HFONT g_font_big, g_font, g_font_small, g_font_bold;
static HWND g_status = NULL, g_banner = NULL;
static COLORREF g_status_color = RGB(120, 120, 120);
static bool g_started = false;
static std::map<std::wstring, std::string> g_faculties;

static HWND mk(const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h,
               int id, HFONT f) {
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, g_hwnd,
                             (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)f, TRUE);
    return c;
}

static std::wstring get_text(int id) {
    HWND c = GetDlgItem(g_hwnd, id);
    int n = GetWindowTextLengthW(c);
    std::vector<wchar_t> b(n + 2, 0);
    GetWindowTextW(c, &b[0], n + 1);
    return &b[0];
}

static void build_login(const std::wstring& server_arg) {
    mk(L"STATIC", L"Exam Session", SS_CENTER, 20, 12, 400, 32, 0, g_font_big);
    mk(L"STATIC", L"Student ID:", 0, 20, 52, 400, 20, 0, g_font);
    HWND id = mk(L"EDIT", L"", WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL, 20, 74, 400, 30, IDC_ID, g_font_big);
    mk(L"STATIC", L"Session (choose yours):", 0, 20, 112, 400, 18, 0, g_font_small);
    HWND combo = mk(L"COMBOBOX", L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWN | CBS_AUTOHSCROLL,
                    20, 132, 400, 180, IDC_SERVER, g_font);
    if (!server_arg.empty()) SetWindowTextW(combo, server_arg.c_str());
    mk(L"BUTTON", L"Join Session", WS_TABSTOP | BS_DEFPUSHBUTTON, 20, 168, 400, 36, IDC_START, g_font_bold);
    g_status = mk(L"STATIC", server_arg.empty() ? L"Searching for sessions..." : L"", SS_CENTER,
                  20, 212, 400, 20, IDC_STATUS, g_font_small);
    SetFocus(id);
}

static void start_monitoring() {
    std::wstring sid = get_text(IDC_ID), srv = get_text(IDC_SERVER);
    std::string sid8 = trim(to_utf8(sid));
    std::string srv8 = trim(to_utf8(srv));
    std::map<std::wstring, std::string>::iterator mi = g_faculties.find(srv);
    if (mi != g_faculties.end()) srv8 = mi->second;
    if (sid8.empty()) {
        MessageBoxW(g_hwnd, L"Please enter your Student ID.", L"Exam Session", MB_ICONWARNING);
        return;
    }
    if (srv8.empty()) {
        MessageBoxW(g_hwnd, L"No session selected yet.\nWait a moment, or type the address shown on the console.",
                    L"Exam Session", MB_ICONWARNING);
        return;
    }
    if (!parse_server(srv8, g_host, g_port)) {
        MessageBoxW(g_hwnd, L"Session address is not valid.", L"Exam Session", MB_ICONWARNING);
        return;
    }
    std::wstring q = L"Your Student ID is:\n\n" + from_utf8(sid8) + L"\n\nIs this correct?";
    if (MessageBoxW(g_hwnd, q.c_str(), L"Exam Session", MB_YESNO | MB_ICONQUESTION) != IDYES) return;

    g_sid = cut(sid8, 40);
    g_started = true;
    InterlockedExchange(&g_disc_stop, 1);
    HWND child;
    while ((child = GetWindow(g_hwnd, GW_CHILD)) != NULL) DestroyWindow(child);

    g_banner = mk(L"STATIC", L"Exam session active", SS_CENTER, 20, 14, 400, 32, IDC_BANNER, g_font_big);
    mk(L"STATIC", (L"Student ID:  " + from_utf8(g_sid)).c_str(), SS_CENTER, 20, 56, 400, 30, 0, g_font_big);
    mk(L"STATIC", L"Connected to the exam session.\nKeep this window open until the test ends.\n"
                  L"You can minimize it.", SS_CENTER, 20, 98, 400, 60, 0, g_font_small);
    g_status = mk(L"STATIC", L"", SS_CENTER, 20, 175, 400, 24, IDC_STATUS, g_font_bold);

    spawn(dns_monitor);
    spawn(window_monitor);
    spawn(sender);
    SetTimer(g_hwnd, TIMER_MINIMIZE, 1500, NULL);
}

static LRESULT CALLBACK wnd_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
        case WM_COMMAND:
            if (!g_started && (LOWORD(wp) == IDC_START || LOWORD(wp) == IDOK)) start_monitoring();
            return 0;
        case WM_APP_STATUS: {
            std::wstring* t = (std::wstring*)lp;
            g_status_color = (COLORREF)wp;
            if (g_status) SetWindowTextW(g_status, t->c_str());
            delete t;
            return 0;
        }
        case WM_APP_FOUND: {
            std::pair<std::wstring, std::string>* f = (std::pair<std::wstring, std::string>*)lp;
            if (!g_started) {
                std::wstring label = f->first + L"   (" + from_utf8(f->second) + L")";
                HWND combo = GetDlgItem(h, IDC_SERVER);
                if (g_faculties.find(label) == g_faculties.end()) {
                    g_faculties[label] = f->second;
                    SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)label.c_str());
                    if (get_text(IDC_SERVER).empty()) SetWindowTextW(combo, label.c_str());
                    g_status_color = RGB(0, 140, 0);
                    SetWindowTextW(g_status, g_faculties.size() > 1 ?
                                   L"Sessions found - pick yours." : L"Session found.");
                }
            }
            delete f;
            return 0;
        }
        case WM_TIMER:
            if (wp == TIMER_MINIMIZE) {
                KillTimer(h, TIMER_MINIMIZE);
                ShowWindow(h, SW_MINIMIZE);
            }
            return 0;
        case WM_CTLCOLORSTATIC: {
            HDC dc = (HDC)wp;
            SetBkMode(dc, TRANSPARENT);
            if ((HWND)lp == g_status) SetTextColor(dc, g_status_color);
            else if ((HWND)lp == g_banner) SetTextColor(dc, RGB(31, 111, 235));
            return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
        }
        case WM_CLOSE:
            if (!g_started) {
                InterlockedExchange(&g_disc_stop, 1);
                DestroyWindow(h);
            } else if (MessageBoxW(h, L"Closing will disconnect you from the exam session and notify\n"
                                      L"your instructor.\n\nOnly close this when the test is over.\n\nClose now?",
                                   L"Exam Session", MB_YESNO | MB_ICONWARNING) == IDYES) {
                InterlockedExchange(&g_stop, 1);
                SetEvent(g_qevent);
                WaitForSingleObject(g_sender_done, 2500);
                DestroyWindow(h);
            }
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR, int show) {
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    g_qevent = CreateEventW(NULL, FALSE, FALSE, NULL);
    g_sender_done = CreateEventW(NULL, TRUE, FALSE, NULL);

    std::wstring server_arg;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; argv && i + 1 < argc; ++i)
        if (std::wstring(argv[i]) == L"--server") server_arg = argv[i + 1];
    if (argv) LocalFree(argv);

    g_font_big = make_font(22, true);
    g_font = make_font(15);
    g_font_small = make_font(13);
    g_font_bold = make_font(15, true);

    WNDCLASSW wc;
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon = LoadIcon(NULL, IDI_SHIELD);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"AtriumClient";
    RegisterClassW(&wc);

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT r = { 0, 0, 440, 245 };
    AdjustWindowRect(&r, style, FALSE);
    g_hwnd = CreateWindowExW(0, wc.lpszClassName, L"Exam Session", style, CW_USEDEFAULT, CW_USEDEFAULT,
                             r.right - r.left, r.bottom - r.top, NULL, NULL, inst, NULL);
    build_login(server_arg);
    spawn(discover);
    ShowWindow(g_hwnd, show);
    UpdateWindow(g_hwnd);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (!IsDialogMessageW(g_hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    WSACleanup();
    return 0;
}
