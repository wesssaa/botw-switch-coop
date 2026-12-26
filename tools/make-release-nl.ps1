# Maakt een GitHub-release van de Nederlandse versie, die de launcher (SelfUpdate.cs) bij het starten aanbiedt.
# Assets: botw-coop-mod-nl.zip, BotwCoopLauncher.exe en update.json (versies + SHA-256).
# Gebruik:  .\make-release-nl.ps1 -Zip <pad\botw-coop-mod-nl.zip> -Exe <pad\BotwCoopLauncher.exe> [-Publish]
# VERSION in de zip is de technische naam: "v1.1-nl.10.1" was V1.1, "v1.2-nl.11.0" is V1.2, "v1.2.1-nl.11.0.1" zou V1.2.1 zijn.
# De staart is alleen voor launchers tot en met 0.99.4: die lezen het nummer achter "-nl." en moeten dat bij elke
# uitgave hoger vinden dan bij de vorige, anders bieden ze de mod niet aan. Spelers zien "V1.2"; ook de tag en de titel van de uitgave zijn zonder staart.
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
if ($mod -notmatch '^v(?<name>1\.\d+(\.\d+)?)-nl\.(?<tail>\d+(\.\d+){1,3})$' -or [version]$Matches.tail -lt [version]"11.0") {
    throw "VERSION in de zip is '$mod'; verwacht zoiets als v1.2-nl.11.0 (zie boven in dit script)."
}
$name = $Matches.name
if (($launcher -replace '\.0$', '') -ne $name) { throw "Launcher $launcher hoort niet bij mod $name (Version in BotwCoopLauncher.csproj)." }
$tag = "v$name"
$title = "V$name - NL/English - Windows (Ryujinx)"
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
    if (-not $Notes) { $Notes = $title }
    gh release create $tag -R $Repo --title $title --notes $Notes `
        (Join-Path $out "botw-coop-mod-nl.zip") (Join-Path $out "BotwCoopLauncher.exe") $json
} else {
    Write-Host "Titel: $title (tag $tag)"
    Write-Host "Klaar in $out (niet gepubliceerd; voeg -Publish toe)."
}
