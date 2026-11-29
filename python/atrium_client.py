"""
Atrium Client (exam session agent)
Runs on each student lab PC. The student enters their ID; the agent then
streams visited website domains and foreground window titles to the
faculty console until the lab ends.
"""
import collections
import ctypes
import ctypes.wintypes as wt
import glob
import json
import os
import queue
import re
import shutil
import socket
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time
import tkinter as tk
from tkinter import messagebox, ttk

TCP_PORT = 50510          # faculty console listens here
UDP_PORT = 50511          # faculty console announces itself here
DNS_POLL_SEC = 2.0
WINDOW_POLL_SEC = 1.0
HEARTBEAT_SEC = 5.0
REPORT_AGAIN_SEC = 60     # re-report a domain if it reappears after this long
VERSION = "1.0"

IS_WINDOWS = sys.platform == "win32"
CREATE_NO_WINDOW = 0x08000000

events = queue.Queue(maxsize=50000)


def push(ev):
    ev.setdefault("ts", time.time())
    try:
        events.put_nowait(ev)
    except queue.Full:
        pass


# --------------------------------------------------------------------------
# Website capture: Windows DNS cache
# --------------------------------------------------------------------------
def run_quiet(args):
    kw = {"capture_output": True, "timeout": 15}
    if IS_WINDOWS:
        kw["creationflags"] = CREATE_NO_WINDOW
    return subprocess.run(args, **kw).stdout.decode(errors="ignore")


def read_dns_cache():
    """Return the set of domain names in the Windows DNS client cache.

    Parses `ipconfig /displaydns`. Each entry starts with the name followed
    by a line of dashes, which is the same in every Windows language.
    """
    try:
        text = run_quiet(["ipconfig", "/displaydns"])
    except Exception:
        return set()
    lines = [l.strip() for l in text.splitlines()]
    names = set()
    for i in range(len(lines) - 1):
        nxt = lines[i + 1]
        if lines[i] and len(nxt) >= 5 and set(nxt) == {"-"}:
            n = lines[i].lower().rstrip(".")
            if "." in n and " " not in n and not n.endswith(".arpa"):
                names.add(n)
    return names


DNS_LOG = "Microsoft-Windows-DNS-Client/Operational"
RE_RECORD = re.compile(r"<EventRecordID>(\d+)</EventRecordID>")
RE_QNAME = re.compile(r"<Data Name=['\"]QueryName['\"]>([^<]*)</Data>")


def dns_log_enabled():
    try:
        return "enabled: true" in run_quiet(["wevtutil", "gl", DNS_LOG])
    except Exception:
        return False


def dns_log_query(xpath, extra=()):
    try:
        out = run_quiet(["wevtutil", "qe", DNS_LOG, "/q:" + xpath, "/f:xml", *extra])
    except Exception:
        return []
    result = []
    for chunk in out.split("<Event ")[1:]:
        rid = RE_RECORD.search(chunk)
        name = RE_QNAME.search(chunk)
        if rid:
            result.append((int(rid.group(1)), name.group(1) if name else ""))
    return result


class DomainReporter:
    def __init__(self):
        self.last = {}

    def report(self, name):
        name = name.strip().lower().rstrip(".")
        if "." not in name or " " in name or name.endswith(".arpa"):
            return
        t = time.time()
        if t - self.last.get(name, 0) >= REPORT_AGAIN_SEC:
            self.last[name] = t
            push({"type": "dns", "domain": name})


def dns_monitor(stop):
    rep = DomainReporter()
    # Method 1 (preferred, works for normal users): DNS-Client event log.
    # It must be switched on once per PC by an admin (client_setup.bat).
    if dns_log_enabled():
        newest = dns_log_query("*", ["/c:1", "/rd:true"])
        last_id = newest[0][0] if newest else 0
        while not stop.is_set():
            for rid, name in dns_log_query(
                    f"*[System[(EventID=3006) and (EventRecordID>{last_id})]]"):
                last_id = max(last_id, rid)
                if name:
                    rep.report(name)
            stop.wait(DNS_POLL_SEC)
        return
    # Method 2: read the DNS cache (needs admin on newer Windows 11).
    try:
        run_quiet(["ipconfig", "/flushdns"])
    except Exception:
        pass
    prev = read_dns_cache()
    if not prev and "elevation" in run_quiet(["ipconfig", "/displaydns"]).lower():
        push({"type": "notice", "text": "Website (DNS) logging is NOT enabled on this PC. "
              "Only browser history and window titles are captured. Run client_setup.bat "
              "as administrator once on this PC to fix."})
        return
    for n in prev:
        rep.last[n] = time.time()
    while not stop.is_set():
        cur = read_dns_cache()
        for name in sorted(cur - prev):
            rep.report(name)
        prev = cur
        stop.wait(DNS_POLL_SEC)


# --------------------------------------------------------------------------
# Full URLs: browser history (Chrome, Edge, Brave, Opera, Firefox)
# --------------------------------------------------------------------------
HISTORY_POLL_SEC = 10
CHROME_EPOCH_OFFSET = 11644473600  # seconds between 1601-01-01 and 1970-01-01


def history_files():
    local = os.environ.get("LOCALAPPDATA", "")
    roaming = os.environ.get("APPDATA", "")
    chromium = [
        ("Chrome", os.path.join(local, r"Google\Chrome\User Data")),
        ("Edge", os.path.join(local, r"Microsoft\Edge\User Data")),
        ("Brave", os.path.join(local, r"BraveSoftware\Brave-Browser\User Data")),
        ("Opera", os.path.join(roaming, r"Opera Software\Opera Stable")),
        ("Opera GX", os.path.join(roaming, r"Opera Software\Opera GX Stable")),
        ("Vivaldi", os.path.join(local, r"Vivaldi\User Data")),
    ]
    found = []
    for browser, root in chromium:
        found += [(browser, "chromium", p) for p in glob.glob(os.path.join(root, "*", "History"))]
        if os.path.isfile(os.path.join(root, "History")):
            found.append((browser, "chromium", os.path.join(root, "History")))
    found += [("Firefox", "firefox", p) for p in
              glob.glob(os.path.join(roaming, r"Mozilla\Firefox\Profiles\*\places.sqlite"))]
    return found


def read_history(kind, path, since_unix):
    tmpdir = tempfile.mkdtemp(prefix="lw_")
    dst = os.path.join(tmpdir, "h.sqlite")
    try:
        shutil.copyfile(path, dst)
        for suffix in ("-wal", "-journal"):
            if os.path.exists(path + suffix):
                shutil.copyfile(path + suffix, dst + suffix)
        con = sqlite3.connect(dst)
        if kind == "chromium":
            since = int((since_unix + CHROME_EPOCH_OFFSET) * 1_000_000)
            rows = con.execute(
                "SELECT v.visit_time, u.url, u.title FROM visits v JOIN urls u ON u.id = v.url "
                "WHERE v.visit_time > ? ORDER BY v.visit_time", (since,)).fetchall()
            rows = [(t / 1_000_000 - CHROME_EPOCH_OFFSET, u, ti) for t, u, ti in rows]
        else:
            since = int(since_unix * 1_000_000)
            rows = con.execute(
                "SELECT v.visit_date, p.url, p.title FROM moz_historyvisits v "
                "JOIN moz_places p ON p.id = v.place_id WHERE v.visit_date > ? "
                "ORDER BY v.visit_date", (since,)).fetchall()
            rows = [(t / 1_000_000, u, ti) for t, u, ti in rows]
        con.close()
        return rows
    except Exception:
        return []
    finally:
        shutil.rmtree(tmpdir, ignore_errors=True)


def history_monitor(stop):
    start = time.time()
    last = {}  # path -> newest visit time already reported
    while not stop.is_set():
        for browser, kind, path in history_files():
            since = last.get(path, start)
            for t, url, title in read_history(kind, path, since):
                last[path] = max(last.get(path, since), t)
                push({"type": "url", "browser": browser, "url": url,
                      "title": title or "", "visit": t})
        stop.wait(HISTORY_POLL_SEC)


# --------------------------------------------------------------------------
# Foreground window capture
# --------------------------------------------------------------------------
if IS_WINDOWS:
    user32 = ctypes.WinDLL("user32", use_last_error=True)
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    user32.GetForegroundWindow.restype = wt.HWND
    user32.GetWindowTextLengthW.argtypes = [wt.HWND]
    user32.GetWindowTextW.argtypes = [wt.HWND, wt.LPWSTR, ctypes.c_int]
    user32.GetWindowThreadProcessId.argtypes = [wt.HWND, ctypes.POINTER(wt.DWORD)]
    user32.IsWindowVisible.argtypes = [wt.HWND]
    kernel32.OpenProcess.restype = wt.HANDLE
    kernel32.OpenProcess.argtypes = [wt.DWORD, wt.BOOL, wt.DWORD]
    kernel32.QueryFullProcessImageNameW.argtypes = [wt.HANDLE, wt.DWORD, wt.LPWSTR,
                                                    ctypes.POINTER(wt.DWORD)]
    kernel32.CloseHandle.argtypes = [wt.HANDLE]
    WNDENUMPROC = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    user32.EnumWindows.argtypes = [WNDENUMPROC, wt.LPARAM]


def window_info(hwnd):
    n = user32.GetWindowTextLengthW(hwnd)
    buf = ctypes.create_unicode_buffer(n + 1)
    user32.GetWindowTextW(hwnd, buf, n + 1)
    pid = wt.DWORD()
    user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
    proc = ""
    hp = kernel32.OpenProcess(0x1000, False, pid.value)  # QUERY_LIMITED_INFORMATION
    if hp:
        size = wt.DWORD(1024)
        pb = ctypes.create_unicode_buffer(1024)
        if kernel32.QueryFullProcessImageNameW(hp, 0, pb, ctypes.byref(size)):
            proc = os.path.basename(pb.value)
        kernel32.CloseHandle(hp)
    return buf.value.strip(), proc


def open_windows():
    found = []

    def cb(hwnd, _):
        if user32.IsWindowVisible(hwnd) and user32.GetWindowTextLengthW(hwnd) > 0:
            found.append(window_info(hwnd))
        return True

    user32.EnumWindows(WNDENUMPROC(cb), 0)
    skip = {"Program Manager", "Settings", "Windows Input Experience", ""}
    return [(t, p) for t, p in found if t not in skip]


def window_monitor(stop):
    for title, proc in open_windows():
        push({"type": "window", "title": title, "proc": proc, "startup": True})
    last = None
    while not stop.is_set():
        try:
            hwnd = user32.GetForegroundWindow()
            if hwnd:
                cur = window_info(hwnd)
                if cur != last and cur[0]:
                    last = cur
                    push({"type": "window", "title": cur[0], "proc": cur[1]})
        except Exception:
            pass
        stop.wait(WINDOW_POLL_SEC)


# --------------------------------------------------------------------------
# Network: discovery + persistent connection to faculty console
# --------------------------------------------------------------------------
def discover(found_cb, stop):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.bind(("", UDP_PORT))
    except OSError:
        return
    s.settimeout(1)
    while not stop.is_set():
        try:
            data, addr = s.recvfrom(2048)
            msg = json.loads(data.decode())
            if msg.get("svc") == "atrium":
                found_cb(str(msg.get("name") or addr[0]),
                         f"{addr[0]}:{msg.get('port', TCP_PORT)}")
        except (socket.timeout, ValueError):
            continue
        except OSError:
            break
    s.close()


def parse_server(text):
    text = text.strip()
    if ":" in text:
        host, port = text.rsplit(":", 1)
        return host.strip(), int(port)
    return text, TCP_PORT


class Agent:
    def __init__(self, student_id, server, status_cb):
        self.sid = student_id
        self.host, self.port = parse_server(server)
        self.status_cb = status_cb
        self.stop = threading.Event()
        self.sock = None

    def start(self):
        for fn in (dns_monitor, window_monitor, history_monitor) if IS_WINDOWS else ():
            threading.Thread(target=fn, args=(self.stop,), daemon=True).start()
        threading.Thread(target=self.sender, daemon=True).start()

    def hello(self):
        try:
            user = os.getlogin()
        except OSError:
            user = os.environ.get("USERNAME", "")
        return {"type": "hello", "id": self.sid, "pc": socket.gethostname(),
                "user": user, "ver": VERSION, "ts": time.time()}

    @staticmethod
    def line(msg):
        return (json.dumps(msg, ensure_ascii=False) + "\n").encode("utf-8")

    def sender(self):
        pending = collections.deque(maxlen=50000)
        while not self.stop.is_set():
            try:
                self.status_cb("Connecting to faculty PC...", "orange")
                s = socket.create_connection((self.host, self.port), timeout=5)
                s.settimeout(15)
                s.setsockopt(socket.SOL_SOCKET, socket.SO_KEEPALIVE, 1)
                self.sock = s
                s.sendall(self.line(self.hello()))
                self.status_cb("Connected - monitoring is active", "green")
                last_hb = 0.0
                while not self.stop.is_set():
                    while pending:
                        s.sendall(self.line(pending[0]))
                        pending.popleft()
                    if time.time() - last_hb >= HEARTBEAT_SEC:
                        s.sendall(self.line({"type": "hb", "ts": time.time()}))
                        last_hb = time.time()
                    try:
                        pending.append(events.get(timeout=1))
                    except queue.Empty:
                        pass
            except (OSError, ValueError):
                self.sock = None
                if not self.stop.is_set():
                    self.status_cb("Connection lost - reconnecting...", "red")
                    self.stop.wait(3)

    def shutdown(self):
        s = self.sock
        self.stop.set()
        if s:
            try:
                s.sendall(self.line({"type": "bye", "ts": time.time()}))
                s.close()
            except OSError:
                pass


# --------------------------------------------------------------------------
# GUI
# --------------------------------------------------------------------------
class App:
    def __init__(self, root, server_arg=""):
        self.root = root
        self.agent = None
        self.disc_stop = threading.Event()
        root.title("Exam Session")
        root.geometry("420x260")
        root.resizable(False, False)
        root.protocol("WM_DELETE_WINDOW", self.on_close)

        self.frm = tk.Frame(root, padx=20, pady=15)
        self.frm.pack(fill="both", expand=True)
        tk.Label(self.frm, text="Exam Session", font=("Segoe UI", 15, "bold")).pack(pady=(0, 10))

        tk.Label(self.frm, text="Student ID:", font=("Segoe UI", 10)).pack(anchor="w")
        self.id_var = tk.StringVar()
        e = tk.Entry(self.frm, textvariable=self.id_var, font=("Segoe UI", 13))
        e.pack(fill="x")
        e.focus_set()
        e.bind("<Return>", lambda _: self.start())

        tk.Label(self.frm, text="Session (choose yours):",
                 font=("Segoe UI", 9)).pack(anchor="w", pady=(8, 0))
        self.srv_var = tk.StringVar(value=server_arg)
        self.faculties = {}
        self.combo = ttk.Combobox(self.frm, textvariable=self.srv_var, font=("Segoe UI", 10))
        self.combo.pack(fill="x")

        self.btn = tk.Button(self.frm, text="Join Session", font=("Segoe UI", 11, "bold"),
                             bg="#1f6feb", fg="white", command=self.start)
        self.btn.pack(fill="x", pady=(12, 0))
        self.status = tk.Label(self.frm, text="" if server_arg else "Searching for sessions...",
                               fg="gray", font=("Segoe UI", 9))
        self.status.pack(pady=(6, 0))

        if True:  # always discover so the student can pick a session
            threading.Thread(target=discover, args=(self.on_found, self.disc_stop),
                             daemon=True).start()

    def on_found(self, name, addr):
        def apply():
            if self.agent is not None:
                return
            label = f"{name}   ({addr})"
            if self.faculties.get(label) == addr:
                return
            self.faculties[label] = addr
            self.combo["values"] = list(self.faculties.keys())
            if not self.srv_var.get().strip():
                self.srv_var.set(label)
            n = len(self.faculties)
            self.status.config(text=(f"{n} sessions found - pick yours." if n > 1
                                     else "Session found."), fg="green")
        self.root.after(0, apply)

    def set_status(self, text, color):
        self.root.after(0, lambda: self.status.config(text=text, fg=color))

    def start(self):
        sid = self.id_var.get().strip()
        srv = self.srv_var.get().strip()
        srv = self.faculties.get(srv, srv)
        if not sid:
            messagebox.showwarning("Exam Session", "Please enter your Student ID.")
            return
        if not srv:
            messagebox.showwarning("Exam Session", "No session selected yet.\n"
                                   "Wait for it to appear, or type the address on the instructor's console.")
            return
        try:
            parse_server(srv)
        except ValueError:
            messagebox.showwarning("Exam Session", "Session address is not valid.")
            return
        if not messagebox.askyesno("Exam Session", f"Your Student ID is:\n\n{sid}\n\nIs this correct?"):
            return
        self.disc_stop.set()
        for w in self.frm.winfo_children():
            w.destroy()
        tk.Label(self.frm, text="Exam session active",
                 font=("Segoe UI", 15, "bold"), fg="#1f6feb").pack(pady=(5, 8))
        tk.Label(self.frm, text=f"Student ID:  {sid}", font=("Segoe UI", 13)).pack()
        tk.Label(self.frm, text="Connected to your instructor's session.\n"
                 "Keep this window open until the test ends.\n"
                 "You can minimize it.", font=("Segoe UI", 9), fg="gray").pack(pady=8)
        self.status = tk.Label(self.frm, text="", font=("Segoe UI", 10, "bold"))
        self.status.pack()
        self.agent = Agent(sid, srv, self.set_status)
        self.agent.start()
        self.root.after(1500, self.root.iconify)

    def on_close(self):
        if self.agent is None:
            self.disc_stop.set()
            self.root.destroy()
            return
        if messagebox.askyesno("Exam Session", "Closing will disconnect you from the exam "
                               "session.\n\nOnly close this when the test is over.\n\nClose now?"):
            self.agent.shutdown()
            self.root.destroy()


def main():
    server_arg = ""
    if "--server" in sys.argv:
        i = sys.argv.index("--server")
        if i + 1 < len(sys.argv):
            server_arg = sys.argv[i + 1]
    root = tk.Tk()
    App(root, server_arg)
    root.mainloop()


if __name__ == "__main__":
    main()
