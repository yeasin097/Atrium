# Atrium Console (instructor, C++)

The C++ build of the console. Same behaviour as the Python console, except it shows visited-site
**domains** and window titles (not full URLs). Works with either client (C++ or Python) on the LAN.

## Build
Any C++ compiler; keep `atrium_common.h` next to `atrium_console.cpp`.
```
build.bat
```
or by hand:
```
g++ -std=c++11 -O2 -static -mwindows atrium_console.cpp -o AtriumConsole.exe -lws2_32 -lcomctl32 -lshell32
```

## One-time: let students connect
Run **station_setup.bat** as administrator once on this PC (adds inbound TCP 50510). Or allow the
Windows firewall prompt the first time you open the console.

Optionally put a name in **station.txt** next to the program (e.g. `Room 3 - Dr. Rahman`); students
see it when they pick a session.

## During a test
Open the console (top bar shows its address and name), have students join with their ID, click a
student to filter, and edit **watchlist.txt** / **ignore.txt** (created on first run), then
**Reload lists**.

## Students need NO admin
The client captures via browser domains + window titles without admin. **optional_enable_incognito_capture.bat**
is NOT required — run it (as admin, on a lab PC) only to also capture private/incognito browsing.
