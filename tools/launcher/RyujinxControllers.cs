using System.Text.Json;
using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>
/// Meer dan een speler ingesteld in Ryujinx (Options > Settings > Input): Zelda is voor een speler, vraagt dan om het
/// controllerscherm en kan afsluiten (zwart scherm bij de vriend, 22-12-2026). De launcher waarschuwt en kan de extra spelers na
/// een Ja uitzetten. Alleen input_config bepaalt wie er meedoet (Ryujinx, NpadManager.ReloadConfiguration); de rest van het
/// bestand blijft gelijk.
/// </summary>
static class RyujinxControllers
{
    /// <summary>De instellingen die Zelda gebruikt en de spelers die er teveel in staan.</summary>
    public sealed record Extra(string File, string Keep, List<string> Remove, bool ZeldaOnly)
    {
        /// <summary>Om een Nee te onthouden tot er iets verandert.</summary>
        public string Key => $"{File}|{Keep}|{string.Join(",", Remove)}";
    }

    static JsonObject Read(string file)
    {
        try { return File.Exists(file) ? JsonNode.Parse(File.ReadAllText(file)) as JsonObject : null; }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or JsonException) { return null; }
    }

    static bool IsTrue(JsonNode node) => node is JsonValue v && v.TryGetValue(out bool b) && b;

    /// <summary>
    /// Welk bestand geldt voor Zelda: de eigen instellingen van het spel, behalve als die de algemene controllers gebruiken; anders
    /// Config.json naast Ryujinx.exe als die er is, en anders die in de gegevensmap (zelfde volgorde als Ryujinx).
    /// </summary>
    static (string File, bool ZeldaOnly) Effective(string dataDir, string exe)
    {
        var game = Path.Combine(dataDir, "games", Setup.TitleId, "Config.json");
        if (Read(game) is { } own && !IsTrue(own["use_input_global_config"]))
            return (game, true);
        var local = Path.Combine(Path.GetDirectoryName(exe) ?? "", "Config.json");
        return (File.Exists(local) ? local : Path.Combine(dataDir, "Config.json"), false);
    }

    static string Player(JsonNode entry) => (entry as JsonObject)?["player_index"] is JsonValue v && v.TryGetValue(out string s) ? s : null;

    static List<string> Players(string file) =>
        Read(file)?["input_config"] is JsonArray inputs ? inputs.Select(Player).Where(x => x != null).ToList() : null;

    /// <summary>Is er wel een lijst met controllers, maar niet voor Player 1 of Handheld? Niet te lezen telt niet.</summary>
    public static bool NoPlayerOne(string dataDir, string exe) =>
        Players(Effective(dataDir, exe).File) is { } players && !players.Contains("Player1") && !players.Contains("Handheld");

    /// <summary>De spelers die teveel zijn, of null: hoogstens een speler, of niet te lezen.</summary>
    public static Extra Find(string dataDir, string exe)
    {
        var (file, zeldaOnly) = Effective(dataDir, exe);
        if (Players(file) is not { Count: > 1 } players)
            return null;
        var keep = players.Contains("Player1") ? "Player1" : players.Contains("Handheld") ? "Handheld" : players[0];
        var remove = players.Where(x => x != keep).ToList();
        return remove.Count == 0 ? null : new Extra(file, keep, remove, zeldaOnly);
    }

    /// <summary>Zet de extra spelers uit. Maakt eerst een kopie ernaast en geeft het pad daarvan. Ryujinx moet dicht zijn.</summary>
    public static string TurnOff(Extra extra, bool ryujinxRunning)
    {
        if (ryujinxRunning)
            throw new InvalidOperationException(RyujinxProfiles.AlreadyOpenMessage);   // Ryujinx schrijft het bestand bij het sluiten terug
        if (Read(extra.File) is not { } root || root["input_config"] is not JsonArray inputs)
            throw new InvalidOperationException(L.T("De instellingen van Ryujinx zijn niet te lezen.", "Ryujinx's settings cannot be read."));
        var backup = $"{extra.File}.voor-controllers-{DateTime.Now:yyyyMMdd-HHmmss}";
        File.Copy(extra.File, backup, true);
        foreach (var entry in inputs.Where(x => extra.Remove.Contains(Player(x))).ToList())
            inputs.Remove(entry);
        RyujinxSession.WriteJson(extra.File, root);
        return backup;
    }

    /// <summary>"Player2" wordt "Player 2" zoals in Ryujinx.</summary>
    public static string Names(IEnumerable<string> players) => string.Join(", ", players.Select(x => x.Replace("Player", "Player ")));
}
