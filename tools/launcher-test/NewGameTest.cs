using BotwCoopLauncher;

// Nieuw co-op-spel, elkaar raken, startpakket en snelkoppeling (Setup.cs), in de tijdelijke map van de test.
static class NewGameTest
{
    public static void Run(Action<string, bool> check, string dir)
    {
        Console.WriteLine("nieuw co-op-spel");
        var parties = Path.GetDirectoryName(Setup.CoopSavePath)!;
        check("zonder oude voortgang: niets te doen", Setup.SetAsideCoopGame() == null);
        var files = new[] { "partie-coop.json", "partie-coop.transferts.sqlite3", "partie-coop.transferts.sqlite3-wal", "partie-coop.niet-delen.txt" };
        void Old()
        {
            Directory.CreateDirectory(parties);
            foreach (var f in files)
                File.WriteAllText(Path.Combine(parties, f), "{\"flags\":[\"00000001\"]}");
        }
        Old();
        File.WriteAllText(Path.Combine(parties, "anders.txt"), "x");
        check("oude voortgang is te lezen", Setup.ReadCoopSave() is { Exists: true, Progress: 1 });
        var aside = Setup.SetAsideCoopGame();
        check("alles opzij in een map met de datum", Path.GetFileName(aside).StartsWith("oud-" + DateTime.Now.Year) && files.All(f => File.Exists(Path.Combine(aside, f)) && !File.Exists(Path.Combine(parties, f))));
        check("de rest blijft staan en het spel is nieuw", File.Exists(Path.Combine(parties, "anders.txt")) && !Setup.ReadCoopSave().Exists);
        Old();
        check("nog een keer: eigen map", Setup.SetAsideCoopGame() is var second && second != aside && File.Exists(Path.Combine(aside, files[0])));
        Old();
        var before = Directory.GetDirectories(parties).Length;
        using (File.Open(Path.Combine(parties, files[1]), FileMode.Open, FileAccess.Read, FileShare.Read))
        {
            var refused = false;
            try { Setup.SetAsideCoopGame(); } catch (IOException) { refused = true; }
            check("een bestand bezet: geweigerd en alles terug", refused && files.All(f => File.Exists(Path.Combine(parties, f))) && Directory.GetDirectories(parties).Length == before);
        }

        var relay = Path.Combine(dir, "relay.py");
        File.WriteAllText(relay, "parser.add_argument(\"--friendly-fire\", type=int)");
        check("elkaar raken: standaard uit", Setup.FriendlyFireArgument(relay, new Settings(), _ => { }) == " --friendly-fire 0");
        check("elkaar raken: aan", Setup.FriendlyFireArgument(relay, new Settings { FriendlyFire = true }, _ => { }) == " --friendly-fire 1");
        File.WriteAllText(relay, "parser.add_argument(\"--state\")");
        check("elkaar raken: oudere server krijgt niets onbekends", Setup.FriendlyFireArgument(relay, new Settings { FriendlyFire = true }, _ => { }) == "");

        bool Kit(Settings s) => Setup.PlayerLines(new[] { "starter_kit=1" }, s).Contains("starter_kit=1");
        check("startpakket: alleen met ontwikkelaarsmodus en vinkje", Kit(new Settings { DeveloperMode = true, StarterKit = true })
            && !Kit(new Settings { DeveloperMode = true }) && !Kit(new Settings { StarterKit = true }));
        check("startpakket wordt niet bewaard", !new Settings { StarterKit = true }.ToJson().Contains("StarterKit"));
        var config = Path.Combine(dir, "botw-coop.txt");
        File.WriteAllLines(config, new[] { "relay=127.0.0.1:47800", "starter_kit=1", "lang=nl" });
        Setup.ClearStarterKit(config);
        check("startpakket na het spelen uit, de rest blijft", File.ReadAllLines(config).SequenceEqual(new[] { "relay=127.0.0.1:47800", "starter_kit=0", "lang=nl" }));

        var link = Path.Combine(dir, "test.lnk");
        Setup.WriteShortcut(link, Path.Combine(dir, "BotwCoopLauncher.exe"));
        check("snelkoppeling gemaakt", new FileInfo(link).Length > 0);
    }
}
