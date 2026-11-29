@echo off
:: Atrium - one-time setup for the INSTRUCTOR console PC.  Right-click -> Run as administrator.
net session >nul 2>&1
if errorlevel 1 (
  echo Please right-click this file and choose "Run as administrator".
  pause & exit /b 1
)
echo Allowing student PCs to connect to the console (TCP port 50510)...
netsh advfirewall firewall delete rule name="Atrium console" >nul 2>&1
netsh advfirewall firewall add rule name="Atrium console" dir=in action=allow protocol=TCP localport=50510 >nul
echo.
echo Optional: put a name in station.txt next to AtriumConsole.exe (e.g. "Room 3 - Dr. Rahman").
echo Students see that name when they pick a session.
echo.
echo Done.
pause
