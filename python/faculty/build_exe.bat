@echo off
:: OPTIONAL: turn atrium_console.py into a standalone AtriumConsole.exe.
cd /d "%~dp0"
python -m pip install --upgrade pyinstaller || goto :err
python -m PyInstaller --noconfirm --onefile --windowed --name AtriumConsole atrium_console.py || goto :err
echo. & echo Built dist\AtriumConsole.exe & pause & exit /b 0
:err
echo Build failed. & pause & exit /b 1
