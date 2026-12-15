# Optional Authenticode signing helper for release artifacts.
# Set repository secrets SIGN_PFX_BASE64 (base64 of a .pfx) and SIGN_PFX_PASSWORD to enable.
param(
    [Parameter(Mandatory = $true)][string[]]$Files
)
$ErrorActionPreference = 'Stop'

$pfxBase64 = $env:SIGN_PFX_BASE64
$pfxPassword = $env:SIGN_PFX_PASSWORD
if ([string]::IsNullOrWhiteSpace($pfxBase64) -or [string]::IsNullOrWhiteSpace($pfxPassword)) {
    Write-Output '::notice::SIGN_PFX_BASE64 or SIGN_PFX_PASSWORD is not set; skipping code signing.'
    exit 0
}

$signtool = (Get-Command signtool.exe -ErrorAction SilentlyContinue).Source
if (-not $signtool) {
    $kits = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\bin'
    $signtool = Get-ChildItem -Path $kits -Filter signtool.exe -Recurse -ErrorAction SilentlyContinue |
        Where-Object { $_.FullName -match '\\x64\\signtool\.exe$' } |
        Sort-Object FullName -Descending |
        Select-Object -First 1 -ExpandProperty FullName
}
if (-not $signtool) { throw 'signtool.exe not found; install the Windows SDK.' }

$pfx = Join-Path ([IO.Path]::GetTempPath()) ("tinycast-sign-" + [guid]::NewGuid().ToString('N') + '.pfx')
try {
    [IO.File]::WriteAllBytes($pfx, [Convert]::FromBase64String($pfxBase64))
    foreach ($file in $Files) {
        if (-not (Test-Path $file)) { throw "Sign target not found: $file" }
        & $signtool sign /fd SHA256 /f $pfx /p $pfxPassword /tr http://timestamp.digicert.com /td SHA256 $file
        if ($LASTEXITCODE -ne 0) { throw "signtool failed for $file (exit $LASTEXITCODE)" }
    }
} finally {
    Remove-Item -Force -ErrorAction SilentlyContinue $pfx
}
