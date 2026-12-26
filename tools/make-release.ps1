<#
Prepare les fichiers d'une release pour le launcher (rien n'est publie) :
  build\release\botw-coop-mod.zip    : subsdk9 (plugin, notre code), scripts de generation, relais, VERSION
  build\release\BotwCoopLauncher.exe : le launcher (un seul fichier)
  build\release\launcher.json        : {"version": "a.b.c"}, version de cet executable
  build\release\SHA256SUMS           : empreintes des trois fichiers ci-dessus

  powershell -ExecutionPolicy Bypass -File tools\make-release.ps1 -Version 0.96.0
  powershell -ExecutionPolicy Bypass -File tools\make-release.ps1 -Version 1.0.0-rc.1

Une candidate est fabriquee dans build\release-candidates\<version>. Le launcher
conserve sa version numerique et tools\launcher\RELEASED reste reserve aux releases stables.

Version du launcher : elle ne change que si ses sources ont change depuis la derniere release
(empreinte gardee dans tools\launcher\RELEASED : "<version> <empreinte>"). Sinon l'executable est
recompile avec l'ancienne version et le launcher des joueurs ne se retelecharge pas (il compare
launcher.json a sa propre version). -NewLauncher force une nouvelle version.

Le plugin est recompile ici sans option d'essai (plugin\build.sh, COOP_DEFINES vide) : la v0.99.17 avait
ete publiee avec la compilation d'un essai (COOP_REMOTE_PAD, COOP_TEST_GODMODE), restee dans build\deploy.
Aucun fichier du jeu n'entre dans l'archive : le launcher genere tout sur le PC du joueur.
La publication (release GitHub du depot public, etiquette v<Version>, les trois fichiers) se fait
a part, sur accord.
#>
param([Parameter(Mandatory = $true)][string]$Version, [switch]$NewLauncher)

$ErrorActionPreference = 'Stop'
$project = Split-Path -Parent $PSScriptRoot
if ($Version -notmatch '^(\d+\.\d+\.\d+)(?:-rc\.([1-9]\d*))?$') { throw "Version attendue : a.b.c ou a.b.c-rc.n (recu : $Version)" }
$numericVersion = $Matches[1]
$candidate = $Matches.ContainsKey(2)
$out = if ($candidate) { Join-Path $project "build\release-candidates\$Version" } else { Join-Path $project 'build\release' }
$stage = Join-Path $out 'stage'
if (Test-Path -LiteralPath $stage) {
    $resolvedStage = (Resolve-Path -LiteralPath $stage).Path
    if ($resolvedStage -ne $stage -or ((Get-Item -LiteralPath $stage).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw "Dossier de fabrication inattendu : $resolvedStage"
    }
    Remove-Item -LiteralPath $resolvedStage -Recurse -Force -Confirm:$false
}
New-Item -ItemType Directory -Force (Join-Path $stage 'scripts') | Out-Null
$utf8 = New-Object Text.UTF8Encoding($false)

# Recompilation de production dans un dossier distinct des builds utilises par les essais.
$buildOutput = "release-builds/$Version"
$plugin = Join-Path $project "build\$buildOutput\subsdk9"
$previous = @{}
foreach ($key in 'MSYSTEM', 'COOP_DEFINES', 'COOP_MAKE_ARGS', 'COOP_PATCH_HEADER', 'COOP_PROJECT', 'COOP_OUT', 'COOP_WORK') {
    $previous[$key] = [Environment]::GetEnvironmentVariable($key)
}
try {
    $env:MSYSTEM = 'MSYS'
    $env:COOP_DEFINES = ''
    $env:COOP_MAKE_ARGS = ''
    $env:COOP_PATCH_HEADER = '1'
    $env:COOP_PROJECT = $project
    $env:COOP_OUT = $buildOutput
    $env:COOP_WORK = Join-Path $env:USERPROFILE "botwcoop-release-$Version"
    & C:\msys64\usr\bin\bash.exe -lc 'IFS=; P=$(cygpath -u "$COOP_PROJECT"); export COOP_WORK=$(cygpath -u "$COOP_WORK"); mkdir -p "$P/build/$COOP_OUT"; bash "$P/plugin/build.sh" "$COOP_PROJECT" > "$P/build/$COOP_OUT/build.log" 2>&1'
    if ($LASTEXITCODE -ne 0) { throw "Compilation du plugin de production en echec (build/$buildOutput/build.log)" }
} finally {
    foreach ($key in $previous.Keys) { [Environment]::SetEnvironmentVariable($key, $previous[$key], 'Process') }
}
if (-not (Test-Path $plugin)) { throw "Pas de plugin compile ($plugin)" }
"Plugin recompile sans option d'essai : $((Get-Item $plugin).Length) octets"
Copy-Item $plugin (Join-Path $stage 'subsdk9')
foreach ($s in 'gamedata_names.py', 'audit_quest_objects.py', 'build_sync_flags.py','build_travel_points.py', 'build_puppet.py', 'build_item_names.py', 'build_cutscenes.py', 'build_combat_stats.py', 'build_coop_layout.py', 'build_tracks.py', 'tracks.json', 'relay.py', 'coop_ledger.py', 'ledger_admin.py', 'testmaat.py') {
    Copy-Item (Join-Path $project "tools\$s") (Join-Path $stage "scripts\$s")
}
[IO.File]::WriteAllText((Join-Path $stage 'VERSION'), "v$Version", $utf8)

$checksums = Join-Path $out 'SHA256SUMS'
if (Test-Path -LiteralPath $checksums) { Remove-Item -LiteralPath $checksums -Confirm:$false }
$zip = Join-Path $out 'botw-coop-mod.zip'
if (Test-Path $zip) { Remove-Item $zip -Confirm:$false }
Add-Type -AssemblyName System.IO.Compression.FileSystem
[IO.Compression.ZipFile]::CreateFromDirectory($stage, $zip)

# Empreinte des sources du launcher (fichiers suivis par git, fins de ligne normalisees)
$launcherDir = Join-Path $project 'tools\launcher'
$sha = [Security.Cryptography.SHA256]::Create()
$all = New-Object Text.StringBuilder
Get-ChildItem $launcherDir -File | Where-Object { $_.Extension -in '.cs', '.csproj', '.config' } | Sort-Object Name | ForEach-Object {
    $text = [IO.File]::ReadAllText($_.FullName) -replace "`r`n", "`n"
    $h = [BitConverter]::ToString($sha.ComputeHash($utf8.GetBytes($text))) -replace '-', ''
    [void]$all.Append("$($_.Name):$h|")
}
$hash = ([BitConverter]::ToString($sha.ComputeHash($utf8.GetBytes($all.ToString()))) -replace '-', '').Substring(0, 16)
$releasedFile = Join-Path $launcherDir 'RELEASED'
$launcherVersion = $numericVersion
if (-not $NewLauncher -and (Test-Path $releasedFile)) {
    $prev = ([IO.File]::ReadAllText($releasedFile)).Trim() -split '\s+'
    if ($prev.Count -eq 2 -and $prev[1] -eq $hash) { $launcherVersion = $prev[0] }
}
if ($candidate) {
    "Launcher de la candidate : $launcherVersion"
} elseif ($launcherVersion -eq $Version) {
    [IO.File]::WriteAllText($releasedFile, "$Version $hash`n", $utf8)
    "Launcher modifie : nouvelle version $Version (tools\launcher\RELEASED mis a jour, a commiter)"
} else {
    "Launcher inchange : il garde la version $launcherVersion (les joueurs ne le retelechargent pas)"
}

$dotnet = Join-Path $project 'build\tools\dotnet\dotnet.exe'
$launcherOut = if ($candidate) { Join-Path $stage 'launcher' } else { Join-Path $project 'build\launcher' }
& $dotnet publish (Join-Path $launcherDir 'BotwCoopLauncher.csproj') -c Release -o $launcherOut "-p:Version=$launcherVersion" | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'Compilation du launcher en echec' }
Copy-Item (Join-Path $launcherOut 'BotwCoopLauncher.exe') (Join-Path $out 'BotwCoopLauncher.exe') -Force
[IO.File]::WriteAllText((Join-Path $out 'launcher.json'), "{`"version`": `"$launcherVersion`"}`n", $utf8)

$sums = foreach ($name in 'botw-coop-mod.zip', 'BotwCoopLauncher.exe', 'launcher.json') {
    $file = Get-Item -LiteralPath (Join-Path $out $name)
    $hash = (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash
    Write-Host ('{0,-24} {1,12:N0} octets  SHA256 {2}' -f $file.Name, $file.Length, $hash)
    '{0} *{1}' -f $hash.ToLowerInvariant(), $file.Name
}
[IO.File]::WriteAllLines($checksums, [string[]]$sums, $utf8)
