<#
Installe le mod dans un dossier de donnees Ryujinx (ou un dossier de mods du meme
format), a partir de la derniere build (build\deploy\subsdk9).

  powershell -File tools\install-mod.ps1 -DataDir <dossier de donnees Ryujinx> [-Relay a.b.c.d:47800]
  powershell -File tools\install-mod.ps1 -DataDir <dossier> -Uninstall

-DataDir : le dossier qui contient "mods", "bis", "system" (pour l'installation
           standard de Ryujinx : %APPDATA%\Ryujinx).
-Relay   : adresse IPv4:port du relais (tools\relay.py). Sans cette option le mod
           se connecte a 127.0.0.1:47800 (relais sur le meme PC).
-Password : mot de passe de la session, le meme que celui du relais (relay.py --password) ;
           63 caracteres au plus, sans espace. Il n'est jamais envoye en clair sur le reseau.

Le script n'ecrit que dans <DataDir>\mods\contents\01007ef00011e000\botw-coop.
#>
param(
    [Parameter(Mandatory = $true)][string]$DataDir,
    [string]$Relay = '',
    [string]$Password = '',
    [switch]$Uninstall
)

$ErrorActionPreference = 'Stop'
$project = Split-Path -Parent $PSScriptRoot
if (-not (Test-Path $DataDir)) { throw "Dossier introuvable : $DataDir" }
$mod = Join-Path $DataDir 'mods\contents\01007ef00011e000\botw-coop'

if ($Uninstall) {
    $generated = @('romfs\botw-coop.txt', 'romfs\botw-coop\sync-flags.bin', 'romfs\Actor\Pack\CoopPlayer.sbactorpack',
                   'romfs\Actor\ActorInfo.product.sbyml', 'romfs\System\Resource\ResourceSizeTable.product.srsizetable',
                   'romfs\Pack\Bootup.pack')
    foreach ($f in @((Join-Path $mod 'exefs\subsdk9')) + ($generated | ForEach-Object { Join-Path $mod $_ })) {
        if (Test-Path $f) { Remove-Item $f -Confirm:$false; Write-Output "retire : $f" }
    }
    exit 0
}

$src = Join-Path $project 'build\deploy\subsdk9'
if (-not (Test-Path $src)) { throw "Pas de build : lancer d'abord plugin\build.sh (voir README.md)" }
if ($Relay -ne '' -and $Relay -notmatch '^\d{1,3}(\.\d{1,3}){3}:\d{1,5}$') { throw "Adresse de relais invalide : $Relay (attendu a.b.c.d:port)" }
if ($Password -ne '' -and $Password -notmatch '^[!-~]{1,63}$') { throw 'Mot de passe invalide : 1 a 63 caracteres ASCII visibles, sans espace ni accent' }

New-Item -ItemType Directory -Force (Join-Path $mod 'exefs') | Out-Null
Copy-Item $src (Join-Path $mod 'exefs\subsdk9') -Force
Write-Output "installe : $(Join-Path $mod 'exefs\subsdk9')"

# Fichiers generes depuis la RomFS de l'utilisateur (README.md, « Liste blanche ») : liste blanche
# des drapeaux, acteur CoopPlayer et tables du jeu qui le declarent.
$romfsSrc = Join-Path $project 'build\deploy\romfs'
if (Test-Path (Join-Path $romfsSrc 'botw-coop\sync-flags.bin')) {
    New-Item -ItemType Directory -Force (Join-Path $mod 'romfs') | Out-Null
    # Pack\Bootup.pack (tools\build_coop_layout.py : icone et textes du partenaire) est facultatif : s'il
    # n'a pas ete genere, retirer celui d'une installation precedente (le plugin n'affiche alors pas les textes).
    $oldPack = Join-Path $mod 'romfs\Pack\Bootup.pack'
    if (-not (Test-Path (Join-Path $romfsSrc 'Pack\Bootup.pack')) -and (Test-Path $oldPack)) {
        Remove-Item $oldPack -Confirm:$false; Write-Output "retire : $oldPack"
    }
    Copy-Item (Join-Path $romfsSrc '*') (Join-Path $mod 'romfs') -Recurse -Force
    Write-Output "installe : $(Join-Path $mod 'romfs\botw-coop\sync-flags.bin')"
} else {
    Write-Warning "Pas de liste blanche (build\deploy\romfs\botw-coop\sync-flags.bin) : aucun drapeau ne sera partage. Voir README.md."
}

$cfg = Join-Path $mod 'romfs\botw-coop.txt'
$lines = @()
if ($Relay -ne '') { $lines += "relay=$Relay" }
if ($Password -ne '') { $lines += "password=$Password" }
if ($lines.Count -gt 0) {
    New-Item -ItemType Directory -Force (Join-Path $mod 'romfs') | Out-Null
    $lines | Set-Content $cfg -Encoding ascii
    $where = if ($Relay -ne '') { $Relay } else { '127.0.0.1:47800' }
    Write-Output "relais : $where, mot de passe : $(if ($Password -ne '') { 'oui' } else { 'non' }) ($cfg)"
} elseif (Test-Path $cfg) {
    Remove-Item $cfg -Confirm:$false
    Write-Output 'relais : 127.0.0.1:47800 (ancien fichier de configuration retire)'
} else {
    Write-Output 'relais : 127.0.0.1:47800 (par defaut)'
}
