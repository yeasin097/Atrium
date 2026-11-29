# Exam Session (student, C++)

The C++ build of the client. **No administrator rights are needed.** Same behaviour as the Python
client, except it reports visited-site **domains** and window titles (not full URLs).

## Build
Needs any C++ compiler (Code::Blocks / Dev-C++ / MinGW g++, or Visual Studio). Keep
`atrium_common.h` next to `atrium_client.cpp`.
```
git clone <this-repo-url>
cd <repo>
build.bat
```
`build.bat` finds the compiler itself, or compile by hand:
```
g++ -std=c++11 -O2 -static -mwindows atrium_client.cpp -o AtriumClient.exe -lws2_32 -lshell32
```
The resulting `AtriumClient.exe` is standalone and runs with no Python and no admin.

## Using it
1. Type your **Student ID**.
2. **Session:** pick your instructor's session, or type the address shown on the instructor's screen.
3. Click **Join Session**; keep the window open until the test ends (you may minimize it).

It does not need or use admin, and does not hide itself.
