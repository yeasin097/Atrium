"""
Atrium Console
Run on the faculty PC. Shows which students are connected and a live feed of
every website domain and window each student PC opens. Everything is also
saved to logs/session_<date>.csv.
"""
import csv
import json
import os
import queue
import socket
import sys
import threading
import time
import tkinter as tk
from tkinter import ttk, messagebox

TCP_PORT = 50510
UDP_PORT = 50511
HB_TIMEOUT = 15           # seconds without heartbeat -> "Not responding"
MAX_FEED_ROWS = 4000

DEFAULT_WATCH = """# Atrium watchlist: anything containing one of these words is shown in RED.
# One entry per line. Edit freely, then restart the console (or press Reload lists).
# AI tools
chatgpt
openai
chat.com
gemini
bard.google
claude.ai
anthropic
copilot
perplexity
deepseek
poe.com
blackbox
phind
grok
character.ai
huggingface
# Code / answers
github
gitlab
stackoverflow
stackexchange
geeksforgeeks
w3schools
programiz
tutorialspoint
leetcode
chegg
quora
brainly
pastebin
codeshare
replit
# File sharing / messaging
drive.google
docs.google
dropbox
onedrive
wetransfer
mega.nz
facebook
messenger
whatsapp
telegram
discord
instagram
mail.google
gmail
outlook
# Remote control
anydesk
teamviewer
rustdesk
ultraviewer
"""

DEFAULT_IGNORE = """# Atrium ignore list: background domains hidden when "Hide background traffic"
# is ticked (still saved in the log). A domain matches if it equals an entry or
# ends with ".entry".
microsoft.com
windows.com
windowsupdate.com
msftconnecttest.com
msftncsi.com
msedge.net
microsoftonline.com
office.net
azureedge.net
azurefd.net
trafficmanager.net
akamaiedge.net
akamai.net
akadns.net
edgekey.net
edgesuite.net
digicert.com
verisign.com
globalsign.com
sectigo.com
letsencrypt.org
gvt1.com
gvt2.com
gstatic.com
googleapis.com
googleusercontent.com
doubleclick.net
google-analytics.com
googletagmanager.com
googlesyndication.com
cloudflare.com
cloudflare-dns.com
nvidia.com
adobe.io
local
lan
localhost
"""


def app_dir():
    if getattr(sys, "frozen", False):
        return os.path.dirname(sys.executable)
    return os.path.dirname(os.path.abspath(__file__))


def load_list(name, default):
    path = os.path.join(app_dir(), name)
    if not os.path.exists(path):
        with open(path, "w", encoding="utf-8") as f:
            f.write(default)
    with open(path, encoding="utf-8") as f:
        return [l.strip().lower() for l in f if l.strip() and not l.strip().startswith("#")]


def station_name():
    path = os.path.join(app_dir(), "station.txt")
    try:
        if os.path.exists(path):
            t = open(path, encoding="utf-8").read().strip()
            if t:
                return t[:40]
    except OSError:
        pass
    return socket.gethostname()


def local_ips():
    ips = set()
    try:
        for info in socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET):
            ips.add(info[4][0])
    except OSError:
        pass
    try:  # finds the LAN-facing address; a UDP "connect" sends no packet
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(("10.255.255.255", 1))
        ips.add(s.getsockname()[0])
        s.close()
    except OSError:
        pass
    return sorted(ip for ip in ips if not ip.startswith(("127.", "169.254.")))


# --------------------------------------------------------------------------
# Network hub (background threads -> queue -> GUI)
# --------------------------------------------------------------------------
class Hub:
    def __init__(self, q, name="", port=TCP_PORT):
        self.q = q
        self.name = name
        self.port = port

    def start(self):
        srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        srv.bind(("", self.port))       # raises OSError if port busy
        srv.listen(256)
        self.srv = srv
        threading.Thread(target=self.accept_loop, daemon=True).start()
        threading.Thread(target=self.broadcast_loop, daemon=True).start()

    def accept_loop(self):
        while True:
            try:
                c, addr = self.srv.accept()
            except OSError:
                return
            threading.Thread(target=self.client, args=(c, addr), daemon=True).start()

    def client(self, c, addr):
        token = object()
        sid, bye = None, False
        c.settimeout(HB_TIMEOUT * 4)
        try:
            f = c.makefile("r", encoding="utf-8", errors="replace")
            for line in f:
                try:
                    msg = json.loads(line)
                except ValueError:
                    continue
                if not isinstance(msg, dict):
                    continue
                if msg.get("type") == "hello":
                    sid = str(msg.get("id", "")).strip()[:40] or "?"
                if sid is None:
                    continue
                if msg.get("type") == "bye":
                    bye = True
                self.q.put(("msg", token, sid, addr[0], msg))
        except OSError:
            pass
        finally:
            try:
                c.close()
            except OSError:
                pass
            if sid:
                self.q.put(("closed", token, sid, addr[0], {"bye": bye}))

    def broadcast_loop(self):
        payload = json.dumps({"svc": "atrium", "port": self.port, "name": self.name}).encode()
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        while True:
            targets = {"255.255.255.255"}
            for ip in local_ips():
                targets.add(".".join(ip.split(".")[:3] + ["255"]))
            for t in targets:
                try:
                    s.sendto(payload, (t, UDP_PORT))
                except OSError:
                    pass
            time.sleep(2)


# --------------------------------------------------------------------------
# GUI
# --------------------------------------------------------------------------
class Console:
    def __init__(self, root):
        self.root = root
        self.q = queue.Queue()
        self.station = station_name()
        self.students = {}     # sid -> dict
        self.events = []       # list of dicts
        self.selected = None   # sid filter
        self.watch = load_list("watchlist.txt", DEFAULT_WATCH)
        self.ignore = load_list("ignore.txt", DEFAULT_IGNORE)

        os.makedirs(os.path.join(app_dir(), "logs"), exist_ok=True)
        self.log_path = os.path.join(app_dir(), "logs",
                                     time.strftime("session_%Y-%m-%d_%H-%M-%S.csv"))
        self.log_file = open(self.log_path, "w", newline="", encoding="utf-8-sig")
        self.log = csv.writer(self.log_file)
        self.log.writerow(["time", "student_id", "pc", "ip", "type", "detail", "flag"])

        self.build_ui()
        try:
            Hub(self.q, self.station).start()
        except OSError as e:
            messagebox.showerror("Atrium", f"Cannot listen on port {TCP_PORT}.\n"
                                 f"Is the console already running?\n\n{e}")
            root.destroy()
            return
        root.protocol("WM_DELETE_WINDOW", self.on_close)
        root.after(200, self.pump)
        root.after(2000, self.check_timeouts)

    # ---------- layout ----------
    def build_ui(self):
        r = self.root
        r.title("Atrium Console  -  " + self.station)
        r.geometry("1250x720")
        style = ttk.Style()
        style.theme_use("clam")
        style.configure("Treeview", rowheight=22, font=("Segoe UI", 9))
        style.configure("Treeview.Heading", font=("Segoe UI", 9, "bold"))

        top = tk.Frame(r, bg="#0d1117", padx=10, pady=6)
        top.pack(fill="x")
        ips = ", ".join(local_ips()) or "unknown"
        tk.Label(top, text=self.station, fg="white", bg="#0d1117",
                 font=("Segoe UI", 14, "bold")).pack(side="left")
        tk.Label(top, text=f"   Console address: {ips}  (port {TCP_PORT})",
                 fg="#8b949e", bg="#0d1117", font=("Segoe UI", 10)).pack(side="left")
        self.count_lbl = tk.Label(top, text="", fg="#3fb950", bg="#0d1117",
                                  font=("Segoe UI", 11, "bold"))
        self.count_lbl.pack(side="right")

        pane = ttk.PanedWindow(r, orient="horizontal")
        pane.pack(fill="both", expand=True, padx=6, pady=6)

        # students
        left = ttk.Frame(pane)
        pane.add(left, weight=2)
        ttk.Label(left, text="Students (click one to filter the feed)",
                  font=("Segoe UI", 10, "bold")).pack(anchor="w")
        cols = ("id", "pc", "ip", "status", "since", "sites", "alerts")
        self.stu = ttk.Treeview(left, columns=cols, show="headings", selectmode="browse")
        for c, w, t in zip(cols, (90, 90, 95, 115, 65, 45, 50),
                           ("Student ID", "PC", "IP", "Status", "Since", "Sites", "Alerts")):
            self.stu.heading(c, text=t)
            self.stu.column(c, width=w, anchor="w")
        self.stu.tag_configure("ok", background="#dff5e1")
        self.stu.tag_configure("warn", background="#fff3cd")
        self.stu.tag_configure("bad", background="#f8d7da")
        self.stu.tag_configure("flagged", background="#ffb3b8")
        self.stu.pack(fill="both", expand=True)
        self.stu.bind("<<TreeviewSelect>>", self.on_select)
        ttk.Button(left, text="Show all students", command=self.clear_select).pack(fill="x", pady=(4, 0))

        # feed
        right = ttk.Frame(pane)
        pane.add(right, weight=5)
        bar = ttk.Frame(right)
        bar.pack(fill="x")
        self.feed_title = ttk.Label(bar, text="Live activity: all students",
                                    font=("Segoe UI", 10, "bold"))
        self.feed_title.pack(side="left")
        self.hide_noise = tk.BooleanVar(value=True)
        self.only_alerts = tk.BooleanVar(value=False)
        self.show_windows = tk.BooleanVar(value=True)
        self.autoscroll = tk.BooleanVar(value=True)
        for text, var in (("Auto-scroll", self.autoscroll), ("Only alerts", self.only_alerts),
                          ("Show windows", self.show_windows),
                          ("Hide background traffic", self.hide_noise)):
            ttk.Checkbutton(bar, text=text, variable=var, command=self.refresh_feed).pack(side="right", padx=4)
        bar2 = ttk.Frame(right)
        bar2.pack(fill="x", pady=3)
        ttk.Label(bar2, text="Search:").pack(side="left")
        self.search = tk.StringVar()
        self.search.trace_add("write", lambda *_: self.refresh_feed())
        ttk.Entry(bar2, textvariable=self.search, width=30).pack(side="left", padx=4)
        ttk.Button(bar2, text="Reload lists", command=self.reload_lists).pack(side="right")
        ttk.Button(bar2, text="Open logs folder", command=self.open_logs).pack(side="right", padx=4)

        fcols = ("time", "id", "type", "detail")
        frame = ttk.Frame(right)
        frame.pack(fill="both", expand=True)
        self.feed = ttk.Treeview(frame, columns=fcols, show="headings")
        for c, w, t in zip(fcols, (70, 90, 80, 600), ("Time", "Student ID", "Type", "Detail")):
            self.feed.heading(c, text=t)
            self.feed.column(c, width=w, anchor="w", stretch=(c == "detail"))
        self.feed.tag_configure("alert", background="#ffb3b8", foreground="#58000a")
        self.feed.tag_configure("sys", foreground="#0b5394")
        self.feed.tag_configure("noise", foreground="#999999")
        sb = ttk.Scrollbar(frame, orient="vertical", command=self.feed.yview)
        self.feed.configure(yscrollcommand=sb.set)
        self.feed.pack(side="left", fill="both", expand=True)
        sb.pack(side="right", fill="y")

        self.statusbar = ttk.Label(r, text=f"Logging to {self.log_path}", foreground="gray")
        self.statusbar.pack(fill="x", padx=8, pady=(0, 4))

    # ---------- matching ----------
    def is_noise(self, domain):
        return any(domain == x or domain.endswith("." + x) for x in self.ignore)

    def watch_hit(self, text):
        t = text.lower()
        for w in self.watch:
            if w in t:
                return w
        return None

    # ---------- event handling ----------
    def add_event(self, sid, kind, detail, alert=False, noise=False):
        st = self.students.get(sid, {})
        ev = {"ts": time.time(), "sid": sid, "kind": kind, "detail": detail,
              "alert": alert, "noise": noise}
        self.events.append(ev)
        self.log.writerow([time.strftime("%Y-%m-%d %H:%M:%S"), sid, st.get("pc", ""),
                           st.get("ip", ""), kind, detail, "ALERT" if alert else ""])
        self.log_file.flush()
        if alert and sid in self.students:
            self.students[sid]["alerts"] += 1
            self.root.bell()
        if self.passes(ev):
            self.insert_feed(ev)
        if len(self.feed.get_children()) > MAX_FEED_ROWS:
            self.feed.delete(self.feed.get_children()[0])

    def handle(self, item):
        what, token, sid, ip, msg = item
        now = time.time()
        if what == "closed":
            st = self.students.get(sid)
            if st and st["token"] is token:
                st["token"] = None
                if msg.get("bye"):
                    st["status"] = "Closed app"
                else:
                    st["status"] = "Connection lost"
                    self.add_event(sid, "DISCONNECT", "Connection lost (app killed, PC "
                                   "restarted, or network cable removed)", alert=True)
                self.update_student(sid)
            return

        t = msg.get("type")
        if t == "hello":
            st = self.students.get(sid)
            if st and st["token"] is not None and st["ip"] != ip:
                self.add_event(sid, "ALERT", f"Same Student ID also logged in from another PC "
                               f"({msg.get('pc')} {ip}); previously {st['pc']} {st['ip']}",
                               alert=True)
            reconnect = st is not None
            if not st:
                st = {"sites": set(), "alerts": 0, "since": now}
                self.students[sid] = st
            st.update(token=token, ip=ip, pc=str(msg.get("pc", ""))[:40],
                      user=str(msg.get("user", ""))[:40], status="Connected", last=now)
            self.add_event(sid, "CONNECT", f"{'Reconnected' if reconnect else 'Logged in'} "
                           f"from {st['pc']} ({ip}), Windows user '{st['user']}'", noise=False)
            self.update_student(sid)
            return

        st = self.students.get(sid)
        if not st or st["token"] is not token:
            return
        st["last"] = now
        if st["status"] != "Connected":
            st["status"] = "Connected"
            self.update_student(sid)

        if t == "dns":
            d = str(msg.get("domain", ""))[:255]
            noise = self.is_noise(d)
            hit = self.watch_hit(d)
            if not noise:
                st["sites"].add(d)
            self.add_event(sid, "SITE", d + (f"    <-- matches '{hit}'" if hit else ""),
                           alert=bool(hit), noise=noise and not hit)
            self.update_student(sid)
        elif t == "window":
            title = str(msg.get("title", ""))[:300]
            proc = str(msg.get("proc", ""))[:60]
            hit = self.watch_hit(title) or self.watch_hit(proc)
            prefix = "(already open at login) " if msg.get("startup") else ""
            self.add_event(sid, "WINDOW", f"{prefix}{title}   [{proc}]"
                           + (f"    <-- matches '{hit}'" if hit else ""), alert=bool(hit))
            if hit:
                self.update_student(sid)
        elif t == "url":
            url = str(msg.get("url", ""))[:500]
            title = str(msg.get("title", ""))[:200]
            hit = self.watch_hit(url) or self.watch_hit(title)
            when = msg.get("visit")
            at = time.strftime("%H:%M:%S", time.localtime(when)) if isinstance(when, (int, float)) else ""
            self.add_event(sid, "URL", f"{url}   \"{title}\"   [{msg.get('browser', '')} {at}]"
                           + (f"    <-- matches '{hit}'" if hit else ""), alert=bool(hit))
            if hit:
                self.update_student(sid)
        elif t == "notice":
            self.add_event(sid, "WARNING", str(msg.get("text", ""))[:300], alert=True)
            self.update_student(sid)
        elif t == "bye":
            self.add_event(sid, "DISCONNECT", "Student closed the exam session app", alert=True)

    def pump(self):
        try:
            for _ in range(500):
                self.handle(self.q.get_nowait())
        except queue.Empty:
            pass
        self.update_count()
        self.root.after(200, self.pump)

    def check_timeouts(self):
        now = time.time()
        for sid, st in self.students.items():
            if st["token"] is not None and st["status"] == "Connected" and now - st["last"] > HB_TIMEOUT:
                st["status"] = "Not responding"
                self.add_event(sid, "WARNING", "No heartbeat for 15 s (network problem or "
                               "app frozen)", alert=True)
                self.update_student(sid)
        self.root.after(2000, self.check_timeouts)

    # ---------- views ----------
    def update_student(self, sid):
        st = self.students[sid]
        status = st["status"]
        if st["alerts"]:
            tag = "flagged"
        elif status == "Connected":
            tag = "ok"
        elif status == "Not responding":
            tag = "warn"
        else:
            tag = "bad"
        vals = (sid, st["pc"], st["ip"], status, time.strftime("%H:%M", time.localtime(st["since"])),
                len(st["sites"]), st["alerts"])
        if self.stu.exists(sid):
            self.stu.item(sid, values=vals, tags=(tag,))
        else:
            self.stu.insert("", "end", iid=sid, values=vals, tags=(tag,))

    def update_count(self):
        on = sum(1 for s in self.students.values() if s["status"] == "Connected")
        flagged = sum(1 for s in self.students.values() if s["alerts"])
        self.count_lbl.config(text=f"Connected: {on} / {len(self.students)}    "
                                   f"Flagged: {flagged}")

    def passes(self, ev):
        if self.selected and ev["sid"] != self.selected:
            return False
        if self.only_alerts.get() and not ev["alert"]:
            return False
        if self.hide_noise.get() and ev["noise"]:
            return False
        if not self.show_windows.get() and ev["kind"] == "WINDOW":
            return False
        if self.hide_noise.get() and ev["kind"] == "SITE" and not ev["alert"] and self.is_noise(ev["detail"]):
            return False
        q = self.search.get().strip().lower()
        if q and q not in ev["detail"].lower() and q not in ev["sid"].lower():
            return False
        return True

    def insert_feed(self, ev):
        tag = "alert" if ev["alert"] else ("noise" if ev["noise"] else
                                           ("sys" if ev["kind"] not in ("SITE", "WINDOW", "URL") else ""))
        iid = self.feed.insert("", "end", values=(
            time.strftime("%H:%M:%S", time.localtime(ev["ts"])), ev["sid"], ev["kind"],
            ev["detail"]), tags=(tag,))
        if self.autoscroll.get():
            self.feed.see(iid)

    def refresh_feed(self):
        self.feed.delete(*self.feed.get_children())
        shown = [e for e in self.events if self.passes(e)][-MAX_FEED_ROWS:]
        auto = self.autoscroll.get()
        self.autoscroll.set(False)
        for ev in shown:
            self.insert_feed(ev)
        self.autoscroll.set(auto)
        kids = self.feed.get_children()
        if auto and kids:
            self.feed.see(kids[-1])

    def on_select(self, _=None):
        sel = self.stu.selection()
        self.selected = sel[0] if sel else None
        self.feed_title.config(text=f"Live activity: {self.selected}" if self.selected
                               else "Live activity: all students")
        self.refresh_feed()

    def clear_select(self):
        self.stu.selection_remove(*self.stu.selection())
        self.selected = None
        self.on_select()

    def reload_lists(self):
        self.watch = load_list("watchlist.txt", DEFAULT_WATCH)
        self.ignore = load_list("ignore.txt", DEFAULT_IGNORE)
        self.statusbar.config(text=f"Lists reloaded ({len(self.watch)} watch words, "
                                   f"{len(self.ignore)} ignored domains). New events use them.")

    def open_logs(self):
        path = os.path.join(app_dir(), "logs")
        if sys.platform == "win32":
            os.startfile(path)

    def on_close(self):
        on = sum(1 for s in self.students.values() if s["status"] == "Connected")
        if on and not messagebox.askyesno("Atrium", f"{on} students are still connected.\n"
                                          "Stop monitoring and close?"):
            return
        self.log_file.close()
        self.root.destroy()


def main():
    root = tk.Tk()
    Console(root)
    root.mainloop()


if __name__ == "__main__":
    main()
