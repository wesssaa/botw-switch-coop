using BotwCoopLauncher;

// Samen-functies (Together.cs): altijd aan in botw-coop.txt, ook als een oude launcher.json of een oude regel ze uitzet.
// Alles in de tijdelijke map van de test; er gaat geen venster open.
static class TogetherTest
{
    static readonly string[] s_defaults = { "tree_fall=1", "fires_placed=1", "raft=1", "night_enemies=1", "far_jump=1", "partner_enemy_safe=1", "rune_share=1", "share_armor=1", "share_rupees=1", "minigames=1" };
    static readonly string[] s_off = s_defaults.Select(x => x[..^1] + "0").ToArray();

    public static void Run(Action<string, bool> check, string dir)
    {
        Console.WriteLine("samen-functies");
        var s = new Settings { RelayAddress = "127.0.0.1", Password = "test" };
        Upgrade(check, dir);
        ModSettings(check);

        var data = Path.Combine(dir, "data");
        var romfs = Path.Combine(Setup.ModTarget(data), "romfs");
        var config = Path.Combine(romfs, "botw-coop.txt");
        var setup = new Setup(_ => { }, _ => { });
        foreach (var (who, host) in new[] { ("meespeler", false), ("host", true) })
        {
            // Opnieuw installeren zet een kale map neer.
            if (Directory.Exists(data))
                Directory.Delete(data, true);
            Directory.CreateDirectory(romfs);
            s.Host = host;
            // Een bestaande installatie waarin de regel nooit stond (V1.2 en V1.3).
            File.WriteAllLines(config, ["relay=127.0.0.1:47800", "share_rupees=1"]);
            check($"{who}: minigames gaan aan bij de eerste start van een bestaande installatie", Setup.PlayerLines(File.ReadAllLines(config), s).Count(x => x == "minigames=1") == 1);
            File.WriteAllLines(config, ["minigames=0", "minigames=0", "minigames=1"]);
            check($"{who}: oude en dubbele regels van de minigames worden er een", Setup.PlayerLines(File.ReadAllLines(config), s).Where(x => x.StartsWith("minigames=")).SequenceEqual(["minigames=1"]));
            setup.ApplyPartySettings(s, data);
            check($"{who}: na installeren staat alles aan", Written(config, s_defaults));
            File.AppendAllLines(config, s_off);
            File.WriteAllLines(config, Setup.PlayerLines(File.ReadAllLines(config), s));
            check($"{who}: oude =0 bij het starten vervangen, niet dubbel", Written(config, s_defaults));
            check($"{who}: alleen de meespeler is gast", File.ReadAllLines(config).Count(x => x == "role=guest") == (host ? 0 : 1));
            s.PartnerIcon = false;
            File.WriteAllLines(config, Setup.PlayerLines(File.ReadAllLines(config), s));
            check($"{who}: je vriend niet op de kaart, een regel", File.ReadAllLines(config).Where(x => x.StartsWith("partner_icon=")).SequenceEqual(new[] { "partner_icon=0" }));
            s.PartnerIcon = true;
            File.WriteAllLines(config, Setup.PlayerLines(File.ReadAllLines(config), s));
            check($"{who}: en weer wel op de kaart", File.ReadAllLines(config).Where(x => x.StartsWith("partner_icon=")).SequenceEqual(new[] { "partner_icon=1" }));
            check($"{who}: adres en wachtwoord blijven staan", File.ReadAllLines(config).Contains("password=test") && (host || File.ReadAllLines(config).Contains("relay=127.0.0.1:47800")));
        }
    }

    /// <summary>
    /// Alles wat de mod uit botw-coop.txt leest (config.cpp) en wat zonder regel uit staat (config.hpp). Staat iets uit, dan schrijft de launcher het,
    /// of het staat hier met de reden. Zo blijft er nooit meer ongemerkt iets uit, zoals de minigames in V1.2 en V1.3.
    /// </summary>
    static void ModSettings(Action<string, bool> check)
    {
        var program = Path.Combine(UpdateTest.ProjectDir(), "..", "..", "plugin", "overlay", "source", "program");
        var (hpp, cpp) = (File.ReadAllText(Path.Combine(program, "config.hpp")), File.ReadAllText(Path.Combine(program, "config.cpp")).ReplaceLineEndings("\n"));
        cpp = cpp[cpp.IndexOf("void ApplyLine(", StringComparison.Ordinal)..];
        cpp = cpp[..cpp.IndexOf("\n        }\n", StringComparison.Ordinal)];
        // Met opzet uit in de uitgave.
        var off = new Dictionary<string, string>
        {
            ["g_BeastEyes"] = "proef met de Godsbeesten", ["g_BeastIntercycle"] = "proef met de Godsbeesten", ["g_CutsceneAgain"] = "alleen in een testbouw",
            ["g_Meal"] = "eten delen is er op verzoek uit", ["g_ExtraMessages"] = "meldingen over de partner zijn er op verzoek uit", ["g_StarterKit"] = "alleen voor ontwikkelaars, een start",
            ["g_RoleGuest"] = "alleen bij de meespeler", ["g_English"] = "volgt de taal van de launcher", ["g_SocketStress"] = "alleen in een testbouw",
            ["g_GearFollows"] = "geen instelling",
        };
        var written = Setup.PlayerLines([], new Settings());
        string KeyOf(string field) => System.Text.RegularExpressions.Regex.Match(cpp, @"line, ""(\w+)=[^""]*""(?:(?!line, "").)*?\b" + field + @"\b", System.Text.RegularExpressions.RegexOptions.Singleline).Groups[1].Value;
        var fields = System.Text.RegularExpressions.Regex.Matches(hpp, @"inline (?:bool|std::atomic<bool>) ([^;]+);").SelectMany(m => m.Groups[1].Value.Split(','))
            .Select(x => System.Text.RegularExpressions.Regex.Match(x, @"(g_\w+)\s*(?:=|\{)\s*(true|false)")).Where(m => m.Success && m.Groups[2].Value == "false").Select(m => m.Groups[1].Value).Distinct().ToList();
        var forgotten = fields.Where(f => !off.ContainsKey(f) && !written.Contains(KeyOf(f) + "=1")).ToList();
        check($"mod: wat zonder regel uit staat, zet de launcher aan of hoort uit{string.Concat(forgotten.Select(f => " | " + f))}", forgotten.Count == 0 && fields.Contains("g_Minigames") && KeyOf("g_Minigames") == "minigames" && fields.Count >= 9);
        var keys = System.Text.RegularExpressions.Regex.Matches(cpp, @"line, ""(\w+)=").Select(m => m.Groups[1].Value).ToHashSet();
        string[] known =
        [
            "relay", "password", "nickname_hex", "role", "lang", "dialogue", "tp_consent", "partner_hud_ingame", "partner_icon", "starter_kit", "minigames", "share_armor", "share_rupees", "desktop_hud_port",
            "mouse_port", "icon_port",   // schrijft de launcher
            "enemy_anim", "cutscene_range", "partner_range", "other_pops", "partner_hide", "gestures", "warp_look", "minimap_edge", "partner_pins", "revive_delay", "share_groups", "socket_turns",   // staan zonder regel al goed
            "beast_eyes", "beast_intercycle", "cutscene_again", "meal_share", "extra_messages", "socket_stress",   // met opzet uit
        ];
        var strange = keys.Except(known).Concat(known.Except(keys)).ToList();
        check($"mod: elke instelling is nagelopen (nieuw? zet hem aan in Together.cs of hier bij de juiste rij){string.Concat(strange.Select(k => " | " + k))}", strange.Count == 0);
    }

    /// <summary>
    /// Bijwerken vanaf nl.7.7 (launcher 0.96.0) en nl.7.9 (0.98.0). Beide schreven dezelfde regels in botw-coop.txt; in hun
    /// launcher.json ontbreken bij nl.7.7 InstallPending en InstalledDataDir.
    /// </summary>
    static void Upgrade(Action<string, bool> check, string dir)
    {
        foreach (var (version, missing) in new[]
        {
            ("nl.7.7", new[] { "InstallPending", "InstalledDataDir" }),
            ("nl.7.9", Array.Empty<string>()),
        })
        {
            var chosen = new Settings
            {
                Host = false, RelayAddress = "127.0.0.1", Password = "test", PlayerNickname = "Link", DialogueMode = 1,
                TpConsent = false, InstalledVersion = "v1.0.0-rc.5-" + version, RyujinxProfile = "proef",
            };
            var json = System.Text.Json.Nodes.JsonNode.Parse(chosen.ToJson())!.AsObject();
            foreach (var key in missing)
                check($"{version}: {key} stond er nog niet in", json.Remove(key));
            // Oude keuzes die niet meer mogen tellen: elkaar raken (stond standaard aan) en het startpakket.
            json["Pvp"] = true;
            // Samen-functies die in een oudere launcher uit stonden.
            json["ShareRupees"] = false;
            json["ShareArmor"] = false;
            json["Experiments"] = new System.Text.Json.Nodes.JsonObject { ["raft"] = false, ["night_enemies"] = false };
            json["StarterKit"] = true;
            json["DeveloperMode"] = chosen.DeveloperMode = true;
            File.WriteAllText(Path.Combine(Settings.WorkDir, "launcher.json"), json.ToJsonString());
            var s = Settings.Load();
            // Oude velden blijven in het bestand staan (terug naar een oudere launcher wist zo niets), maar tellen niet mee.
            check($"{version}: oude velden bewaard zonder te tellen", s.Unknown?.Count == 4 && !s.FriendlyFire && !s.StarterKit);
            s.Unknown = null;
            check($"{version}: eigen instellingen blijven", !s.LoadFailed && s.ToJson() == chosen.ToJson());

            var data = Path.Combine(dir, "data-" + version);
            var config = Path.Combine(Setup.ModTarget(data), "romfs", "botw-coop.txt");
            Directory.CreateDirectory(Path.GetDirectoryName(config)!);
            string[] old =
            {
                "relay=127.0.0.1:47800", "password=test", "dialogue=1", "pvp=1", "share_armor=0", "tp_consent=0", "share_rupees=0",
                "partner_hud_ingame=1", "starter_kit=1", "lang=" + (L.En ? "en" : "nl"), "desktop_hud_port=50000", "nickname_hex=4C696E6B",
            };
            // Speler 2 op deze pc: diens bestand gaat niet door een installatie, alleen door de start.
            File.WriteAllLines(config, old);
            var started = Setup.PlayerLines(File.ReadAllLines(config), s);
            var expected = old[..10].Where(x => x != "pvp=1" && !Together.IsLine(x)).Select(x => x == "starter_kit=1" ? "starter_kit=0" : x).Append("partner_icon=1").Concat(s_defaults).ToArray();
            check($"{version}: elkaar raken en startpakket uit, ook als ze aan stonden", !s.FriendlyFire && !s.StarterKit);
            check($"{version}: oud bestand bij het starten aangevuld", started.SequenceEqual(expected));

            new Setup(_ => { }, _ => { }).ApplyPartySettings(s, data);
            expected = expected.Append("role=guest").ToArray();   // nieuw in V1.1
            check($"{version}: na bijwerken en starten hetzelfde", Setup.PlayerLines(File.ReadAllLines(config), s).ToHashSet().SetEquals(expected)
                && Setup.PlayerLines(File.ReadAllLines(config), s).Count == expected.Length);
        }
    }

    /// <summary>Precies deze regels voor de samen-functies, elk een keer.</summary>
    static bool Written(string config, string[] lines) => File.ReadAllLines(config).Where(Together.IsLine).SequenceEqual(lines);

}
