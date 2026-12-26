using System.Globalization;

namespace BotwCoopLauncher;

/// <summary>
/// Reservekopie van de Zelda-save van het co-op-profiel (25-12-2026), voordat een nieuwe versie van de mod er voor het eerst mee
/// speelt: WorkDir\saves-reserve\profiel\datum_tijd. De laatste drie per profiel blijven, en de allereerste altijd.
/// Alleen het gekozen co-op-profiel, en alleen als Ryujinx dicht is. Welke mappen dat zijn staat in de index van Ryujinx
/// (ProfileSetup.SaveFolders); is die niet te lezen, dan gebeurt er niets. Andere profielen worden nooit geopend.
/// </summary>
static class SaveBackup
{
    internal const int Keep = 3;
    const string Info = "versie.txt", NameFormat = "yyyy-MM-dd_HHmmss";

    public sealed record Copy(string Folder, DateTime When, string Mod);

    static string Root(string userId) => Path.Combine(Settings.WorkDir, "saves-reserve", userId);
    static string SaveRoot(string dataDir) => Path.Combine(dataDir, "bis", "user", "save");
    static bool Expected(Exception e) => e is IOException or UnauthorizedAccessException or InvalidOperationException;

    /// <summary>Het co-op-profiel, of null (Eden, geen of verdwenen profiel).</summary>
    static string User(Settings s, string dataDir)
    {
        if (Eden.IsEdenExe(s.RyujinxExe) || string.IsNullOrWhiteSpace(s.RyujinxProfile))
            return null;
        // Het nummer wordt een mapnaam: alleen zoals Ryujinx het schrijft.
        return RyujinxProfiles.IdOf(dataDir, s.RyujinxProfile) is { Length: 32 } id && id.All(char.IsAsciiHexDigit) ? id : null;
    }

    /// <summary>De kopieën van het co-op-profiel, nieuwste eerst.</summary>
    public static List<Copy> List(Settings s, string dataDir)
    {
        var found = new List<Copy>();
        if (User(s, dataDir) is not { } user || !Directory.Exists(Root(user)))
            return found;
        foreach (var dir in Directory.GetDirectories(Root(user)))
            if (DateTime.TryParseExact(Path.GetFileName(dir), NameFormat, CultureInfo.InvariantCulture, DateTimeStyles.None, out var when)
                && File.Exists(Path.Combine(dir, Info)))
                found.Add(new Copy(dir, when, File.ReadLines(Path.Combine(dir, Info)).FirstOrDefault() ?? ""));
        return found.OrderByDescending(c => c.When).ToList();
    }

    /// <summary>Voor het starten: een kopie als deze versie van de mod nog niet met dit profiel speelde. Een fout houdt het spel niet tegen.</summary>
    public static void BeforePlay(Settings s, string dataDir, Action<string> log)
    {
        try
        {
            if (List(s, dataDir).All(c => c.Mod != (s.InstalledVersion ?? "")))
                Create(s, dataDir, log);
        }
        catch (Exception e) when (Expected(e))
        {
            log?.Invoke(L.T("Reservekopie van de co-op-save lukte niet: ", "Could not back up the co-op save: ") + e.Message);
        }
    }

    /// <summary>Kopieert de Zelda-save van het co-op-profiel. Null als er nog geen is, of als de index niet te lezen is.</summary>
    public static string Create(Settings s, string dataDir, Action<string> log, DateTime? now = null)
    {
        if (User(s, dataDir) is not { } user || ProfileSetup.SaveFolders(dataDir, user) is not { Count: > 0 } saves)
            return null;
        if (RyujinxProfiles.RyujinxRunning(s.RyujinxExe))
            throw new InvalidOperationException(RyujinxProfiles.AlreadyOpenMessage);
        var root = Root(user);
        var fresh = Path.Combine(root, "nieuw.tmp");
        if (Directory.Exists(fresh))
            Directory.Delete(fresh, true);
        foreach (var save in saves)
            CopyFolder(Path.Combine(SaveRoot(dataDir), save), Path.Combine(fresh, save));
        File.WriteAllText(Path.Combine(fresh, Info), s.InstalledVersion ?? "");   // als laatste: zonder dit telt de kopie niet
        var when = now ?? DateTime.Now;
        string dest;
        while (Directory.Exists(dest = Path.Combine(root, when.ToString(NameFormat, CultureInfo.InvariantCulture))))
            when = when.AddSeconds(1);
        Directory.Move(fresh, dest);
        log?.Invoke(L.T("Reservekopie van de co-op-save gemaakt.", "Backup of the co-op save made."));
        // De allereerste is van voor de co-op en gaat nooit weg.
        foreach (var old in List(s, dataDir).SkipLast(1).Where(c => c.Folder != dest).Skip(Keep - 1))
            Directory.Delete(old.Folder, true);
        return dest;
    }

    /// <summary>
    /// Zet een kopie terug; Ryujinx moet dicht zijn. Eerst een kopie van nu. De map van nu gaat pas weg als de oude er helemaal
    /// staat; lukt het niet, dan komt die van nu terug.
    /// </summary>
    public static void Restore(Settings s, string dataDir, Copy copy, Action<string> log)
    {
        if (RyujinxProfiles.RyujinxRunning(s.RyujinxExe))
            throw new InvalidOperationException(RyujinxProfiles.AlreadyOpenMessage);
        var user = User(s, dataDir);
        var saves = Directory.GetDirectories(copy.Folder).Select(Path.GetFileName).ToList();
        // Alleen naar mappen die volgens Ryujinx nu van dit profiel en van Zelda zijn.
        if (user == null || Path.GetDirectoryName(copy.Folder) != Root(user) || saves.Count == 0
            || ProfileSetup.SaveFolders(dataDir, user) is not { } known || saves.Except(known).Any())
            throw new InvalidOperationException(L.T("Deze kopie hoort niet bij de save die het co-op-profiel nu heeft; er is niets veranderd.",
                "This copy does not belong to the save the co-op profile has now; nothing was changed."));
        const string New = ".botwcoop-nieuw", Old = ".botwcoop-oud";
        var root = SaveRoot(dataDir);
        foreach (var save in saves)
        {
            var target = Path.Combine(root, save);
            // Rest van een keer die halverwege afbrak: zonder map van nu is dat de save zelf.
            if (Directory.Exists(target + Old) && Directory.Exists(target))
                Directory.Delete(target + Old, true);
            if (Directory.Exists(target + New))
                Directory.Delete(target + New, true);
            CopyFolder(Path.Combine(copy.Folder, save), target + New);
        }
        Create(s, dataDir, log);
        var done = new List<string>();
        try
        {
            foreach (var save in saves)
            {
                var target = Path.Combine(root, save);
                Directory.Move(target, target + Old);
                done.Add(target);
                Directory.Move(target + New, target);
            }
        }
        catch (Exception e) when (Expected(e))
        {
            foreach (var target in done)
            {
                if (Directory.Exists(target))
                    Directory.Delete(target, true);
                Directory.Move(target + Old, target);
            }
            throw;
        }
        foreach (var target in done)
            Directory.Delete(target + Old, true);
        log?.Invoke(L.T($"Co-op-save van {copy.When:dd-MM-yyyy HH:mm} teruggezet.", $"Co-op save from {copy.When:yyyy-MM-dd HH:mm} restored."));
    }

    static void CopyFolder(string from, string to)
    {
        Directory.CreateDirectory(to);
        foreach (var file in Directory.GetFiles(from))
            File.Copy(file, Path.Combine(to, Path.GetFileName(file)));
        foreach (var dir in Directory.GetDirectories(from))
            CopyFolder(dir, Path.Combine(to, Path.GetFileName(dir)));
    }
}
