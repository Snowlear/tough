# keypass.ps1 - the upload key's password, kept on this PC so that a signed build need not ask for it.
#
#   .\tools\keypass.ps1 -Keystore C:\Users\you\keys\upload.jks            asks for the password (it is not shown),
#                                                                         tries the keystore with it, keeps it
#   .\tools\keypass.ps1 -Keystore C:\Users\you\keys\upload.jks -Forget    removes what was kept
#   & tools\keypass.ps1 -Keystore ... -Use                                for a build script: the kept password goes
#                                                                         into $env:TOUGH_KS_PASS of that process
#
# It is kept beside the keystore, in <keystore>.pass, encrypted by Windows for the account that ran this
# (DPAPI): another account or another PC cannot read it; any program this account runs can. Nothing here
# prints the password, and it is never put on a command line.
param([Parameter(Mandatory = $true)][string]$Keystore, [switch]$Forget, [switch]$Use)
$ErrorActionPreference = "Stop"
$file = "$Keystore.pass"

function Get-Plain([Security.SecureString]$s) {
    $b = [Runtime.InteropServices.Marshal]::SecureStringToBSTR($s)
    try { return [Runtime.InteropServices.Marshal]::PtrToStringBSTR($b) } finally { [Runtime.InteropServices.Marshal]::ZeroFreeBSTR($b) }
}

if ($Forget) {
    if (Test-Path $file) { Remove-Item $file -Confirm:$false; Write-Host "forgotten: $file" } else { Write-Host "nothing was kept for $Keystore" }
    return
}

if ($Use) {                                                  # a build: quietly, and never over a password that is already given
    if ($env:TOUGH_KS_PASS -or -not (Test-Path $file)) { return }
    try { $env:TOUGH_KS_PASS = Get-Plain ((Get-Content -Raw $file).Trim() | ConvertTo-SecureString) }
    catch { Write-Host "the password kept in $file could not be read (another account, or another PC?): the build will ask for it" }
    return
}

if (-not (Test-Path $Keystore)) { throw "no keystore at $Keystore" }
$typed = Read-Host -AsSecureString "Password of $Keystore (it is not shown)"
if ($typed.Length -eq 0) { throw "nothing was typed: nothing is kept" }

# does the keystore open with it? keytool is asked, with the password in its environment
$jdk = if ($env:JAVA_HOME) { $env:JAVA_HOME } else { Join-Path $HOME "Android\jdk" }
$keytool = Get-ChildItem -Path $jdk -Filter keytool.exe -Recurse -ErrorAction SilentlyContinue | Select-Object -First 1
if ($keytool) {
    $env:TOUGH_KS_TRY = Get-Plain $typed
    $ErrorActionPreference = "Continue"
    & $keytool.FullName -list -keystore $Keystore -storepass:env TOUGH_KS_TRY *> $null
    $ok = $LASTEXITCODE -eq 0
    $ErrorActionPreference = "Stop"
    Remove-Item Env:TOUGH_KS_TRY
    if (-not $ok) { throw "the keystore does not open with that password: nothing is kept" }
    Write-Host "the keystore opens with it"
} else {
    Write-Host "keytool was not found (JAVA_HOME, or ~\Android\jdk): the password is kept untried"
}
ConvertFrom-SecureString $typed | Set-Content -Encoding ascii $file
Write-Host "kept in $file, readable by this Windows account only; a signed build will not ask from now on"
Write-Host "to undo: tools\keypass.ps1 -Keystore `"$Keystore`" -Forget"
