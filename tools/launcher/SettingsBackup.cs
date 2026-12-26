using System.Globalization;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>
/// Reservekopie van de instellingen (gebruiker 23-12-2026: na een update waren ze weg). Gemaakt voor elke installatie van de
/// mod en bij de eerste start van een nieuwe launcher, in WorkDir\instellingen-reserve\datum_tijd. De laatste vijf blijven.
/// Alleen instellingen: launcher.json, besturing.json, de algemene Config.json van Ryujinx en die van Zelda. Nooit saves, sleutels of profielen.
/// </summary>
static class SettingsBackup
{
    internal const int Keep = 5;
    internal const string Launcher = "launcher.json", Controls = "besturing.json";
    const string General = "ryujinx-Config.json", Game = "ryujinx-zelda-Config.json", Info = "versie.txt";
    const string NameFormat = "yyyy-MM-dd_HHmmss";

    /// <summary>Hoort bij wat er nu geïnstalleerd is of nu loopt, niet bij de keuzes: blijft bij terugzetten zoals het is.</summary>
    static readonly string[] s_state =
    {
        nameof(Settings.InstalledVersion), nameof(Settings.InstallPending), nameof(Settings.InstalledDataDir), nameof(Settings.InstalledModZip),
        nameof(Settings.PreviousVersion), nameof(Settings.PreviousModZip), nameof(Settings.HoldVersion), nameof(Settings.GeneratedKey),
        nameof(Settings.ProfileRestoreId), nameof(Settings.ProfileRestoreDataDir), nameof(Settings.WindowPlace),
    };

    /// <summary>Zo ook in Ryujinx: de spelmappen verhuizen met een nieuwe Ryujinx mee, en zonder de laatste stopt het spel na 2 minuten.</summary>
    static readonly string[] s_ryujinxState = { "game_dirs", "autoload_dirs", "ignore_missing_services" };

    /// <summary>En in besturing.json: een keuze die nog op Ryujinx wacht.</summary>
    static readonly string[] s_controlsState = { "wacht" };

    static string[] State(string name) => name switch { Launcher => s_state, Controls => s_controlsState, _ => s_ryujinxState };

    public static bool IsRyujinx(string name) => name is General or Game;

    /// <summary>
    /// Voor het vangnet (SettingsGuard): is dit een keuze van de speler, of iets dat bij een update hoort te veranderen? In
    /// besturing.json is alleen het bewegen een losse keuze; de lijst en de knoppen houdt de launcher bij als er een controller bij komt.
    /// </summary>
    public static bool IsChoice(string name, string key) => name == Controls ? key == "beweging"
        : key != "version" && !State(name).Contains(key) && !(name == Launcher && (s_paths.Contains(key) || key == nameof(Settings.IconRefreshedFor)));

    static readonly string[] s_paths = { nameof(Settings.RyujinxExe), nameof(Settings.BaseNsp), nameof(Settings.UpdateNsp) };

    /// <summary>Uit de nieuwste kopie waar dit bestand goed in staat, of null: voor als het echte bestand beschadigd is.</summary>
    public static JsonObject Newest(string name)
    {
        try { return List().Select(c => RyujinxControllers.Read(Path.Combine(c.Folder, name))).FirstOrDefault(x => x != null); }
        catch (Exception e) when (Expected(e)) { return null; }
    }

    public sealed record Copy(string Folder, DateTime When, string Mod, string LauncherVersion);

    static string Root => Path.Combine(Settings.WorkDir, "instellingen-reserve");

    static bool Expected(Exception e) => e is IOException or UnauthorizedAccessException or JsonException or InvalidOperationException;

    /// <summary>De bewaarde kopieën, nieuwste eerst.</summary>
    public static List<Copy> List()
    {
        var found = new List<Copy>();
        if (!Directory.Exists(Root))
            return found;
        foreach (var dir in Directory.GetDirectories(Root))
        {
            if (!DateTime.TryParseExact(Path.GetFileName(dir), NameFormat, CultureInfo.InvariantCulture, DateTimeStyles.None, out var when)
                || !File.Exists(Path.Combine(dir, Launcher)))
                continue;
            var info = File.Exists(Path.Combine(dir, Info)) ? File.ReadAllLines(Path.Combine(dir, Info)) : [];
            found.Add(new Copy(dir, when, info.ElementAtOrDefault(0) ?? "", info.ElementAtOrDefault(1) ?? ""));
        }
        return found.OrderByDescending(c => c.When).ToList();
    }

    /// <summary>Naam in de kopie en waar het bestand nu staat.</summary>
    internal static IEnumerable<(string Name, string File)> Sources(Settings s, string dataDir)
    {
        yield return (Launcher, Path.Combine(Settings.WorkDir, "launcher.json"));
        yield return (Controls, Path.Combine(Settings.WorkDir, Controls));
        if (string.IsNullOrEmpty(s.RyujinxExe) || Eden.IsEdenDataDir(dataDir))
            yield break;
        // Zelfde volgorde als Ryujinx: een Config.json naast de exe gaat voor.
        var local = Path.Combine(Path.GetDirectoryName(s.RyujinxExe) ?? "", "Config.json");
        yield return (General, File.Exists(local) ? local : Path.Combine(dataDir, "Config.json"));
        yield return (Game, Path.Combine(dataDir, "games", Setup.TitleId, "Config.json"));
    }

    /// <summary>
    /// Maakt een kopie, behalve als er niets te bewaren is of de nieuwste al hetzelfde is. Een fout houdt het bijwerken niet tegen.
    /// Geeft de map, of null.
    /// </summary>
    public static string Create(Settings s, string dataDir, Action<string> log, DateTime? now = null)
    {
        var fresh = Path.Combine(Root, "nieuw.tmp");
        try
        {
            var files = Sources(s, dataDir).Where(x => File.Exists(x.File)).Select(x => (x.Name, Data: File.ReadAllBytes(x.File))).ToList();
            if (files.All(f => f.Name != Launcher))
                return null;
            var all = List();
            if (all.FirstOrDefault() is { } last && Same(last.Folder, files))
                return null;
            if (Directory.Exists(fresh))
                Directory.Delete(fresh, true);
            Directory.CreateDirectory(fresh);
            foreach (var (name, data) in files)
                File.WriteAllBytes(Path.Combine(fresh, name), data);
            File.WriteAllLines(Path.Combine(fresh, Info), new[] { s.InstalledVersion ?? "", Setup.LauncherVersion.ToString(3) });
            var when = now ?? DateTime.Now;
            while (Directory.Exists(Path.Combine(Root, Name(when))))
                when = when.AddSeconds(1);
            var dest = Path.Combine(Root, Name(when));
            Directory.Move(fresh, dest);
            log?.Invoke(L.T("Reservekopie van je instellingen gemaakt.", "Backup of your settings made."));
            foreach (var old in List().Where(c => c.Folder != dest).Skip(Keep - 1))
                Directory.Delete(old.Folder, true);
            return dest;
        }
        catch (Exception e) when (Expected(e))
        {
            log?.Invoke(L.T("Reservekopie van je instellingen lukte niet: ", "Could not back up your settings: ") + e.Message);
            return null;
        }
    }

    static string Name(DateTime when) => when.ToString(NameFormat, CultureInfo.InvariantCulture);

    static bool Same(string folder, List<(string Name, byte[] Data)> files)
        => new[] { Launcher, Controls, General, Game }.All(name =>
        {
            var kept = Path.Combine(folder, name);
            var now = files.FirstOrDefault(f => f.Name == name).Data;
            return now == null ? !File.Exists(kept) : File.Exists(kept) && File.ReadAllBytes(kept).AsSpan().SequenceEqual(now);
        });

    /// <summary>
    /// Bij de start, voordat er iets verandert: is de nieuwste kopie niet van deze launcher, dan eerst een maken. Daarna onthoudt het
    /// vangnet de stand van nu (SettingsGuard.End in MainForm).
    /// </summary>
    public static void OnStart(string dataDirOverride)
    {
        try
        {
            if (!File.Exists(Path.Combine(Settings.WorkDir, "launcher.json")))
                return;
            var s = Settings.Load();
            if (s.LoadFailed)
                return;
            var dataDir = s.RyujinxDataDir(dataDirOverride);
            if (List().FirstOrDefault()?.LauncherVersion != Setup.LauncherVersion.ToString(3))
                Create(s, dataDir, null);
            SettingsGuard.Begin(s, dataDir);
        }
        catch (Exception e) when (Expected(e)) { }
    }

    /// <summary>
    /// Zet de keuzes uit een kopie terug; de emulator moet dicht zijn. Maakt eerst een kopie van nu. Eerst alles lezen en
    /// samenvoegen, dan pas schrijven, zodat een kapotte kopie niets verandert.
    /// </summary>
    public static void Restore(Copy copy, string dataDirOverride, Action<string> log)
    {
        var now = Settings.Load();
        var dataDir = now.RyujinxDataDir(dataDirOverride);
        var launcherFile = Path.Combine(Settings.WorkDir, "launcher.json");
        var write = new List<(string File, string Text)>();
        foreach (var (name, file) in Sources(now, dataDir))
        {
            var kept = Path.Combine(copy.Folder, name);
            if (!File.Exists(kept))
                continue;
            var old = Parse(kept) ?? throw new InvalidDataException(L.T("Deze reservekopie is beschadigd; er is niets veranderd.", "This backup is damaged; nothing was changed."));
            var current = File.Exists(file) ? Parse(file) : null;
            foreach (var key in State(name))
                Take(old, current, key);
            // Een spel of emulator dat intussen verhuisd is: het pad van nu houden.
            if (name == Launcher)
                foreach (var key in s_paths)
                    if (old[key]?.ToString() is not { Length: > 0 } path || !File.Exists(path))
                        Take(old, current, key);
            write.Add((file, old.ToJsonString(new JsonSerializerOptions { WriteIndented = true })));
        }
        if (write.All(w => w.File != launcherFile))
            throw new InvalidDataException(L.T("Deze reservekopie is beschadigd; er is niets veranderd.", "This backup is damaged; nothing was changed."));
        // De gekozen kopie is al gelezen: het opruimen van de oudste mag haar nu weggooien.
        Create(now, dataDir, log);
        foreach (var (file, text) in write)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(file)!);
            File.WriteAllText(file + ".tmp", text);
            File.Move(file + ".tmp", file, true);
        }
        log?.Invoke(L.T($"Instellingen van {copy.When:dd-MM-yyyy HH:mm} teruggezet.", $"Settings from {copy.When:yyyy-MM-dd HH:mm} restored."));
    }

    static JsonObject Parse(string file)
    {
        try { return JsonNode.Parse(File.ReadAllText(file)) as JsonObject; }
        catch (JsonException) { return null; }
    }

    static void Take(JsonObject old, JsonObject current, string key)
    {
        if (current == null)
            return;
        if (current.TryGetPropertyValue(key, out var value))
            old[key] = value?.DeepClone();
        else
            old.Remove(key);
    }
}
