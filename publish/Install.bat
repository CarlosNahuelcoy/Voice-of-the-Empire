@echo off
rem Voice of the Empire - installer: copies the files of this zip to their places
rem Plain text on purpose: you can read everything it does. It downloads nothing and does not touch your saves.
rem If it cannot find the game, drag stellaris.exe onto this file.
rem Instalador: copia los archivos de este zip en su sitio. Si no encuentra el juego, arrastra stellaris.exe sobre este archivo.
setlocal EnableExtensions DisableDelayedExpansion
title Voice of the Empire
set "PATH=%SystemRoot%\System32;%PATH%"
for /f "tokens=2 delims=:." %%C in ('chcp') do set "OLDCP=%%C"
chcp 65001 >nul
set "ES="
for /f "tokens=3" %%L in ('reg query "HKCU\Control Panel\International" /v LocaleName 2^>nul ^| findstr REG_SZ') do set "LOC=%%L"
if /i "%LOC:~0,2%"=="es" set "ES=1"
echo.
echo   VOICE OF THE EMPIRE
echo.
set "SRC=%~dp01 - Stellaris game folder"
set "SRCMOD=%~dp02 - Documents mod folder"
if not exist "%SRC%\version.dll" goto missing
if not exist "%SRC%\vote_overlay.exe" goto missing
if not exist "%SRC%\vote_ui\app.js" goto missing

rem --- Find the game: what was dragged here, what Windows knows, Steam's libraries, or ask ---
set "GAME="
set "TRY=%~1"
call :check
for %%V in (64 32) do for /f "tokens=2,*" %%A in ('reg query "HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\Steam App 281990" /v InstallLocation /reg:%%V 2^>nul ^| findstr REG_SZ') do set "TRY=%%B" & call :check
if defined GAME goto found
set "STEAM="
for /f "tokens=2,*" %%A in ('reg query "HKCU\Software\Valve\Steam" /v SteamPath 2^>nul ^| findstr REG_SZ') do set "STEAM=%%B"
if not defined STEAM goto ask
set "STEAM=%STEAM:/=\%"
set "TRY=%STEAM%\steamapps\common\Stellaris"
call :check
if exist "%STEAM%\steamapps\libraryfolders.vdf" for /f usebackq^ tokens^=2^,4^ delims^=^" %%K in ("%STEAM%\steamapps\libraryfolders.vdf") do if /i "%%K"=="path" set "LIB=%%L" & call :library
if defined GAME goto found
:ask
call :say "I cannot find Stellaris on this PC." "No encuentro Stellaris en este PC."
call :say "Drag stellaris.exe into this window and press Enter. Press Enter alone to leave." "Arrastra stellaris.exe hasta esta ventana y pulsa Intro. Pulsa solo Intro para salir."
set "TRY="
set /p "TRY=  > "
if not defined TRY goto failed
call :check
if not defined GAME goto ask
:found
call :say "Stellaris is in:" "Stellaris se encuentra en:"
echo   "%GAME%"
echo.

rem --- The mod folder in Documents ---
set "DOCS="
for /f "tokens=2,*" %%A in ('reg query "HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\User Shell Folders" /v Personal 2^>nul ^| findstr REG_') do set "DOCS=%%B"
if not defined DOCS set "DOCS=%USERPROFILE%\Documents"
call set "DOCS=%DOCS%"
set "MODS=%DOCS%\Paradox Interactive\Stellaris\mod"
if not "%~2"=="" set "MODS=%~2"

tasklist /nh /fi "imagename eq stellaris.exe" 2>nul | find /i "stellaris.exe" >nul && goto running
tasklist /nh /fi "imagename eq vote_overlay.exe" 2>nul | find /i "vote_overlay.exe" >nul && goto running

rem --- Another tool's version.dll is never replaced ---
if not exist "%GAME%\version.dll" goto copy
pushd "%GAME%"
set "OURS="
findstr /m /c:"Voice of the Empire" version.dll >nul 2>nul && set "OURS=1"
popd
if defined OURS goto copy
call :say "There is already a version.dll from another tool next to stellaris.exe. It was left as it is." "Ya hay un version.dll de otra herramienta junto a stellaris.exe. Lo he dejado como estaba."
goto failed

:copy
call :say "Copying the program..." "Copiando el programa..."
robocopy "%SRC%" "%GAME%" /e /is /it /r:1 /w:1 >nul
if errorlevel 8 goto notcopied
fc /b "%SRC%\version.dll" "%GAME%\version.dll" >nul 2>nul || goto notcopied
fc /b "%SRC%\vote_overlay.exe" "%GAME%\vote_overlay.exe" >nul 2>nul || goto notcopied
fc /b "%SRC%\vote_ui\app.js" "%GAME%\vote_ui\app.js" >nul 2>nul || goto notcopied

rem --- The mod, only in the "full" zip and only if Steam does not bring it already ---
if not exist "%SRCMOD%\voice_of_the_empire.mod" goto done
set "HAVE="
if not exist "%GAME%\..\..\workshop\content\281990\" goto local
pushd "%GAME%\..\..\workshop\content\281990"
for /d %%D in (*) do findstr /m /b /c:"name=\"Voice of the Empire\"" "%%D\descriptor.mod" >nul 2>nul && set "HAVE=1"
popd
:local
if defined HAVE goto subscribed
if not exist "%MODS%\" goto copymod
pushd "%MODS%"
set "HAVE="
findstr /m /b /c:"name=\"Voice of the Empire\"" ugc_*.mod >nul 2>nul && set "HAVE=1"
findstr /m /b /c:"remote_file_id" voice_of_the_empire\descriptor.mod >nul 2>nul && set "HAVE=1"
popd
if defined HAVE goto subscribed
:copymod
call :say "Copying the mod..." "Copiando el mod..."
robocopy "%SRCMOD%" "%MODS%" /e /is /it /r:1 /w:1 >nul
if errorlevel 8 goto notcopied
fc /b "%SRCMOD%\voice_of_the_empire.mod" "%MODS%\voice_of_the_empire.mod" >nul 2>nul || goto notcopied
fc /b "%SRCMOD%\voice_of_the_empire\events\vote_events.txt" "%MODS%\voice_of_the_empire\events\vote_events.txt" >nul 2>nul || goto notcopied
goto done
:subscribed
call :say "You already have the mod from the Steam Workshop, so it was not copied again." "Ya tienes el mod por Steam Workshop, así que no lo he copiado otra vez."
:done
echo.
call :say "DONE. Start the launcher, turn on Voice of the Empire and play." "LISTO. Abre el launcher, activa Voice of the Empire y juega."
call :say "In your campaign, press the adviser button in the bottom bar." "En la partida, pulsa el botón del consejero en la barra inferior."
goto finished

:missing
call :say "Some files are missing. Extract the whole zip into a folder first, then open this file from there." "Faltan archivos. Extrae primero todo el zip en una carpeta y abre este archivo desde ella."
call :say "If you already did, your antivirus may have removed one of them." "Si ya lo has hecho, puede que tu antivirus haya quitado alguno."
goto failed
:notcopied
call :say "Not everything could be copied." "No se ha podido copiar todo."
call :say "Right click on this file and choose Run as administrator." "Haz clic derecho en este archivo y elige Ejecutar como administrador."
call :say "If it fails again, check whether your antivirus removed version.dll or vote_overlay.exe." "Si vuelve a fallar, mira si tu antivirus ha quitado version.dll o vote_overlay.exe."
goto failed

:running
call :say "Stellaris is still open. Close the game and open this file again." "Stellaris sigue abierto. Cierra el juego y vuelve a abrir este archivo."
goto failed
:failed
echo.
call :say "Nothing else was done." "No se ha hecho nada más."
set "CODE=1"
goto end
:finished
set "CODE=0"
:end
echo.
pause
chcp %OLDCP% >nul
exit /b %CODE%

:say
if defined ES goto say_es
echo   %~1
exit /b
:say_es
echo   %~2
exit /b

:library
set "TRY=%LIB:\\=\%\steamapps\common\Stellaris"
goto check

:check
if defined GAME exit /b
if not defined TRY exit /b
set "TRY=%TRY:"=%"
if not defined TRY exit /b
if /i "%TRY:~-14%"=="\stellaris.exe" set "TRY=%TRY:~0,-14%"
if "%TRY:~-1%"=="\" set "TRY=%TRY:~0,-1%"
if exist "%TRY%\stellaris.exe" set "GAME=%TRY%"
exit /b
