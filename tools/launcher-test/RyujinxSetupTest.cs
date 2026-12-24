using System.Text.Json.Nodes;
using BotwCoopLauncher;

// Snelkoppelingen (RyujinxShortcuts.cs) en controllers (RyujinxControllers.cs), alles in de tijdelijke map van de test.
// Een nep-Ryujinx is een tekstbestand met een versienummer.
static class RyujinxSetupTest
{
    public static void Run(Action<string, bool> check, string dir)
    {
        Shortcuts(check, Path.Combine(dir, "snel"));
        Controllers(check, Path.Combine(dir, "knoppen"));
    }

    /// <summary>Alleen lezen: het plan voor de echte snelkoppelingen van deze pc.</summary>
    public static int Look(string exe)
    {
        RyujinxShortcuts.VersionOf = RyujinxLocator.VersionOf;
        var plan = RyujinxShortcuts.Find(RyujinxShortcuts.Folders(), exe, RyujinxLocator.VersionOf(exe), RyujinxLocator.IsPortable(exe));
        Console.WriteLine($"{plan.Old.Count} oud, nog geen algemene: {plan.NoneYet}. {plan.Sentence()}");
        return 0;
    }

    static void Shortcuts(Action<string, bool> check, string dir)
    {
        Console.WriteLine("snelkoppelingen naar Ryujinx");
        RyujinxShortcuts.VersionOf = exe => Version.TryParse(File.ReadAllText(exe), out var v) ? v : new Version(0, 0);
        dynamic shell = Activator.CreateInstance(Type.GetTypeFromProgID("WScript.Shell", true));
        string Exe(string folder, string version, string name = "Ryujinx.exe")
        {
            var path = Path.Combine(dir, folder, "publish", name);
            Directory.CreateDirectory(Path.GetDirectoryName(path));
            File.WriteAllText(path, version);
            return path;
        }
        var desk = Path.Combine(dir, "bureaublad");
        var bar = Path.Combine(dir, "Quick Launch");
        void Link(string name, string target, string args = "", string icon = null, string work = null)
        {
            var path = Path.Combine(dir, name);
            Directory.CreateDirectory(Path.GetDirectoryName(path));
            var l = shell.CreateShortcut(path);
            (l.TargetPath, l.Arguments, l.WorkingDirectory) = (target, args, work ?? Path.GetDirectoryName(target));
            if (icon != null)
                l.IconLocation = icon;
            l.Save();
        }
        (string Target, string Args, string Work, string Icon) Get(string name)
        {
            var l = shell.CreateShortcut(Path.Combine(dir, name));
            return ((string)l.TargetPath, (string)l.Arguments, (string)l.WorkingDirectory, (string)l.IconLocation);
        }
        var chosen = Exe("ryujinx-canary-1.4.18", "1.4.18.0");
        var old = Exe("ryujinx-1.3.3 (1)", "1.3.3.0");
        var portable = Exe("ryujinx-portable", "1.3.3.0");
        Directory.CreateDirectory(Path.Combine(Path.GetDirectoryName(portable), "portable"));
        const string gameArgs = "--application-id \"01007ef00011e000\" \"D:\\mijn spellen\\zelda é.xci\"";
        Link(@"bureaublad\Zelda.lnk", old, gameArgs, @"D:\plaatjes\app.ico,0", "");
        Link(@"Quick Launch\User Pinned\TaskBar\Ryujinx.lnk", old, "", old + ",0");
        Link(@"bureaublad\Weg.lnk", Path.Combine(dir, "ryujinx-weg", "Ryujinx.exe"), "", null, dir);
        var stay = new[] { @"bureaublad\Portable.lnk", @"bureaublad\Start.lnk", @"bureaublad\Nieuwer.lnk", @"bureaublad\Eigen map.lnk", @"bureaublad\Eigen build.lnk", @"bureaublad\Schijf weg.lnk", @"bureaublad\Ander.lnk" };
        Link(stay[0], portable);
        Link(stay[1], Exe("ryujinx-1.3.351", "1.3.351.0", "Start Ryujinx.exe"));
        Link(stay[2], Exe("ryujinx-1.5", "1.5.0.0"));
        Link(stay[3], old, "--root-data-dir \"D:\\eigen\"");
        Link(stay[4], Exe("ryujinx-zelf", "eigen build"));
        var gone = "ZYXWVUTSRQPONMLKJIHGFED".First(x => !Directory.Exists(x + ":\\"));
        Link(stay[5], gone + @":\ryujinx\Ryujinx.exe");
        Link(stay[6], Path.Combine(dir, "kladblok.exe"));
        var bytes = stay.ToDictionary(x => x, x => Convert.ToHexString(File.ReadAllBytes(Path.Combine(dir, x))));
        var version = new Version(1, 4, 18, 0);
        var folders = new[] { desk, bar, Path.Combine(dir, "bestaat niet") };

        var plan = RyujinxShortcuts.Find(folders, "", version, false);
        check("alleen de drie oude gevonden (ook voor het downloaden)", plan.Old.Select(Path.GetFileName).Order().SequenceEqual(new[] { "Ryujinx.lnk", "Weg.lnk", "Zelda.lnk" }) && !plan.NoneYet);
        check("de vraag noemt ze", plan.Sentence().Contains("3 snelkoppelingen") && plan.Sentence().Contains("« Zelda »"));
        check("gekozen Ryujinx met portable: niets", RyujinxShortcuts.Find(folders, chosen, version, true).Empty);
        check("nieuwere Ryujinx op een andere plek gevonden via de snelkoppeling", RyujinxShortcuts.Targets(folders) is var seen
            && seen.Any(x => x.Contains("ryujinx-1.5")) && !seen.Any(x => x.Contains("Start") || x.Contains("ryujinx-weg") || x.Contains("kladblok")));
        var log = new List<string>();
        RyujinxShortcuts.Apply(plan, chosen, desk, log.Add);
        check("spel: nieuwe Ryujinx, argumenten en eigen plaatje blijven", Get(@"bureaublad\Zelda.lnk") is var z && z.Target == chosen && z.Args == gameArgs && z.Icon == @"D:\plaatjes\app.ico,0" && z.Work == "");
        check("taakbalk: nieuwe Ryujinx met zijn plaatje", Get(@"Quick Launch\User Pinned\TaskBar\Ryujinx.lnk") is var t && t.Target == chosen && t.Icon == chosen + ",0" && t.Work == Path.GetDirectoryName(chosen));
        check("verdwenen Ryujinx hersteld, eigen werkmap blijft", Get(@"bureaublad\Weg.lnk") is var w && w.Target == chosen && w.Work == dir);
        check("al het andere is niet aangeraakt", stay.All(x => bytes[x] == Convert.ToHexString(File.ReadAllBytes(Path.Combine(dir, x)))));
        check("oude Ryujinx staat er nog", File.ReadAllText(old) == "1.3.3.0");
        var copies = Directory.GetFiles(Path.Combine(Settings.WorkDir, "snelkoppelingen-oud"), "*.lnk", SearchOption.AllDirectories);
        check("van alle drie een kopie bewaard", copies.Length == 3);
        check("daarna niets meer te doen", RyujinxShortcuts.Find(folders, chosen, version, false).Empty);

        foreach (var f in new[] { @"Quick Launch\User Pinned\TaskBar\Ryujinx.lnk", @"bureaublad\Weg.lnk" })
            File.Delete(Path.Combine(dir, f));
        plan = RyujinxShortcuts.Find(folders, chosen, version, false);
        check("alleen een spel: Ryujinx zelf aanbieden op het bureaublad", plan is { NoneYet: true, Old.Count: 0 } && plan.Sentence().Contains("bureaublad"));
        Link(@"bureaublad\Ryujinx.lnk", portable);
        RyujinxShortcuts.Apply(plan, chosen, desk, log.Add);
        check("bestaande naam niet overschreven", Get(@"bureaublad\Ryujinx.lnk").Target == portable && Get(@"bureaublad\Ryujinx 2.lnk").Target == chosen);

        Link(@"bureaublad\Vast.lnk", old);
        var locked = Path.Combine(dir, @"bureaublad\Vast.lnk");
        File.SetAttributes(locked, FileAttributes.ReadOnly);
        log.Clear();
        RyujinxShortcuts.Apply(RyujinxShortcuts.Find(folders, chosen, version, false), chosen, desk, log.Add);
        check("niet te schrijven: gemeld en niets kapot", log.Count == 1 && log[0].Contains("niet aangepast") && Get(@"bureaublad\Vast.lnk").Target == old);
        foreach (var f in Directory.GetFiles(Path.Combine(Settings.WorkDir, "snelkoppelingen-oud"), "*.lnk", SearchOption.AllDirectories).Append(locked))
            File.SetAttributes(f, FileAttributes.Normal);   // anders kan de test niet opruimen
    }

    static void Controllers(Action<string, bool> check, string dir)
    {
        Console.WriteLine("controllers in Ryujinx");
        var exe = Path.Combine(dir, "ryu", "Ryujinx.exe");
        var data = Path.Combine(dir, "data");
        var global = Path.Combine(data, "Config.json");
        var game = Path.Combine(data, "games", Setup.TitleId, "Config.json");
        Directory.CreateDirectory(Path.GetDirectoryName(exe));
        Directory.CreateDirectory(Path.GetDirectoryName(game));
        void Write(string file, string players, bool useGlobal = false) => File.WriteAllText(file, new JsonObject
        {
            ["version"] = 73, ["game_dirs"] = new JsonArray("D:\\spellen é"), ["use_input_global_config"] = useGlobal,
            ["input_config"] = new JsonArray(players.Split(',', StringSplitOptions.RemoveEmptyEntries).Select(p => (JsonNode)new JsonObject { ["player_index"] = p, ["deadzone_left"] = 0.1, ["id"] = "0-" + p }).ToArray()),
            ["player_input_assignments"] = new JsonArray(new JsonObject { ["player_index"] = "Player2" }),
        }.ToJsonString());
        string Players(string file) => string.Join(",", JsonNode.Parse(File.ReadAllText(file))["input_config"].AsArray().Select(x => (string)x["player_index"]));

        check("geen Config.json: niets", RyujinxControllers.Find(data, exe) == null);
        File.WriteAllText(global, "{ kapot");
        check("kapotte Config.json: niets", RyujinxControllers.Find(data, exe) == null);
        foreach (var one in new[] { "", "Player1", "Handheld", "Player2" })
        {
            Write(global, one);
            check($"\"{one}\": geen waarschuwing", RyujinxControllers.Find(data, exe) == null);
        }
        foreach (var (players, keep) in new[] { ("Player1,Player2,Player3,Player4", "Player1"), ("Handheld,Player1", "Player1"), ("Player2,Handheld", "Handheld"), ("Player3,Player8", "Player3") })
        {
            Write(global, players);
            var before = JsonNode.Parse(File.ReadAllText(global));
            var text = File.ReadAllText(global);
            var extra = RyujinxControllers.Find(data, exe);
            var backup = RyujinxControllers.TurnOff(extra, false);
            var after = JsonNode.Parse(File.ReadAllText(global));
            var same = Players(global) == keep && File.ReadAllText(backup) == text;
            before["input_config"] = null;
            after["input_config"] = null;
            check($"{players}: {keep} blijft, kopie gemaakt, de rest gelijk", same && JsonNode.DeepEquals(before, after) && RyujinxControllers.Find(data, exe) == null);
        }

        foreach (var (players, none) in new[] { ("", true), ("Player2", true), ("Player2,Player3", true), ("Player1", false), ("Handheld,Player2", false) })
        {
            Write(global, players);
            check($"\"{players}\": Player 1 {(none ? "ontbreekt" : "staat aan")}", RyujinxInput.Read(data, exe) is { Entry: null } == none);
        }
        File.WriteAllText(global, "{ kapot");
        check("kapotte Config.json: geen waarschuwing over Player 1", RyujinxInput.Read(data, exe) == null);

        Write(global, "Player1,Player2");
        Write(game, "Player1");
        check("Zelda heeft eigen controllers: de algemene tellen niet", RyujinxControllers.Find(data, exe) == null);
        Write(game, "Player1", useGlobal: true);
        check("Zelda gebruikt de algemene: die tellen wel", RyujinxControllers.Find(data, exe) is { ZeldaOnly: false } e1 && e1.File == global);
        Write(game, "Player1,Player2");
        var own = RyujinxControllers.Find(data, exe);
        RyujinxControllers.TurnOff(own, false);
        check("eigen instellingen van Zelda aangepast, de algemene niet", own.ZeldaOnly && Players(game) == "Player1" && Players(global) == "Player1,Player2");
        File.Delete(game);
        var local = Path.Combine(Path.GetDirectoryName(exe), "Config.json");
        Write(local, "Player1");
        check("Config.json naast Ryujinx.exe gaat voor", RyujinxControllers.Find(data, exe) == null);
        File.Delete(local);

        var open = RyujinxControllers.Find(data, exe);
        var untouched = File.ReadAllText(global);
        var refused = false;
        try { RyujinxControllers.TurnOff(open, true); } catch (InvalidOperationException) { refused = true; }
        check("Ryujinx staat open: geweigerd, niets veranderd", refused && File.ReadAllText(global) == untouched);
        check("namen zoals in Ryujinx", RyujinxControllers.Names(open.Remove) == "Player 2");
    }
}
