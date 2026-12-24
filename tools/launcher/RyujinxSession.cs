using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>
/// De co-op-mod (botw-coop) staat in games\&lt;titel&gt;\mods.json alleen aan tijdens een co-op-sessie en daarbuiten altijd
/// uit: anders komt hij bij de eigen save van de speler, die dan ook nog op een host gaat wachten. De spellenlijst van Ryujinx blijft van de speler. Launchers
/// tot en met 0.99.4 zetten die tijdelijk op « alleen BotW »; hier staat alleen nog het herstel daarvan.
/// Raakt geen opslagbestanden aan.
/// </summary>
static class RyujinxSession
{
    const string CoopModName = "botw-coop";

    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool GetFileInformationByHandle(Microsoft.Win32.SafeHandles.SafeFileHandle file, [Out] uint[] info);

    static readonly JsonSerializerOptions Indented = new() { WriteIndented = true };

    /// <summary>Eén slot rond aanpassen en terugzetten (UI-draad, terugzet-draad).</summary>
    public static readonly object Gate = new();

    /// <summary>Nummer van de laatste start: een terugzetter van een oudere sessie doet dan niets meer.</summary>
    public static int Generation;

    /// <summary>
    /// Eén tegelijk, ook tussen processen: starten (profiel en mod kiezen tot en met Ryujinx openen) en terugzetten. Anders
    /// kan het hulpproces het eigen profiel terugzetten vlak voordat de nieuwe sessie start. Null = na 10 s nog bezet.
    /// </summary>
    public static IDisposable Exclusive()
    {
        var mutex = new Mutex(false, "Local\\BotwCoopLauncher-ryujinx");
        try
        {
            if (!mutex.WaitOne(10000))
            {
                mutex.Dispose();
                return null;
            }
        }
        catch (AbandonedMutexException)
        {
            // Het andere proces is halverwege gestopt: het slot is nu van ons.
        }
        return new Held(mutex);
    }

    sealed class Held(Mutex mutex) : IDisposable
    {
        public void Dispose()
        {
            mutex.ReleaseMutex();
            mutex.Dispose();
        }
    }

    public static void WriteJson(string file, JsonNode root)
    {
        var tmp = file + ".tmp";
        File.WriteAllText(tmp, root.ToJsonString(Indented), new UTF8Encoding(false));
        File.Move(tmp, file, true);
    }

    // ---- wat terug moet: eigen bestand naast launcher.json (los van de instellingen) ----

    sealed class PendingState
    {
        public string DataDir { get; set; } = "";
        public string GameDirs { get; set; }       // van een launcher t/m 0.99.4: game_dirs van voor de sessie, null = niets
        public string CoopMod { get; set; }        // "off" = nog uitzetten in DataDir ("on" schreven launchers t/m 0.99.4), null = niets
    }

    static string PendingFile => Path.Combine(Settings.WorkDir, "ryujinx-terugzetten.json");

    static PendingState ReadPending()
    {
        try
        {
            if (File.Exists(PendingFile))
                return JsonSerializer.Deserialize<PendingState>(File.ReadAllText(PendingFile));
        }
        catch (Exception) { }
        return null;
    }

    static void WritePending(PendingState p)
    {
        Directory.CreateDirectory(Settings.WorkDir);
        if (p == null || (p.GameDirs == null && p.CoopMod == null))
        {
            if (File.Exists(PendingFile)) File.Delete(PendingFile);
            return;
        }
        var tmp = PendingFile + ".tmp";
        File.WriteAllText(tmp, JsonSerializer.Serialize(p, Indented), new UTF8Encoding(false));
        File.Move(tmp, PendingFile, true);
    }

    // ---- co-op-mod aan -------------------------------------------------------------------------

    /// <summary>
    /// Zet de co-op-mod aan voor deze sessie. Lukt dat niet, dan een fout en start er niets: zonder mod speel je niet samen.
    /// </summary>
    /// <param name="offAfter">Na afloop weer uit (niet voor de eigen map van speler 2, die is alleen voor co-op).</param>
    public static void EnableCoopMod(string dataDir, bool offAfter, Action<string> log)
    {
        lock (Gate)
        {
            if (offAfter)
            {
                var p = ReadPending() ?? new PendingState();
                (p.DataDir, p.CoopMod) = (dataDir, "off");
                WritePending(p);       // eerst onthouden, dan pas aanzetten
            }
            var problem = L.T("De co-op-mod kon niet aangezet worden in Ryujinx. Het spel start niet.", "The co-op mod could not be turned on in Ryujinx. The game does not start.");
            if (CoopModDir(dataDir) == null)
                throw new InvalidOperationException(problem + L.T(" De mod is niet gevonden: klik op « Installeren / bijwerken ».", " The mod was not found: click « Install / update »."));
            try
            {
                if (SetCoopMod(dataDir, true))
                    log?.Invoke(L.T("Co-op-mod aangezet in Ryujinx (gaat na afloop weer uit).", "Co-op mod turned on in Ryujinx (turned off again afterwards)."));
            }
            catch (Exception e)
            {
                throw new InvalidOperationException(problem + " " + e.Message);
            }
        }
    }

    /// <summary>De map van de mod zoals hij op schijf heet, of null. Ryujinx vergelijkt dit pad letterlijk, ook hoofdletters.</summary>
    static string CoopModDir(string dataDir)
    {
        var target = Setup.ModTarget(dataDir);
        if (!Directory.Exists(target))
            return null;
        var title = Path.GetDirectoryName(target);
        title = Directory.GetDirectories(Path.GetDirectoryName(title), Path.GetFileName(title)).FirstOrDefault() ?? title;
        return Directory.GetDirectories(title, CoopModName).FirstOrDefault() ?? target;
    }

    static string ModsFile(string dataDir) => Path.Combine(dataDir, "games", Setup.TitleId, "mods.json");

    /// <summary>Zet botw-coop aan of uit in de lijst van Ryujinx. Onwaar = stond al goed.</summary>
    static bool ChangeCoopMod(JsonObject root, string modDir, bool on)
    {
        if (root["mods"] is not JsonArray mods)
            root["mods"] = mods = new JsonArray();
        static string Text(JsonNode n) => n is JsonValue v && v.TryGetValue<string>(out var text) ? text : "";
        var ours = mods.OfType<JsonObject>().Where(m => Text(m["name"]).Equals(CoopModName, StringComparison.OrdinalIgnoreCase)
            || Text(m["path"]).TrimEnd('\\', '/').EndsWith("\\" + CoopModName, StringComparison.OrdinalIgnoreCase)).ToList();
        if (ours.Count == 0)
        {
            if (on)
                return false;   // niet in de lijst: Ryujinx zet hem zelf aan
            mods.Add(new JsonObject { ["name"] = CoopModName, ["path"] = modDir, ["enabled"] = false });
            return true;
        }
        var changed = false;
        foreach (var m in ours)
        {
            var was = m["enabled"] is not JsonValue e || !e.TryGetValue<bool>(out var enabled) || enabled;
            // Met een ander pad (Ryujinx verplaatst) telt de regel niet en staat de mod gewoon aan.
            if (was == on && Text(m["path"]) == modDir)
                continue;
            (m["path"], m["enabled"], changed) = (modDir, on, true);
        }
        return changed;
    }

    static bool SetCoopMod(string dataDir, bool on)
    {
        var modDir = CoopModDir(dataDir);
        if (modDir == null)
            return false;
        var file = ModsFile(dataDir);
        JsonObject root = null;
        try
        {
            root = File.Exists(file) ? JsonNode.Parse(File.ReadAllText(file)) as JsonObject : new JsonObject();
        }
        catch (JsonException) { }
        if (root == null)
        {
            if (on)
                return false;   // onleesbaar: ook voor Ryujinx, en dan staan alle mods aan
            throw new InvalidDataException(L.T("mods.json is niet leesbaar.", "mods.json is unreadable."));
        }
        if (!ChangeCoopMod(root, modDir, on))
            return false;
        Directory.CreateDirectory(Path.GetDirectoryName(file));
        WriteJson(file, root);
        return true;
    }

    /// <summary>Staat de co-op-mod aan voor een gewone start van Ryujinx? Niet te lezen telt als nee.</summary>
    static bool CoopModOn(string dataDir)
    {
        try
        {
            return CoopModDir(dataDir) is { } modDir
                && (File.Exists(ModsFile(dataDir)) ? JsonNode.Parse(File.ReadAllText(ModsFile(dataDir))) as JsonObject : new JsonObject()) is { } root
                && ChangeCoopMod(root, modDir, false);
        }
        catch (Exception)
        {
            return false;
        }
    }

    /// <summary>De mappen van Ryujinx waar de co-op-mod buiten een sessie uit hoort te staan (Eden kent mods.json niet).</summary>
    static List<string> RyujinxDirs(Settings s, PendingState p) => new[] { p?.DataDir, s.RyujinxDataDir(), StandardDataDir }
        .Where(d => !string.IsNullOrEmpty(d) && !Eden.IsEdenDataDir(d)).Select(Path.GetFullPath).Distinct(StringComparer.OrdinalIgnoreCase).ToList();

    // ---- spellenlijst herstellen (launchers t/m 0.99.4 zetten hem op « alleen BotW ») -------------

    /// <summary>Map met een harde koppeling naar het spel, gemaakt door een oude launcher.</summary>
    static string OnlyBotwFolder => Path.Combine(Settings.WorkDir, "alleen-botw");

    /// <summary>De gewone map van Ryujinx; met een andere werkmap (testen) nooit, dan blijft die van deze pc met rust.</summary>
    static string StandardDataDir => Settings.WorkDirOverride != null ? null
        : Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "Ryujinx");

    /// <summary>Waar naar snelkoppelingen gezocht wordt die nog naar de oude map wijzen (de test zet hier zijn eigen map).</summary>
    public static Func<string[]> ShortcutFolders = RyujinxShortcuts.Folders;

    /// <summary>Bestaat zolang de speler nog moet horen dat zijn mappen niet terug te vinden waren (ook na het hulpproces).</summary>
    static string NoticeFile => Path.Combine(Settings.WorkDir, "spellenlijst-melding");

    /// <summary>De uitleg daarover, één keer; anders null.</summary>
    public static string TakeListNotice()
    {
        try
        {
            if (!File.Exists(NoticeFile))
                return null;
            File.Delete(NoticeFile);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            return null;   // volgende keer
        }
        return ListText;
    }

    static string ListText => L.T("Een oudere versie van de launcher had de spellenlijst van Ryujinx op alleen Zelda gezet. Dat is nu weg en gebeurt niet meer.\n\n" +
            "Je andere spellen staan nog gewoon op je pc. Mis je ze in Ryujinx? Kies hun map dan opnieuw: Options > Settings > Game Directories.",
        "An older version of the launcher had set Ryujinx's game list to Zelda only. That is now undone and will not happen again.\n\n" +
            "Your other games are still on your PC. Missing them in Ryujinx? Choose their folder again: Options > Settings > Game Directories.");

    /// <summary>De mappen uit de reservekopie van voor de eerste installatie (Setup.FixRyujinxConfig); leeg = niets bruikbaars.</summary>
    static List<string> BackupFolders(string config)
    {
        try
        {
            var dirs = Folders(JsonNode.Parse(File.ReadAllText(config + ".avant-botw-coop"))?["game_dirs"]).Where(d => !Inside(d, OnlyBotwFolder)).ToList();
            return dirs.Any(Directory.Exists) ? dirs : new();
        }
        catch (Exception)
        {
            return new();   // geen reservekopie, of onleesbaar
        }
    }

    static string Norm(string path)
    {
        try { return Path.GetFullPath(path).TrimEnd('\\', '/') + "\\"; }
        catch (Exception) { return path ?? ""; }
    }

    /// <summary>Is dit de map zelf, of iets erin?</summary>
    static bool Inside(string path, string folder) =>
        !string.IsNullOrWhiteSpace(path) && Norm(path).StartsWith(Norm(folder), StringComparison.OrdinalIgnoreCase);

    static List<string> Folders(JsonNode dirs) => (dirs as JsonArray ?? new JsonArray())
        .Select(d => d is JsonValue v && v.TryGetValue<string>(out var text) ? text : null).Where(d => !string.IsNullOrWhiteSpace(d)).ToList();

    static List<string> ConfigFiles(Settings s, PendingState p) => new[]
        {
            p?.DataDir, s.RyujinxDataDir(), StandardDataDir, string.IsNullOrEmpty(s.RyujinxExe) ? null : Path.GetDirectoryName(s.RyujinxExe),
        }
        .Where(d => !string.IsNullOrEmpty(d)).Select(d => Path.GetFullPath(Path.Combine(d, "Config.json")))
        .Distinct(StringComparer.OrdinalIgnoreCase).Where(File.Exists).ToList();

    /// <summary>Moet er nog iets terug zodra Ryujinx dicht is?</summary>
    public static bool NeedsRestore(Settings s)
    {
        var p = ReadPending();
        if (p != null || Performance.HasPending || RyujinxDirs(s, null).Any(CoopModOn))
            return true;
        foreach (var file in ConfigFiles(s, null))
        {
            try
            {
                if (Folders(JsonNode.Parse(File.ReadAllText(file))?["game_dirs"]).Any(d => Inside(d, OnlyBotwFolder)))
                    return true;
            }
            catch (Exception) { }   // onleesbaar: hier niets te herstellen
        }
        return false;
    }

    /// <summary>
    /// Haalt « alleen BotW » uit de spellenlijst. Met een bewaarde lijst komt die terug, samen met mappen die de speler
    /// intussen zelf heeft toegevoegd. Zonder bewaarde lijst komen de mappen uit de reservekopie, en altijd de map van het
    /// spel, zodat Zelda niet uit de lijst valt. Is er ook geen reservekopie, dan krijgt de speler uitleg.
    /// </summary>
    static void RestoreGameList(Settings s, PendingState p, Action<string> log)
    {
        var savedFor = p?.GameDirs == null ? null
            : Path.GetFullPath(Path.Combine(string.IsNullOrEmpty(p.DataDir) ? s.RyujinxDataDir() : p.DataDir, "Config.json"));
        var clean = true;   // geen enkele Config.json wijst nog naar de oude map
        foreach (var file in ConfigFiles(s, p))
        {
            try
            {
                if (JsonNode.Parse(File.ReadAllText(file)) is not JsonObject root)
                    throw new InvalidDataException(L.T("Config.json is niet leesbaar.", "Config.json is unreadable."));
                var now = Folders(root["game_dirs"]);
                List<string> saved = null;
                if (file.Equals(savedFor, StringComparison.OrdinalIgnoreCase))
                {
                    try { saved = JsonNode.Parse(p.GameDirs) is JsonArray a ? Folders(a) : null; }
                    catch (JsonException) { }   // bewaarde lijst kapot: als niet bewaard
                }
                if (saved == null && !now.Any(d => Inside(d, OnlyBotwFolder)))
                {
                    if (file.Equals(savedFor, StringComparison.OrdinalIgnoreCase))
                        p.GameDirs = null;
                    continue;
                }
                var backup = saved == null ? BackupFolders(file) : new();
                var dirs = (saved ?? backup).Concat(now).Where(d => !Inside(d, OnlyBotwFolder)).DistinctBy(d => Norm(d), StringComparer.OrdinalIgnoreCase).ToList();
                if (saved == null && File.Exists(s.BaseNsp) && !Inside(s.BaseNsp, OnlyBotwFolder))
                {
                    var own = Path.GetDirectoryName(Path.GetFullPath(s.BaseNsp));
                    if (!dirs.Any(d => Inside(own, d)))
                        dirs.Add(own);
                }
                root["game_dirs"] = new JsonArray(dirs.Select(d => (JsonNode)d).ToArray());
                WriteJson(file, root);
                if (file.Equals(savedFor, StringComparison.OrdinalIgnoreCase))
                    p.GameDirs = null;
                if (saved != null)
                    log?.Invoke(L.T("Spellenlijst van Ryujinx teruggezet.", "Ryujinx game list restored."));
                else if (backup.Count > 0)
                    log?.Invoke(L.T("Spellenlijst van Ryujinx teruggezet uit de reservekopie.", "Ryujinx game list restored from the backup."));
                else
                {
                    log?.Invoke(ListText.Replace("\n\n", " "));
                    File.WriteAllText(NoticeFile, "");
                }
            }
            catch (Exception e)
            {
                clean = false;
                if (file.Equals(savedFor, StringComparison.OrdinalIgnoreCase))
                    log?.Invoke(L.T("Spellenlijst niet teruggezet (wordt later opnieuw geprobeerd): ", "Game list not restored (will retry later): ") + e.Message);
            }
        }
        if (savedFor != null && !File.Exists(savedFor))
            p.GameDirs = null;   // die Ryujinx is weg
        if (clean && p?.GameDirs == null)
            RemoveOnlyBotwFolder(s);
    }

    /// <summary>
    /// Ruimt de oude map op als niets er meer naar wijst. Een bestand gaat alleen weg als het spel ook nog op een andere
    /// plek staat (meer dan één harde koppeling); is dit de laatste, dan blijft alles staan.
    /// </summary>
    static void RemoveOnlyBotwFolder(Settings s)
    {
        try
        {
            var folder = OnlyBotwFolder;
            if (!Directory.Exists(folder) || Inside(s.BaseNsp, folder) || Inside(s.UpdateNsp, folder))
                return;
            var files = Directory.GetFiles(folder);
            if (Directory.GetDirectories(folder).Length > 0 || files.Any(f => LinkCount(f) < 2)
                || RyujinxShortcuts.Links(ShortcutFolders()).Any(MentionsOnlyBotw))
                return;
            foreach (var f in files)
                File.Delete(f);
            Directory.Delete(folder);
        }
        catch (Exception)
        {
            // Bezet of niet te lezen: laten staan, kost geen ruimte.
        }
    }

    static bool MentionsOnlyBotw(string link)
    {
        var bytes = File.ReadAllBytes(link);
        return bytes.AsSpan().IndexOf("alleen-botw"u8) >= 0 || bytes.AsSpan().IndexOf(Encoding.Unicode.GetBytes("alleen-botw")) >= 0;
    }

    /// <summary>Op hoeveel plekken dit bestand staat (harde koppelingen); 0 = niet te bepalen.</summary>
    static uint LinkCount(string file)
    {
        using var handle = File.OpenHandle(file, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
        var info = new uint[13];   // BY_HANDLE_FILE_INFORMATION, nNumberOfLinks is het elfde getal
        return GetFileInformationByHandle(handle, info) ? info[10] : 0;
    }

    // ---- terugzetten ----------------------------------------------------------------------------

    /// <summary>Zet de co-op-mod uit (altijd, hoe hij ook stond) en een oude spellenlijst terug. De aanroeper kijkt of Ryujinx dicht is.</summary>
    public static void Restore(Settings s, Action<string> log)
    {
        lock (Gate)
        {
            var p = ReadPending();
            RestoreGameList(s, p, log);
            try
            {
                foreach (var dir in RyujinxDirs(s, p))
                    if (SetCoopMod(dir, false))
                        log?.Invoke(L.T("Co-op-mod uitgezet: je eigen Zelda start zonder co-op. « Spelen » zet hem weer aan.",
                            "Co-op mod turned off: your own Zelda starts without co-op. « Play » turns it on again."));
                if (p != null)
                    p.CoopMod = null;
            }
            catch (Exception e)
            {
                log?.Invoke(L.T("Co-op-mod niet uitgezet: ", "Co-op mod not turned off: ") + e.Message);
            }
            if (p != null)
                WritePending(p);
        }
    }
}
