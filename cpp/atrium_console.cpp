// Atrium Console (C++)
// Shows which students are connected and a live feed of every website and window
// each student PC opens. Everything is saved to logs\session_<date>.csv.
//
// Build (MinGW / Code::Blocks / Dev-C++):
//   g++ -std=c++11 -O2 -static -mwindows atrium_console.cpp  -o AtriumConsole.exe -lws2_32 -lcomctl32 -lshell32
// Build (Visual Studio Developer Prompt):
//   cl /EHsc /O2 atrium_console.cpp /link /SUBSYSTEM:WINDOWS
#include "atrium_common.h"
#include <commctrl.h>

#ifndef LVS_EX_DOUBLEBUFFER
#define LVS_EX_DOUBLEBUFFER 0x00010000
#endif

using namespace lw;

static const double HB_TIMEOUT = 15;  // seconds without heartbeat -> "Not responding"

#define WM_APP_NET (WM_APP + 1)
enum {
    IDC_HEADER = 200, IDC_COUNT, IDC_STU_LABEL, IDC_STUDENTS, IDC_SHOW_ALL, IDC_FEED_LABEL,
    IDC_AUTOSCROLL, IDC_ONLY_ALERTS, IDC_SHOW_WINDOWS, IDC_HIDE_NOISE, IDC_SEARCH_LABEL, IDC_SEARCH,
    IDC_RELOAD, IDC_OPEN_LOGS, IDC_FEED, IDC_STATUSBAR
};
#define TIMER_CHECK 1

static const char* DEFAULT_WATCH =
    "# Atrium watchlist: anything containing one of these words is shown in RED.\n"
    "# One entry per line. Edit freely, then press Reload lists.\n"
    "# AI tools\nchatgpt\nopenai\nchat.com\ngemini\nbard.google\nclaude.ai\nanthropic\ncopilot\n"
    "perplexity\ndeepseek\npoe.com\nblackbox\nphind\ngrok\ncharacter.ai\nhuggingface\n"
    "# Code / answers\ngithub\ngitlab\nstackoverflow\nstackexchange\ngeeksforgeeks\nw3schools\n"
    "programiz\ntutorialspoint\nleetcode\nchegg\nquora\nbrainly\npastebin\ncodeshare\nreplit\n"
    "# File sharing / messaging\ndrive.google\ndocs.google\ndropbox\nonedrive\nwetransfer\nmega.nz\n"
    "facebook\nmessenger\nwhatsapp\ntelegram\ndiscord\ninstagram\nmail.google\ngmail\noutlook\n"
    "# Remote control\nanydesk\nteamviewer\nrustdesk\nultraviewer\n";

static const char* DEFAULT_IGNORE =
    "# Atrium ignore list: background domains hidden when \"Hide background traffic\"\n"
    "# is ticked (still saved in the log). A domain matches if it equals an entry or\n"
    "# ends with \".entry\".\n"
    "microsoft.com\nwindows.com\nwindowsupdate.com\nmsftconnecttest.com\nmsftncsi.com\nmsedge.net\n"
    "microsoftonline.com\noffice.net\nazureedge.net\nazurefd.net\ntrafficmanager.net\nakamaiedge.net\n"
    "akamai.net\nakadns.net\nedgekey.net\nedgesuite.net\ndigicert.com\nverisign.com\nglobalsign.com\n"
    "sectigo.com\nletsencrypt.org\ngvt1.com\ngvt2.com\ngstatic.com\ngoogleapis.com\n"
    "googleusercontent.com\ndoubleclick.net\ngoogle-analytics.com\ngoogletagmanager.com\n"
    "googlesyndication.com\ncloudflare.com\ncloudflare-dns.com\nnvidia.com\nadobe.io\nlocal\nlan\n"
    "localhost\n";

// ---------------------------------------------------------------- data
struct Student {
    std::string sid, pc, user, ip, status;
    long token;
    double since, last;
    std::set<std::string> sites;
    int alerts;
    Student() : token(0), since(0), last(0), alerts(0) {}
};

struct Event {
    double ts;
    std::string sid, kind, detail;
    bool alert, noise;
};

struct NetItem {
    bool closed, bye;
    long token;
    std::string sid, ip;
    JsonObj msg;
};

static std::map<std::string, Student> g_students;
static std::vector<std::string> g_order;   // student list order
static std::vector<Event> g_events;
static std::vector<int> g_view;            // indices of g_events shown in the feed
static std::string g_selected;
static std::vector<std::string> g_watch, g_ignore;

static Mutex g_nlock;
static std::deque<NetItem> g_net;
static volatile LONG g_net_posted = 0;
static volatile LONG g_token_seq = 0;

static HWND g_hwnd, g_students_lv, g_feed_lv;
static FILE* g_log = NULL;
static std::wstring g_log_path;
static HFONT g_font, g_font_bold, g_font_title;
static HBRUSH g_dark;
static DWORD g_last_beep = 0;
static std::string g_station;

// ---------------------------------------------------------------- lists / log
static std::vector<std::string> load_list(const wchar_t* name, const char* deflt) {
    std::wstring path = app_dir() + L"\\" + name;
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) {
        f = _wfopen(path.c_str(), L"wb");
        if (f) { fputs(deflt, f); fclose(f); }
        f = _wfopen(path.c_str(), L"rb");
    }
    std::string text;
    if (f) {
        char b[4096];
        size_t n;
        while ((n = fread(b, 1, sizeof b, f)) > 0) text.append(b, n);
        fclose(f);
    } else {
        text = deflt;
    }
    if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.erase(0, 3);
    std::vector<std::string> out;
    size_t st = 0;
    while (st < text.size()) {
        size_t e = text.find('\n', st);
        if (e == std::string::npos) e = text.size();
        std::string l = lower(trim(text.substr(st, e - st)));
        if (!l.empty() && l[0] != '#') out.push_back(l);
        st = e + 1;
    }
    return out;
}

static std::string station_name() {
    std::wstring path = app_dir() + L"\\station.txt";
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (f) {
        char b[160];
        size_t n = fread(b, 1, sizeof b - 1, f);
        fclose(f);
        b[n] = 0;
        std::string v(b);
        if (v.compare(0, 3, "\xEF\xBB\xBF") == 0) v.erase(0, 3);
        v = trim(v);
        if (!v.empty()) return cut(v, 40);
    }
    wchar_t pc[256];
    DWORD cn = 256;
    if (GetComputerNameW(pc, &cn)) return to_utf8(std::wstring(pc, cn));
    return "Console";
}

static std::string csv(const std::string& s) {
    std::string o = "\"";
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '"') o += "\"\"";
        else if (s[i] != '\r' && s[i] != '\n') o += s[i];
    }
    return o + "\"";
}

static void open_log() {
    std::wstring dir = app_dir() + L"\\logs";
    CreateDirectoryW(dir.c_str(), NULL);
    g_log_path = dir + L"\\session_" + from_utf8(fmt_time(unix_now(), "%Y-%m-%d_%H-%M-%S")) + L".csv";
    g_log = _wfopen(g_log_path.c_str(), L"wb");
    if (g_log) {
        fputs("\xEF\xBB\xBF" "time,student_id,pc,ip,type,detail,flag\r\n", g_log);
        fflush(g_log);
    }
}

// ---------------------------------------------------------------- matching / filtering
static bool is_noise(const std::string& d) {
    for (size_t i = 0; i < g_ignore.size(); ++i)
        if (d == g_ignore[i] || ends_with(d, "." + g_ignore[i])) return true;
    return false;
}

static std::string watch_hit(const std::string& text) {
    std::string t = lower(text);
    for (size_t i = 0; i < g_watch.size(); ++i)
        if (t.find(g_watch[i]) != std::string::npos) return g_watch[i];
    return "";
}

static bool checked(int id) { return IsDlgButtonChecked(g_hwnd, id) == BST_CHECKED; }

static std::string search_text() {
    HWND c = GetDlgItem(g_hwnd, IDC_SEARCH);
    int n = GetWindowTextLengthW(c);
    std::vector<wchar_t> b(n + 2, 0);
    GetWindowTextW(c, &b[0], n + 1);
    return lower(trim(to_utf8(&b[0])));
}

static bool passes(const Event& ev, const std::string& q) {
    if (!g_selected.empty() && ev.sid != g_selected) return false;
    if (checked(IDC_ONLY_ALERTS) && !ev.alert) return false;
    if (checked(IDC_HIDE_NOISE) && ev.noise) return false;
    if (!checked(IDC_SHOW_WINDOWS) && ev.kind == "WINDOW") return false;
    if (!q.empty() && lower(ev.detail).find(q) == std::string::npos &&
        lower(ev.sid).find(q) == std::string::npos)
        return false;
    return true;
}

// ---------------------------------------------------------------- views
static void scroll_feed_end() {
    if (checked(IDC_AUTOSCROLL) && !g_view.empty()) ListView_EnsureVisible(g_feed_lv, (int)g_view.size() - 1, FALSE);
}

static void refresh_feed() {
    std::string q = search_text();
    g_view.clear();
    for (size_t i = 0; i < g_events.size(); ++i)
        if (passes(g_events[i], q)) g_view.push_back((int)i);
    ListView_SetItemCountEx(g_feed_lv, (int)g_view.size(), 0);
    InvalidateRect(g_feed_lv, NULL, TRUE);
    scroll_feed_end();
    std::wstring t = g_selected.empty() ? L"Live activity: all students" : L"Live activity: " + from_utf8(g_selected);
    SetDlgItemTextW(g_hwnd, IDC_FEED_LABEL, t.c_str());
}

static void refresh_students() {
    ListView_SetItemCountEx(g_students_lv, (int)g_order.size(), LVSICF_NOSCROLL);
    InvalidateRect(g_students_lv, NULL, TRUE);
    int on = 0, flagged = 0;
    for (std::map<std::string, Student>::iterator it = g_students.begin(); it != g_students.end(); ++it) {
        if (it->second.status == "Connected") ++on;
        if (it->second.alerts) ++flagged;
    }
    std::string t = "Connected: " + std::to_string(on) + " / " + std::to_string(g_students.size()) +
                    "      Flagged: " + std::to_string(flagged);
    SetDlgItemTextW(g_hwnd, IDC_COUNT, from_utf8(t).c_str());
}

static void add_event(const std::string& sid, const std::string& kind, const std::string& detail,
                      bool alert = false, bool noise = false) {
    Event ev;
    ev.ts = unix_now();
    ev.sid = sid;
    ev.kind = kind;
    ev.detail = detail;
    ev.alert = alert;
    ev.noise = noise;
    g_events.push_back(ev);
    std::map<std::string, Student>::iterator st = g_students.find(sid);
    if (g_log) {
        std::string line = csv(fmt_time(ev.ts, "%Y-%m-%d %H:%M:%S")) + "," + csv(sid) + "," +
            csv(st != g_students.end() ? st->second.pc : "") + "," +
            csv(st != g_students.end() ? st->second.ip : "") + "," + csv(kind) + "," + csv(detail) + "," +
            csv(alert ? "ALERT" : "") + "\r\n";
        fputs(line.c_str(), g_log);
        fflush(g_log);
    }
    if (alert && st != g_students.end()) {
        st->second.alerts++;
        if (GetTickCount() - g_last_beep > 1000) {
            MessageBeep(MB_ICONEXCLAMATION);
            g_last_beep = GetTickCount();
        }
    }
    if (passes(ev, search_text())) g_view.push_back((int)g_events.size() - 1);
}

// ---------------------------------------------------------------- message handling
static void handle(NetItem& it) {
    const std::string& sid = it.sid;
    double now = unix_now();
    if (it.closed) {
        std::map<std::string, Student>::iterator s = g_students.find(sid);
        if (s != g_students.end() && s->second.token == it.token) {
            s->second.token = 0;
            if (it.bye) {
                s->second.status = "Closed app";
            } else {
                s->second.status = "Connection lost";
                add_event(sid, "DISCONNECT", "Connection lost (app killed, PC restarted, or network cable removed)", true);
            }
        }
        return;
    }
    std::string t = jget(it.msg, "type");
    if (t == "hello") {
        std::map<std::string, Student>::iterator s = g_students.find(sid);
        bool reconnect = s != g_students.end();
        std::string pc = cut(jget(it.msg, "pc"), 40), user = cut(jget(it.msg, "user"), 40);
        if (reconnect && s->second.token != 0 && s->second.ip != it.ip)
            add_event(sid, "ALERT", "Same Student ID also logged in from another PC (" + pc + " " + it.ip +
                      "); previously " + s->second.pc + " " + s->second.ip, true);
        if (!reconnect) {
            Student ns;
            ns.sid = sid;
            ns.since = now;
            g_students[sid] = ns;
            g_order.push_back(sid);
        }
        Student& st = g_students[sid];
        st.token = it.token;
        st.ip = it.ip;
        st.pc = pc;
        st.user = user;
        st.status = "Connected";
        st.last = now;
        add_event(sid, "CONNECT", std::string(reconnect ? "Reconnected" : "Logged in") + " from " + pc +
                  " (" + it.ip + "), Windows user '" + user + "'");
        return;
    }

    std::map<std::string, Student>::iterator s = g_students.find(sid);
    if (s == g_students.end() || s->second.token != it.token) return;
    Student& st = s->second;
    st.last = now;
    if (st.status != "Connected") st.status = "Connected";

    if (t == "dns") {
        std::string d = cut(jget(it.msg, "domain"), 255);
        bool noise = is_noise(d);
        std::string hit = watch_hit(d);
        if (!noise) st.sites.insert(d);
        add_event(sid, "SITE", d + (hit.empty() ? "" : "    <-- matches '" + hit + "'"), !hit.empty(),
                  noise && hit.empty());
    } else if (t == "window") {
        std::string title = cut(jget(it.msg, "title"), 300), proc = cut(jget(it.msg, "proc"), 60);
        std::string hit = watch_hit(title);
        if (hit.empty()) hit = watch_hit(proc);
        std::string prefix = jtrue(it.msg, "startup") ? "(already open at login) " : "";
        add_event(sid, "WINDOW", prefix + title + "   [" + proc + "]" +
                  (hit.empty() ? "" : "    <-- matches '" + hit + "'"), !hit.empty());
    } else if (t == "url") {   // sent by the Python student agent (browser history)
        std::string url = cut(jget(it.msg, "url"), 500), title = cut(jget(it.msg, "title"), 200);
        std::string hit = watch_hit(url);
        if (hit.empty()) hit = watch_hit(title);
        std::string v = jget(it.msg, "visit");
        std::string at = v.empty() ? "" : fmt_time(atof(v.c_str()), "%H:%M:%S");
        add_event(sid, "URL", url + "   \"" + title + "\"   [" + jget(it.msg, "browser") + " " + at + "]" +
                  (hit.empty() ? "" : "    <-- matches '" + hit + "'"), !hit.empty());
    } else if (t == "notice") {
        add_event(sid, "WARNING", cut(jget(it.msg, "text"), 300), true);
    } else if (t == "bye") {
        add_event(sid, "DISCONNECT", "Student closed the exam session app", true);
    }
}

static void drain_net() {
    InterlockedExchange(&g_net_posted, 0);
    std::deque<NetItem> items;
    {
        Guard g(g_nlock);
        items.swap(g_net);
    }
    if (items.empty()) return;
    size_t before = g_view.size();
    for (size_t i = 0; i < items.size(); ++i) handle(items[i]);
    if (g_view.size() != before) {
        ListView_SetItemCountEx(g_feed_lv, (int)g_view.size(), LVSICF_NOSCROLL);
        scroll_feed_end();
    }
    refresh_students();
}

static void check_timeouts() {
    double now = unix_now();
    bool changed = false;
    size_t before = g_view.size();
    for (std::map<std::string, Student>::iterator it = g_students.begin(); it != g_students.end(); ++it) {
        Student& st = it->second;
        if (st.token != 0 && st.status == "Connected" && now - st.last > HB_TIMEOUT) {
            st.status = "Not responding";
            add_event(st.sid, "WARNING", "No heartbeat for 15 s (network problem or app frozen)", true);
            changed = true;
        }
    }
    if (changed) {
        if (g_view.size() != before) {
            ListView_SetItemCountEx(g_feed_lv, (int)g_view.size(), LVSICF_NOSCROLL);
            scroll_feed_end();
        }
        refresh_students();
    }
}

// ---------------------------------------------------------------- network threads
static void net_push(const NetItem& it) {
    {
        Guard g(g_nlock);
        g_net.push_back(it);
    }
    if (InterlockedExchange(&g_net_posted, 1) == 0) PostMessageW(g_hwnd, WM_APP_NET, 0, 0);
}

static void client_thread(SOCKET c, std::string ip) {
    long token = InterlockedIncrement(&g_token_seq);
    std::string sid, buf;
    bool bye = false;
    DWORD to = (DWORD)(HB_TIMEOUT * 4 * 1000);
    setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, (const char*)&to, sizeof to);
    char tmp[8192];
    for (;;) {
        int r = recv(c, tmp, sizeof tmp, 0);
        if (r <= 0) break;
        buf.append(tmp, r);
        size_t nl;
        while ((nl = buf.find('\n')) != std::string::npos) {
            std::string line = buf.substr(0, nl);
            buf.erase(0, nl + 1);
            JsonObj o;
            if (!json_parse_flat(line, o)) continue;
            std::string t = jget(o, "type");
            if (t == "hello") {
                sid = cut(trim(jget(o, "id")), 40);
                if (sid.empty()) sid = "?";
            }
            if (sid.empty()) continue;
            if (t == "bye") bye = true;
            NetItem it;
            it.closed = false;
            it.bye = false;
            it.token = token;
            it.sid = sid;
            it.ip = ip;
            it.msg.swap(o);
            net_push(it);
        }
        if (buf.size() > (1 << 20)) break;
    }
    closesocket(c);
    if (!sid.empty()) {
        NetItem it;
        it.closed = true;
        it.bye = bye;
        it.token = token;
        it.sid = sid;
        it.ip = ip;
        net_push(it);
    }
}

static SOCKET g_listen = INVALID_SOCKET;

static void accept_loop() {
    for (;;) {
        sockaddr_in a;
        int len = sizeof a;
        SOCKET c = accept(g_listen, (sockaddr*)&a, &len);
        if (c == INVALID_SOCKET) {
            if (WSAGetLastError() == WSAENOTSOCK) return;
            Sleep(100);
            continue;
        }
        std::string ip = inet_ntoa(a.sin_addr);
        spawn([c, ip]() { client_thread(c, ip); });
    }
}

static void broadcast_loop() {
    std::string payload = JsonOut().str("svc", "atrium").str("name", g_station).integer("port", TCP_PORT).line();
    payload.erase(payload.size() - 1);
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    BOOL yes = TRUE;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char*)&yes, sizeof yes);
    for (;;) {
        std::set<std::string> targets;
        targets.insert("255.255.255.255");
        std::vector<std::string> ips = local_ips();
        for (size_t i = 0; i < ips.size(); ++i) {
            size_t k = ips[i].rfind('.');
            if (k != std::string::npos) targets.insert(ips[i].substr(0, k) + ".255");
        }
        for (std::set<std::string>::iterator t = targets.begin(); t != targets.end(); ++t) {
            sockaddr_in a;
            ZeroMemory(&a, sizeof a);
            a.sin_family = AF_INET;
            a.sin_port = htons(UDP_PORT);
            a.sin_addr.s_addr = inet_addr(t->c_str());
            sendto(s, payload.data(), (int)payload.size(), 0, (sockaddr*)&a, sizeof a);
        }
        Sleep(2000);
    }
}

// ---------------------------------------------------------------- GUI
static HWND mk(DWORD ex, const wchar_t* cls, const wchar_t* text, DWORD style, int id, HFONT f) {
    HWND c = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_hwnd,
                             (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)f, TRUE);
    return c;
}

static void add_col(HWND lv, int i, const wchar_t* text, int w) {
    LVCOLUMNW c;
    ZeroMemory(&c, sizeof c);
    c.mask = LVCF_TEXT | LVCF_WIDTH;
    c.pszText = (LPWSTR)text;
    c.cx = w;
    ListView_InsertColumn(lv, i, &c);
}

static HWND make_list(int id, DWORD extra) {
    HWND lv = mk(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"", LVS_REPORT | LVS_OWNERDATA | LVS_SHOWSELALWAYS | extra, id, g_font);
    ListView_SetExtendedListViewStyle(lv, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_GRIDLINES);
    return lv;
}

static void build_ui() {
    std::vector<std::string> ips = local_ips();
    std::string addr;
    for (size_t i = 0; i < ips.size(); ++i) addr += (i ? ", " : "") + ips[i];
    if (addr.empty()) addr = "unknown";
    std::wstring hdr = from_utf8(g_station) + L"      Console address: " + from_utf8(addr) + L"   (port " +
                       from_utf8(std::to_string(TCP_PORT)) + L")";
    mk(0, L"STATIC", hdr.c_str(), SS_LEFT | SS_CENTERIMAGE, IDC_HEADER, g_font_title);
    mk(0, L"STATIC", L"", SS_RIGHT | SS_CENTERIMAGE, IDC_COUNT, g_font_title);

    mk(0, L"STATIC", L"Students (click one to filter the feed)", 0, IDC_STU_LABEL, g_font_bold);
    g_students_lv = make_list(IDC_STUDENTS, LVS_SINGLESEL);
    const wchar_t* sc[] = { L"Student ID", L"PC", L"IP", L"Status", L"Since", L"Sites", L"Alerts" };
    int sw[] = { 90, 82, 95, 105, 48, 42, 48 };
    for (int i = 0; i < 7; ++i) add_col(g_students_lv, i, sc[i], sw[i]);
    mk(0, L"BUTTON", L"Show all students", BS_PUSHBUTTON, IDC_SHOW_ALL, g_font);

    mk(0, L"STATIC", L"Live activity: all students", 0, IDC_FEED_LABEL, g_font_bold);
    mk(0, L"BUTTON", L"Auto-scroll", BS_AUTOCHECKBOX, IDC_AUTOSCROLL, g_font);
    mk(0, L"BUTTON", L"Only alerts", BS_AUTOCHECKBOX, IDC_ONLY_ALERTS, g_font);
    mk(0, L"BUTTON", L"Show windows", BS_AUTOCHECKBOX, IDC_SHOW_WINDOWS, g_font);
    mk(0, L"BUTTON", L"Hide background traffic", BS_AUTOCHECKBOX, IDC_HIDE_NOISE, g_font);
    CheckDlgButton(g_hwnd, IDC_AUTOSCROLL, BST_CHECKED);
    CheckDlgButton(g_hwnd, IDC_SHOW_WINDOWS, BST_CHECKED);
    CheckDlgButton(g_hwnd, IDC_HIDE_NOISE, BST_CHECKED);
    mk(0, L"STATIC", L"Search:", SS_CENTERIMAGE, IDC_SEARCH_LABEL, g_font);
    mk(WS_EX_CLIENTEDGE, L"EDIT", L"", ES_AUTOHSCROLL, IDC_SEARCH, g_font);
    mk(0, L"BUTTON", L"Reload lists", BS_PUSHBUTTON, IDC_RELOAD, g_font);
    mk(0, L"BUTTON", L"Open logs folder", BS_PUSHBUTTON, IDC_OPEN_LOGS, g_font);

    g_feed_lv = make_list(IDC_FEED, 0);
    const wchar_t* fc[] = { L"Time", L"Student ID", L"Type", L"Detail" };
    int fw[] = { 70, 95, 85, 900 };
    for (int i = 0; i < 4; ++i) add_col(g_feed_lv, i, fc[i], fw[i]);

    mk(0, L"STATIC", (L"Logging to " + g_log_path).c_str(), SS_LEFT | SS_CENTERIMAGE, IDC_STATUSBAR, g_font);
}

static void place(int id, int x, int y, int w, int h) {
    MoveWindow(GetDlgItem(g_hwnd, id), x, y, w, h, TRUE);
}

static void layout(int W, int H) {
    const int HDR = 40, M = 8;
    place(IDC_HEADER, 12, 0, W * 2 / 3, HDR);
    place(IDC_COUNT, W * 2 / 3, 0, W / 3 - 12, HDR);
    int lw = W * 40 / 100;
    if (lw < 420) lw = 420;
    int top = HDR + M, bottom = H - 26;
    place(IDC_STU_LABEL, M, top, lw, 20);
    place(IDC_STUDENTS, M, top + 22, lw, bottom - top - 22 - 34);
    place(IDC_SHOW_ALL, M, bottom - 30, lw, 28);
    int rx = M * 2 + lw, rw = W - rx - M;
    place(IDC_FEED_LABEL, rx, top, rw - 530, 20);
    place(IDC_HIDE_NOISE, rx + rw - 178, top, 178, 20);
    place(IDC_SHOW_WINDOWS, rx + rw - 305, top, 120, 20);
    place(IDC_ONLY_ALERTS, rx + rw - 412, top, 100, 20);
    place(IDC_AUTOSCROLL, rx + rw - 515, top, 96, 20);
    place(IDC_SEARCH_LABEL, rx, top + 24, 52, 24);
    place(IDC_SEARCH, rx + 54, top + 24, 260, 24);
    place(IDC_OPEN_LOGS, rx + rw - 130, top + 24, 130, 24);
    place(IDC_RELOAD, rx + rw - 240, top + 24, 105, 24);
    place(IDC_FEED, rx, top + 54, rw, bottom - top - 54 - 4);
    place(IDC_STATUSBAR, M, H - 24, W - 2 * M, 22);
}

static void set_disp_text(LVITEMW& item, const std::string& s) {
    std::wstring w = from_utf8(s);
    if (item.cchTextMax > 0) {
        size_t n = w.size() < (size_t)item.cchTextMax - 1 ? w.size() : (size_t)item.cchTextMax - 1;
        wmemcpy(item.pszText, w.c_str(), n);
        item.pszText[n] = 0;
    }
}

static LRESULT on_notify(NMHDR* nm) {
    if (nm->code == LVN_GETDISPINFOW) {
        NMLVDISPINFOW* di = (NMLVDISPINFOW*)nm;
        if (!(di->item.mask & LVIF_TEXT)) return 0;
        int row = di->item.iItem, col = di->item.iSubItem;
        if (nm->hwndFrom == g_feed_lv && row >= 0 && row < (int)g_view.size()) {
            const Event& e = g_events[g_view[row]];
            set_disp_text(di->item, col == 0 ? fmt_time(e.ts, "%H:%M:%S") : col == 1 ? e.sid :
                                    col == 2 ? e.kind : e.detail);
        } else if (nm->hwndFrom == g_students_lv && row >= 0 && row < (int)g_order.size()) {
            const Student& s = g_students[g_order[row]];
            std::string v;
            switch (col) {
                case 0: v = s.sid; break;
                case 1: v = s.pc; break;
                case 2: v = s.ip; break;
                case 3: v = s.status; break;
                case 4: v = fmt_time(s.since, "%H:%M"); break;
                case 5: v = std::to_string(s.sites.size()); break;
                default: v = std::to_string(s.alerts);
            }
            set_disp_text(di->item, v);
        }
        return 0;
    }
    if (nm->code == NM_CUSTOMDRAW && (nm->hwndFrom == g_feed_lv || nm->hwndFrom == g_students_lv)) {
        NMLVCUSTOMDRAW* cd = (NMLVCUSTOMDRAW*)nm;
        if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
        if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
            int row = (int)cd->nmcd.dwItemSpec;
            if (nm->hwndFrom == g_feed_lv && row < (int)g_view.size()) {
                const Event& e = g_events[g_view[row]];
                if (e.alert) { cd->clrTextBk = RGB(255, 179, 184); cd->clrText = RGB(88, 0, 10); }
                else if (e.noise) cd->clrText = RGB(150, 150, 150);
                else if (e.kind != "SITE" && e.kind != "WINDOW" && e.kind != "URL") cd->clrText = RGB(11, 83, 148);
            } else if (nm->hwndFrom == g_students_lv && row < (int)g_order.size()) {
                const Student& s = g_students[g_order[row]];
                if (s.alerts) cd->clrTextBk = RGB(255, 179, 184);
                else if (s.status == "Connected") cd->clrTextBk = RGB(223, 245, 225);
                else if (s.status == "Not responding") cd->clrTextBk = RGB(255, 243, 205);
                else cd->clrTextBk = RGB(248, 215, 218);
            }
            return CDRF_NEWFONT;
        }
        return CDRF_DODEFAULT;
    }
    if (nm->code == LVN_ITEMCHANGED && nm->hwndFrom == g_students_lv) {
        int idx = ListView_GetNextItem(g_students_lv, -1, LVNI_SELECTED);
        std::string sel = idx >= 0 && idx < (int)g_order.size() ? g_order[idx] : "";
        if (sel != g_selected) {
            g_selected = sel;
            refresh_feed();
        }
    }
    return 0;
}

static LRESULT CALLBACK wnd_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
        case WM_SIZE:
            layout(LOWORD(lp), HIWORD(lp));
            return 0;
        case WM_GETMINMAXINFO:
            ((MINMAXINFO*)lp)->ptMinTrackSize.x = 1000;
            ((MINMAXINFO*)lp)->ptMinTrackSize.y = 500;
            return 0;
        case WM_APP_NET:
            drain_net();
            return 0;
        case WM_TIMER:
            if (wp == TIMER_CHECK) check_timeouts();
            return 0;
        case WM_NOTIFY:
            return on_notify((NMHDR*)lp);
        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case IDC_AUTOSCROLL: case IDC_ONLY_ALERTS: case IDC_SHOW_WINDOWS: case IDC_HIDE_NOISE:
                    refresh_feed();
                    break;
                case IDC_SEARCH:
                    if (HIWORD(wp) == EN_CHANGE) refresh_feed();
                    break;
                case IDC_SHOW_ALL:
                    ListView_SetItemState(g_students_lv, -1, 0, LVIS_SELECTED);
                    g_selected.clear();
                    refresh_feed();
                    break;
                case IDC_RELOAD: {
                    g_watch = load_list(L"watchlist.txt", DEFAULT_WATCH);
                    g_ignore = load_list(L"ignore.txt", DEFAULT_IGNORE);
                    std::string t = "Lists reloaded (" + std::to_string(g_watch.size()) + " watch words, " +
                                    std::to_string(g_ignore.size()) + " ignored domains). New events use them.";
                    SetDlgItemTextW(h, IDC_STATUSBAR, from_utf8(t).c_str());
                    break;
                }
                case IDC_OPEN_LOGS:
                    ShellExecuteW(h, L"open", (app_dir() + L"\\logs").c_str(), NULL, NULL, SW_SHOWNORMAL);
                    break;
            }
            return 0;
        case WM_CTLCOLORSTATIC: {
            HDC dc = (HDC)wp;
            int id = GetDlgCtrlID((HWND)lp);
            if (id == IDC_HEADER || id == IDC_COUNT) {
                SetTextColor(dc, id == IDC_COUNT ? RGB(63, 185, 80) : RGB(255, 255, 255));
                SetBkColor(dc, RGB(13, 17, 23));
                return (LRESULT)g_dark;
            }
            SetBkMode(dc, TRANSPARENT);
            if (id == IDC_STATUSBAR) SetTextColor(dc, RGB(110, 110, 110));
            return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            RECT r;
            GetClientRect(h, &r);
            r.bottom = 40;
            FillRect(dc, &r, g_dark);
            EndPaint(h, &ps);
            return 0;
        }
        case WM_CLOSE: {
            int on = 0;
            for (std::map<std::string, Student>::iterator it = g_students.begin(); it != g_students.end(); ++it)
                if (it->second.status == "Connected") ++on;
            if (on) {
                std::wstring q = from_utf8(std::to_string(on)) + L" students are still connected.\nStop monitoring and close?";
                if (MessageBoxW(h, q.c_str(), L"Atrium", MB_YESNO | MB_ICONQUESTION) != IDYES) return 0;
            }
            if (g_log) fclose(g_log);
            g_log = NULL;
            DestroyWindow(h);
            return 0;
        }
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR, int show) {
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    INITCOMMONCONTROLSEX icc = { sizeof icc, ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);
    g_station = station_name();

    g_listen = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a;
    ZeroMemory(&a, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(TCP_PORT);
    a.sin_addr.s_addr = INADDR_ANY;
    BOOL excl = TRUE;
    setsockopt(g_listen, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*)&excl, sizeof excl);
    if (bind(g_listen, (sockaddr*)&a, sizeof a) != 0 || listen(g_listen, 256) != 0) {
        MessageBoxW(NULL, L"Cannot listen on port 50510.\nIs the faculty console already running?",
                    L"Atrium", MB_ICONERROR);
        return 1;
    }

    g_watch = load_list(L"watchlist.txt", DEFAULT_WATCH);
    g_ignore = load_list(L"ignore.txt", DEFAULT_IGNORE);
    open_log();

    g_font = make_font(14);
    g_font_bold = make_font(14, true);
    g_font_title = make_font(17, true);
    g_dark = CreateSolidBrush(RGB(13, 17, 23));

    WNDCLASSW wc;
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon = LoadIcon(NULL, IDI_SHIELD);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"AtriumConsole";
    RegisterClassW(&wc);
    std::wstring wtitle = L"Atrium Console  -  " + from_utf8(g_station);
    g_hwnd = CreateWindowExW(0, wc.lpszClassName, wtitle.c_str(),
                             WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, 1300, 740,
                             NULL, NULL, inst, NULL);
    build_ui();
    RECT r;
    GetClientRect(g_hwnd, &r);
    layout(r.right, r.bottom);
    refresh_students();
    ShowWindow(g_hwnd, show);
    UpdateWindow(g_hwnd);

    spawn(accept_loop);
    spawn(broadcast_loop);
    SetTimer(g_hwnd, TIMER_CHECK, 2000, NULL);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (!IsDialogMessageW(g_hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    closesocket(g_listen);
    WSACleanup();
    return 0;
}
