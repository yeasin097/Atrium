@echo off
:: OPTIONAL: turn atrium_client.py into a standalone AtriumClient.exe (for PCs without Python).
:: Run this on any one PC that has Python; copy dist\AtriumClient.exe to the lab PCs.
cd /d "%~dp0"
python -m pip install --upgrade pyinstaller || goto :err
python -m PyInstaller --noconfirm --onefile --windowed --name AtriumClient atrium_client.py || goto :err
echo. & echo Built dist\AtriumClient.exe & pause & exit /b 0
:err
echo Build failed. & pause & exit /b 1
