@echo off
setlocal
REM Build on Windows with MSVC (Developer Command Prompt) using the provided raylib.
REM Adjust RAYLIB_ROOT if needed.

set RAYLIB_ROOT=D:\Applications\raylib-5.5_win64_msvc16\raylib-5.5_win64_msvc16
set SRC=main.c
set OUT=lan_share.exe

where cl >nul 2>nul
if errorlevel 1 (
  echo [ERROR] cl.exe not found. Run this from a "Developer Command Prompt for VS".
  echo Alternatively use build_mingw.bat if you have gcc.
  exit /b 1
)

echo Building %OUT% ...
rc /nologo app.rc
if errorlevel 1 (
  echo Resource build failed.
  exit /b 1
)
cl /nologo /MD /utf-8 /O2 /W3 /D_CRT_SECURE_NO_WARNINGS /I"%RAYLIB_ROOT%\include" %SRC% app.res /link /LIBPATH:"%RAYLIB_ROOT%\lib" raylib.lib winmm.lib gdi32.lib user32.lib shell32.lib advapi32.lib ws2_32.lib iphlpapi.lib opengl32.lib kernel32.lib /SUBSYSTEM:WINDOWS /OUT:%OUT%
if errorlevel 1 (
  echo Build failed.
  exit /b 1
)
del app.res >nul 2>nul
del main.obj >nul 2>nul
echo Build OK: %OUT%
echo.
echo NOTE: If Windows Firewall prompts, allow access on Private networks so peers can connect.
endlocal


