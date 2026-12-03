# Build (and optionally run) a program written in the Tough language.
#   .\lang\build.ps1 lang\examples\bounce3d.tgh -Run
param([string]$Source = (Join-Path $PSScriptRoot "examples\bounce3d.tgh"), [switch]$Run)
$ErrorActionPreference = "Stop"
$name = [IO.Path]::GetFileNameWithoutExtension($Source)
$out = Join-Path $PSScriptRoot "..\build\tough-lang\$name.exe"
python (Join-Path $PSScriptRoot "compiler\toughc.py") $Source -o $out
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
if ($Run) { & $out }
