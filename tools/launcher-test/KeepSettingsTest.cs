using System.IO.Compression;
using System.Reflection;
using System.Text.Json;
using System.Text.Json.Nodes;
using BotwCoopLauncher;

/// <summary>
/// Een update verandert nooit iemands instellingen: alles op iets anders dan standaard, bijwerken van V1.1 naar V1.2 met de echte
/// installatie, en alles is daarna gelijk. Ook het vangnet zelf en beschadigde bestanden. Eigen werkmap en nagemaakte Ryujinx.
/// </summary>
static class KeepSettingsTest
{
    static Action<string, bool> s_check;
    static string s_data, s_work, s_exe, s_zip;
    static string General => Path.Combine(s_data, "Config.json");
    static string Game => Path.Combine(s_data, "games", Setup.TitleId, "Config.json");
    static string Launcher => Path.Combine(s_work, "launcher.json");
    static string Controls => Path.Combine(s_work, "besturing.json");

    public static async Task RunAsync(Action<string, bool> check, string dir)
    {
        s_check = check;
        var (work, running) = (Settings.WorkDirOverride, RyujinxProfiles.RunningForTest);
        dir = Path.Combine(dir, "instellingen");
        (s_data, s_work, s_exe, s_zip) = (Path.Combine(dir, "data"), Path.Combine(dir, "werk"), Path.Combine(dir, "prog", "Ryujinx.exe"), Path.Combine(dir, "mod.zip"));
        Settings.WorkDirOverride = s_work;
        RyujinxProfiles.RunningForTest = false;
        try
        {
            Prepare(dir);
            await Update();
            await Net();
            Damaged();
        }
        finally { (Settings.WorkDirOverride, RyujinxProfiles.RunningForTest) = (work, running); }
    }

    static JsonObject Read(string file) => (JsonObject)JsonNode.Parse(File.ReadAllText(file));
    static void Write(string file, JsonObject o)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(file)!);
        File.WriteAllText(file, o.ToJsonString());
    }

    static readonly HashSet<string> s_versions = [nameof(Settings.InstalledVersion), nameof(Settings.InstallPending), nameof(Settings.InstalledDataDir),
        nameof(Settings.InstalledModZip), nameof(Settings.PreviousVersion), nameof(Settings.PreviousModZip), nameof(Settings.HoldVersion),
        nameof(Settings.GeneratedKey), nameof(Settings.IconRefreshedFor), nameof(Settings.ProfileRestoreId), nameof(Settings.ProfileRestoreDataDir)];

    /// <summary>launcher.json van V1.1 (dezelfde velden als nu) met elke keuze op iets anders dan standaard, en een veld dat wij niet kennen.</summary>
    static JsonObject AllDifferent()
    {
        var plain = new Settings();
        var o = new JsonObject();
        foreach (var p in typeof(Settings).GetProperties(BindingFlags.Public | BindingFlags.Instance).Where(p => p.CanWrite && !s_versions.Contains(p.Name)))
            if (p.PropertyType == typeof(bool))
                o[p.Name] = !(bool)p.GetValue(plain);
            else if (p.PropertyType == typeof(int))
                o[p.Name] = (int)p.GetValue(plain) == 0 ? 1 : (int)p.GetValue(plain) - 1;
            else if (p.PropertyType == typeof(string))
                o[p.Name] = "eigen" + p.Name;
        o.Remove(nameof(Settings.StarterKit));   // geldt een keer en wordt nooit bewaard
        o.Remove(nameof(Settings.LoadFailed));
        o["Language"] = "en";
        o["FixIgnoreMissingServices"] = true;    // zodat de installatie ook in Config.json schrijft
        (o["RyujinxExe"], o["BaseNsp"], o["UpdateNsp"]) = (s_exe, Path.Combine(Path.GetDirectoryName(s_zip)!, "spel.nsp"), Path.Combine(Path.GetDirectoryName(s_zip)!, "update.nsp"));
        o["InstalledVersion"] = "v1.1-nl.10.1";
        o["LaterErbij"] = new JsonObject { ["a"] = 1 };
        return o;
    }

    static JsonObject Config(string own) => new()
    {
        ["version"] = 70, ["enable_vsync"] = false, ["vsync_mode"] = 0, ["res_scale"] = 3, ["max_anisotropy"] = 8.0, ["anti_aliasing"] = "SmaaHigh",
        ["scaling_filter"] = "Fsr", ["graphics_backend"] = "OpenGl", ["backend_threading"] = "Off", ["enable_shader_cache"] = false, ["enable_ptc"] = false,
        ["enable_low_power_ptc"] = true, ["memory_manager_mode"] = "SoftwarePageTable", ["dram_size"] = 2, ["enable_texture_recompression"] = true,
        ["enable_macro_hle"] = false, ["logging_enable_debug"] = true, ["audio_volume"] = 0.35, ["eigen"] = own, ["game_dirs"] = new JsonArray("spellen"),
        ["ignore_missing_services"] = false,
        ["input_config"] = new JsonArray(new JsonObject
        {
            ["id"] = "0-00000003-18d1-0000-0094-000000000000", ["player_index"] = "Player1", ["deadzone_left"] = 0.27,
            ["motion"] = new JsonObject { ["enable_motion"] = false, ["sensitivity"] = 55 }, ["right_joycon"] = new JsonObject { ["button_a"] = "Y" },
        }),
    };

    static void Prepare(string dir)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(s_exe)!);
        foreach (var f in new[] { s_exe, Path.Combine(dir, "spel.nsp"), Path.Combine(dir, "update.nsp") })
            File.WriteAllText(f, "nep");
        Directory.CreateDirectory(Path.Combine(s_data, "system"));
        File.WriteAllText(Setup.KeysFile(s_data), "");
        // Modarchief met een nep-mod; de bestanden uit het spel lijken al gemaakt, zodat er geen spel of Python nodig is.
        var mod = Path.Combine(dir, "mod");
        Directory.CreateDirectory(Path.Combine(mod, "scripts"));
        File.WriteAllText(Path.Combine(mod, "subsdk9"), "nep");
        File.WriteAllText(Path.Combine(mod, "VERSION"), "v1.2-nl.11");
        File.WriteAllText(Path.Combine(mod, "scripts", "leeg.py"), "");
        ZipFile.CreateFromDirectory(mod, s_zip);
        foreach (var f in new[] { "generated/romfs/Actor/ActorInfo.product.sbyml", "generated/romfs/botw-coop/sync-flags.bin", "python/python.exe" })
        {
            var file = Path.Combine(s_work, f);
            Directory.CreateDirectory(Path.GetDirectoryName(file)!);
            File.WriteAllText(file, "nep");
        }
        var start = AllDifferent();
        Write(Launcher, start);
        start["GeneratedKey"] = Setup.GenerationKey(Settings.Load(), mod);
        Write(Launcher, start);
        Write(General, Config("algemeen"));
        Write(Game, Config("zelda"));
        Write(Controls, new JsonObject   // zoals V1.1 het opschreef: zonder "per-model"
        {
            ["beweging"] = false,
            ["knoppen"] = new JsonObject { ["0-00000003-18d1-0000-0094-000000000000"] = Config("")["input_config"][0].DeepClone() },
        });
    }

    static Task Install(Settings s, Action<string> log = null, Action<int> progress = null) =>
        new Setup(log ?? (_ => { }), progress ?? (_ => { })).InstallAsync(new Setup.Options { Settings = s, DataDirOverride = s_data, LocalModZip = s_zip });

    static List<string> Different(JsonObject before, JsonObject now, params string[] except) =>
        before.Where(x => !except.Contains(x.Key) && !JsonNode.DeepEquals(x.Value, now[x.Key])).Select(x => x.Key).ToList();

    static async Task Update()
    {
        var (launcher, general, game, controls) = (Read(Launcher), Read(General), Read(Game), Read(Controls));
        // Eerste start van de nieuwe launcher, en dan de nieuwe mod.
        SettingsBackup.OnStart(s_data);
        var s = Settings.Load();
        s_check("bijwerken: bij de eerste start niets terug te zetten", SettingsGuard.End(s, null).Count == 0);
        _ = new ControlsMemory();
        var log = new List<string>();
        await Install(s, log.Add);
        void Same(string what, List<string> different) => s_check($"bijwerken V1.1 naar V1.2: {what} gelijk{(different.Count > 0 ? " - anders: " + string.Join(", ", different) : "")}", different.Count == 0);
        s_check("bijwerken: de nieuwe mod staat er", s.InstalledVersion == "v1.2-nl.11" && File.Exists(Path.Combine(Setup.ModTarget(s_data), "exefs", "subsdk9")));
        Same("launcher.json", Different(launcher, Read(Launcher), [.. s_versions]));
        Same("Ryujinx algemeen", Different(general, Read(General), "ignore_missing_services"));
        Same("Ryujinx voor Zelda", Different(game, Read(Game)));
        Same("besturing.json", Different(controls, Read(Controls)));
        s_check("bijwerken: « Ignore Missing Services » is wel aangezet", (bool)Read(General)["ignore_missing_services"]);
        s_check("bijwerken: het vangnet hoefde niets te doen", !log.Any(x => x.Contains("teruggezet") || x.Contains("put back")));
        s_check("bijwerken: de kopie van ervoor heeft alles", Different(game, Read(Path.Combine(SettingsBackup.List()[^1].Folder, "ryujinx-zelda-Config.json"))).Count == 0
            && File.Exists(Path.Combine(SettingsBackup.List()[^1].Folder, "besturing.json")));
        s.PlayerNickname = "nog eens";
        s.Save();
        s_check("een onbekend veld blijft bij het opslaan", (int?)Read(Launcher)["LaterErbij"]?["a"] == 1);
        var items = Performance.Load(s_exe, s_data).SelectMany(g => g.Items).ToList();
        s_check("VSync: uit wordt eerlijk als uit getoond, ook met vsync_mode 0", items.Single(i => i.Name == "VSync").Current == 1);
    }

    /// <summary>Doet alsof een fout in het bijwerken dingen verandert, terwijl de speler tegelijk ook iets kiest.</summary>
    static async Task Net()
    {
        var s = Settings.Load();
        var broken = false;
        var old = new[] { "botw-coop/tracks.bin", "Model/CoopTrack_proef_00.sbfres", "Actor/Pack/CoopTrack_proef_00.sbactorpack" }
            .Select(f => Path.Combine(Setup.ModTarget(s_data), "romfs", f)).ToArray();
        foreach (var f in old)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(f)!);
            File.WriteAllText(f, "oud");
        }
        await Install(s, null, percent =>
        {
            if (percent != 100 || broken)
                return;
            broken = true;
            // Hier zit de installatie op het eind: al haar stappen zijn geweest.
            s.Host = true; s.TpConsent = true;
            s.Save();
            var r = Read(Game);
            r["enable_vsync"] = true; r["res_scale"] = 1; r.Remove("audio_volume");
            r["game_dirs"] = new JsonArray("nieuw");
            r["input_config"][0]["id"] = "0-00000005-18d1-0000-0094-000000000000";
            r["input_config"][0]["motion"]["enable_motion"] = true;
            Write(Game, r);
            var c = Read(Controls);
            c["beweging"] = true;
            Write(Controls, c);
        });
        var now = Read(Game);
        s_check("vangnet: launcher.json terug, ook in het geheugen", broken && !s.Host && !s.TpConsent && Settings.Load() is { Host: false, TpConsent: false });
        s_check("vangnet: Ryujinx terug", !(bool)now["enable_vsync"] && (int)now["res_scale"] == 3 && (double)now["audio_volume"] == 0.35);
        s_check("vangnet: beweging terug, het nummer van de controller blijft", !(bool)now["input_config"][0]["motion"]["enable_motion"]
            && ((string)now["input_config"][0]["id"]).StartsWith("0-00000005") && new ControlsMemory().Motion == false);
        s_check("vangnet: de spelmap van nu blijft", (string)now["game_dirs"][0] == "nieuw");
        s_check("banen van een eerdere installatie zijn weg als ze nu niet gemaakt zijn", !File.Exists(old[0]) && !File.Exists(old[1]) && !File.Exists(old[2]));
        s_check("vangnet: versie blijft de nieuwe", Settings.Load().InstalledVersion == "v1.2-nl.11");

        // Wat de speler zelf kiest terwijl er bijgewerkt wordt, blijft.
        SettingsGuard.Begin(s, s_data);
        s.PartnerIcon = true;
        s.Save();
        var vsync = Performance.Load(s_exe, s_data).SelectMany(g => g.Items).Single(i => i.Name == "VSync");
        Performance.Choose(s_exe, s_data, vsync, 0);
        s_check("vangnet: eigen keuze is toegepast", Performance.ApplyPending(s_exe, null));
        new ControlsMemory().SetMotion(true);
        s_check("vangnet: eigen keuzes blijven staan", SettingsGuard.End(s, null).Count == 0 && Settings.Load().PartnerIcon && (bool)Read(Game)["enable_vsync"] && new ControlsMemory().Motion == true);

        // Ryujinx open: dan is het zijn bestand.
        SettingsGuard.Begin(s, s_data);
        var open = Read(Game);
        open["res_scale"] = 2;
        Write(Game, open);
        RyujinxProfiles.RunningForTest = true;
        s_check("vangnet: met Ryujinx open niets terugzetten", SettingsGuard.End(s, null).Count == 0 && (int)Read(Game)["res_scale"] == 2);
        SettingsGuard.Begin(s, s_data);
        RyujinxProfiles.RunningForTest = false;
        open["res_scale"] = 4;
        Write(Game, open);
        s_check("vangnet: wat er bij het openen al door Ryujinx liep, telt niet", SettingsGuard.End(s, null).Count == 0 && (int)Read(Game)["res_scale"] == 4);
    }

    static void Damaged()
    {
        var s = Settings.Load();
        SettingsBackup.Create(s, s_data, null, DateTime.Now.AddMinutes(1));
        var good = File.ReadAllText(Launcher);
        File.WriteAllText(Launcher, "{ kapot");
        var back = Settings.Load();
        s_check("launcher.json beschadigd: de keuzes uit de laatste kopie, niet de standaard", back.LoadFailed && back.Language == "en" && !back.Host && back.PlayerNickname == s.PlayerNickname);
        var one = (JsonObject)JsonNode.Parse(good);
        one["PartnerHudX"] = "links";
        one["PlayerNickname"] = "na de kopie";
        Write(Launcher, one);
        back = Settings.Load();
        s_check("een instelling beschadigd: de rest telt gewoon", back.PlayerNickname == "na de kopie" && back.PartnerHudX == s.PartnerHudX && !back.Host);
        File.WriteAllText(Launcher, good);

        var controls = File.ReadAllText(Controls);
        using (new FileStream(Controls, FileMode.Open, FileAccess.ReadWrite, FileShare.None))
            new ControlsMemory().SetMotion(false);
        s_check("besturing.json even bezet: niet leeg overschreven", File.ReadAllText(Controls) == controls);
        File.WriteAllText(Controls, "{ kapot");
        new ControlsMemory().SetMotion(true);
        s_check("besturing.json beschadigd: knoppen uit de laatste kopie", ((JsonObject)Read(Controls)["knoppen"]).Count == 1);
    }
}
