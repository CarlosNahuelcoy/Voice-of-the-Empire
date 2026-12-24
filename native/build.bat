@echo off
rem Builds version.dll (x64, static CRT). Requires Visual Studio 2022 with C++.
setlocal
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0"
if not exist build mkdir build
rc /nologo /fo build\version_dll.res version_info.rc || exit /b 1
rc /nologo /dOVERLAY /fo build\version_exe.res version_info.rc || exit /b 1
cl /nologo /O2 /MT /EHsc /W4 /std:c++17 /utf-8 /DUNICODE /D_UNICODE vote_bridge.cpp vote_util.cpp vote_loc.cpp vote_llm.cpp vote_brain.cpp vote_ui.cpp vote_guipatch.cpp vote_click.cpp /LD /Fe:build\version.dll /Fo:build\ /link /DEF:version.def build\version_dll.res /NOLOGO || exit /b 1
echo OK build\version.dll
cl /nologo /O2 /MT /EHsc /W4 /std:c++17 /utf-8 /DUNICODE /D_UNICODE vote_overlay.cpp /Fe:build\vote_overlay.exe /Fo:build\ /link /SUBSYSTEM:WINDOWS build\version_exe.res /NOLOGO || exit /b 1
echo OK build\vote_overlay.exe
