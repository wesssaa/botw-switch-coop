using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>
/// Tijdelijke Ryujinx-instellingen voor een co-op-sessie, die na het sluiten van Ryujinx worden teruggezet:
/// - de co-op-mod (botw-coop) staat aan in games\&lt;titel&gt;\mods.json;
/// - bij « Ryujinx openen »: de spellenlijst (game_dirs in Config.json) toont alleen BotW, via een map
///   met een harde koppeling naar het eigen spelbestand (geen kopie, kost geen ruimte).
/// Raakt geen opslagbestanden aan.
/// </summary>
static class RyujinxSession
{
    const string CoopModName = "botw-coop";

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool CreateHardLink(string newFile, string existingFile, IntPtr security);

    static readonly JsonSerializerOptions Indented = new() { WriteIndented = true };

    /// <summary>Eén slot rond aanpassen en terugzetten (UI-draad, terugzet-draad).</summary>
    public static readonly object Gate = new();

    /// <summary>Nummer van de laatste start: een terugzetter van een oudere sessie doet dan niets meer.</summary>
    public static int Generation;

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
        public string GameDirs { get; set; }       // JSON-array van game_dirs van voor de sessie, null = niets
        public string CoopMod { get; set; }        // "on" / "off", null = niets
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

    public static bool Pending(Settings s) => File.Exists(PendingFile);

    // ---- co-op-mod aan -------------------------------------------------------------------------

    /// <summary>Zet de co-op-mod aan voor deze sessie; de vorige stand wordt onthouden.</summary>
    public static void EnableCoopMod(Settings s, string dataDir, Action<string> log)
    {
        lock (Gate)
        {
            try
            {
                var was = SetCoopMod(dataDir, true);
                if (was == null) return;                       // mod niet gevonden
                var p = ReadPending() ?? new PendingState { DataDir = dataDir };
                if (p.CoopMod == null)
                {
                    p.CoopMod = was.Value ? "on" : "off";
                    p.DataDir = dataDir;
                    WritePending(p);
                }
                if (!was.Value) log?.Invoke(L.T("Co-op-mod aangezet in Ryujinx (gaat na afloop weer uit).", "Co-op mod turned on in Ryujinx (turned off again afterwards)."));
            }
            catch (Exception e)
            {
                log?.Invoke(L.T("Co-op-mod niet aangezet: ", "Co-op mod not turned on: ") + e.Message);
            }
        }
    }

    /// <summary>Zet enabled van botw-coop; geeft de vorige stand terug (null = mod niet gevonden).</summary>
    static bool? SetCoopMod(string dataDir, bool enabled)
    {
        var modDir = Setup.ModTarget(dataDir);
        var json = Path.Combine(dataDir, "games", Setup.TitleId, "mods.json");
        JsonObject root = null;
        if (File.Exists(json))
        {
            try { root = JsonNode.Parse(File.ReadAllText(json)) as JsonObject; } catch { root = null; }
        }
        if (root == null)
        {
            // Geen (leesbare) mods.json: Ryujinx zet gevonden mods dan standaard aan.
            return Directory.Exists(modDir) ? true : null;
        }
        if (root["mods"] is not JsonArray mods) { mods = new JsonArray(); root["mods"] = mods; }
        JsonObject entry = null;
        foreach (var m in mods)
        {
            if (m is not JsonObject o) continue;
            var name = o["name"]?.GetValue<string>() ?? "";
            var path = o["path"]?.GetValue<string>() ?? "";
            if (name.Equals(CoopModName, StringComparison.OrdinalIgnoreCase) ||
                path.TrimEnd('\\', '/').EndsWith("\\" + CoopModName, StringComparison.OrdinalIgnoreCase))
            { entry = o; break; }
        }
        if (entry == null)
        {
            // Niet in de lijst: Ryujinx behandelt hem als aan.
            if (!Directory.Exists(modDir)) return null;
            if (enabled) return true;
            entry = new JsonObject { ["name"] = CoopModName, ["path"] = modDir, ["enabled"] = false };
            mods.Add(entry);
            WriteJson(json, root);
            return true;
        }
        var was = entry["enabled"]?.GetValue<bool>() ?? true;
        if (was == enabled) return was;
        entry["enabled"] = enabled;
        WriteJson(json, root);
        return was;
    }

    // ---- alleen BotW in de spellenlijst ---------------------------------------------------------

    static string OnlyBotwFolder => Path.Combine(Settings.WorkDir, "alleen-botw");

    static bool IsOnlyBotw(JsonArray dirs) =>
        dirs.Count == 1 && (dirs[0]?.GetValue<string>() ?? "").TrimEnd('\\', '/')
            .Equals(OnlyBotwFolder.TrimEnd('\\', '/'), StringComparison.OrdinalIgnoreCase);

    /// <summary>Laat in de spellenlijst van Ryujinx alleen BotW zien (tot Ryujinx weer dicht is).</summary>
    public static bool ShowOnlyBotw(Settings s, string dataDir, Action<string> log)
    {
        lock (Gate)
        {
            try
            {
                var game = s.BaseNsp;
                if (string.IsNullOrEmpty(game) || !File.Exists(game))
                {
                    log?.Invoke(L.T("Spelbestand niet gevonden: de spellenlijst blijft zoals hij was.", "Game file not found: the game list stays as it was."));
                    return false;
                }
                var folder = OnlyBotwFolder;
                Directory.CreateDirectory(folder);
                var link = Path.Combine(folder, Path.GetFileName(game));
                foreach (var old in Directory.GetFiles(folder))
                    if (!old.Equals(link, StringComparison.OrdinalIgnoreCase))
                        File.Delete(old);              // alleen de koppeling, niet het echte spel
                if (!File.Exists(link) || new FileInfo(link).Length != new FileInfo(game).Length)
                {
                    if (File.Exists(link)) File.Delete(link);
                    bool made = false;
                    for (int i = 0; i < 5 && !(made = CreateHardLink(link, game, IntPtr.Zero)); i++)
                        Thread.Sleep(500);   // bv. virusscanner heeft het bestand even vast
                    if (!made)
                    {
                        log?.Invoke(L.T($"Kon BotW niet apart zetten (Windows-fout {Marshal.GetLastWin32Error()}; " +
                                    "staat het spel op een andere schijf?). De spellenlijst blijft zoals hij was.",
                                    $"Could not set BotW apart (Windows error {Marshal.GetLastWin32Error()}; " +
                                    "is the game on another drive?). The game list stays as it was."));
                        return false;
                    }
                }

                var config = Path.Combine(dataDir, "Config.json");
                if (JsonNode.Parse(File.ReadAllText(config)) is not JsonObject root)
                    return false;
                var dirs = root["game_dirs"] as JsonArray ?? new JsonArray();
                var p = ReadPending() ?? new PendingState { DataDir = dataDir };
                if (p.GameDirs == null)
                {
                    if (IsOnlyBotw(dirs))
                    {
                        // Al « alleen BotW » zonder bewaarde lijst: nooit die als origineel bewaren.
                        log?.Invoke(L.T("Let op: de spellenlijst van Ryujinx stond nog op « alleen BotW » van een eerdere keer. " +
                                    "Voeg je spellenmappen zo nodig opnieuw toe in Ryujinx (Options > Settings > Game Directories).",
                                    "Note: Ryujinx's game list was still set to « BotW only » from an earlier time. " +
                                    "Add your game folders again in Ryujinx if needed (Options > Settings > Game Directories)."));
                    }
                    else
                    {
                        p.GameDirs = dirs.ToJsonString();
                        p.DataDir = dataDir;
                        WritePending(p);       // eerst bewaren, dan pas aanpassen
                    }
                }
                root["game_dirs"] = new JsonArray(folder + Path.DirectorySeparatorChar);
                WriteJson(config, root);
                log?.Invoke(L.T("Spellenlijst van Ryujinx: alleen BotW (wordt na afloop teruggezet).", "Ryujinx game list: BotW only (restored afterwards)."));
                return true;
            }
            catch (Exception e)
            {
                log?.Invoke(L.T("Spellenlijst niet aangepast: ", "Game list not changed: ") + e.Message);
                return false;
            }
        }
    }

    // ---- terugzetten ----------------------------------------------------------------------------

    /// <summary>Zet spellenlijst en co-op-mod terug zoals ze voor de sessie waren (alleen als Ryujinx dicht is).</summary>
    public static void RestoreIfPending(Settings s, Action<string> log)
    {
        lock (Gate)
        {
            var p = ReadPending();
            if (p == null || RyujinxProfiles.RyujinxRunning())
                return;
            var dataDir = string.IsNullOrEmpty(p.DataDir) ? s.RyujinxDataDir() : p.DataDir;
            if (p.GameDirs != null)
            {
                try
                {
                    var config = Path.Combine(dataDir, "Config.json");
                    if (JsonNode.Parse(File.ReadAllText(config)) is JsonObject root)
                    {
                        root["game_dirs"] = JsonNode.Parse(p.GameDirs);
                        WriteJson(config, root);
                        log?.Invoke(L.T("Spellenlijst van Ryujinx teruggezet.", "Ryujinx game list restored."));
                        p.GameDirs = null;
                    }
                    else
                    {
                        log?.Invoke(L.T("Spellenlijst niet teruggezet: Config.json niet leesbaar (wordt later opnieuw geprobeerd).", "Game list not restored: Config.json unreadable (will retry later)."));
                    }
                }
                catch (Exception e)
                {
                    log?.Invoke(L.T("Spellenlijst niet teruggezet: ", "Game list not restored: ") + e.Message);
                }
            }
            if (p.CoopMod != null)
            {
                try
                {
                    if (p.CoopMod == "off")
                    {
                        SetCoopMod(dataDir, false);
                        log?.Invoke(L.T("Co-op-mod weer uitgezet.", "Co-op mod turned off again."));
                    }
                    p.CoopMod = null;
                }
                catch (Exception e)
                {
                    log?.Invoke(L.T("Co-op-mod niet teruggezet: ", "Co-op mod not restored: ") + e.Message);
                }
            }
            WritePending(p);
        }
    }
}
