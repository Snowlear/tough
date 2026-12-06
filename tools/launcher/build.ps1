# Tough Launcher on Windows: ToughLauncher.exe with its icon, from launcher.c and sys_windows.c, by the engine's
# own build.ps1. It lands in the engine's build\<target>\ (git ignores build\).
#   .\tools\launcher\build.ps1                          -> build\windows-x64\ToughLauncher.exe
#   .\tools\launcher\build.ps1 -Install C:\Tools\Tough  -> and a copy there, a place that stays for a shortcut
#   .\tools\launcher\build.ps1 -Target windows-arm64
# Started from anywhere outside an engine folder, the launcher finds the engine it was last pointed at (its
# settings: %APPDATA%\Tough Launcher\launcher.txt, the line "engine <folder>"), or asks for it.
param([ValidateSet("windows-x64", "windows-arm64")][string]$Target = "windows-x64", [string]$Install = "")
$ErrorActionPreference = "Stop"
$here = $PSScriptRoot
$root = Split-Path (Split-Path $here)
& (Join-Path $root "build.ps1") (Join-Path $here "launcher.c") -Target $Target -Name "ToughLauncher" `
    -WinExtra (Join-Path $here "launcher.rc")
$exe = Join-Path $root "build\$Target\ToughLauncher.exe"
if (-not (Test-Path $exe)) { throw "no $exe" }
if ($Install) {
    New-Item -ItemType Directory -Force $Install | Out-Null
    Copy-Item $exe (Join-Path $Install "ToughLauncher.exe") -Force
    Write-Host "installed      $(Join-Path $Install 'ToughLauncher.exe')"
}
