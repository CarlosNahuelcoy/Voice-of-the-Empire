# Installs the mod, the DLL, the window program and its page. Never touches a running game:
# without -Wait it stops if Stellaris is open; with -Wait it installs once the game is closed.
param([switch]$Wait, [string]$Game = 'D:\SteamLibrary\steamapps\common\Stellaris')
$ErrorActionPreference = 'Stop'
$base = Split-Path $PSScriptRoot -Parent
$mods = [Environment]::GetFolderPath('MyDocuments') + '\Paradox Interactive\Stellaris\mod'

function Test-Running { [bool](Get-Process stellaris, vote_overlay -ErrorAction SilentlyContinue) }
if (Test-Running) {
    if (-not $Wait) { 'JUEGO ABIERTO: no se instala.'; exit 2 }
    while (Test-Running) { Start-Sleep -Seconds 3 }
    Start-Sleep -Seconds 2
}
# Steam's launcher writes the Workshop number into the installed copy when the mod is uploaded: keep it, or
# the next update would become a different Workshop item.
# It goes only in the installed copy: in the zips, Install.bat would take it as "already have it from the Workshop".
$dst = "$mods\voice_of_the_empire\descriptor.mod"; $id = $null
if (Test-Path $dst) { $id = Select-String -Path $dst -Pattern '^\s*remote_file_id=' | Select-Object -First 1 }
robocopy "$base\mod\voice_of_the_empire" "$mods\voice_of_the_empire" /MIR /XF "*_vote_main_bottom.gui" /NJH /NJS /NP /NFL /NDL | Out-Null
if ($id -and -not (Select-String -Path $dst -Pattern '^\s*remote_file_id=' -Quiet)) { [IO.File]::AppendAllText($dst, "`n" + $id.Line.Trim()) }
robocopy "$base\native\vote_ui" "$game\vote_ui" /MIR /NJH /NJS /NP /NFL /NDL | Out-Null
$ok = $true
foreach ($f in 'version.dll', 'vote_overlay.exe') {
    Copy-Item "$base\native\build\$f" "$game\$f" -Force
    $same = (Get-FileHash "$base\native\build\$f").Hash -eq (Get-FileHash "$game\$f").Hash
    "${f}: $same"; $ok = $ok -and $same
}
$ev = 'events\vote_report_events.txt'
$same = (Get-FileHash "$base\mod\voice_of_the_empire\$ev").Hash -eq (Get-FileHash "$mods\voice_of_the_empire\$ev").Hash
"mod: $same"; $ok = $ok -and $same
if ($ok) { 'INSTALADO'; exit 0 } else { 'FALLO'; exit 1 }
