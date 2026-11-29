@echo off
:: Builds AtriumClient.exe and AtriumConsole.exe from the C++ sources.
:: Finds g++ from Code::Blocks / Dev-C++ / MinGW / MSYS2, or Visual Studio's cl.
setlocal
cd /d "%~dp0"

set "GPP="
where g++ >nul 2>&1 && set "GPP=g++"
if not defined GPP for %%P in (
  "%ProgramFiles%\CodeBlocks\MinGW\bin\g++.exe"
  "%ProgramFiles(x86)%\CodeBlocks\MinGW\bin\g++.exe"
  "%ProgramFiles(x86)%\Dev-Cpp\MinGW64\bin\g++.exe"
  "%ProgramFiles%\Dev-Cpp\MinGW64\bin\g++.exe"
  "%ProgramFiles(x86)%\Embarcadero\Dev-Cpp\TDM-GCC-64\bin\g++.exe"
  "C:\MinGW\bin\g++.exe"
  "C:\mingw64\bin\g++.exe"
  "C:\msys64\ucrt64\bin\g++.exe"
  "C:\msys64\mingw64\bin\g++.exe"
) do if not defined GPP if exist %%P set "GPP=%%~P"

if defined GPP (
  echo Using "%GPP%"
  for %%D in ("%GPP%") do if not "%%~dpD"=="" set "PATH=%%~dpD;%PATH%"
  "%GPP%" -std=c++11 -O2 -static -mwindows atrium_client.cpp  -o AtriumClient.exe  -lws2_32 -lshell32 || goto :err
  "%GPP%" -std=c++11 -O2 -static -mwindows atrium_console.cpp -o AtriumConsole.exe -lws2_32 -lcomctl32 -lshell32 || goto :err
  goto :ok
)

where cl >nul 2>&1
if not errorlevel 1 (
  echo Using Visual Studio cl
  cl /nologo /EHsc /O2 atrium_client.cpp  /Fe:AtriumClient.exe  /link /SUBSYSTEM:WINDOWS || goto :err
  cl /nologo /EHsc /O2 atrium_console.cpp /Fe:AtriumConsole.exe /link /SUBSYSTEM:WINDOWS || goto :err
  del /q *.obj >nul 2>&1
  goto :ok
)

echo No C++ compiler found. Install Code::Blocks (with MinGW), or run this from a
echo "Developer Command Prompt for Visual Studio".
pause
exit /b 1

:ok
copy /y ..\client_setup.bat  . >nul 2>&1
copy /y ..\station_setup.bat . >nul 2>&1
echo.
echo Built AtriumClient.exe and AtriumConsole.exe in %CD%
pause
exit /b 0

:err
echo Build failed.
pause
exit /b 1
