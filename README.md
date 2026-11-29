# Atrium

Lightweight exam-session monitor for computer labs. During a test, each student PC connects to the
instructor's console and reports the websites it visits and the windows it opens, grouped by Student
ID. Built for integrity checks on institution-owned lab machines.

> **Students need no administrator rights**, and the tool is deliberately plain, not hidden: it does
> not evade Task Manager, block being closed, or disguise what it is. Use it openly — state in your
> course/exam rules that lab PCs are monitored during tests.

## Layout — one folder per side, so each can be its own repo
```
python/                       (recommended)
  student/   -> Exam Session client   (no admin; run with python or a prebuilt .exe)
  faculty/   -> Atrium Console         (+ station_setup.bat, optional advanced script)
cpp/                          (for PCs without Python; domains only, no full URLs)
  student/   -> client   (atrium_client.cpp + atrium_common.h + build.bat)
  faculty/   -> console  (atrium_console.cpp + atrium_common.h + build.bat + station_setup.bat)
```
Each `student/` and `faculty/` folder is self-contained. Put `python/student` in the repo students
clone, and keep `python/faculty` in your own (private) repo. The C++ and Python builds share one
network protocol, so any client works with any console on the same LAN.

## Capture, by side
| | Student PC | Needs admin? |
|---|---|---|
| Websites | browser history — full URLs + search terms (Python) / domains (C++) | **no** |
| Windows | every window title the student switches to | **no** |
| Private/incognito sites | only with the optional advanced script on the faculty side | yes (optional) |

## Quick start (Python)
- **Students:** `git clone` the student repo, then `python atrium_client.py` (or run `AtriumClient.exe`).
  Enter ID, pick the session, Join. No admin.
- **You:** `python atrium_console.py`, run `station_setup.bat` once (firewall), optionally set
  `station.txt` with your name. See `python/faculty/README.md`.

## Limits
- A student with admin rights on the lab PC can defeat any monitor — use standard student accounts.
- Without the optional advanced script, private/incognito sites are not captured (only that a private
  window is open). Phones and VPNs are never visible. For a hard block, pair Atrium with an exam-only
  firewall/router rule that allows only the sites the test needs.

Suggested repo names: `atrium` (console/faculty) and `atrium-client` or `exam-session` (student).
