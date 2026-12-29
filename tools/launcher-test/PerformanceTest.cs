using System.Text.Json.Nodes;
using BotwCoopLauncher;

/// <summary>Instellingen > Prestaties : bewaren terwijl Ryujinx open is en toepassen als hij dicht is, in een nagemaakte Ryujinx-map.</summary>
static class PerformanceTest
{
    public static void Run(Action<string, bool> check, string dir)
    {
        var before = Settings.WorkDirOverride;
        Settings.WorkDirOverride = Path.Combine(dir, "prestaties-werk");
        try { Steps(check, Path.Combine(dir, "prestaties")); }
        finally
        {
            Settings.WorkDirOverride = before;
            RyujinxProfiles.RunningForTest = null;
        }
    }

    static void Steps(Action<string, bool> check, string dir)
    {
        var exe = Path.Combine(dir, "Ryujinx.exe");
        var data = Path.Combine(dir, "portable");
        var general = Path.Combine(data, "Config.json");
        var game = Path.Combine(data, "games", Setup.TitleId, "Config.json");
        var pending = Path.Combine(Settings.WorkDir, "prestaties.json");
        Directory.CreateDirectory(data);
        Directory.CreateDirectory(Settings.WorkDir);
        File.WriteAllText(exe, "");
        var s = new Settings { RyujinxExe = exe };
        s.Save();

        Performance.Item Find(string key) => Performance.Load(exe, data).SelectMany(g => g.Items).First(i => i.Keys[0] == key);
        void Pick(string key, string text) { var item = Find(key); Performance.Choose(exe, data, item, item.Options.FindIndex(o => o.Text == text)); }
        string Now(string key) { var item = Find(key); return item.Options[item.Current].Text; }
        JsonObject Read(string file) => (JsonObject)JsonNode.Parse(File.ReadAllText(file));
        // Zoals de launcher zelf : bij het openen, na het spel en voor elke start.
        bool Restore() => RyujinxProfiles.RestoreIfPending(s, null);

        check("prestaties: zonder Config.json geen lijst", Performance.Load(exe, data) == null);
        File.WriteAllText(general, Config(1).ToJsonString());
        var text = File.ReadAllText(general);
        check("prestaties: niets gekozen, niets te doen", Performance.Load(exe, data).Count == 3 && !Performance.HasPending && Restore() && !File.Exists(game));

        // Ryujinx open.
        RyujinxProfiles.RunningForTest = true;
        Pick("res_scale", "2x");
        Pick("enable_vsync", L.T("Uit", "Off"));
        check("Ryujinx open: bewaard, Config.json nog hetzelfde", File.ReadAllText(general) == text && !File.Exists(game) && Performance.HasPending);
        check("Ryujinx open: de pagina toont de keuze", Now("res_scale") == "2x" && Now("enable_vsync") == L.T("Uit", "Off"));
        check("Ryujinx open: niets toegepast, wel onthouden", !Performance.ApplyPending(exe, null) && !Restore() && RyujinxSession.NeedsRestore(s) && !File.Exists(game));
        var fields = (JsonObject)((JsonObject)Read(pending)[data])["velden"];
        check("bewaard: alleen de gewijzigde velden", fields.Select(x => x.Key).Order().SequenceEqual(new[] { "enable_vsync", "res_scale", "vsync_mode" }));
        Pick("enable_vsync", L.T("Aan", "On"));
        check("terug naar hoe het was: dat veld wacht niet meer", ((JsonObject)((JsonObject)Read(pending)[data])["velden"]).Count == 1);

        // Ryujinx schrijft bij het sluiten zijn eigen instellingen terug, met iets wat de speler daar veranderde.
        var closed = Config(1);
        closed["system_language"] = "Dutch";
        File.WriteAllText(general, closed.ToJsonString());
        RyujinxProfiles.RunningForTest = false;
        check("launcher later weer open: toegepast", Restore() && !Performance.HasPending && !RyujinxSession.NeedsRestore(s));
        var made = Read(game);
        check("Zelda krijgt eigen instellingen met de keuze", (int)made["res_scale"] == 2 && (string)made["system_language"] == "Dutch" && (bool)made["enable_vsync"]);
        check("andere spellen veranderen niet", File.ReadAllText(general) == closed.ToJsonString());

        // Taal van Zelda : gelijk aan de launcher, of een vraag met de goede keuze.
        var speech = Performance.OtherLanguage(exe, data);
        check("Zelda op Nederlands: alleen een vraag bij een Engelse launcher", L.En ? speech is { Now: "Dutch" } q && q.Item.Options[q.Option].Text == "English" : speech == null);
        foreach (var (value, english, dutch) in new[] { ("AmericanEnglish", true, false), ("BritishEnglish", true, false), ("German", false, false) })
        {
            var spoken = Path.Combine(dir, "taal-" + value);
            Directory.CreateDirectory(spoken);
            var c = Config(1);
            c["system_language"] = value;
            File.WriteAllText(Path.Combine(spoken, "Config.json"), c.ToJsonString());
            var differs = Performance.OtherLanguage(Path.Combine(dir, "ergens", "Ryujinx.exe"), spoken);
            check($"Zelda op {value}: {((L.En ? english : dutch) ? "geen vraag" : "vraag")}", (differs == null) == (L.En ? english : dutch) && (differs == null || differs.Value.Now == value));
            if (differs is not { } ask)
                continue;
            Performance.Choose(Path.Combine(dir, "ergens", "Ryujinx.exe"), spoken, ask.Item, ask.Option);
            var after = Performance.OtherLanguage(Path.Combine(dir, "ergens", "Ryujinx.exe"), spoken);
            var applied = Performance.ApplyPending("", null);
            check($"Zelda op {value}: na ja gelijk, alleen voor Zelda", after == null && applied
                && (string)Read(Path.Combine(spoken, "games", Setup.TitleId, "Config.json"))["system_language"] == (L.En ? "AmericanEnglish" : "Dutch")
                && (string)Read(Path.Combine(spoken, "Config.json"))["system_language"] == value);
        }

        // Zelda heeft nu eigen instellingen : reservekopie, en de rest blijft van Ryujinx.
        var first = File.ReadAllText(game);
        RyujinxProfiles.RunningForTest = true;
        Pick("anti_aliasing", "FXAA");
        made["volume"] = 0.5;
        File.WriteAllText(game, made.ToJsonString());
        var own = File.ReadAllText(game);
        RyujinxProfiles.RunningForTest = false;
        check("tweede keer: ook toegepast", Restore());
        var expected = (JsonObject)JsonNode.Parse(own);
        expected["anti_aliasing"] = "Fxaa";
        check("tweede keer: alleen dat veld anders", JsonNode.DeepEquals(Read(game), expected));
        check("reservekopie van voor de wijziging", File.ReadAllText(game + ".avant-botw-coop") == own && first != own);
        Pick("res_scale", "3x");
        check("Ryujinx dicht: meteen toe te passen, eerste reservekopie blijft", Performance.ApplyPending(exe, null) && (int)Read(game)["res_scale"] == 3
            && File.ReadAllText(game + ".avant-botw-coop") == own);

        // Een andere Ryujinx schrijft vsync_mode als naam, of kent een veld niet meer.
        RyujinxProfiles.RunningForTest = true;
        Pick("enable_vsync", L.T("Uit", "Off"));
        Pick("backend_threading", L.T("Uit", "Off"));
        var other = Read(game);
        other["vsync_mode"] = "Switch";
        other.Remove("backend_threading");
        File.WriteAllText(game, other.ToJsonString());
        RyujinxProfiles.RunningForTest = false;
        check("andere Ryujinx: geen veld met een verkeerde vorm", Restore() && (string)Read(game)["vsync_mode"] == "Switch" && !(bool)Read(game)["enable_vsync"]
            && !Read(game).ContainsKey("backend_threading"));

        // Kapot of bezet : niets kwijt.
        RyujinxProfiles.RunningForTest = true;
        Pick("res_scale", "1x");
        RyujinxProfiles.RunningForTest = false;
        var good = File.ReadAllText(game);
        File.WriteAllText(game, "{ kapot");
        check("Config.json kapot: niet overschreven, keuze bewaard", !Restore() && File.ReadAllText(game) == "{ kapot" && Performance.HasPending && Performance.Load(exe, data) == null);
        File.WriteAllText(game, good);
        using (File.Open(game, FileMode.Open, FileAccess.Read, FileShare.None))
            check("Config.json bezet: later opnieuw", !Restore() && Performance.HasPending);
        check("daarna alsnog", Restore() && (int)Read(game)["res_scale"] == 1 && !Performance.HasPending);

        RyujinxProfiles.RunningForTest = true;
        Pick("res_scale", "2x");
        Directory.Delete(data, true);
        RyujinxProfiles.RunningForTest = false;
        check("Ryujinx-map weg: keuze vervalt, niets aangemaakt", Performance.ApplyPending(exe, null) && !Directory.Exists(data) && !Performance.HasPending);
    }

    static JsonObject Config(int scale) => new()
    {
        ["version"] = 70, ["res_scale"] = scale, ["anti_aliasing"] = "None", ["enable_vsync"] = true, ["vsync_mode"] = 0, ["backend_threading"] = "Auto",
        ["dram_size"] = 0, ["volume"] = 1, ["system_language"] = "AmericanEnglish", ["ignore_missing_services"] = true,
    };
}
