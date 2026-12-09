@echo off
rem LLM maintained
rem
rem Builds the skcc command line tool into build\skcc.exe with MSVC, without
rem cmake or fibs. Run it from a Visual Studio Developer Command Prompt
rem (x64). The tool is a unity build: src\app\main.c includes the whole
rem compiler.
setlocal
cd /d "%~dp0"

where cl >nul 2>nul
if errorlevel 1 (
    echo build_win.cmd: cl.exe not found, run this script from a Visual Studio Developer Command Prompt
    exit /b 1
)

if not exist build mkdir build
cl /nologo /std:c11 /O2 /W4 /wd4100 /D_CRT_SECURE_NO_WARNINGS /Isrc /Fobuild\ /Fdbuild\ /Febuild\skcc.exe src\app\main.c
if errorlevel 1 exit /b 1
echo build_win.cmd: build\skcc.exe
