@echo off
rem Builds version.dll and vote_overlay.exe into native\build. Double click it.
rem Needs Visual Studio 2022 (any edition, or the free Build Tools) with "Desktop development with C++".
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VS="
if exist "%VSWHERE%" for /f "usebackq delims=" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%I"
if not defined VS goto novs
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || goto novs
cd /d "%~dp0"
if not exist build mkdir build
rc /nologo /fo build\version_dll.res version_info.rc || goto failed
rc /nologo /dOVERLAY /fo build\version_exe.res version_info.rc || goto failed
cl /nologo /O2 /MT /EHsc /W4 /std:c++17 /utf-8 /DUNICODE /D_UNICODE vote_bridge.cpp vote_util.cpp vote_loc.cpp vote_llm.cpp vote_brain.cpp vote_ui.cpp vote_guipatch.cpp vote_click.cpp /LD /Fe:build\version.dll /Fo:build\ /link /DEF:version.def build\version_dll.res /NOLOGO || goto failed
echo OK build\version.dll
cl /nologo /O2 /MT /EHsc /W4 /std:c++17 /utf-8 /DUNICODE /D_UNICODE vote_overlay.cpp /Fe:build\vote_overlay.exe /Fo:build\ /link /SUBSYSTEM:WINDOWS build\version_exe.res /NOLOGO || goto failed
echo OK build\vote_overlay.exe
set "CODE=0"
goto end
:novs
echo Visual Studio 2022 with "Desktop development with C++" was not found.
echo Get it free from https://visualstudio.microsoft.com/downloads/
:failed
echo BUILD FAILED
set "CODE=1"
:end
if not defined NOPAUSE pause
exit /b %CODE%
