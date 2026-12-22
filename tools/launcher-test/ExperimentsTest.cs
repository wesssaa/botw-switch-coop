using System.Drawing;
using System.Windows.Forms;
using BotwCoopLauncher;

// Proeffuncties (Experiments.cs): wat er in botw-coop.txt komt, en of een keuze een update en opnieuw installeren overleeft.
// Alles in de tijdelijke map van de test; er gaat geen venster open.
static class ExperimentsTest
{
    static readonly string[] s_defaults = { "tree_fall=1", "fires_placed=1", "raft=1", "night_enemies=0", "far_jump=1", "partner_enemy_safe=1", "rune_share=1" };

    public static void Run(Action<string, bool> check, string dir)
    {
        Console.WriteLine("proeffuncties");
        check("standaard: alles aan behalve nachtvijanden", Experiments.Lines(new Settings()).SequenceEqual(s_defaults));
        check("launcher.json van een oudere versie of met null", Experiments.Lines(new Settings { Experiments = null }).SequenceEqual(s_defaults));

        // Het venster zelf: alles omzetten en opslaan.
        var s = new Settings { RelayAddress = "127.0.0.1", Password = "test" };
        Click(s, "Annuleren", "Cancel");
        check("annuleren verandert niets", Experiments.Lines(s).SequenceEqual(s_defaults));
        Click(s, "Opslaan", "Save");
        var flipped = s_defaults.Select(x => x[..^1] + (x[^1] == '1' ? '0' : '1')).ToArray();
        check("vinkjes omgezet in het venster", Experiments.Lines(s).SequenceEqual(flipped));

        s.Save();
        s = Settings.Load();
        check("keuze blijft na opslaan en opnieuw openen", Experiments.Lines(s).SequenceEqual(flipped));

        Upgrade(check, dir);

        var data = Path.Combine(dir, "data");
        var romfs = Path.Combine(Setup.ModTarget(data), "romfs");
        var config = Path.Combine(romfs, "botw-coop.txt");
        var setup = new Setup(_ => { }, _ => { });
        foreach (var (who, host, duo) in new[] { ("meespeler", false, false), ("host", true, false), ("samen op deze pc", true, true) })
        {
            // Opnieuw installeren zet een kale map neer.
            if (Directory.Exists(data))
                Directory.Delete(data, true);
            Directory.CreateDirectory(romfs);
            (s.Host, s.LocalDuo) = (host, duo);
            setup.ApplyPartySettings(s, data);
            check($"{who}: na installeren staat elke keuze erin, ook =0", Written(config, flipped));
            File.AppendAllLines(config, s_defaults);
            File.WriteAllLines(config, Setup.PlayerLines(File.ReadAllLines(config), s));
            check($"{who}: bij het starten vervangen, niet dubbel", Written(config, flipped));
            check($"{who}: adres en wachtwoord blijven staan", File.ReadAllLines(config).Contains("password=test") && (host && !duo || File.ReadAllLines(config).Contains("relay=127.0.0.1:47800")));
        }
    }

    /// <summary>
    /// Bijwerken vanaf nl.7.7 (launcher 0.96.0) en nl.7.9 (0.98.0). Beide schreven dezelfde regels in botw-coop.txt; in hun
    /// launcher.json ontbreken de proeffuncties, bij nl.7.7 ook InstallPending en InstalledDataDir.
    /// </summary>
    static void Upgrade(Action<string, bool> check, string dir)
    {
        foreach (var (version, missing) in new[]
        {
            ("nl.7.7", new[] { "Experiments", "InstallPending", "InstalledDataDir" }),
            ("nl.7.9", new[] { "Experiments" }),
        })
        {
            var chosen = new Settings
            {
                Host = false, RelayAddress = "127.0.0.1", Password = "test", PlayerNickname = "Link", DialogueMode = 1, ShareRupees = false,
                TpConsent = false, InstalledVersion = "v1.0.0-rc.5-" + version, RyujinxProfile = "proef",
            };
            var json = System.Text.Json.Nodes.JsonNode.Parse(chosen.ToJson())!.AsObject();
            foreach (var key in missing)
                check($"{version}: {key} stond er nog niet in", json.Remove(key));
            // Oude keuzes die niet meer mogen tellen: elkaar raken (stond standaard aan) en het startpakket.
            json["Pvp"] = true;
            json["StarterKit"] = true;
            json["DeveloperMode"] = chosen.DeveloperMode = true;
            File.WriteAllText(Path.Combine(Settings.WorkDir, "launcher.json"), json.ToJsonString());
            var s = Settings.Load();
            check($"{version}: eigen instellingen blijven", !s.LoadFailed && s.ToJson() == chosen.ToJson());

            var data = Path.Combine(dir, "data-" + version);
            var config = Path.Combine(Setup.ModTarget(data), "romfs", "botw-coop.txt");
            Directory.CreateDirectory(Path.GetDirectoryName(config)!);
            string[] old =
            {
                "relay=127.0.0.1:47800", "password=test", "dialogue=1", "pvp=1", "share_armor=1", "tp_consent=0", "share_rupees=0",
                "partner_hud_ingame=1", "starter_kit=1", "lang=" + (L.En ? "en" : "nl"), "desktop_hud_port=50000", "nickname_hex=4C696E6B",
            };
            // Speler 2 op deze pc: diens bestand gaat niet door een installatie, alleen door de start.
            File.WriteAllLines(config, old);
            var started = Setup.PlayerLines(File.ReadAllLines(config), s);
            var expected = old[..10].Where(x => x != "pvp=1").Select(x => x == "starter_kit=1" ? "starter_kit=0" : x).Concat(s_defaults).ToArray();
            check($"{version}: elkaar raken en startpakket uit, ook als ze aan stonden", !s.FriendlyFire && !s.StarterKit);
            check($"{version}: oud bestand bij het starten aangevuld", started.SequenceEqual(expected));

            new Setup(_ => { }, _ => { }).ApplyPartySettings(s, data);
            check($"{version}: na bijwerken en starten hetzelfde", Setup.PlayerLines(File.ReadAllLines(config), s).ToHashSet().SetEquals(expected)
                && Setup.PlayerLines(File.ReadAllLines(config), s).Count == expected.Length);
        }
    }

    /// <summary>Precies deze regels voor de proeffuncties, elk een keer.</summary>
    static bool Written(string config, string[] lines) => File.ReadAllLines(config).Where(Experiments.IsLine).SequenceEqual(lines);

    static void Click(Settings s, string nl, string en)
    {
        using var dialog = Experiments.Build(s, x => x);
        foreach (var box in All(dialog).OfType<BigCheck>())
            box.Checked = !box.Checked;
        var button = All(dialog).OfType<FlatButton>().Single(x => x.Text == nl || x.Text == en);
        typeof(Control).GetMethod("OnClick", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)!
            .Invoke(button, new object[] { EventArgs.Empty });
    }

    static IEnumerable<Control> All(Control c) => c.Controls.Cast<Control>().SelectMany(x => All(x).Prepend(x));
}
