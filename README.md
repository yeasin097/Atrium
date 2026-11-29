# Atrium

Lightweight exam-session monitor for computer labs. During a test, each student PC connects to the
instructor's console and reports the websites it visits and the windows it opens, grouped under the
student ID. Built for integrity checks on institution-owned lab machines.

> **Use it openly.** Tell students, in your course or exam rules, that lab PCs are monitored during
> tests. The tool is deliberately plain-looking, not hidden: it does not evade Task Manager, block
> being closed, or disguise what it is. Covert surveillance of people is a different thing and is not
> what this is for.

Two interchangeable builds share one network protocol, so a Python client and a C++ console (or the
reverse) work together on the same LAN.

| | Python (`python/`) | C++ (`cpp/`) |
|---|---|---|
| To build you need | Python + PyInstaller | Any C++ compiler: Code::Blocks / Dev-C++ / MinGW g++, or Visual Studio |
| Websites (SITE) + windows (WINDOW) | yes | yes |
| Full URLs from browser history (URL) | yes | no |
| The lab PC needs, to run the `.exe` | nothing | nothing |

## The two programs
- **AtriumConsole** — runs on the instructor PC. Live list of connected students, a searchable feed of
  each one's activity, red alerts for flagged sites/apps, a disconnect alert within ~15 s if a client
  is closed or killed, and a CSV log under `logs\`.
- **AtriumClient** ("Exam Session") — runs on each lab PC. The student enters their ID, picks their
  instructor's session from a dropdown (multiple consoles on the network each advertise a name), and
  joins. It then stays connected for the whole test.

## Multiple instructors on one network
Each console advertises a name. Put it in a file called `station.txt` next to `AtriumConsole.exe`,
e.g. `Room 3 - Dr. Rahman`. With no file, the PC's computer name is used. Students see every live
session in the dropdown and pick theirs.

## Build
**Python:** run `python\build.bat` → creates `python\dist\AtriumClient.exe` and `AtriumConsole.exe`.
**C++:** run `cpp\build_cpp.bat` (finds the compiler itself), or compile by hand:
```
g++ -std=c++11 -O2 -static -mwindows atrium_client.cpp  -o AtriumClient.exe  -lws2_32 -lshell32
g++ -std=c++11 -O2 -static -mwindows atrium_console.cpp -o AtriumConsole.exe -lws2_32 -lcomctl32 -lshell32
```
Either way the `.exe` files are standalone; lab PCs need no Python and no compiler.

## One-time setup
1. **Instructor PC:** copy `AtriumConsole.exe` + `station_setup.bat`; run `station_setup.bat` as
   administrator (opens the firewall port). Optionally add `station.txt`.
2. **Each lab PC:** copy `AtriumClient.exe` + `client_setup.bat` into one folder; run
   `client_setup.bat` as administrator. It turns on DNS logging, disables browser "Secure DNS" (which
   would hide sites), opens the firewall for discovery, and installs the client with a desktop
   shortcut named "Exam Session" plus auto-start at login.

## During a test
1. Open **AtriumConsole**. The top bar shows the console's address and name.
2. Students open **Exam Session**, enter their ID, pick the session, and click *Join Session*.
3. Click a student to filter the feed to them; tick *Only alerts* for a quick scan.

Edit `watchlist.txt` (red-flag words) and `ignore.txt` (hidden background domains) next to the
console `.exe`, then press *Reload lists*.

## Limits
- A student with administrator rights can defeat any monitor — students should use standard accounts.
- Phones, VPN apps, and portable browsers with their own encrypted DNS are not visible as SITE; the
  window title still shows the browser. For a hard block, pair this with an exam-only firewall/router
  rule that allows only the sites the test needs.
- The C++ build reports sites and window titles but not full URLs or search terms.
