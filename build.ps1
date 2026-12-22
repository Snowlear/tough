# Build a Tough game with the Zig C compiler (used only as a compiler: no libc, no libraries).
#   .\build.ps1                                  -> build\windows-x64\bounce3d.exe
#   .\build.ps1 examples\city.c -Run
#   .\build.ps1 examples\city.c -Run -RunArgs "--threads=1"
#   .\build.ps1 examples\bounce3d.c -Target linux-arm64     (Raspberry Pi 3/4/5, 64-bit OS)
#   .\build.ps1 examples\bounce3d.c -Target macos-arm64     (a Mac's program, made here; on the Mac itself
#                                                            build.sh also makes a .app)
#   .\build.ps1 -All                             -> every example for every target
#   -Cpu baseline                                -> x86-64 builds for CPUs older than 2013 (no AVX2)
# A game that lives outside this repository passes its own main file and output folder:
#   ..\tough\build.ps1 C:\games\mygame\src\main.c -OutDir C:\games\mygame\build -Name mygame
# -Define NAME=VALUE (or NAME alone, which is 1; several: -Define ADS_REAL=1,LEVEL=3) gives -DNAME=VALUE to the
# engine's code and the game's, so a build switches a setting without its code being edited; build.sh and
# build_android.sh take the same as --define.
# -WinExtra adds files to Windows builds only: a .rc whose ICON 1 becomes the exe's and the window's icon.
param([string]$Source = "examples\bounce3d.c",
      [ValidateSet("windows-x64", "windows-arm64", "linux-x64", "linux-arm64", "macos-arm64", "macos-x64")][string]$Target = "windows-x64",
      [ValidateSet("modern", "baseline")][string]$Cpu = "baseline",
      [string]$OutDir = "", [string]$Name = "", [string[]]$WinExtra = @(), [string[]]$Define = @(),
      [string[]]$RunArgs = @(), [switch]$Run, [switch]$All)
$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$defs = @(foreach ($d in $Define) {
    if (($d -split "=", 2)[0] -cnotmatch '^[A-Za-z_][A-Za-z0-9_]*$') { throw "-Define: '$d': NAME=VALUE, NAME a C name (letters, digits, _)" }
    "-D$d"
})

$zig = Get-Command zig -ErrorAction SilentlyContinue
$zig = if ($zig) { $zig.Source } else {
    Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\zig.zig*\zig-*\zig.exe" | Select-Object -First 1 -ExpandProperty FullName
}
if (-not $zig) { throw "zig not found: winget install zig.zig" }

function Build-One($src, $target) {
    $src = if ([IO.Path]::IsPathRooted($src)) { $src } else { Join-Path $root $src }
    $name = if ($Name) { $Name } else { [IO.Path]::GetFileNameWithoutExtension($src) }
    $dir = if ($OutDir) { Join-Path $OutDir $target } else { Join-Path $root "build\$target" }
    $engine = "base", "core", "gfx", "g3d", "phys", "text", "audio", "intro" | ForEach-Object { Join-Path $root "engine\$_.c" }
    $common = "-O3", "-std=c11", "-ffreestanding", "-nostdlib", "-fno-stack-protector", "-fno-builtin",
              "-Wall", "-Wextra", "-Wno-unused-parameter", "-I", (Join-Path $root "engine")
    $common += $defs
    if ($target -like "windows-*") {
        $arch = if ($target -eq "windows-x64") { "x86_64" } else { "aarch64" }
        $out = Join-Path $dir "$name.exe"
        $plat = @((Join-Path $root "engine\platform_win32.c"), (Join-Path $root "engine\gpu_d3d11.c")) + $WinExtra
        $net = "net_win32"; $lan = "lan_win32"
        $code = "-target", "$arch-windows-gnu", "-mno-stack-arg-probe"
        $link = "-Wl,--subsystem,windows", "-Wl,--entry,tough_entry", "-lkernel32", "-luser32", "-lgdi32", "-lwinmm",
                "-lapi-ms-win-core-synch-l1-2-0"
    } elseif ($target -like "macos-*") {
        $arch = if ($target -eq "macos-x64") { "x86_64" } else { "aarch64" }
        $out = Join-Path $dir $name
        $plat = (Join-Path $root "engine\platform_macos.c"), (Join-Path $root "engine\gpu_metal.c")
        $code = "-target", "$arch-macos"
        $link = @("-lSystem")                          # the rest (AppKit, Metal, ...) is loaded when it starts
        $net = "net_macos"; $lan = "lan_macos"
    } else {
        $arch = if ($target -eq "linux-x64") { "x86_64" } else { "aarch64" }
        $out = Join-Path $dir $name
        $plat = (Join-Path $root "engine\platform_linux.c"), (Join-Path $root "engine\gpu_none.c")
        $code = "-target", "$arch-linux-none", "-fno-pie"
        $link = "-static", "-no-pie", "-s", "-Wl,--gc-sections"
        $net = "net_none"                              # no C library: no HTTPS
        $lan = "lan_linux"                             # UDP by the kernel's own calls
    }
    if ($arch -eq "x86_64") { $code += "-mcpu=" + $(if ($Cpu -eq "modern") { "x86_64_v3" } else { "x86_64" }) }
    New-Item -ItemType Directory -Force $dir | Out-Null
    # the store, the ads, the network, the local network and Play Games (store.c, store_try.c, ads.c, ads_try.c,
    # net.c and the system's own half of it, lan_*.c, cloud.c, cloud_try.c) in an archive: the linker takes each
    # only into a game that calls store_*, ads_*, net_*, lan_*, or cloud_* and achievement_*
    $tmp = Join-Path ([IO.Path]::GetTempPath()) ("tough-parts-" + [guid]::NewGuid().ToString("N"))
    New-Item -ItemType Directory -Force $tmp | Out-Null
    try {
        $parts = @()
        foreach ($f in "store", "store_try", "ads", "ads_try", "net", $net, $lan, "textin_none", "cloud", "cloud_try") {
            & $zig cc @common @code -c (Join-Path $root "engine\$f.c") -o (Join-Path $tmp "$f.o")
            if ($LASTEXITCODE -ne 0) { throw "build failed: engine\$f.c ($target)" }
            $parts += Join-Path $tmp "$f.o"
        }
        & $zig ar rcs (Join-Path $tmp "parts.a") @parts
        if ($LASTEXITCODE -ne 0) { throw "build failed: the archive of the store, the ads, the network and Play Games ($target)" }
        & $zig cc @common @code @link @engine @plat $src (Join-Path $tmp "parts.a") -o $out
        if ($LASTEXITCODE -ne 0) { throw "build failed: $src ($target)" }
    } finally { Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue }
    Write-Host ("{0,-14} {1}  ({2:N0} bytes)" -f $target, $out, (Get-Item $out).Length)
    return $out
}

if ($All) {
    foreach ($t in "windows-x64", "windows-arm64", "linux-x64", "linux-arm64") {
        Get-ChildItem (Join-Path $root "examples\*.c") | ForEach-Object { Build-One "examples\$($_.Name)" $t | Out-Null }
    }
    exit 0
}
$exe = Build-One $Source $Target
if ($Run) { & $exe @RunArgs }
