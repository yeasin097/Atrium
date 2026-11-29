@echo off
:: OPTIONAL / ADVANCED - NOT required. Atrium works on students with NO admin rights.
:: Run this (as admin) on a lab PC ONLY if you also want to capture private/incognito browsing.
net session >nul 2>&1
if errorlevel 1 (
  echo Please right-click this file and choose "Run as administrator".
  pause & exit /b 1
)

echo [1/4] Turning on Windows DNS-Client logging (lets Atrium see every website)...
wevtutil sl Microsoft-Windows-DNS-Client/Operational /e:true /ms:52428800

echo [2/4] Stopping browsers from hiding lookups with "Secure DNS" (DNS-over-HTTPS)...
reg add "HKLM\SOFTWARE\Policies\Google\Chrome" /v DnsOverHttpsMode /t REG_SZ /d off /f >nul
reg add "HKLM\SOFTWARE\Policies\Google\Chrome" /v BuiltInDnsClientEnabled /t REG_DWORD /d 0 /f >nul
reg add "HKLM\SOFTWARE\Policies\Microsoft\Edge" /v DnsOverHttpsMode /t REG_SZ /d off /f >nul
reg add "HKLM\SOFTWARE\Policies\Microsoft\Edge" /v BuiltInDnsClientEnabled /t REG_DWORD /d 0 /f >nul
reg add "HKLM\SOFTWARE\Policies\BraveSoftware\Brave" /v DnsOverHttpsMode /t REG_SZ /d off /f >nul
reg add "HKLM\SOFTWARE\Policies\Mozilla\Firefox\DNSOverHTTPS" /v Enabled /t REG_DWORD /d 0 /f >nul
reg add "HKLM\SOFTWARE\Policies\Mozilla\Firefox\DNSOverHTTPS" /v Locked /t REG_DWORD /d 1 /f >nul

echo [3/4] Allowing the PC to hear the console's announcement (firewall)...
netsh advfirewall firewall delete rule name="Atrium discovery" >nul 2>&1
netsh advfirewall firewall add rule name="Atrium discovery" dir=in action=allow protocol=UDP localport=50511 >nul

echo [4/4] Installing AtriumClient.exe so it opens automatically at login...
if exist "%~dp0AtriumClient.exe" (
  mkdir "%ProgramData%\Atrium" >nul 2>&1
  copy /y "%~dp0AtriumClient.exe" "%ProgramData%\Atrium\AtriumClient.exe" >nul
  powershell -NoProfile -Command "$s=(New-Object -ComObject WScript.Shell).CreateShortcut('%ProgramData%\Microsoft\Windows\Start Menu\Programs\StartUp\Exam Session.lnk');$s.TargetPath='%ProgramData%\Atrium\AtriumClient.exe';$s.Save()"
  powershell -NoProfile -Command "$s=(New-Object -ComObject WScript.Shell).CreateShortcut('%Public%\Desktop\Exam Session.lnk');$s.TargetPath='%ProgramData%\Atrium\AtriumClient.exe';$s.Save()"
  echo     Installed. A shortcut named "Exam Session" is on the desktop and in Startup.
) else (
  echo     AtriumClient.exe not found next to this script - skipped.
)

echo.
echo Done. Restart any open browsers so the new settings apply.
pause
