@echo off
rem Voice of the Empire - uninstaller: removes only the files that Install put
rem Plain text on purpose: you can read everything it does. It downloads nothing and does not touch your saves.
rem If it cannot find the game, drag stellaris.exe onto this file.
rem Desinstalador: quita solo los archivos que puso Install. Si no encuentra el juego, arrastra stellaris.exe sobre este archivo.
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

call :say "Voice of the Empire will be removed. To cancel, close this window." "Se va a quitar Voice of the Empire. Para cancelar, cierra esta ventana."
echo.
pause
echo.
set "LEFT="
if not exist "%GAME%\version.dll" goto window
pushd "%GAME%"
set "OURS="
findstr /m /c:"Voice of the Empire" version.dll >nul 2>nul && set "OURS=1"
popd
if not defined OURS goto foreign
del /f /q "%GAME%\version.dll" 2>nul
if exist "%GAME%\version.dll" set "LEFT=1"
goto window
:foreign
call :say "The version.dll next to stellaris.exe belongs to another tool, so it stays." "El version.dll que hay junto a stellaris.exe es de otra herramienta, así que se queda."
:window
del /f /q "%GAME%\vote_overlay.exe" "%GAME%\VoiceOfTheEmpire-LICENSES.txt" 2>nul
if exist "%GAME%\vote_ui\app.js" rd /s /q "%GAME%\vote_ui" 2>nul
if exist "%GAME%\vote_overlay.exe" set "LEFT=1"
if exist "%GAME%\vote_ui\app.js" set "LEFT=1"
if not exist "%MODS%\voice_of_the_empire\events\vote_events.txt" goto removed
pushd "%MODS%"
set "HAVE="
findstr /m /b /c:"remote_file_id" voice_of_the_empire\descriptor.mod >nul 2>nul && set "HAVE=1"
popd
if defined HAVE goto removed
rd /s /q "%MODS%\voice_of_the_empire" 2>nul
del /f /q "%MODS%\voice_of_the_empire.mod" 2>nul
if exist "%MODS%\voice_of_the_empire\events\vote_events.txt" set "LEFT=1"
:removed
if defined LEFT goto notremoved
call :say "DONE. If you subscribed on the Steam Workshop, unsubscribe there too." "LISTO. Si te suscribiste en Steam Workshop, cancela también la suscripción."
echo.
call :say "Your conversations and settings, with any key you saved, are still here. Delete the folder if you do not want them:" "Tus conversaciones y ajustes, con la clave que hayas guardado, siguen aquí. Borra la carpeta si no los quieres:"
echo   "%MODS:~0,-4%\voice_of_the_empire"
goto finished
:notremoved
call :say "Not everything could be removed. Right click on this file and choose Run as administrator." "No se ha podido quitar todo. Haz clic derecho en este archivo y elige Ejecutar como administrador."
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
