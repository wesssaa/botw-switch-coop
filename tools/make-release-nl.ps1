# Maakt een GitHub-release van de Nederlandse versie, die de launcher (SelfUpdate.cs) bij het starten aanbiedt.
# Assets: botw-coop-mod-nl.zip, BotwCoopLauncher.exe en update.json (versies + SHA-256).
# Gebruik:  .\make-release-nl.ps1 -Zip <pad\botw-coop-mod-nl.zip> -Exe <pad\BotwCoopLauncher.exe> [-Publish]
# Zonder -Publish wordt alleen update.json gemaakt en getoond (er gaat niets naar GitHub).
param(
    [Parameter(Mandatory)] [string] $Zip,
    [Parameter(Mandatory)] [string] $Exe,
    [string] $Repo = "wesssaa/botw-switch-coop",
    [string] $Notes = "",
    [switch] $Publish
)
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.IO.Compression.FileSystem

$archive = [System.IO.Compression.ZipFile]::OpenRead((Resolve-Path $Zip))
try {
    $entry = $archive.GetEntry("VERSION")
    if (-not $entry) { throw "VERSION ontbreekt in $Zip" }
    $reader = New-Object System.IO.StreamReader($entry.Open())
    $mod = $reader.ReadToEnd().Trim()
    $reader.Close()
} finally { $archive.Dispose() }

$launcher = (Get-Item $Exe).VersionInfo.ProductVersion -replace '\+.*$', ''
$out = Join-Path ([System.IO.Path]::GetTempPath()) ("botwcoop-release-" + [guid]::NewGuid())
New-Item -ItemType Directory $out | Out-Null
Copy-Item $Zip (Join-Path $out "botw-coop-mod-nl.zip")
Copy-Item $Exe (Join-Path $out "BotwCoopLauncher.exe")
$info = [ordered]@{
    mod        = $mod
    launcher   = $launcher
    zip_sha256 = (Get-FileHash (Join-Path $out "botw-coop-mod-nl.zip") -Algorithm SHA256).Hash
    exe_sha256 = (Get-FileHash (Join-Path $out "BotwCoopLauncher.exe") -Algorithm SHA256).Hash
}
$json = Join-Path $out "update.json"
[System.IO.File]::WriteAllText($json, ($info | ConvertTo-Json))
Get-Content $json

if ($Publish) {
    if (-not $Notes) { $Notes = "Mod $mod, launcher $launcher" }
    gh release create $mod -R $Repo --title $mod --notes $Notes `
        (Join-Path $out "botw-coop-mod-nl.zip") (Join-Path $out "BotwCoopLauncher.exe") $json
} else {
    Write-Host "Klaar in $out (niet gepubliceerd; voeg -Publish toe)."
}
