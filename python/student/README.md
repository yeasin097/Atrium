# Exam Session (student)

The client you run during a lab test. **No administrator rights are needed.** It connects to your
instructor's console and, under the Student ID you type, reports the websites you visit and the
windows you open, until the test ends.

## Run it
You need Python 3 installed (it ships with Tkinter on Windows; no extra packages).
```
git clone <this-repo-url>
cd <repo>
python atrium_client.py
```
or just double-click **run.bat**.

If your PC does not have Python, ask your instructor for `AtriumClient.exe` and run that instead
(it needs no Python and no admin). It can be produced with `build_exe.bat` on any PC that has Python.

## Using it
1. Type your **Student ID**.
2. **Session:** pick your instructor's session from the list. If the list is empty, type the
   address shown on the instructor's screen (e.g. `192.168.1.20`).
3. Click **Join Session**. Keep the window open until the test ends; you may minimize it.

## What it reports (and what it does not)
- Websites you visit (from your browser history: full address and page title) and the titles of
  windows you switch to.
- It does **not** need or use admin rights, does not read your files beyond browser history, and does
  not hide itself. Private/incognito pages are **not** captured (only that a private window is open).
