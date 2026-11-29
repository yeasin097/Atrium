@echo off
:: Builds AtriumClient.exe and AtriumConsole.exe into the "dist" folder.
:: Needs Python on THIS PC only - lab PCs just get the .exe files.
cd /d "%~dp0"
python -m pip install --upgrade pyinstaller || goto :err
python -m PyInstaller --noconfirm --onefile --windowed --name AtriumClient  atrium_client.py  || goto :err
python -m PyInstaller --noconfirm --onefile --windowed --name AtriumConsole atrium_console.py || goto :err
copy /y ..\client_setup.bat  dist\ >nul 2>&1
copy /y ..\station_setup.bat dist\ >nul 2>&1
echo.
echo Built: dist\AtriumClient.exe and dist\AtriumConsole.exe
pause
exit /b 0
:err
echo Build failed.
pause
exit /b 1
