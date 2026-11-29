@echo off
:: Builds AtriumConsole.exe from atrium_console.cpp (+ atrium_common.h in this folder).
:: Finds g++ (Code::Blocks / Dev-C++ / MinGW / MSYS2) or Visual Studio cl. No admin needed.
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
  "C:\MinGW\bin\g++.exe" "C:\mingw64\bin\g++.exe"
  "C:\msys64\ucrt64\bin\g++.exe" "C:\msys64\mingw64\bin\g++.exe"
) do if not defined GPP if exist %%P set "GPP=%%~P"
if defined GPP (
  echo Using "%GPP%"
  "%GPP%" -std=c++11 -O2 -static -mwindows atrium_console.cpp -o AtriumConsole.exe -lws2_32 -lcomctl32 -lshell32 || goto :err
  goto :ok
)
where cl >nul 2>&1 && (
  cl /nologo /EHsc /O2 atrium_console.cpp /Fe:AtriumConsole.exe /link /SUBSYSTEM:WINDOWS || goto :err
  del /q *.obj >nul 2>&1 & goto :ok
)
echo No C++ compiler found. Install Code::Blocks, or use a Visual Studio Developer Prompt. & pause & exit /b 1
:ok
echo. & echo Built AtriumConsole.exe & pause & exit /b 0
:err
echo Build failed. & pause & exit /b 1
