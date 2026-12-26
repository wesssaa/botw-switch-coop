using System.Text.Json;
using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>
/// Vangnet bij een update (gebruiker 26-12-2026: een update mag nooit iemands instellingen veranderen). Begin onthoudt de keuzes
/// van ervoor, End vergelijkt en zet terug wat veranderde zonder dat de speler het koos. Alleen rond de eigen stappen van de
/// launcher (eerste seconden na het openen, en het plaatsen van de mod), met Ryujinx dicht: wat de speler in Ryujinx zelf
/// verandert, blijft dus altijd staan. Wat hij in de launcher kiest, meldt zich met Chosen.
/// </summary>
static class SettingsGuard
{
    sealed record Kept(string Name, string File, JsonObject Before);

    static readonly object s_gate = new();
    static readonly List<Kept> s_kept = new();
    static readonly HashSet<string> s_chosen = new(StringComparer.OrdinalIgnoreCase);
    static readonly AsyncLocal<bool> s_byUpdate = new();
    static string s_exe = "";

    /// <summary>Waar in de stappen van de installatie: wat die in launcher.json opslaat, is geen keuze van de speler.</summary>
    public static bool ByUpdate { get => s_byUpdate.Value; set => s_byUpdate.Value = value; }

    static bool Expected(Exception e) => e is IOException or UnauthorizedAccessException or JsonException or InvalidOperationException;

    static string Id(string file, string key) => Path.GetFullPath(file) + "|" + key;

    /// <summary>De speler koos dit zelf: niet terugzetten.</summary>
    public static void Chosen(string file, params IEnumerable<string> keys)
    {
        lock (s_gate)
            if (s_kept.Count > 0)
                foreach (var key in keys)
                    s_chosen.Add(Id(file, key));
    }

    /// <summary>De stand van nu onthouden. ryujinx: ook de instellingen van Ryujinx, als die dicht is.</summary>
    public static void Begin(Settings s, string dataDir, bool ryujinx = true)
    {
        lock (s_gate)
        {
            s_kept.Clear();
            s_chosen.Clear();
            s_exe = s.RyujinxExe;
            Add(s, dataDir, ryujinx);
        }
    }

    /// <summary>Alsnog de instellingen van Ryujinx erbij, vlak voordat de installatie daar aankomt.</summary>
    public static void AddRyujinx(Settings s, string dataDir)
    {
        lock (s_gate)
            Add(s, dataDir, true);
    }

    static void Add(Settings s, string dataDir, bool ryujinx)
    {
        try
        {
            ryujinx = ryujinx && !RyujinxProfiles.RyujinxRunning(s.RyujinxExe);
            foreach (var (name, file) in SettingsBackup.Sources(s, dataDir))
                if ((ryujinx || !SettingsBackup.IsRyujinx(name)) && s_kept.All(k => k.Name != name) && RyujinxControllers.Read(file) is { } now)
                    s_kept.Add(new Kept(name, file, now));
        }
        catch (Exception e) when (Expected(e)) { }
    }

    /// <summary>Vergelijken en terugzetten. Geeft wat er teruggezet is (naam van het bestand en de instelling).</summary>
    public static List<string> End(Settings s, Action<string> log)
    {
        var back = new List<string>();
        lock (s_gate)
        {
            try
            {
                foreach (var kept in s_kept)
                    One(kept, s, back);
            }
            catch (Exception e) when (Expected(e))
            {
                log?.Invoke(L.T("Instellingen vergelijken na het bijwerken lukte niet: ", "Could not compare your settings after the update: ") + e.Message);
            }
            s_kept.Clear();
            s_chosen.Clear();
        }
        if (back.Count > 0)
            log?.Invoke(L.T("Door het bijwerken veranderd en weer teruggezet: ", "Changed by the update and put back: ") + string.Join(", ", back));
        return back;
    }

    static void One(Kept kept, Settings s, List<string> back)
    {
        if (Changes(kept).Count == 0)
            return;
        // Pas nu het slot: meestal is er niets veranderd. Ryujinx open: die schrijft zijn eigen stand toch terug.
        using var alone = SettingsBackup.IsRyujinx(kept.Name) ? RyujinxSession.Exclusive() : null;
        if (SettingsBackup.IsRyujinx(kept.Name) && (alone == null || RyujinxProfiles.RyujinxRunning(s_exe)))
            return;
        var changes = Changes(kept);
        if (changes.Count == 0 || RyujinxControllers.Read(kept.File) is not { } now)
            return;
        foreach (var (key, value) in changes)
            now[key] = value;
        if (kept.Name == SettingsBackup.Launcher)
            s.Put(changes);   // anders schrijft de launcher de verkeerde stand zo weer terug
        RyujinxSession.WriteJson(kept.File, now);
        back.AddRange(changes.Select(c => kept.Name + " " + c.Key));
    }

    static Dictionary<string, JsonNode> Changes(Kept kept)
    {
        var found = new Dictionary<string, JsonNode>();
        if (RyujinxControllers.Read(kept.File) is not { } now)
            return found;   // weg of even bezet: niets aanraken
        foreach (var (key, old) in kept.Before)
        {
            if (s_chosen.Contains(Id(kept.File, key)) || !SettingsBackup.IsChoice(kept.Name, key))
                continue;
            var wanted = Blend(old, now[key]);
            if (!now.ContainsKey(key) || !JsonNode.DeepEquals(wanted, now[key]))
                found[key] = wanted;
        }
        return found;
    }

    /// <summary>De oude waarde, maar met het nummer dat een controller nu heeft: dat hoort bij de aansluiting en niet bij de keuze.</summary>
    static JsonNode Blend(JsonNode old, JsonNode now)
    {
        if (old is JsonObject a && now is JsonObject b)
        {
            var made = new JsonObject();
            foreach (var (key, value) in a)
                made[key] = key == "id" && b["id"] != null ? b["id"].DeepClone() : Blend(value, b[key]);
            return made;
        }
        if (old is JsonArray x && now is JsonArray y)
            return new JsonArray(x.Select((value, i) => Blend(value, i < y.Count ? y[i] : null)).ToArray());
        return old?.DeepClone();
    }
}
