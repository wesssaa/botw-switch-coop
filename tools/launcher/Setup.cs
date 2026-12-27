using System.Diagnostics;
using System.IO.Compression;
using System.Net;
using System.Net.Http.Headers;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using LibHac.Common;
using LibHac.Common.Keys;
using LibHac.Fs;
using LibHac.Fs.Fsa;
using LibHac.FsSystem;
using LibHac.Spl;
using LibHac.Tools.Es;
using LibHac.Tools.Fs;
using LibHac.Tools.FsSystem;
using LibHac.Tools.FsSystem.NcaUtils;
using LibHac.Tools.FsSystem.RomFs;
using Path = System.IO.Path;

namespace BotwCoopLauncher;

/// <summary>Une version publiee du mod (release GitHub du depot public).</summary>
public sealed class Release
{
    public string Tag = "";
    public string ModZipUrl = "";
    public string LauncherUrl = "";
    /// <summary>
    /// Version de l'executable joint, lue dans l'asset launcher.json ({"version": "a.b.c"}) ; elle ne
    /// change que si le launcher a change (tools/make-release.ps1). Absente : etiquette de la release.
    /// </summary>
    public Version LauncherVersion;
    public Version Version => ParseVersion(Tag);

    public static Version ParseVersion(string tag)
    {
        var t = (tag ?? "").Trim().TrimStart('v', 'V');
        return Version.TryParse(t, out var v) ? v : new Version(0, 0);
    }
}

/// <summary>
/// Installation du mod : telechargement de la release, lecture des fichiers du jeu de l'utilisateur,
/// generation des fichiers du mod (scripts Python du projet), copie dans Ryujinx.
/// </summary>
public sealed class Setup
{
    /// <summary>Depot public du mod (releases : botw-coop-mod.zip et BotwCoopLauncher.exe).</summary>
    public const string Repo = "dorianskyfr/BOTW-COOP-mod";
    public const string TitleId = "01007ef00011e000";

    /// <summary>
    /// Python-onderdelen: vaste versie en vaste SHA-256; klopt de hash niet, dan wordt het bestand geweigerd.
    /// Bron van de hashes (22-12-2026):
    /// - Python: SBOM van python.org, https://www.python.org/ftp/python/3.12.10/python-3.12.10-embed-amd64.zip.spdx.json;
    /// - oead en rstb: PyPI, https://pypi.org/pypi/oead/1.3.0/json en https://pypi.org/pypi/rstb/1.2.2/json.
    /// Een nieuwe versie: adres en hash samen aanpassen. De wheels worden zelf uitgepakt, pip is niet nodig.
    /// </summary>
    static readonly (string Url, string Sha256) PythonZip = (
        "https://www.python.org/ftp/python/3.12.10/python-3.12.10-embed-amd64.zip",
        "4acbed6dd1c744b0376e3b1cf57ce906f9dc9e95e68824584c8099a63025a3c3");
    static readonly (string Url, string Sha256)[] PythonWheels =
    {
        ("https://files.pythonhosted.org/packages/7b/13/1dd11eae3e952cdd59d3eda8b049d674403b2eeccb267efc1b5c47bb4da4/oead-1.3.0-cp312-cp312-win_amd64.whl",
            "818f15bf6eb814d4faa535593952ae98580ed89da1529c1d2dda913b7bf31578"),
        ("https://files.pythonhosted.org/packages/0c/9d/09a3e82d35ff036f00980577d4e586bcc92a719d7a97f5f89dfd5eed882f/rstb-1.2.2-py3-none-any.whl",
            "5f3b6a66172d5cd22c0d351bdb4d750d08953c4cab9502eded3ff4043fc83592"),
    };

    /// <summary>Taal van de objectnamen (build_item_names.py) : Nederlands.</summary>
    public const string ItemNameLanguage = "EUnl";

    /// <summary>Archief van de mod naast de launcher (bijwerken via GitHub alleen na Ja, zie SelfUpdate).</summary>
    public const string LocalModZipName = "botw-coop-mod-nl.zip";

    /// <summary>Fichiers du jeu lus par les scripts (README, « Liste blanche des drapeaux »).</summary>
    static readonly string[] RomfsPrefixes =
    {
        "/Pack/Bootup.pack", "/Pack/Bootup_" + ItemNameLanguage + ".pack", "/Pack/Bootup_EUen.pack",
        "/Actor/Pack/Npc_DungeonPriest001.sbactorpack", "/Actor/Pack/PauseMenuPlayer.sbactorpack",
        "/Actor/Pack/Armor_", "/Actor/Pack/Weapon_", "/Model/Armor_",
        "/Actor/Pack/GameROMMotorcycle.sbactorpack", "/Actor/Pack/Dm_PlayerStole2.sbactorpack",
        "/Actor/Pack/PlayerStole2_Vagrant.sbactorpack", "/Actor/Pack/Item_Conductor.sbactorpack",
        "/Actor/Pack/GameRomHorse", "/Actor/Pack/Horse_Link_Mane",
        // Doelen van de minigame boogschieten (build_puppet.py, TARGETS)
        "/Actor/Pack/YabusameMato.sbactorpack", "/Actor/Pack/FldObj_KorokTarget_A_01.sbactorpack",
        "/Actor/Pack/TwnObj_FlightTraningTarget_A_01.sbactorpack",
        // Eigen banen voor de minigames (build_tracks.py, BASE_ACTOR en LOOKS)
        "/Actor/Pack/DgnObj_Hrl_Box1x1x4Center_02_Col.sbactorpack", "/Actor/Pack/FldObj_StableHostelWoodDeck_A_01.sbactorpack",
        "/Model/FldObj_StableHostelWoodDeck_A.",
        "/Actor/Pack/FldObj_DLC_WaterShrineGround_A_01.sbactorpack", "/Model/FldObj_DLC_WaterShrineGround_A.",
        "/Actor/ActorInfo.product.sbyml", "/System/Resource/ResourceSizeTable.product.srsizetable",
        "/Event/Demo",
    };

    static readonly string[] QuestAuditPrefixes = { "/Pack/TitleBG.pack", "/Map/MainField/" };

    readonly Action<string> _log;
    readonly Action<int> _progress;
    int _at;   // waar de balk nu staat
    // Pas maken als er iets te downloaden is: dat scheelt bij het opstarten.
    static readonly Lazy<HttpClient> s_http = new(CreateHttp);
    static HttpClient Http => s_http.Value;

    public Setup(Action<string> log, Action<int> progress)
    {
        _log = log;
        _progress = progress;
    }

    /// <summary>De balk gaat alleen vooruit, en alleen als er iets verandert.</summary>
    void Report(int percent)
    {
        if (percent <= _at)
            return;
        _at = percent;
        _progress(percent);
    }

    static HttpClient CreateHttp()
    {
        var http = new HttpClient { Timeout = TimeSpan.FromMinutes(10) };
        // Nom de client generique (GitHub exige un User-Agent) ; aucune donnee personnelle.
        http.DefaultRequestHeaders.UserAgent.Add(new ProductInfoHeaderValue("BotwCoopLauncher", LauncherVersion.ToString()));
        return http;
    }

    public static Version LauncherVersion => Assembly.GetExecutingAssembly().GetName().Version ?? new Version(0, 0);

    internal static string Work => Settings.WorkDir;

    // ---- Releases ----

    public async Task<Release> GetLatestReleaseAsync()
    {
        using var req = new HttpRequestMessage(HttpMethod.Get, $"https://api.github.com/repos/{Repo}/releases/latest");
        req.Headers.Accept.Add(new MediaTypeWithQualityHeaderValue("application/vnd.github+json"));
        using var resp = await Http.SendAsync(req);
        if (resp.StatusCode == System.Net.HttpStatusCode.NotFound)
            return null; // pas encore de release publiee
        resp.EnsureSuccessStatusCode();
        var json = JsonNode.Parse(await resp.Content.ReadAsStringAsync());
        var rel = new Release { Tag = (string)json?["tag_name"] ?? "" };
        string infoUrl = null;
        foreach (var a in json?["assets"]?.AsArray() ?? new JsonArray())
        {
            var name = (string)a?["name"] ?? "";
            var url = (string)a?["browser_download_url"] ?? "";
            if (!url.StartsWith($"https://github.com/{Repo}/releases/download/", StringComparison.Ordinal))
                continue; // on ne telecharge que depuis les releases du depot
            if (name.Equals("botw-coop-mod.zip", StringComparison.OrdinalIgnoreCase))
                rel.ModZipUrl = url;
            else if (name.Equals("BotwCoopLauncher.exe", StringComparison.OrdinalIgnoreCase))
                rel.LauncherUrl = url;
            else if (name.Equals("launcher.json", StringComparison.OrdinalIgnoreCase))
                infoUrl = url;
        }
        if (infoUrl != null)
        {
            try
            {
                var info = JsonNode.Parse(await Http.GetStringAsync(infoUrl));
                rel.LauncherVersion = Release.ParseVersion((string)info?["version"]);
            }
            catch (Exception)
            {
                // Illisible : on retombe sur l'etiquette de la release.
            }
        }
        return rel;
    }

    /// <summary>
    /// Staat de mod niet (goed) in de emulator, dan is het modarchief nodig om te kunnen spelen. Vorige installatie afgebroken,
    /// of een andere emulator gekozen waar de mod nog niet in staat: anders start het spel met een halve mod of zonder mod.
    /// </summary>
    static bool ModMissing(Options o)
    {
        var dataDir = o.Settings.RyujinxDataDir(o.DataDirOverride);
        return o.Settings.InstallPending || !File.Exists(Path.Combine(ModTarget(dataDir), "exefs", "subsdk9"))
            || (!string.IsNullOrEmpty(o.Settings.InstalledDataDir) && !PathEquals(o.Settings.InstalledDataDir, dataDir));
    }

    /// <summary>De host heeft ook de server nodig (kan weggehaald zijn door een virusscanner of opruimprogramma).</summary>
    static bool RelayMissing(Options o) => o.Settings.Host && !RelayFilesPresent();

    /// <summary>Moet er voor het spelen (opnieuw) geïnstalleerd worden, ook als er geen andere versie klaarstaat?</summary>
    public static bool NeedsInstall(Options o) => string.IsNullOrEmpty(o.Settings.InstalledVersion) || ModMissing(o) || RelayMissing(o);

    /// <summary>Hetzelfde, terwijl het modarchief ontbreekt?</summary>
    public static bool NeedsArchive(Options o) => ZipVersion(o.LocalModZip) == null && NeedsInstall(o);

    /// <summary>Staat er naast de launcher een andere versie klaar die bij « Spelen » geïnstalleerd wordt?</summary>
    public static bool NeedsUpdate(Options o) => !o.Settings.HoldVersion && ZipVersion(o.LocalModZip) is { } zip
        && (zip != o.Settings.InstalledVersion || OtherBuild(o.Settings, o.LocalModZip));

    /// <summary>
    /// Zelfde versienaam, maar een andere inhoud dan wat er geïnstalleerd is (proefversie, of een opnieuw uitgegeven versie).
    /// Vergelijkt met het bewaarde archief; is dat er niet, dan telt alleen de naam.
    /// </summary>
    internal static bool OtherBuild(Settings s, string zip)
    {
        try
        {
            if (s.HoldVersion || string.IsNullOrEmpty(s.InstalledModZip) || !File.Exists(s.InstalledModZip) || ZipVersion(zip) is not { } version
                || version != s.InstalledVersion || ZipVersion(s.InstalledModZip) != version)
                return false;
            return !File.ReadAllBytes(zip).AsSpan().SequenceEqual(File.ReadAllBytes(s.InstalledModZip));
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            return false;
        }
    }

    /// <summary>
    /// Avant de jouer : installe la derniere version du mod si celle installee est differente
    /// (le relais refuse deux versions differentes). Renvoie vrai si une mise a jour a ete installee.
    /// Sans reseau, on garde la version installee.
    /// </summary>
    public async Task<bool> UpdateIfNeededAsync(Options o)
    {
        // Versie lokaal: alleen het archief naast de launcher telt, er wordt niets gedownload.
        var zipVersion = ZipVersion(o.LocalModZip);
        if (ModMissing(o))
        {
            _log(L.T("De mod staat niet volledig in de emulator: opnieuw installeren.", "The mod is not fully installed in the emulator: installing again."));
            await InstallAsync(o);
            return true;
        }
        if (RelayMissing(o))
        {
            _log(L.T("De server van het spel (of Python) is weg: opnieuw installeren.", "The game server (or Python) is gone: installing again."));
            await InstallAsync(o);
            return true;
        }
        if (zipVersion == null)
        {
            _log(L.T($"Geen modarchief gevonden ({LocalModZipName} naast de launcher): versie {SelfUpdate.Show(o.Settings.InstalledVersion)} blijft.",
                $"No mod archive found ({LocalModZipName} next to the launcher): version {SelfUpdate.Show(o.Settings.InstalledVersion)} stays."));
            return false;
        }
        if (zipVersion == o.Settings.InstalledVersion && !OtherBuild(o.Settings, o.LocalModZip))
        {
            _log(L.T($"Mod is bijgewerkt ({SelfUpdate.Show(o.Settings.InstalledVersion)}).", $"Mod is up to date ({SelfUpdate.Show(o.Settings.InstalledVersion)})."));
            return false;
        }
        if (o.Settings.HoldVersion)
        {
            _log(L.T($"Versie {SelfUpdate.Show(o.Settings.InstalledVersion)} blijft na het terugzetten: versie {SelfUpdate.Show(zipVersion)} "
                 + "installeer je met de knop « Installeren / bijwerken ».",
                 $"Version {SelfUpdate.Show(o.Settings.InstalledVersion)} stays after the rollback: install version {SelfUpdate.Show(zipVersion)} "
                 + "with the « Install / update » button."));
            return false;
        }
        _log(L.T($"Mod bijwerken: {SelfUpdate.Show(o.Settings.InstalledVersion)} → {SelfUpdate.Show(zipVersion)}", $"Updating mod: {SelfUpdate.Show(o.Settings.InstalledVersion)} → {SelfUpdate.Show(zipVersion)}"));
        await InstallAsync(o);
        return true;
    }

    /// <summary>Versie in het VERSION-bestand van een modarchief, of null als het archief ontbreekt.</summary>
    public static string ZipVersion(string zip)
    {
        if (string.IsNullOrEmpty(zip) || !File.Exists(zip))
            return null;
        try
        {
            using var archive = ZipFile.OpenRead(zip);
            var entry = archive.GetEntry("VERSION");
            if (entry == null)
                return "local";
            using var reader = new StreamReader(entry.Open());
            var v = reader.ReadToEnd().Trim();
            return v.Length == 0 ? "local" : v;
        }
        catch (Exception)
        {
            return null;
        }
    }

    /// <summary>
    /// Capture d'ecran du depot public (docs/evidence, deja publiee dans le README), telechargee une
    /// fois puis gardee dans le cache. ref = etiquette de release (ou "main"). null si indisponible.
    /// </summary>
    public static async Task<string> CachedRepoImageAsync(string file, string gitRef)
    {
        var dest = Path.Combine(Work, "cache", "captures", file);
        if (File.Exists(dest))
            return dest;
        try
        {
            var url = $"https://raw.githubusercontent.com/{Repo}/{Uri.EscapeDataString(gitRef)}/docs/evidence/{Uri.EscapeDataString(file)}";
            var data = await Http.GetByteArrayAsync(url);
            Directory.CreateDirectory(Path.GetDirectoryName(dest)!);
            await File.WriteAllBytesAsync(dest, data);
            return dest;
        }
        catch (Exception)
        {
            return null; // hors ligne : le carrousel reste vide
        }
    }

    /// <summary>Bestand met vaste SHA-256 in Work/downloads; een goede kopie van een vorige keer wordt hergebruikt.</summary>
    async Task<string> DownloadPinnedAsync((string Url, string Sha256) file)
    {
        var dest = Path.Combine(Work, "downloads", Path.GetFileName(file.Url));
        if (File.Exists(dest) && SelfUpdate.FileSha256(dest).Equals(file.Sha256, StringComparison.OrdinalIgnoreCase))
            return dest;
        _log(L.T($"Downloaden: {file.Url}", $"Downloading: {file.Url}"));
        Directory.CreateDirectory(Path.GetDirectoryName(dest)!);
        try
        {
            await Net.RetryAsync(async () => { await SelfUpdate.DownloadAsync(file.Url, file.Sha256, dest + ".part", null); return true; }, _log);
        }
        catch (Exception e)
        {
            throw new InvalidOperationException(L.T("Voor de eerste installatie moet de launcher Python ophalen, en dat lukt nu niet. ",
                "The first installation needs to download Python, and that does not work right now. ") + Net.Explain(e)
                + L.T(" Klik daarna opnieuw op « Spelen »; wat al binnen is, wordt bewaard.", " Then click « Play » again; what was already downloaded is kept."), e);
        }
        File.Move(dest + ".part", dest, true);
        return dest;
    }

    // Zelf-update van de launcher is verwijderd: deze versie downloadt of vervangt zichzelf nooit.

    // ---- Installation ----

    public sealed class Options
    {
        public Settings Settings;
        /// <summary>Dossier de donnees de Ryujinx impose (essais) ; sinon detecte.</summary>
        public string DataDirOverride;
        /// <summary>Archive du mod locale (essais, ou hors ligne) ; sinon telechargee.</summary>
        public string LocalModZip;
        public Release Release;
    }

    /// <summary>Plaatst de mod. Wat er daarna in de instellingen anders is zonder dat de speler het koos, gaat terug (SettingsGuard).</summary>
    public async Task InstallAsync(Options o)
    {
        SettingsGuard.ByUpdate = true;   // alleen in deze taak en wat die aanroept
        try { await InstallStepsAsync(o); }
        finally { SettingsGuard.End(o.Settings, _log); }
    }

    async Task InstallStepsAsync(Options o)
    {
        var s = o.Settings;
        _progress(_at = 0);
        CheckInputs(s);
        var dataDir = s.RyujinxDataDir(o.DataDirOverride);
        var keys = KeysFile(dataDir);
        if (!File.Exists(keys))
            throw new InvalidOperationException(L.T($"Sleutels niet gevonden: {keys}. Start de emulator eerst één keer met je sleutels (prod.keys) geïnstalleerd.",
                $"Keys not found: {keys}. Start the emulator once first with your keys (prod.keys) installed."));

        // 1. Archive du mod (toujours locale : jamais telechargee depuis GitHub)
        if (string.IsNullOrEmpty(o.LocalModZip) || !File.Exists(o.LocalModZip))
            throw new InvalidOperationException(L.T($"Modarchief niet gevonden: {(string.IsNullOrEmpty(o.LocalModZip) ? LocalModZipName : o.LocalModZip)}. "
                + $"Zet {LocalModZipName} in dezelfde map als de launcher.",
                $"Mod archive not found: {(string.IsNullOrEmpty(o.LocalModZip) ? LocalModZipName : o.LocalModZip)}. "
                + $"Put {LocalModZipName} in the same folder as the launcher."));
        string zip = o.LocalModZip, version = "local";
        var modDir = Path.Combine(Work, "mod");
        // Extraction a cote puis echange : une archive abimee laisse la version installee intacte.
        var fresh = modDir + ".new";
        if (Directory.Exists(fresh))
            Directory.Delete(fresh, true);
        ZipFile.ExtractToDirectory(zip, fresh);
        if (!File.Exists(Path.Combine(fresh, "subsdk9")))
        {
            Directory.Delete(fresh, true);
            throw new InvalidOperationException(L.T("Modarchief onvolledig (subsdk9 ontbreekt).", "Mod archive incomplete (subsdk9 is missing)."));
        }
        SettingsBackup.Create(s, dataDir, _log);
        SettingsGuard.Begin(s, dataDir, ryujinx: false);
        // Vanaf hier is de installatie half tot hij klaar is: dat staat op schijf, zodat « Spelen » hem na afbreken overdoet.
        s.InstallPending = true;
        s.Save();
        if (Directory.Exists(modDir))
            Directory.Delete(modDir, true);
        Directory.Move(fresh, modDir);
        var modVersion = File.Exists(Path.Combine(modDir, "VERSION")) ? File.ReadAllText(Path.Combine(modDir, "VERSION")).Trim() : version;
        _log(L.T($"Mod: versie {SelfUpdate.Show(modVersion)}", $"Mod: version {SelfUpdate.Show(modVersion)}"));
        Report(10);

        // 2. Fichiers generes depuis le jeu de l'utilisateur (une fois par version et par copie du jeu)
        var generated = Path.Combine(Work, "generated", "romfs");
        var scripts = Path.Combine(modDir, "scripts");
        var questAudit = Path.Combine(scripts, "audit_quest_objects.py");
        var hasQuestAudit = File.Exists(questAudit);
        var questLocal = Path.Combine(Work, "generated", "quest-local.tsv");
        var syncFlags = Path.Combine(generated, "botw-coop", "sync-flags.bin");
        var key = GenerationKey(s, modDir);
        if (s.GeneratedKey != key || !File.Exists(Path.Combine(generated, "Actor", "ActorInfo.product.sbyml"))
            || !File.Exists(syncFlags) || (hasQuestAudit && !File.Exists(questLocal)))
        {
            var python = await EnsurePythonAsync();
            Report(20);
            var romfs = Path.Combine(Work, "romfs-1.9.0");
            ExtractRomfs(keys, s.BaseNsp, s.UpdateNsp, romfs, hasQuestAudit);
            s.GeneratedKey = "";
            s.Save();
            if (Directory.Exists(Path.Combine(Work, "generated")))
                Directory.Delete(Path.Combine(Work, "generated"), true);
            Directory.CreateDirectory(Path.Combine(generated, "botw-coop"));
            var flags = Path.Combine(Work, "generated", "flags.tsv");
            await RunAsync(python, $"-I \"{Path.Combine(scripts, "gamedata_names.py")}\" \"{romfs}\" \"{flags}\"", L.T("catalogus van de vlaggen", "flag catalogue"), 42, 12);
            var syncArgs = $"-I \"{Path.Combine(scripts, "build_sync_flags.py")}\" \"{flags}\" \"{syncFlags}\"";
            if (hasQuestAudit)
            {
                // La liste compilee dans le plugin couvre aussi le DLC, que le lanceur n'extrait pas.
                await RunAsync(python, $"-I \"{questAudit}\" \"{romfs}\" - \"{flags}\" \"{questLocal}\"", L.T("persoonlijke questvoorwerpen", "personal quest items"), 52, 18);
                syncArgs += $" \"{questLocal}\"";
            }
            await RunAsync(python, syncArgs, L.T("witte lijst", "whitelist"), 54, 3);
            await RunAsync(python, $"-I \"{Path.Combine(scripts, "build_travel_points.py")}\" \"{romfs}\" \"{Path.Combine(generated, "botw-coop", "travel-points.txt")}\"", L.T("reispunten", "travel points"), 55, 1);
            await RunAsync(python, $"-I \"{Path.Combine(scripts, "build_puppet.py")}\" \"{romfs}\" \"{generated}\" --kleding-volgt", L.T("Link van je partner, harnassen, wapens", "your partner's Link, armour, weapons"), 76, 30);
            await RunAsync(python, $"-I \"{Path.Combine(scripts, "build_item_names.py")}\" \"{romfs}\" {ItemNameLanguage} \"{generated}\"", L.T("namen van voorwerpen (Nederlands)", "item names (Dutch)"), 77, 1);
            // Engelse namen voor als de launcher op EN staat (lang=en, plugin config.cpp kiest item-names-en.bin).
            try
            {
                await RunAsync(python, $"-I \"{Path.Combine(scripts, "build_item_names.py")}\" \"{romfs}\" EUen \"{generated}\" item-names-en.bin", L.T("namen van voorwerpen (Engels)", "item names (English)"), 78, 1);
            }
            catch (Exception e) when (!s_aborted)
            {
                // Niet nodig om te spelen: zonder dit bestand toont de mod de Nederlandse namen.
                _log(L.T($"Engelse namen van voorwerpen niet gemaakt: {e.Message}", $"English item names not created: {e.Message}"));
            }
            if (File.Exists(Path.Combine(scripts, "build_cutscenes.py")))
                await RunAsync(python, $"-I \"{Path.Combine(scripts, "build_cutscenes.py")}\" \"{romfs}\" \"{generated}\"", L.T("lijst met tussenfilmpjes", "list of cutscenes"), 79, 1);
            if (File.Exists(Path.Combine(scripts, "build_combat_stats.py")))
                await RunAsync(python, $"-I \"{Path.Combine(scripts, "build_combat_stats.py")}\" \"{romfs}\" \"{generated}\"", L.T("aanvalskracht en verdediging (elkaar raken)", "attack power and defence (hitting each other)"), 80, 2);
            // Layouts van het spel voor de co-op (Pack/Bootup.pack), na build_puppet (leest diens tabel met groottes) :
            // icoon van de partner op de kaart (pijl van Link in oranje i.p.v. het blad-stempel) en de tekstvakken voor
            // de partner in het pauzemenu en onder de klok. Niet nodig om te spelen: mislukt het, dan geen Bootup.pack
            // (gewoon stempel, en de plugin toont die twee teksten niet; de levensbalk boven de partner blijft).
            var coopLayout = Path.Combine(scripts, "build_coop_layout.py");
            if (File.Exists(coopLayout))
            {
                try
                {
                    await RunAsync(python, $"-I \"{coopLayout}\" \"{romfs}\" \"{generated}\"", L.T("icoon en teksten van je partner in het spel", "your partner's icon and texts in the game"), 85, 8);
                }
                catch (Exception e) when (!s_aborted)
                {
                    var half = Path.Combine(generated, "Pack");
                    if (Directory.Exists(half))
                        Directory.Delete(half, true);
                    _log(L.T($"Icoon en teksten van de partner niet gemaakt (gewoon stempel, geen tekst in pauzemenu en bij de klok): {e.Message}",
                        $"Partner icon and texts not created (plain stamp, no text in the pause menu or by the clock): {e.Message}"));
                }
            }
            // Eigen banen voor de minigames, na build_puppet (vult diens lijst van acteurs en groottes aan). Mislukt het, dan speelt
            // al het andere gewoon door: de mod zegt bij zo'n baan dat hij ontbreekt.
            var tracks = Path.Combine(scripts, "build_tracks.py");
            if (File.Exists(tracks))
            {
                try
                {
                    await RunAsync(python, $"-I \"{tracks}\" \"{romfs}\" \"{generated}\"", L.T("eigen banen voor de minigames", "custom minigame tracks"), 90, 8);
                }
                catch (Exception e) when (!s_aborted)
                {
                    RemoveTracks(generated);
                    _log(L.T($"Eigen banen voor de minigames niet gemaakt; de rest werkt gewoon. {e.Message}",
                        $"Custom minigame tracks not created; everything else works. {e.Message}"));
                }
            }
            s.GeneratedKey = key;
        }
        else
        {
            _log(L.T("Modbestanden zijn al gemaakt voor deze versie en dit spel.", "Mod files were already built for this version and this game."));
            if (!File.Exists(PythonExe))
                await EnsurePythonAsync();   // de server draait er ook op
        }
        Report(90);

        // 3. Copie dans Ryujinx. Zijn instellingen pas nu onthouden: het maken hiervoor duurt minuten, en dan kan de speler er zelf in zitten.
        SettingsGuard.AddRyujinx(s, dataDir);
        var target = ModTarget(dataDir);
        Directory.CreateDirectory(Path.Combine(target, "exefs"));
        File.Copy(Path.Combine(modDir, "subsdk9"), Path.Combine(target, "exefs", "subsdk9"), true);
        // Bootup.pack van een eerdere installatie weghalen als hij nu niet gemaakt is (build_coop_layout.py).
        var oldPack = Path.Combine(target, "romfs", "Pack", "Bootup.pack");
        if (!File.Exists(Path.Combine(generated, "Pack", "Bootup.pack")) && File.Exists(oldPack))
            File.Delete(oldPack);
        // Banen van een eerdere installatie ook: zonder hun acteurs in de nieuwe ActorInfo zou de mod ze neerzetten terwijl ze niet bestaan.
        RemoveTracks(Path.Combine(target, "romfs"));
        CopyTree(generated, Path.Combine(target, "romfs"));
        WriteModConfig(target, s);
        _log(L.T($"Mod geïnstalleerd in {target}", $"Mod installed in {target}"));
        if (Eden.IsEdenDataDir(dataDir))
        {
            EnsureEdenUpdate(dataDir, s.UpdateNsp);
        }
        else
        {
            if (s.FixIgnoreMissingServices)
                FixRyujinxConfig(dataDir);
            EnsureUpdateSelected(dataDir, s.UpdateNsp);
        }
        RememberInstalledZip(s, zip, modVersion);
        s.InstalledVersion = modVersion;
        s.InstalledDataDir = dataDir;
        s.InstallPending = false;
        // Installatie vanuit het archief naast de launcher: automatisch bijwerken gaat weer aan
        // (RollbackAsync zet HoldVersion daarna zelf weer op waar).
        s.HoldVersion = false;
        s.Save();
        Report(100);
    }

    /// <summary>Haalt de eigen banen (build_tracks.py) uit een romfs-map; de lijst eerst, want zonder die lijst zet de mod niets neer.</summary>
    internal static void RemoveTracks(string romfs)
    {
        var list = Path.Combine(romfs, "botw-coop", "tracks.bin");
        if (File.Exists(list))
            File.Delete(list);
        foreach (var dir in new[] { Path.Combine(romfs, "Model"), Path.Combine(romfs, "Actor", "Pack") }.Where(Directory.Exists))
            foreach (var file in Directory.GetFiles(dir, "CoopTrack_*"))
                File.Delete(file);
    }

    /// <summary>
    /// Garde l'archive de chaque version installee dans Work/versions (deux au plus : l'actuelle et la
    /// precedente). Les archives locales d'essai y sont copiees aussi, le fichier d'origine pouvant disparaitre.
    /// </summary>
    internal static void RememberInstalledZip(Settings s, string zip, string modVersion)
    {
        var dir = Path.Combine(Work, "versions");
        Directory.CreateDirectory(dir);
        var safe = string.Concat(modVersion.Select(c => char.IsLetterOrDigit(c) || c == '.' || c == '-' ? c : '_'));
        var kept = Path.Combine(dir, $"botw-coop-mod-{safe}.zip");
        if (!string.Equals(Path.GetFullPath(zip), Path.GetFullPath(kept), StringComparison.OrdinalIgnoreCase))
            File.Copy(zip, kept, true);
        if (!string.IsNullOrEmpty(s.InstalledVersion) && s.InstalledVersion != modVersion
            && !string.IsNullOrEmpty(s.InstalledModZip) && File.Exists(s.InstalledModZip))
        {
            s.PreviousVersion = s.InstalledVersion;
            s.PreviousModZip = s.InstalledModZip;
        }
        s.InstalledModZip = kept;
        foreach (var old in Directory.GetFiles(dir, "botw-coop-mod-*.zip"))
            if (!PathEquals(old, kept) && !PathEquals(old, s.PreviousModZip))
                File.Delete(old);
    }

    static bool PathEquals(string a, string b) => !string.IsNullOrEmpty(a) && !string.IsNullOrEmpty(b)
        && string.Equals(Path.GetFullPath(a), Path.GetFullPath(b), StringComparison.OrdinalIgnoreCase);

    public static bool CanRollback(Settings s) => !string.IsNullOrEmpty(s.PreviousModZip) && File.Exists(s.PreviousModZip);

    /// <summary>
    /// Reinstalle la version precedente depuis son archive gardee. Les sauvegardes ne sont pas touchees ; les deux
    /// joueurs doivent avoir la meme version (le relais refuse un protocole different).
    /// </summary>
    public async Task<string> RollbackAsync(Options o)
    {
        var s = o.Settings;
        if (!CanRollback(s))
            throw new InvalidOperationException(L.T("Er is geen vorige versie bewaard op deze pc.", "No previous version is kept on this PC."));
        var target = s.PreviousVersion;
        _log(L.T($"Terug naar versie {SelfUpdate.Show(target)} (huidige: {SelfUpdate.Show(s.InstalledVersion)}).", $"Back to version {SelfUpdate.Show(target)} (current: {SelfUpdate.Show(s.InstalledVersion)})."));
        o.LocalModZip = s.PreviousModZip;
        await InstallAsync(o);
        s.HoldVersion = true;
        s.Save();
        return L.T($"Versie {SelfUpdate.Show(s.InstalledVersion)} opnieuw geïnstalleerd. Iedereen moet dezelfde versie gebruiken.",
            $"Version {SelfUpdate.Show(s.InstalledVersion)} reinstalled. Everyone must use the same version.");
    }

    static void CheckInputs(Settings s)
    {
        if (string.IsNullOrEmpty(s.RyujinxExe) || !File.Exists(s.RyujinxExe))
            throw new InvalidOperationException(L.T("Kies de emulator (Ryujinx.exe of eden.exe).", "Choose the emulator (Ryujinx.exe or eden.exe)."));
        if (!File.Exists(s.BaseNsp))
            throw new InvalidOperationException(L.T("Kies het basisspel (.nsp of .xci).", "Choose the base game (.nsp or .xci)."));
        if (!File.Exists(s.UpdateNsp))
            throw new InvalidOperationException(L.T("Kies de update 1.9.0 (.nsp).", "Choose update 1.9.0 (.nsp)."));
    }

    public static string ModTarget(string dataDir) => Eden.IsEdenDataDir(dataDir)
        ? Eden.ModTarget(dataDir)
        : Path.Combine(dataDir, "mods", "contents", TitleId, "botw-coop");

    /// <summary>Fichier prod.keys de l'emulateur (Ryujinx : system\, Eden : keys\).</summary>
    public static string KeysFile(string dataDir) => Eden.IsEdenDataDir(dataDir)
        ? Eden.KeysFile(dataDir)
        : Path.Combine(dataDir, "system", "prod.keys");

    /// <summary>Eden : la mise a jour 1.9.0 doit etre installee dans sa NAND (voir Eden.cs).</summary>
    void EnsureEdenUpdate(string dataDir, string updateNsp)
    {
        var n = Eden.InstallNsp(updateNsp, dataDir, _log);
        _log(n > 0 ? L.T($"Eden: update 1.9.0 geïnstalleerd ({n} bestanden).", $"Eden: update 1.9.0 installed ({n} files).")
            : L.T("Eden: update 1.9.0 was al geïnstalleerd.", "Eden: update 1.9.0 was already installed."));
    }

    internal static string GenerationKey(Settings s, string modDir)
    {
        var sb = new StringBuilder();
        foreach (var f in new[] { s.BaseNsp, s.UpdateNsp })
            sb.Append(Path.GetFileName(f)).Append('|').Append(new FileInfo(f).Length).Append('|');
        foreach (var f in Directory.GetFiles(Path.Combine(modDir, "scripts")).OrderBy(x => x, StringComparer.Ordinal))
            sb.Append(Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(f)))).Append('|');
        // Taal van de objectnamen: bij een andere taal opnieuw genereren.
        sb.Append(ItemNameLanguage);
        return Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(sb.ToString())));
    }

    internal static void CopyTree(string src, string dst, Func<string, bool> skipDirectory = null)
    {
        Directory.CreateDirectory(dst);
        foreach (var file in Directory.EnumerateFiles(src))
            File.Copy(file, Path.Combine(dst, Path.GetFileName(file)), true);
        foreach (var dir in Directory.EnumerateDirectories(src))
            if (skipDirectory?.Invoke(dir) != true)
                CopyTree(dir, Path.Combine(dst, Path.GetFileName(dir)), skipDirectory);
    }

    void WriteModConfig(string target, Settings s)
    {
        var lines = new List<string>();
        var relay = RelayFor(s);
        if (!string.IsNullOrEmpty(relay))
            lines.Add($"relay={relay}");
        if (!string.IsNullOrEmpty(s.Password))
            lines.Add($"password={s.Password}");
        if (!s.Host)
            lines.Add("role=guest");   // ook zonder verbinding weet de mod dan dat hij op de host moet wachten (host_wait.cpp)
        lines.AddRange(Together.Lines);
        var cfg = Path.Combine(target, "romfs", "botw-coop.txt");
        Directory.CreateDirectory(Path.GetDirectoryName(cfg)!);
        File.WriteAllLines(cfg, lines, new UTF8Encoding(false));
        _log($"Server: {(string.IsNullOrEmpty(relay) ? "127.0.0.1:47800" : relay)}, {L.T("wachtwoord", "password")}: {(string.IsNullOrEmpty(s.Password) ? L.T("nee", "no") : L.T("ja", "yes"))}");
    }

    /// <summary>Hote : son propre relais sur son adresse de reseau local ; invite : l'adresse saisie.</summary>
    public static string RelayFor(Settings s)
    {
        if (s.Host)
        {
            var ip = LanAddress();
            return ip == null ? "" : $"{ip}:47800";
        }
        var a = (s.RelayAddress ?? "").Trim();
        if (a.Length > 0 && !a.Contains(':'))
            a += ":47800";
        return a;
    }

    /// <summary>
    /// Test de connexion au relais : connexion TCP (3 s au plus), lecture de la premiere ligne
    /// (HELLO &lt;id&gt; &lt;version du protocole&gt; &lt;defi&gt;), puis fermeture sans rien envoyer : le relais
    /// note juste une connexion et un depart. Renvoie un message pour l'utilisateur.
    /// </summary>
    /// <param name="myMod">Eigen modversie om aan de host door te geven (alleen als gast), of null.</param>
    public static async Task<ServerInfo> TestRelayAsync(string address, string myMod = null)
    {
        var a = (address ?? "").Trim();
        if (a.Length == 0)
            return new(false, L.T("Vul het adres van de host in.", "Enter the host's address."));
        var host = a;
        var port = 47800;
        var colon = a.LastIndexOf(':');
        if (colon > 0 && int.TryParse(a[(colon + 1)..], out var p))
        {
            host = a[..colon];
            port = p;
        }
        try
        {
            using var client = new TcpClient();
            using var cts = new CancellationTokenSource(TimeSpan.FromSeconds(3));
            await client.ConnectAsync(host, port, cts.Token);
            client.ReceiveTimeout = 3000;
            using var reader = new StreamReader(client.GetStream(), Encoding.ASCII);
            var hello = await reader.ReadLineAsync(cts.Token) ?? "";
            var parts = hello.Split(' ', StringSplitOptions.RemoveEmptyEntries);
            if (parts.Length >= 3 && parts[0] == "HELLO")
            {
                // Een server die de 5e waarde niet kent, begrijpt MOD ook niet: dan niets sturen.
                if (parts.Length >= 5 && PartnerMod.IsVersion(myMod))
                    await client.GetStream().WriteAsync(Encoding.ASCII.GetBytes($"MOD {myMod}\n"), cts.Token);
                return new(true, L.T($"Server van het spel bereikbaar ({host}:{port}, protocol v{parts[2]}).",
                    $"Game server reachable ({host}:{port}, protocol v{parts[2]})."),
                    int.TryParse(parts[2], out var protocol) ? protocol : 0,
                    parts.Length >= 5 && PartnerMod.IsVersion(parts[4]) ? parts[4] : null, parts.Length >= 5);
            }
            return new(false, L.T($"{host}:{port} antwoordt, maar het is niet de server van BOTW Coop.",
                $"{host}:{port} answers, but it is not the BOTW Coop server."));
        }
        catch (OperationCanceledException)
        {
            return new(false, L.T($"Geen antwoord van {host}:{port} binnen 3 s. Controleer het adres, of de host op « Spelen » heeft geklikt, " +
                           "en of de Windows-firewall van de host Python toestaat (privénetwerk).",
                           $"No answer from {host}:{port} within 3 s. Check the address, whether the host clicked « Play », " +
                           "and whether the host's Windows firewall allows Python (private network)."));
        }
        catch (SocketException e) when (e.SocketErrorCode == SocketError.ConnectionRefused)
        {
            return new(false, L.T($"{host} weigert de verbinding: de server draait niet. De host moet op « Spelen » klikken.",
                $"{host} refuses the connection: the server is not running. The host must click « Play »."));
        }
        catch (Exception e)
        {
            return new(false, L.T($"Verbinden met {host}:{port} mislukt: {e.Message}", $"Connecting to {host}:{port} failed: {e.Message}"));
        }
    }

    /// <summary>
    /// Adresse IPv4 privee du reseau local (VPN exclus). Les cartes physiques (Wi-Fi, Ethernet) passent
    /// d'abord : constate le 2026-11-16 chez l'utilisateur, un VPN commercial (CyberGhost, WireGuard) avait
    /// une adresse 10.x et etait choisi a la place du Wi-Fi 192.168.x, injoignable pour un joueur du reseau local.
    /// </summary>
    public static string LanAddress() => PrivateAddress(physicalOnly: true) ?? PrivateAddress(physicalOnly: false);

    static bool IsPhysicalNic(NetworkInterface nic)
    {
        var d = (nic.Name + " " + nic.Description).ToLowerInvariant();
        foreach (var word in new[] { "vpn", "wireguard", "tap-windows", "tunnel", "virtual", "hyper-v", "vmware", "virtualbox", "cyberghost", "openvpn", "wintun", "radmin" })
            if (d.Contains(word))
                return false;
        return nic.NetworkInterfaceType is NetworkInterfaceType.Ethernet or NetworkInterfaceType.Wireless80211
            or NetworkInterfaceType.GigabitEthernet or NetworkInterfaceType.FastEthernetT or NetworkInterfaceType.FastEthernetFx;
    }

    static string PrivateAddress(bool physicalOnly)
    {
        foreach (var nic in NetworkInterface.GetAllNetworkInterfaces())
        {
            if (nic.OperationalStatus != OperationalStatus.Up || nic.NetworkInterfaceType == NetworkInterfaceType.Loopback || IsVpnNic(nic))
                continue;
            if (physicalOnly && !IsPhysicalNic(nic))
                continue;
            foreach (var u in nic.GetIPProperties().UnicastAddresses)
            {
                if (u.Address.AddressFamily != AddressFamily.InterNetwork)
                    continue;
                var b = u.Address.GetAddressBytes();
                var isPrivate = b[0] == 10 || (b[0] == 172 && b[1] >= 16 && b[1] <= 31) || (b[0] == 192 && b[1] == 168);
                if (isPrivate)
                    return u.Address.ToString();
            }
        }
        return null;
    }

    /// <summary>
    /// Interface d'un VPN prive entre joueurs : Tailscale, ZeroTier ou Radmin VPN (nom ou description de la
    /// carte reseau), ou adresse dans 100.64.0.0/10 (plage partagee utilisee par Tailscale, RFC 6598).
    /// Radmin VPN utilise des adresses 26.0.0.0/8 : reconnues seulement sur une carte « radmin ».
    /// </summary>
    static bool IsVpnNic(NetworkInterface nic)
    {
        var text = (nic.Name + " " + nic.Description).ToLowerInvariant();
        if (text.Contains("tailscale") || text.Contains("zerotier") || text.Contains("radmin"))
            return true;
        foreach (var u in nic.GetIPProperties().UnicastAddresses)
        {
            var b = u.Address.GetAddressBytes();
            if (u.Address.AddressFamily == AddressFamily.InterNetwork && b[0] == 100 && b[1] >= 64 && b[1] <= 127)
                return true;
        }
        return false;
    }

    /// <summary>Adresse IPv4 de ce PC sur un VPN prive (Tailscale, ZeroTier, Radmin VPN), ou null.</summary>
    public static string VpnAddress()
    {
        string fallback = null;
        foreach (var nic in NetworkInterface.GetAllNetworkInterfaces())
        {
            if (nic.OperationalStatus != OperationalStatus.Up || !IsVpnNic(nic))
                continue;
            var radmin = (nic.Name + " " + nic.Description).Contains("radmin", StringComparison.OrdinalIgnoreCase);
            foreach (var u in nic.GetIPProperties().UnicastAddresses)
            {
                if (u.Address.AddressFamily != AddressFamily.InterNetwork)
                    continue;
                // Radmin VPN : de voorkeur het adres in 26.0.0.0/8 (de kaart kan ook een link-local adres hebben).
                if (radmin && u.Address.GetAddressBytes()[0] != 26)
                {
                    fallback ??= u.Address.ToString();
                    continue;
                }
                return u.Address.ToString();
            }
        }
        return fallback;
    }

    /// <summary>
    /// Ryujinx : « Ignorer les services manquants » doit etre active (sinon le jeu 1.9.0 s'arrete
    /// apres environ 2 minutes, README). Copie de securite de Config.json avant modification.
    /// </summary>
    void FixRyujinxConfig(string dataDir)
    {
        var cfg = Path.Combine(dataDir, "Config.json");
        if (!File.Exists(cfg))
        {
            _log(L.T("Config.json van Ryujinx ontbreekt: zet « Ignore Missing Services » zelf aan in Ryujinx.",
                "Ryujinx's Config.json is missing: turn on « Ignore Missing Services » yourself in Ryujinx."));
            return;
        }
        var json = JsonNode.Parse(File.ReadAllText(cfg));
        if (json is not JsonObject obj)
            return;
        if (obj["ignore_missing_services"]?.GetValue<bool>() == true)
            return;
        var backup = cfg + ".avant-botw-coop";
        if (!File.Exists(backup))
            File.Copy(cfg, backup);
        obj["ignore_missing_services"] = true;
        RyujinxSession.WriteJson(cfg, obj);   // in een keer vervangen
        _log(L.T($"Ryujinx: « Ignore Missing Services » aangezet (reservekopie: {backup}).", $"Ryujinx: « Ignore Missing Services » turned on (backup: {backup})."));
    }

    /// <summary>
    /// Ryujinx applique la mise a jour choisie dans games\&lt;titre&gt;\updates.json
    /// ({"selected": chemin, "paths": [...]}, format ecrit aussi par tools/run-live.ps1).
    /// </summary>
    void EnsureUpdateSelected(string dataDir, string updateNsp)
    {
        var file = Path.Combine(dataDir, "games", TitleId, "updates.json");
        JsonObject obj = null;
        if (File.Exists(file))
            obj = JsonNode.Parse(File.ReadAllText(file)) as JsonObject;
        obj ??= new JsonObject();
        if (string.Equals((string)obj["selected"], updateNsp, StringComparison.OrdinalIgnoreCase))
            return;
        if (File.Exists(file) && !File.Exists(file + ".avant-botw-coop"))
            File.Copy(file, file + ".avant-botw-coop");
        var paths = obj["paths"] as JsonArray ?? new JsonArray();
        if (!paths.Any(p => string.Equals((string)p, updateNsp, StringComparison.OrdinalIgnoreCase)))
            paths.Add(updateNsp);
        obj["paths"] = paths.DeepClone();
        obj["selected"] = updateNsp;
        Directory.CreateDirectory(Path.GetDirectoryName(file)!);
        File.WriteAllText(file, obj.ToJsonString(new JsonSerializerOptions { WriteIndented = true }));
        _log(L.T("Ryujinx: update 1.9.0 gekozen voor het spel.", "Ryujinx: update 1.9.0 selected for the game."));
    }

    /// <summary>Recrit la configuration de la partie (relais, mot de passe) dans le mod deja installe.</summary>
    public void ApplyPartySettings(Settings s, string dataDirOverride)
    {
        var target = ModTarget(s.RyujinxDataDir(dataDirOverride));
        if (Directory.Exists(Path.Combine(target, "romfs")))
            WriteModConfig(target, s);
    }

    public void Uninstall(Settings s, string dataDirOverride)
    {
        var target = ModTarget(s.RyujinxDataDir(dataDirOverride));
        if (Directory.Exists(target))
        {
            Directory.Delete(target, true);
            _log(L.T($"Verwijderd: {target}", $"Removed: {target}"));
        }
        else
        {
            _log(L.T("De mod was niet geïnstalleerd.", "The mod was not installed."));
        }
        // Mod du joueur 2 (deux joueurs sur ce PC) ; son dossier et ses sauvegardes restent.
        var p2 = ModTarget(Player2DataDirFor(s));
        if (Directory.Exists(p2))
        {
            Directory.Delete(p2, true);
            _log(L.T($"Verwijderd: {p2}", $"Removed: {p2}"));
        }
        s.InstalledVersion = "";
        s.InstallPending = false;
        s.Save();
    }

    // ---- Python portable ----

    static string PythonExe => Path.Combine(Work, "python", "python.exe");

    /// <summary>Staat alles er wat de host nodig heeft om de server te starten?</summary>
    internal static bool RelayFilesPresent() => File.Exists(PythonExe) && File.Exists(Path.Combine(Work, "mod", "scripts", "relay.py"));

    async Task<string> EnsurePythonAsync()
    {
        var exe = PythonExe;
        var dir = Path.GetDirectoryName(exe)!;
        if (File.Exists(exe) && await TryRunAsync(exe, "-I -c \"import oead, rstb.util\""))
            return exe;
        _log(L.T("Draagbare Python (python.org) en de pakketten oead, rstb (PyPI) installeren…", "Installing portable Python (python.org) and the packages oead, rstb (PyPI)…"));
        // Eerst alles binnen en gecontroleerd, dan pas de oude map weg.
        var zip = await DownloadPinnedAsync(PythonZip);
        var wheels = new List<string>();
        foreach (var wheel in PythonWheels)
            wheels.Add(await DownloadPinnedAsync(wheel));
        if (Directory.Exists(dir))
            Directory.Delete(dir, true);
        ZipFile.ExtractToDirectory(zip, dir);
        // Python portable : « import site » est commente dans pythonXY._pth ; il faut l'activer pour site-packages.
        foreach (var pth in Directory.GetFiles(dir, "python*._pth"))
        {
            var text = File.ReadAllText(pth).Replace("#import site", "import site");
            File.WriteAllText(pth, text);
        }
        foreach (var wheel in wheels)
            ExtractWheel(wheel, Path.Combine(dir, "Lib", "site-packages"));
        if (!await TryRunAsync(exe, "-I -c \"import oead, rstb.util\""))
            throw new InvalidOperationException(L.T("Python is uitgepakt, maar de pakketten oead en rstb werken niet.",
                "Python was extracted, but the packages oead and rstb do not work."));
        return exe;
    }

    /// <summary>Wheel (een zip) uitpakken zoals pip: de inhoud van *.data/platlib en purelib hoort in site-packages zelf.</summary>
    static void ExtractWheel(string wheel, string sitePackages)
    {
        using var archive = ZipFile.OpenRead(wheel);
        foreach (var entry in archive.Entries.Where(e => e.Name.Length > 0))
        {
            var name = System.Text.RegularExpressions.Regex.Replace(entry.FullName, @"^[^/]+\.data/(platlib|purelib)/", "");
            var dest = Path.Combine(sitePackages, name.Replace('/', Path.DirectorySeparatorChar));
            Directory.CreateDirectory(Path.GetDirectoryName(dest)!);
            entry.ExtractToFile(dest, true);
        }
    }

    static async Task<bool> TryRunAsync(string exe, string args)
    {
        try
        {
            using var p = Process.Start(new ProcessStartInfo(exe, args)
            { UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, RedirectStandardError = true });
            if (p == null)
                return false;
            await p.WaitForExitAsync();
            return p.ExitCode == 0;
        }
        catch (Exception)
        {
            return false;
        }
    }

    /// <summary>Script dat nu draait (installatie), en of de speler de installatie heeft afgebroken.</summary>
    static volatile Process s_script;
    static volatile bool s_aborted;

    /// <summary>Installatie afbreken (launcher gaat dicht): het script stoppen, zodat het geen bestanden bezet houdt.</summary>
    public static void AbortInstall()
    {
        s_aborted = true;
        try { s_script?.Kill(true); }
        catch (Exception e) when (e is InvalidOperationException or System.ComponentModel.Win32Exception) { /* al klaar */ }
    }

    /// <summary>
    /// Draait een script. De scripts melden zelf geen voortgang: de balk loopt daarom langzaam naar <paramref name="to"/>, op gevoel van
    /// de tijd die het meestal duurt (<paramref name="seconds"/>), en komt daar pas als het script echt klaar is.
    /// </summary>
    async Task RunAsync(string exe, string args, string what, int to, int seconds)
    {
        if (s_aborted)
            throw new OperationCanceledException();
        _log($"→ {what}");
        var psi = new ProcessStartInfo(exe, args)
        {
            UseShellExecute = false, CreateNoWindow = true,
            RedirectStandardOutput = true, RedirectStandardError = true,
            StandardOutputEncoding = Encoding.UTF8, StandardErrorEncoding = Encoding.UTF8,
        };
        psi.Environment["PYTHONIOENCODING"] = "utf-8";
        using var p = Process.Start(psi) ?? throw new InvalidOperationException(L.T($"{what}: kan {exe} niet starten", $"{what}: cannot start {exe}"));
        s_script = p;
        var stdout = p.StandardOutput.ReadToEndAsync();
        var stderr = p.StandardError.ReadToEndAsync();
        var exited = p.WaitForExitAsync();
        var (from, clock) = (_at, Stopwatch.StartNew());
        while (await Task.WhenAny(exited, Task.Delay(400)) != exited)
            Report(from + (int)((to - from) * (1 - Math.Exp(-1.5 * clock.Elapsed.TotalSeconds / seconds))));
        await exited;
        Report(to);
        s_script = null;
        var outText = (await stdout).Trim();
        var errText = (await stderr).Trim();
        foreach (var line in outText.Split('\n').TakeLast(4))
            if (line.Trim().Length > 0)
                _log("   " + line.TrimEnd());
        if (p.ExitCode != 0)
        {
            foreach (var line in errText.Split('\n').TakeLast(8))
                _log("   " + line.TrimEnd());
            throw new InvalidOperationException(L.T($"{what}: mislukt (code {p.ExitCode})", $"{what}: failed (code {p.ExitCode})"));
        }
    }

    // ---- Lecture des fichiers du jeu (meme methode que tools/romfs-extract) ----

    void ExtractRomfs(string keysPath, string baseNsp, string updateNsp, string outDir, bool hasQuestAudit)
    {
        _log(L.T("Benodigde bestanden uit je spel lezen (alleen lezen)…", "Reading the needed files from your game (read only)…"));
        var keys = new KeySet();
        ExternalKeyReader.ReadKeyFile(keys, keysPath, null, null, null, null);
        using var baseFile = new LocalStorage(baseNsp, FileAccess.Read, FileMode.Open);
        using var updFile = new LocalStorage(updateNsp, FileAccess.Read, FileMode.Open);
        var program = ProgramNca(baseFile, keys, baseNsp);
        var update = ProgramNca(updFile, keys, updateNsp);
        var romfs = new RomFsFileSystem(program.OpenStorageWithPatch(update, NcaSectionType.Data, IntegrityCheckLevel.None));
        long total = 0;
        var prefixes = hasQuestAudit ? RomfsPrefixes.Concat(QuestAuditPrefixes).ToArray() : RomfsPrefixes;
        var wanted = romfs.EnumerateEntries("/", "*", SearchOptions.RecurseSubdirectories)
            .Where(e => e.Type == DirectoryEntryType.File && prefixes.Any(p => e.FullPath.StartsWith(p, StringComparison.Ordinal))).ToList();
        var (from, all) = (_at, Math.Max(1, wanted.Sum(e => e.Size)));
        foreach (DirectoryEntryEx e in wanted)
        {
            var dest = Path.Combine(outDir, e.FullPath.TrimStart('/').Replace('/', Path.DirectorySeparatorChar));
            Directory.CreateDirectory(Path.GetDirectoryName(dest)!);
            using var file = new UniqueRef<IFile>();
            romfs.OpenFile(ref file.Ref, e.FullPath.ToU8Span(), OpenMode.Read).ThrowIfFailure();
            using var output = File.Create(dest);
            var buffer = new byte[1 << 22];
            long at = 0;
            while (at < e.Size)
            {
                file.Get.Read(out long got, at, buffer.AsSpan(0, (int)Math.Min(buffer.Length, e.Size - at))).ThrowIfFailure();
                if (got <= 0)
                    throw new IOException(L.T($"{e.FullPath}: lezen gestopt bij {at} van {e.Size}", $"{e.FullPath}: reading stopped at {at} of {e.Size}"));
                output.Write(buffer, 0, (int)got);
                at += got;
            }
            total += e.Size;
            Report(from + (int)((35 - from) * total / all));
        }
        if (wanted.Count == 0)
            throw new InvalidOperationException(L.T("Niets gelezen uit het spel: controleer of het echt BOTW en de update 1.9.0 is.",
                "Nothing read from the game: check that it really is BOTW and update 1.9.0."));
        _log(L.T($"   {wanted.Count} bestanden gelezen ({total / (1024 * 1024)} MB)", $"   {wanted.Count} files read ({total / (1024 * 1024)} MB)"));
    }

    /// <summary>
    /// Icone du jeu (JPEG du contenu « Control » du .nsp de l'utilisateur : fichiers icon_*.dat),
    /// pour l'affichage du launcher. Gardee dans le dossier de travail ; rien n'est distribue.
    /// Renvoie le chemin du JPEG, ou null.
    /// </summary>
    public static string EnsureGameIcon(string keysPath, string nsp)
    {
        var dest = GameIconCache;
        if (File.Exists(dest))
            return dest;
        if (!File.Exists(keysPath) || !File.Exists(nsp))
            return null;
        var keys = new KeySet();
        ExternalKeyReader.ReadKeyFile(keys, keysPath, null, null, null, null);
        using var file = new LocalStorage(nsp, FileAccess.Read, FileMode.Open);
        var control = ContentNca(file, keys, nsp, NcaContentType.Control);
        using var fs = control.OpenFileSystem(NcaSectionType.Data, IntegrityCheckLevel.None);
        string best = null;
        foreach (DirectoryEntryEx e in fs.EnumerateEntries("/", "icon_*.dat"))
        {
            // Nederlands bij voorkeur, anders de eerste gevonden taal.
            if (best == null || e.Name.Contains("Dutch", StringComparison.OrdinalIgnoreCase))
                best = e.FullPath;
        }
        if (best == null)
            return null;
        using var f = new UniqueRef<IFile>();
        fs.OpenFile(ref f.Ref, best.ToU8Span(), OpenMode.Read).ThrowIfFailure();
        f.Get.GetSize(out long size).ThrowIfFailure();
        var data = new byte[size];
        f.Get.Read(out long got, 0, data).ThrowIfFailure();
        Directory.CreateDirectory(Path.GetDirectoryName(dest)!);
        File.WriteAllBytes(dest, data.AsSpan(0, (int)got).ToArray());
        return dest;
    }

    static string GameIconCache => Path.Combine(Work, "cache", "game-icon.jpg");

    /// <summary>Het spelicoon als het al eerder gelezen is, anders null.</summary>
    public static string CachedGameIcon() => File.Exists(GameIconCache) ? GameIconCache : null;

    static Nca ProgramNca(IStorage nspStorage, KeySet keys, string name) =>
        ContentNca(nspStorage, keys, name, NcaContentType.Program);

    /// <summary>
    /// Bestandssysteem met de .nca-bestanden van een spelbestand: .nsp (PFS0) of .xci (de « secure »
    /// partitie van de cartridge-dump). Herkend aan de extensie of aan de XCI-kop (« HEAD » op 0x100).
    /// </summary>
    static IFileSystem OpenGameContainer(IStorage storage, KeySet keys, string name)
    {
        if (IsXci(storage, name))
        {
            var xci = new Xci(keys, storage);
            if (!xci.HasPartition(XciPartitionType.Secure))
                throw new InvalidOperationException(L.T($"{Path.GetFileName(name)}: geen « secure »-partitie gevonden in de .xci.",
                    $"{Path.GetFileName(name)}: no « secure » partition found in the .xci."));
            return xci.OpenPartition(XciPartitionType.Secure);
        }
        var pfs = new PartitionFileSystem();
        pfs.Initialize(storage).ThrowIfFailure();
        return pfs;
    }

    static bool IsXci(IStorage storage, string name)
    {
        if (string.Equals(Path.GetExtension(name), ".xci", StringComparison.OrdinalIgnoreCase))
            return true;
        try
        {
            var magic = new byte[4];
            return storage.Read(0x100, magic).IsSuccess() && Encoding.ASCII.GetString(magic) == "HEAD";
        }
        catch (Exception)
        {
            return false;
        }
    }

    static Nca ContentNca(IStorage nspStorage, KeySet keys, string name, NcaContentType type)
    {
        var pfs = OpenGameContainer(nspStorage, keys, name);
        Nca found = null;
        foreach (DirectoryEntryEx t in pfs.EnumerateEntries("/", "*.tik"))
        {
            using var tik = new UniqueRef<IFile>();
            if (pfs.OpenFile(ref tik.Ref, t.FullPath.ToU8Span(), OpenMode.Read).IsFailure())
                continue;
            var ticket = new Ticket(tik.Get.AsStream());
            var titleKey = ticket.GetTitleKey(keys);
            if (titleKey != null)
                keys.ExternalKeySet.Add(new RightsId(ticket.RightsId), new AccessKey(titleKey));
        }
        foreach (DirectoryEntryEx e in pfs.EnumerateEntries("/", "*.nca"))
        {
            var f = new UniqueRef<IFile>();
            pfs.OpenFile(ref f.Ref, e.FullPath.ToU8Span(), OpenMode.Read).ThrowIfFailure();
            var nca = new Nca(keys, f.Release().AsStorage());
            // Een .xci kan naast het basisspel ook een update bevatten: dan het laagste titel-id (basisspel).
            if (nca.Header.ContentType == type && (found == null || nca.Header.TitleId < found.Header.TitleId))
                found = nca;
        }
        if (found != null)
            return found;
        throw new InvalidOperationException(L.T($"Geen programma gevonden in {Path.GetFileName(name)} (verwacht: een .nsp of .xci van BOTW).",
            $"No program found in {Path.GetFileName(name)} (expected: a BOTW .nsp or .xci)."));
    }

    // ---- Lancement ----

    /// <summary>
    /// Sauvegarde de la partie coop, tenue par le relais de l'hote (--state) : progression partagee
    /// (drapeaux de la liste blanche), heure et jour de la session. Elle survit a la fermeture du relais ;
    /// chaque jeu y renvoie aussi sa propre progression en entrant en jeu (fusion, rien n'est retire).
    /// </summary>
    public static string CoopSavePath => Path.Combine(Work, "parties", "partie-coop.json");

    /// <summary>Journal des transferts d'objets (relay.py --ledger, tools/coop_ledger.py), propre a la partie.</summary>
    public static string CoopLedgerPath => Path.Combine(Work, "parties", "partie-coop.transferts.sqlite3");

    public sealed class CoopSaveInfo
    {
        public int Progress;     // drapeaux partages definitifs
        public int MoonFlags;    // ennemis vaincus / objets pris depuis la derniere lune de sang
        public DateTime Saved;
        public bool Exists;
    }

    /// <summary>Lecture de la sauvegarde de partie coop (format ecrit par relay.py, save_state).</summary>
    public static CoopSaveInfo ReadCoopSave()
    {
        var info = new CoopSaveInfo();
        var path = CoopSavePath;
        if (!File.Exists(path))
            return info;
        try
        {
            // FileShare.Delete: de server vervangt dit bestand en mag niet op ons hoeven wachten.
            using var file = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            var json = JsonNode.Parse(file);
            info.Progress = json?["flags"]?.AsArray().Count ?? 0;
            info.MoonFlags = json?["moon_flags"]?.AsArray().Count ?? 0;
            info.Saved = File.GetLastWriteTime(path);
            info.Exists = true;
        }
        catch (Exception)
        {
            // Fichier en cours d'ecriture ou abime : on l'affiche comme absent.
        }
        return info;
    }

    /// <summary>
    /// Nieuw co-op-spel: zet de gedeelde voortgang (partie-coop.*) opzij in een map met de datum. Er wordt niets gewist en
    /// saves van Ryujinx blijven buiten beeld. Lukt een bestand niet, dan gaat alles terug. De server en het spel moeten uit
    /// zijn (MainForm.NewCoopGame). Geeft de map, of null als er niets opzij te zetten was.
    /// </summary>
    public static string SetAsideCoopGame()
    {
        var parties = Path.GetDirectoryName(CoopSavePath)!;
        var files = Directory.Exists(parties) ? Directory.GetFiles(parties, "partie-coop.*") : Array.Empty<string>();
        if (files.Length == 0)
            return null;
        var name = Path.Combine(parties, $"oud-{DateTime.Now:yyyy-MM-dd_HH-mm-ss}");
        var aside = name;
        for (int i = 2; Directory.Exists(aside); i++)
            aside = $"{name}-{i}";
        Directory.CreateDirectory(aside);
        var moved = new List<string>();
        try
        {
            foreach (var file in files)
            {
                File.Move(file, Path.Combine(aside, Path.GetFileName(file)));
                moved.Add(file);
            }
            return aside;
        }
        catch
        {
            foreach (var file in moved)
                File.Move(Path.Combine(aside, Path.GetFileName(file)), file);
            Directory.Delete(aside);   // alleen als hij leeg is
            throw;
        }
    }

    /// <summary>Maakt (of vervangt) een .lnk naar <paramref name="target"/>, via Windows zelf (WScript.Shell).</summary>
    public static void WriteShortcut(string path, string target)
    {
        dynamic shell = Activator.CreateInstance(Type.GetTypeFromProgID("WScript.Shell", throwOnError: true)!)!;
        var link = shell.CreateShortcut(path);
        link.TargetPath = target;
        link.WorkingDirectory = Path.GetDirectoryName(target);
        link.IconLocation = target + ",0";
        link.Save();
        IconChanged(path);
    }

    [System.Runtime.InteropServices.DllImport("shell32.dll", CharSet = System.Runtime.InteropServices.CharSet.Unicode)]
    static extern void SHChangeNotify(int what, uint flags, string item1, IntPtr item2);

    /// <summary>Zegt Windows dat dit bestand veranderd is (SHCNE_UPDATEITEM): Verkenner leest dan ook het icoon opnieuw.</summary>
    public static void IconChanged(string path) => SHChangeNotify(0x2000, 0x0005, path, IntPtr.Zero);

    /// <summary>Luistert er op deze pc al een server van het spel (ook die van een andere launcher)?</summary>
    public static bool RelayPortInUse() => System.Net.NetworkInformation.IPGlobalProperties.GetIPGlobalProperties()
        .GetActiveTcpListeners().Any(x => x.Port == RelayPort);

    /// <summary>
    /// Voor het starten van de server: staat er nog een op de poort (die van een launcher die net dichtging, slaat eerst op),
    /// dan even wachten. Blijft hij staan, dan is het een andere launcher; daarmee zou het spel in de verkeerde partij komen.
    /// </summary>
    internal static async Task RequireRelayPortFreeAsync(int waitMs = 4000)
    {
        for (var until = Environment.TickCount64 + waitMs; RelayPortInUse(); await Task.Delay(250))
            if (Environment.TickCount64 >= until)
                throw new InvalidOperationException(L.T($"Er draait op deze pc al een andere server van het spel (poort {RelayPort}). Sluit de andere launcher en klik opnieuw op « Spelen ». Zie je er geen, start de pc dan opnieuw op.",
                    $"Another game server is already running on this PC (port {RelayPort}). Close the other launcher and click « Play » again. If you do not see one, restart the PC."));
    }

    /// <summary>Wacht tot de net gestarte server antwoordt. Een trage pc krijgt de tijd; is de server al gestopt, dan meteen klaar.</summary>
    internal static async Task<(bool Ok, string Message)> WaitForRelayAsync(Process relay, string address, int waitMs = 15000)
    {
        for (var until = Environment.TickCount64 + waitMs; ; await Task.Delay(250))
        {
            var (ok, message) = await TestRelayAsync(address);
            if (relay.HasExited)
                return (false, L.T($"De server stopte meteen weer (code {relay.ExitCode}). Kijk of je virusscanner Python tegenhoudt, en klik op het beginscherm op « Installeren / bijwerken ».",
                    $"The server stopped right away (code {relay.ExitCode}). Check whether your antivirus blocks Python, and click « Install / update » on the main screen."));
            if (ok || Environment.TickCount64 >= until)
                return (ok, message);
        }
    }

    /// <summary>Poort van de server van het spel (relay.py).</summary>
    public const int RelayPort = 47800;

    /// <summary>Eerste adres waarop de laatst gestarte server luistert (thuisnetwerk of 127.0.0.1), voor de testmaat.</summary>
    public string RelayIp { get; private set; }

    public static string RelayLogPath => Path.Combine(Work, "relais.log");

    /// <summary>Elkaar kunnen raken, voor de server. Een oudere server kent dit niet en zou er niet mee starten: dan weglaten.</summary>
    internal static string FriendlyFireArgument(string relay, Settings s, Action<string> log)
    {
        if (File.ReadAllText(relay).Contains("\"--friendly-fire\"", StringComparison.Ordinal))
        {
            log(s.FriendlyFire ? L.T("Friendly fire: aan (voor iedereen).", "Friendly fire: on (for everyone).")
                : L.T("Friendly fire: uit (voor iedereen).", "Friendly fire: off (for everyone)."));
            return $" --friendly-fire {(s.FriendlyFire ? 1 : 0)}";
        }
        log(L.T("Friendly fire: deze versie van de mod kent de keuze van de host nog niet.", "Friendly fire: this version of the mod does not know the host's choice yet."));
        return "";
    }

    public Process StartRelay(Settings s, string modDirOverride = null)
    {
        var python = PythonExe;
        var relay = Path.Combine(modDirOverride ?? Path.Combine(Work, "mod"), "scripts", "relay.py");
        if (!File.Exists(python) || !File.Exists(relay))
            throw new InvalidOperationException(L.T("Installeer eerst de mod (Python en de server ontbreken).", "Install the mod first (Python and the server are missing)."));
        var ip = LanAddress() ?? "127.0.0.1";
        RelayIp = ip;
        // Par internet (choix de l'utilisateur) : ecoute aussi sur l'adresse du VPN prive, jamais sur
        // toutes les interfaces ni sur une adresse publique.
        var vpn = s.UseVpn ? VpnAddress() : null;
        var hosts = vpn == null ? ip : $"{ip},{vpn}";
        Directory.CreateDirectory(Path.GetDirectoryName(CoopSavePath)!);
        var args = $"-I \"{relay}\" --host {hosts} --state \"{CoopSavePath}\" --log \"{RelayLogPath}\"";
        // Journal SQLite des transferts d'objets, a cote de la partie coop (relais plus ancien : absent).
        if (File.Exists(Path.Combine(Path.GetDirectoryName(relay)!, "coop_ledger.py")))
            args += $" --ledger \"{CoopLedgerPath}\"";
        args += FriendlyFireArgument(relay, s, _log);
        var save = ReadCoopSave();
        _log(L.T($"Server start op {ip}:47800 (thuisnetwerk). Geef dit adres aan wie bij jou thuis meespeelt.",
                $"Server starting on {ip}:47800 (home network). Give this address to friends who play at your home."));
        if (vpn != null)
            _log(L.T($"Via internet: server ook op {vpn}:47800 (VPN). Geef dit adres aan wie via internet meespeelt.",
                $"Over the internet: server also on {vpn}:47800 (VPN). Give this address to friends who play over the internet."));
        if (vpn != null && string.IsNullOrEmpty(s.Password))
            _log(L.T("Let op: zonder wachtwoord kan iedereen in je VPN-netwerk meedoen. Spreek een wachtwoord af en vul het op elke pc in.",
                "Note: without a password, anyone in your VPN network can join. Agree on a password and enter it on every PC."));
        if (vpn == null && s.UseVpn)
            _log(L.T("Via internet: geen VPN (Radmin VPN, Tailscale, ZeroTier) actief op deze pc, alleen het thuisnetwerk is open.",
                "Over the internet: no VPN (Radmin VPN, Tailscale, ZeroTier) active on this PC, only the home network is open."));
        _log(save.Exists
            ? L.T($"Co-op-spel hervat: {save.Progress} gedeelde voortgangspunten ({CoopSavePath}).",
                $"Co-op game resumed: {save.Progress} shared progress points ({CoopSavePath}).")
            : L.T($"Nieuw co-op-spel: het wordt bewaard in {CoopSavePath}.", $"New co-op game: it is saved in {CoopSavePath}."));
        var startInfo = new ProcessStartInfo(python, args)
        {
            UseShellExecute = false,
            CreateNoWindow = true,
            RedirectStandardInput = true,
            StandardInputEncoding = Encoding.ASCII,
        };
        // Les anciens relais ignorent cette variable et peuvent encore démarrer.
        startInfo.Environment["BOTW_COOP_SHUTDOWN_STDIN"] = "1";
        // Niet op de opdrachtregel : die is voor andere programma's zichtbaar en breekt op een aanhalingsteken.
        startInfo.Environment.Remove("COOP_PASSWORD");
        if (!string.IsNullOrEmpty(s.Password))
            startInfo.Environment["COOP_PASSWORD"] = s.Password;
        return Process.Start(startInfo);
    }

    /// <summary>Logboek van de testmaat (uitvoer van testmaat.py).</summary>
    public static string TestmaatLogPath => Path.Combine(Work, "testmaat.log");

    /// <summary>
    /// Testmaat: een nep-tweede-speler (scripts/testmaat.py) die met de eigen server verbindt. Zonder console,
    /// uitvoer naar testmaat.log. Het wachtwoord gaat alleen via de omgevingsvariabele COOP_PASSWORD van het
    /// kindproces mee, nooit op de commandoregel of in een bestand.
    /// </summary>
    public static Process StartTestmaat(string relayIp, string password, string modDirOverride = null)
    {
        var python = Path.Combine(Work, "python", "python.exe");
        var script = Path.Combine(modDirOverride ?? Path.Combine(Work, "mod"), "scripts", "testmaat.py");
        if (!File.Exists(python))
            throw new InvalidOperationException(L.T("Installeer eerst de mod (Python ontbreekt).", "Install the mod first (Python is missing)."));
        if (!File.Exists(script))
            throw new InvalidOperationException(L.T("De testmaat ontbreekt in deze versie van de mod (scripts\\testmaat.py). Werk de mod bij met « Installeren / bijwerken ».",
                "The test buddy is missing from this version of the mod (scripts\\testmaat.py). Update the mod with « Install / update »."));
        var startInfo = new ProcessStartInfo(python)
        {
            UseShellExecute = false,
            CreateNoWindow = true,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            StandardOutputEncoding = Encoding.UTF8,
            StandardErrorEncoding = Encoding.UTF8,
        };
        // -I zet ook -E aan (PYTHON*-omgevingsvariabelen genegeerd): UTF-8 dus via -X utf8, vóór het script.
        foreach (var a in new[] { "-I", "-X", "utf8", "-u", script, $"{relayIp}:{RelayPort}" })
            startInfo.ArgumentList.Add(a);
        if (string.IsNullOrEmpty(password))
            startInfo.Environment.Remove("COOP_PASSWORD");
        else
            startInfo.Environment["COOP_PASSWORD"] = password;

        Directory.CreateDirectory(Work);
        var log = new StreamWriter(TestmaatLogPath, false, new UTF8Encoding(false)) { AutoFlush = true };
        var gate = new object();
        var open = 2;  // stdout en stderr: het logboek sluit als beide dicht zijn
        void Write(object _, DataReceivedEventArgs e)
        {
            lock (gate)
            {
                if (open == 0)
                    return;
                if (e.Data != null)
                    log.WriteLine(e.Data);
                else if (--open == 0)
                    log.Dispose();
            }
        }
        var process = new Process { StartInfo = startInfo };
        process.OutputDataReceived += Write;
        process.ErrorDataReceived += Write;
        try
        {
            process.Start();
        }
        catch
        {
            log.Dispose();
            process.Dispose();
            throw;
        }
        process.BeginOutputReadLine();
        process.BeginErrorReadLine();
        return process;
    }

    /// <summary>
    /// Reden uit de laatste regel "STOP: …" in testmaat.log (na de tijd "12.3s" vooraan), of null als die er niet is.
    /// Het script schrijft zo'n regel als het zelf stopt (verbinding weg, relay weigert, al een echte partner).
    /// </summary>
    public static string LastTestmaatStop()
    {
        try
        {
            using var stream = new FileStream(TestmaatLogPath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            using var reader = new StreamReader(stream, Encoding.UTF8);
            string last = null;
            for (var line = reader.ReadLine(); line != null; line = reader.ReadLine())
            {
                var m = System.Text.RegularExpressions.Regex.Match(line, @"^\s*(?:\d+(?:\.\d+)?s\s+)?STOP:\s*(.*)$");
                if (m.Success)
                    last = m.Groups[1].Value.Trim();
            }
            return string.IsNullOrEmpty(last) ? null : last;
        }
        catch (IOException)
        {
            return null;
        }
        catch (UnauthorizedAccessException)
        {
            return null;
        }
    }

    /// <summary>Testmaat stoppen (het script heeft geen nette stop zonder commandobestand): proces beëindigen.</summary>
    public static void StopTestmaat(Process testmaat)
    {
        try
        {
            if (!testmaat.HasExited)
            {
                testmaat.Kill(entireProcessTree: true);
                testmaat.WaitForExit(2000);
            }
        }
        catch (InvalidOperationException)
        {
            // Al gestopt.
        }
        catch (System.ComponentModel.Win32Exception)
        {
            // Stopt al.
        }
    }

    public static bool StopRelay(Process relay)
    {
        if (relay.HasExited)
            return relay.ExitCode == 0;

        try
        {
            relay.StandardInput.WriteLine("SHUTDOWN");
            relay.StandardInput.Flush();
        }
        catch (IOException)
        {
            // Le relais peut avoir fermé le tube entre HasExited et l’écriture.
        }
        if (relay.WaitForExit(3000))
            return relay.ExitCode == 0;

        // Compatibilité avec un relais ancien ou bloqué.
        try { relay.Kill(); }
        catch (InvalidOperationException) when (relay.HasExited) { }
        relay.WaitForExit(1000);
        return false;
    }

    /// <summary>
    /// Lance Ryujinx sur le jeu. rootDataDir : dossier de donnees a part (joueur 2 sur le meme PC,
    /// essais) via l'option --root-data-dir de Ryujinx ; null = dossier habituel de l'utilisateur.
    /// </summary>
    public Process StartGame(Settings s, string rootDataDir = null, string who = null, bool openGui = false)
    {
        if (Eden.IsEdenExe(s.RyujinxExe))
        {
            // Eden : le joueur 2 sur ce PC a sa propre copie d'Eden (rootDataDir = son dossier de donnees).
            var exe = rootDataDir != null && Path.GetFullPath(rootDataDir) == Path.GetFullPath(Eden.Player2DataDir) ? Eden.Player2Exe : s.RyujinxExe;
            _log(who == null ? L.T("Eden starten…", "Starting Eden…") : L.T($"Eden starten ({who})…", $"Starting Eden ({PlayerLabel(who)})…"));
            // Eden: het profiel is hier niet te controleren (het venster vraagt het de speler, MainForm.ConfirmEdenProfile).
            _log(L.T("Let op: bij Eden controleert de launcher het profiel niet. Kijk zelf of je co-op-profiel aan staat.",
                "Note: with Eden the launcher does not check the profile. Check yourself that your co-op profile is active."));
            var edenData = Eden.DataDir(exe);
            if (s.EdenImmediatePresent)
                Eden.ApplyImmediatePresent(edenData, _log);
            else
                Eden.RestorePresent(edenData, _log);  // option retiree depuis un arret brutal
            var startInfo = new ProcessStartInfo(exe, $"-g \"{s.BaseNsp}\"")
            {
                UseShellExecute = false, WorkingDirectory = Path.GetDirectoryName(exe),
            };
            void RestorePresent()
            {
                try { Eden.RestorePresent(edenData, _log); }
                catch (Exception e) { _log(L.T("Presentatie-instelling niet teruggezet: ", "Presentation setting not restored: ") + e.Message); }
            }
            return StartLoggedGame(startInfo, s, edenData, who, "eden", s.EdenImmediatePresent ? RestorePresent : null);
        }
        _log(who == null ? L.T("Ryujinx starten…", "Starting Ryujinx…") : L.T($"Ryujinx starten ({who})…", $"Starting Ryujinx ({PlayerLabel(who)})…"));
        // Tot Ryujinx open is mag een ander proces niets terugzetten.
        using var alone = RyujinxSession.Exclusive()
            ?? throw new InvalidOperationException(L.T("De launcher zet nog instellingen van Ryujinx terug. Probeer het zo opnieuw.", "The launcher is still restoring Ryujinx settings. Try again in a moment."));
        // Eerst het profiel controleren: zonder het co-op-profiel start er niets (anders speel je op je eigen save).
        var isMainPlayer = rootDataDir == null || Path.GetFullPath(rootDataDir) != Path.GetFullPath(Player2DataDir);
        // Een open Ryujinx kan het gekozen profiel intussen veranderen: dan start er niets (speler 2 start wel naast speler 1).
        if (isMainPlayer && RyujinxProfiles.RyujinxRunning(s.RyujinxExe))
            throw new InvalidOperationException(RyujinxProfiles.AlreadyOpenMessage);
        if (isMainPlayer)
            RyujinxProfiles.CheckCoopProfile(s, s.RyujinxDataDir(rootDataDir));
        // Alleen de hoofdspeler : telde speler 2 mee, dan dacht het terugzetten van speler 1 dat er opnieuw gestart was en
        // bleven het co-op-profiel en de mod aan staan (gevonden 23-12-2026).
        var generation = isMainPlayer ? Interlocked.Increment(ref RyujinxSession.Generation) : 0;
        // Van een vorige keer kan er nog iets terug moeten: eerst dat, dan pas de stand van nu onthouden.
        if (isMainPlayer)
            RyujinxProfiles.RestoreIfPending(s, _log);
        // Voordat deze versie van de mod er voor het eerst mee speelt: een kopie van de save van alleen het co-op-profiel.
        if (isMainPlayer)
            SaveBackup.BeforePlay(s, s.RyujinxDataDir(rootDataDir), _log);
        try
        {
            Durability.Apply(s, s.RyujinxDataDir(rootDataDir), _log);
            RyujinxSession.EnableCoopMod(s.RyujinxDataDir(rootDataDir), isMainPlayer, _log);
            // Hoofdspeler (niet speler 2 van « met z'n tweeën »): co-op-profiel kiezen, na afloop terugzetten.
            Action restoreProfile = null;
            if (isMainPlayer)
            {
                RyujinxProfiles.SelectForCoop(s, s.RyujinxDataDir(rootDataDir), _log);
                restoreProfile = () =>
                {
                    try
                    {
                        // Meteen, voordat de speler zijn gewone Ryujinx kan openen. Is er intussen opnieuw gestart (bv.
                        // « Ryujinx opnieuw openen »), dan zet die sessie zelf terug.
                        RyujinxProfiles.RestoreWhenClosed(() => s, _log, () => generation != Volatile.Read(ref RyujinxSession.Generation));
                    }
                    catch (Exception)
                    {
                        // Launcher al dicht : het hulpproces (--restore-profile) of de volgende start zet het terug.
                    }
                };
            }
            // Chemin complet : Ryujinx part de son propre dossier, et un chemin relatif introuvable le fait
            // retomber sur le dossier habituel de l'utilisateur (constate a l'essai du 2026-11-15).
            var game = openGui ? "" : $"\"{s.BaseNsp}\"";
            var args = rootDataDir == null ? game : $"--root-data-dir \"{Path.GetFullPath(rootDataDir)}\" {game}".TrimEnd();
            var ryujinx = new ProcessStartInfo(s.RyujinxExe, args)
            {
                UseShellExecute = false, WorkingDirectory = Path.GetDirectoryName(s.RyujinxExe),
            };
            return StartLoggedGame(ryujinx, s, s.RyujinxDataDir(rootDataDir), who, "ryujinx", restoreProfile);
        }
        catch (Exception) when (isMainPlayer)
        {
            RyujinxProfiles.RestoreIfPending(s, _log);   // niet gestart: niets aangepast achterlaten
            throw;
        }
    }

    /// <summary>
    /// Bewaart het log van de vorige keer als "naam.vorige.log". Ryujinx kan zijn eigen log niet altijd schrijven (mappentoegang
    /// van Windows), en na een crash start iemand het spel meestal meteen opnieuw.
    /// </summary>
    internal static void KeepPreviousLog(string path)
    {
        try
        {
            if (File.Exists(path) && new FileInfo(path).Length > 0)
                File.Move(path, Path.ChangeExtension(path, ".vorige.log"), true);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { /* log nog open: dan alleen het nieuwe */ }
    }

    internal Process StartLoggedGame(ProcessStartInfo startInfo, Settings s, string dataDir, string who, string name, Action onExit = null)
    {
        // Eden attend des descripteurs de sortie valides même depuis le lanceur WinForms sans console.
        startInfo.RedirectStandardOutput = true;
        startInfo.RedirectStandardError = true;
        var logName = who == null || who == Player1 ? $"{name}.log" : $"{name}-{who.Replace(' ', '-')}.log";
        KeepPreviousLog(Path.Combine(Work, logName));
        var writer = new StreamWriter(new FileStream(Path.Combine(Work, logName), FileMode.Create, FileAccess.Write, FileShare.ReadWrite),
            new UTF8Encoding(false)) { AutoFlush = true };
        // Ryujinx : geen eigen (leeg) consolevenster, de launcher toont de regels in zijn eigen console.
        bool console = name == "ryujinx";
        if (console)
            startInfo.CreateNoWindow = true;
        var p = new Process { StartInfo = startInfo, EnableRaisingEvents = true };
        var loading = LoadingState.Of(p);
        var gate = new object();
        int streams = 2;
        HostClose hostClose = null;
        void Write(string line)
        {
            lock (gate)
            {
                if (streams == 0)
                    return;
                if (line != null)
                {
                    if (hostClose != null)
                        hostClose.Feed(line);
                    else if (line.Contains(HostAway.ClosedLine, StringComparison.Ordinal))
                        HostAway.Closed = hostClose = new HostClose(p);
                    writer.WriteLine(line);
                    if (loading.Feed(line) is { } note)
                        writer.WriteLine(note);
                    if (console)
                        GameConsole.WriteLine(line);
                }
                else if (--streams == 0)
                {
                    if (loading.Feed(null) is { } last)
                        writer.WriteLine(last);
                    writer.Dispose();
                    if (console)
                        GameConsole.Close();
                }
            }
        }
        p.OutputDataReceived += (_, e) => Write(e.Data);
        p.ErrorDataReceived += (_, e) => Write(e.Data);
        if (onExit != null)
            p.Exited += (_, _) => onExit();
        if (console)
            GameConsole.Open(who == null || who == Player1 ? "Ryujinx - BotW co-op" : $"Ryujinx - BotW co-op ({who})");
        try
        {
            StartWithPartnerHud(p, s, dataDir, who);
            p.BeginOutputReadLine();
            p.BeginErrorReadLine();
        }
        catch
        {
            lock (gate)
            {
                streams = 0;
                writer.Dispose();
            }
            if (console)
                GameConsole.Close();
            throw;
        }
        return p;
    }

    /// <summary>De regels van botw-coop.txt met de keuzes van deze speler: oude weg, nieuwe erbij (bij elke start).</summary>
    internal static List<string> PlayerLines(IEnumerable<string> old, Settings settings)
    {
        var lines = old.Where(line =>
            !line.StartsWith("desktop_hud_port=", StringComparison.Ordinal)
            && !line.StartsWith("mouse_port=", StringComparison.Ordinal)
            && !line.StartsWith("icon_port=", StringComparison.Ordinal)
            && !line.StartsWith("nickname_hex=", StringComparison.Ordinal)
            && !line.StartsWith("dialogue=", StringComparison.Ordinal)
            && !line.StartsWith("pvp=", StringComparison.Ordinal)
            && !line.StartsWith("tp_consent=", StringComparison.Ordinal)
            && !line.StartsWith("lang=", StringComparison.Ordinal)
            && !line.StartsWith("partner_hud_ingame=", StringComparison.Ordinal)
            && !line.StartsWith("starter_kit=", StringComparison.Ordinal)
            && !line.StartsWith("partner_pins=", StringComparison.Ordinal)
            && !line.StartsWith("partner_icon=", StringComparison.Ordinal)
            && !Together.IsLine(line)).ToList();
        lines.Add($"dialogue={Math.Clamp(settings.DialogueMode, 0, 2)}");
        lines.Add($"tp_consent={(settings.TpConsent ? 1 : 0)}");
        lines.Add($"partner_hud_ingame={(settings.PartnerHudInGame ? 1 : 0)}");
        // Startpakket is een ontwikkelaarsoptie: alleen met ontwikkelaarsmodus aan, en alleen voor deze ene start.
        lines.Add($"starter_kit={(settings.DeveloperMode && settings.StarterKit ? 1 : 0)}");
        // Taal van de meldingen in het spel volgt de launcher (NL | EN).
        lines.Add($"lang={(L.En ? "en" : "nl")}");
        lines.Add($"partner_icon={(settings.PartnerIcon ? 1 : 0)}");
        lines.AddRange(Together.Lines);
        return lines;
    }

    internal static void ClearStarterKit(string config)
    {
        try { File.WriteAllLines(config, File.ReadAllLines(config).Select(x => x == "starter_kit=1" ? "starter_kit=0" : x).ToArray()); }
        catch (IOException) { /* bestand weg of bezet: de volgende start schrijft de regel opnieuw */ }
        catch (UnauthorizedAccessException) { }
    }

    /// <summary>Staat Player 1 op « Toetsenbord en muis »? Alleen met Ryujinx.</summary>
    static bool PlaysWithMouse(Settings settings, string dataDir)
    {
        if (Eden.IsEdenExe(settings.RyujinxExe))
            return false;
        var now = RyujinxInput.Read(dataDir, settings.RyujinxExe);
        return RyujinxInput.HasMouse(new ControlsMemory().Mark(now?.Entry));
    }

    void StartWithPartnerHud(Process emulator, Settings settings, string dataDir, string who)
    {
        UdpClient receiver = null;
        MouseFeed mouse = null;
        IconFeed icons = null;
        var nickname = (settings.PlayerNickname)?.Trim();
        bool enableHud = settings.EdenPartnerHud && System.Windows.Forms.Application.MessageLoop;
        bool sendName = nickname?.Length is > 0 and <= 24 && !nickname.Any(char.IsControl);
        var config = Path.Combine(ModTarget(dataDir), "romfs", "botw-coop.txt");
        // Toujours réécrit : un pseudonyme effacé ou un panneau désactivé ne doit pas laisser l'ancienne ligne.
        if (File.Exists(config))
        {
            try
            {
                var lines = PlayerLines(File.ReadAllLines(config), settings);
                if (enableHud)
                {
                    receiver = new UdpClient(new IPEndPoint(IPAddress.Loopback, 0));
                    lines.Add($"desktop_hud_port={((IPEndPoint)receiver.Client.LocalEndPoint).Port}");
                }
                if ((who is null || who == Player1) && PlaysWithMouse(settings, dataDir))
                {
                    mouse = new MouseFeed(new ControlsMemory().Mouse, _log, layout: RyujinxInput.Read(dataDir, settings.RyujinxExe)?.Entry,
                        physical: ControlNames.PhysicalKeys(RyujinxLocator.VersionOf(settings.RyujinxExe)),
                        place: new ControlsMemory().MouseHud, config: RyujinxControllers.Read(RyujinxControllers.Effective(dataDir, settings.RyujinxExe).Item1));
                    lines.Add($"mouse_port={mouse.Port}");
                }
                if ((who is null || who == Player1) && !Eden.IsEdenExe(settings.RyujinxExe))
                {
                    icons = IconFeed.For(dataDir, settings.RyujinxExe);
                    lines.Add($"icon_port={icons.Port}");
                }
                if (sendName)
                    lines.Add("nickname_hex=" + Convert.ToHexString(Encoding.UTF8.GetBytes(nickname)));
                File.WriteAllLines(config, lines);
                // Startpakket was voor deze ene keer: ook niet meer als Ryujinx later zonder de launcher opent.
                if (lines.Contains("starter_kit=1"))
                    emulator.Exited += (_, _) => ClearStarterKit(config);
            }
            catch (Exception e) when (e is SocketException or IOException or UnauthorizedAccessException)
            {
                receiver?.Dispose();
                receiver = null;
                mouse?.Dispose();
                mouse = null;
                icons?.Dispose();
                icons = null;
                _log(L.T("Partnerpaneel: ", "Partner panel: ") + e.Message);
            }
        }
        try { emulator.Start(); }
        catch { receiver?.Dispose(); mouse?.Dispose(); icons?.Dispose(); throw; }
        try { mouse?.Start(emulator); }
        catch (Exception e) when (e is ArgumentException or InvalidOperationException) { mouse.Dispose(); }   // Ryujinx is alweer dicht
        try { icons?.Start(emulator); }
        catch (Exception e) when (e is ArgumentException or InvalidOperationException) { icons.Dispose(); }
        if (receiver == null)
            return;
        try
        {
            var alias = settings.PartnerHudName;
            new PartnerHud(emulator.Id, receiver, alias ?? "", settings).Start();
        }
        catch (ArgumentException) { receiver.Dispose(); }
    }

    // ---- Journaux a envoyer ----

    /// <summary>
    /// Regroupe les journaux de la derniere partie dans une archive sur le Bureau : fenetres de jeu
    /// (Ryujinx et mod), relais, installation, plus un resume (versions, mode). Le mot de passe de la
    /// partie n'y figure pas. Renvoie le chemin de l'archive.
    /// </summary>
    public static string PackLogs(Settings s, string destDir = null)
    {
        var desktop = destDir ?? Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory);
        var dest = Path.Combine(desktop, $"BotwCoop-journaux-{DateTime.Now:yyyy-MM-dd_HH-mm}.zip");
        using var zip = ZipFile.Open(dest, ZipArchiveMode.Create);
        foreach (var name in Directory.GetFiles(Work, "*.log"))
        {
            // Lecture partagee : le jeu et le relais peuvent encore ecrire dans ces fichiers.
            using var src = new FileStream(name, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            using var dst = zip.CreateEntry(Path.GetFileName(name), CompressionLevel.Optimal).Open();
            Privacy.CopyLog(src, dst);
        }
        // Eden ecrit son journal (et celui du mod) dans son propre dossier.
        if (Eden.IsEdenExe(s.RyujinxExe))
        {
            foreach (var (log, label) in new[] { (Eden.LogFile(Eden.DataDir(s.RyujinxExe)), "eden.log"), (Eden.LogFile(Eden.Player2DataDir), "eden-joueur-2.log") })
            {
                if (!File.Exists(log))
                    continue;
                using var src = new FileStream(log, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
                using var dst = zip.CreateEntry(label, CompressionLevel.Optimal).Open();
                Privacy.CopyLog(src, dst);
            }
        }
        var info = new StringBuilder();
        info.AppendLine($"launcher {LauncherVersion.ToString(3)}");
        info.AppendLine($"mod {s.InstalledVersion}");
        info.AppendLine($"emulateur {(Eden.IsEdenExe(s.RyujinxExe) ? "Eden" : "Ryujinx")}");
        info.AppendLine($"mode {(s.Host ? "hote" : "invite")}");
        info.AppendLine($"relais {RelayFor(s)}");
        info.AppendLine($"mot de passe {(string.IsNullOrEmpty(s.Password) ? "non" : "oui (non copie)")}");
        info.AppendLine($"Windows {Environment.OSVersion.Version}");
        var entry = zip.CreateEntry("infos.txt");
        using (var w = new StreamWriter(entry.Open(), new UTF8Encoding(false)))
            w.Write(Privacy.MaskLog(info.ToString()));
        return dest;
    }

    /// <summary>Namen van de spelers in het logboek (ook gebruikt voor de logbestanden).</summary>
    public const string Player1 = "speler 1", Player2 = "speler 2";

    /// <summary>Player1/Player2 zijn ook bestandsnamen (blijven Nederlands); dit is de tekst voor het logboek.</summary>
    static string PlayerLabel(string who) => L.En ? who.Replace("speler", "player") : who;

    /// <summary>Dossier de donnees Ryujinx du joueur 2 (deux fenetres sur ce PC).</summary>
    public static string Player2DataDir => Path.Combine(Work, "joueur2");

    /// <summary>Dossier de donnees du joueur 2 selon l'emulateur (Eden : sa propre copie d'Eden).</summary>
    public static string Player2DataDirFor(Settings s) => Eden.IsEdenExe(s.RyujinxExe) ? Eden.Player2DataDir : Player2DataDir;
}
