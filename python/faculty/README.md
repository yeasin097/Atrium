# Atrium Console (instructor)

Runs on your PC during a lab test. Shows which students are connected and a live, searchable feed of
the websites and windows on each student PC, grouped by Student ID, with red alerts for flagged
sites/apps and a disconnect alert if a client is closed or killed. Everything is saved to `logs\`.

## Run it
Python 3 (with Tkinter, standard on Windows; no extra packages):
```
python atrium_console.py
```
or double-click **run.bat**. For a standalone `AtriumConsole.exe`, run **build_exe.bat**.

## One-time: let students connect
Run **station_setup.bat** as administrator once on *this* PC. It adds a single firewall rule
(inbound TCP 50510) so student PCs can reach the console. (If you skip it, Windows will instead pop a
"Allow access?" firewall prompt the first time you open the console — allowing that also works.)

Optionally create a file **station.txt** next to the program with a friendly name, e.g.
`Room 3 - Dr. Rahman`. Students see that name when they pick a session. Several consoles can run on
the same network; each advertises its own name.

## During a test
1. Open the console. The top bar shows its address (give this to students) and name.
2. Students run **Exam Session**, enter their ID, pick your session, and join.
3. Click a student to filter the feed to them; tick **Only alerts** for a quick scan.

Edit **watchlist.txt** (words that turn a row red) and **ignore.txt** (background domains hidden when
*Hide background traffic* is on) — both are created next to the program on first run. Press
**Reload lists** to apply.

## Students need NO admin
The student client captures via browser history + window titles, which need no admin. The included
**optional_enable_incognito_capture.bat** is NOT required — run it (as admin, on a lab PC) only if you
also want to capture private/incognito browsing; it switches on the Windows DNS log and disables
browser "Secure DNS". Leave it unused for a fully admin-free student setup.

## Limits
- A student with admin rights can defeat any monitor — students should use standard accounts.
- Without the optional script, private/incognito sites are not captured (only that a private window
  is open). Phones and VPNs are never visible. For a hard block, pair this with an exam-only
  firewall/router rule.
