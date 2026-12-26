using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json.Nodes;
using BotwCoopLauncher;

// Spellenlijst van Ryujinx herstellen, en profiel en mod terugzetten als er snel een andere Ryujinx open gaat
// (RyujinxSession.cs, Profiles.cs). Alles in de tijdelijke map van de test: een nep-Ryujinx met een map portable ernaast.
static class GameListTest
{
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool CreateHardLink(string newFile, string existingFile, IntPtr security);

    public static void Run(Action<string, bool> check, string dir)
    {
        Console.WriteLine("spellenlijst van Ryujinx");
        dir = Path.Combine(dir, "lijst");
        var oldWork = Settings.WorkDirOverride;
        var oldFolders = RyujinxSession.ShortcutFolders;
        var links = Path.Combine(dir, "bureaublad");
        Directory.CreateDirectory(links);
        RyujinxSession.ShortcutFolders = () => new[] { links };
        RyujinxProfiles.RunningForTest = false;
        try
        {
            Cases(check, dir, links);
        }
        finally
        {
            RyujinxProfiles.RunningForTest = null;
            RyujinxSession.ShortcutFolders = oldFolders;
            Settings.WorkDirOverride = oldWork;
        }
    }

    static string Here([System.Runtime.CompilerServices.CallerFilePath] string file = null) => file;

    static void Cases(Action<string, bool> check, string dir, string links)
    {
        const string OwnId = "11111111111111111111111111111111", CoopId = "22222222222222222222222222222222";
        string work = null, data = null, game = null, only = null, config = null, pending = null, mods = null, profiles = null;
        Settings s = null;
        var n = 0;

        // Een nieuwe, lege wereld per geval: spel, map alleen-botw met harde koppeling, Config.json.
        void Fresh(params string[] gameDirs)
        {
            var root = Path.Combine(dir, "geval" + ++n);
            (work, data, game) = (Path.Combine(root, "werk"), Path.Combine(root, "ryu", "portable"), Path.Combine(root, "spellen é", "zelda.nsp"));
            (only, config, pending) = (Path.Combine(work, "alleen-botw"), Path.Combine(data, "Config.json"), Path.Combine(work, "ryujinx-terugzetten.json"));
            (mods, profiles) = (Path.Combine(data, "games", Setup.TitleId, "mods.json"), Path.Combine(data, "system", "Profiles.json"));
            foreach (var f in new[] { game, config, mods, profiles, Path.Combine(only, "x") })
                Directory.CreateDirectory(Path.GetDirectoryName(f));
            Settings.WorkDirOverride = work;
            File.WriteAllText(game, "het echte spel");
            CreateHardLink(Path.Combine(only, "zelda.nsp"), game, IntPtr.Zero);
            s = new Settings { RyujinxExe = Path.Combine(root, "ryu", "Ryujinx.exe"), BaseNsp = game };
            SetDirs(gameDirs.Length == 0 ? new[] { only + "\\" } : gameDirs);
        }
        void SetDirs(params string[] list) => File.WriteAllText(config, new JsonObject
        {
            ["version"] = 73, ["game_dirs"] = new JsonArray(list.Select(x => (JsonNode)x).ToArray()), ["vsync"] = true,
        }.ToJsonString());
        void Saved(string dirs, string mod = null) => File.WriteAllText(pending,
            new JsonObject { ["DataDir"] = data, ["GameDirs"] = dirs, ["CoopMod"] = mod }.ToJsonString(), new UTF8Encoding(false));
        string[] Dirs() => JsonNode.Parse(File.ReadAllText(config))["game_dirs"].AsArray().Select(x => (string)x).ToArray();
        bool Restore() => RyujinxProfiles.RestoreIfPending(s, null);

        Fresh();
        Saved("""["D:\\spellen é","E:\\meer"]""");
        check("bewaarde lijst terug, geen melding nodig", Restore() && Dirs().SequenceEqual(new[] { @"D:\spellen é", @"E:\meer" })
            && RyujinxSession.TakeListNotice() == null && !File.Exists(pending));
        check("andere instellingen gelijk", JsonNode.Parse(File.ReadAllText(config)) is var j && (int)j["version"] == 73 && (bool)j["vsync"]);
        check("oude map opgeruimd, het echte spel staat er nog", !Directory.Exists(only) && File.ReadAllText(game) == "het echte spel");

        Fresh();
        Saved("""["D:\\spellen"]""");
        SetDirs(only + "\\", @"E:\zelf toegevoegd", @"d:\SPELLEN\");
        check("zelf toegevoegde map blijft, niets dubbel", Restore() && Dirs().SequenceEqual(new[] { @"D:\spellen", @"E:\zelf toegevoegd" }));

        Fresh();
        Saved("[]");
        check("lege lijst bewaard: weer leeg", Restore() && Dirs().Length == 0 && RyujinxSession.TakeListNotice() == null);

        Fresh();
        check("niets bewaard: map van het spel erin, met melding", Restore() && Dirs().SequenceEqual(new[] { Path.GetDirectoryName(game) })
            && RyujinxSession.TakeListNotice()?.Contains("Game Directories") == true && !Directory.Exists(only));
        var text = File.ReadAllText(config);
        check("tweede keer: niets veranderd, geen melding", Restore() && File.ReadAllText(config) == text && RyujinxSession.TakeListNotice() == null);

        // Alleen de reservekopie van voor de eerste installatie. De mappen daarin moeten bestaan om te tellen.
        void Backup(params string[] list)
        {
            var current = File.ReadAllText(config);
            SetDirs(list);
            File.Move(config, config + ".avant-botw-coop");
            File.WriteAllText(config, current);
        }
        Fresh();
        var games = Directory.CreateDirectory(Path.Combine(dir, "andere spellen")).FullName;
        Backup(games, @"E:\losse schijf");
        SetDirs(only + "\\", @"F:\zelf toegevoegd");
        check("alleen reservekopie: die mappen terug, eigen map en Zelda erbij, geen melding", Restore()
            && Dirs().SequenceEqual(new[] { games, @"E:\losse schijf", @"F:\zelf toegevoegd", Path.GetDirectoryName(game) })
            && RyujinxSession.TakeListNotice() == null && (int)JsonNode.Parse(File.ReadAllText(config))["version"] == 73);
        Fresh();
        Backup(games);
        Saved("""["D:\\spellen"]""");
        check("bewaarde lijst gaat voor de reservekopie", Restore() && Dirs().SequenceEqual(new[] { @"D:\spellen" }));
        Fresh();
        Backup(only, Path.Combine(dir, "bestaat niet"));
        check("reservekopie zonder bruikbare map: map van het spel, met melding", Restore() && Dirs().SequenceEqual(new[] { Path.GetDirectoryName(game) })
            && RyujinxSession.TakeListNotice() != null);
        Fresh(@"D:\zelf hersteld");
        Backup(games);
        text = File.ReadAllText(config);
        check("zelf al hersteld: niets veranderd, ook niet uit de reservekopie", Restore() && File.ReadAllText(config) == text && RyujinxSession.TakeListNotice() == null);

        Fresh();
        SetDirs(Path.GetDirectoryName(Path.GetDirectoryName(game)), only);
        check("spel staat al in een gekozen map: alleen de regel weg", Restore() && Dirs().SequenceEqual(new[] { Path.GetDirectoryName(Path.GetDirectoryName(game)) }));

        Fresh();
        Saved("{ kapot");
        check("bewaarde lijst kapot: als niet bewaard", Restore() && Dirs().SequenceEqual(new[] { Path.GetDirectoryName(game) }) && !File.Exists(pending));

        Fresh(@"D:\spellen");
        text = File.ReadAllText(config);
        check("gewone lijst: Config.json niet aangeraakt", Restore() && File.ReadAllText(config) == text && RyujinxSession.TakeListNotice() == null);

        Fresh();
        File.WriteAllText(config, "{ kapot");
        Saved("""["D:\\spellen"]""");
        check("Config.json onleesbaar: niets kwijt, later opnieuw", !Restore() && File.ReadAllText(config) == "{ kapot" && File.Exists(pending) && Directory.Exists(only));

        Fresh();
        s.BaseNsp = Path.Combine(only, "zelda.nsp");
        check("spel gekozen in de oude map: die niet toegevoegd, map blijft", Restore() && Dirs().Length == 0 && File.Exists(s.BaseNsp));

        Fresh();
        File.Delete(game);
        check("echte spel weg: de laatste kopie blijft staan", Restore() && File.ReadAllText(Path.Combine(only, "zelda.nsp")) == "het echte spel");

        Fresh();
        var link = Path.Combine(links, "Zelda.lnk");
        File.WriteAllBytes(link, Encoding.Unicode.GetBytes("Ryujinx.exe \"" + only + "\\zelda.nsp\""));
        check("snelkoppeling wijst naar de oude map: map blijft", Restore() && Directory.Exists(only));
        File.Delete(link);
        check("snelkoppeling weg: map opgeruimd", Restore() && !Directory.Exists(only) && File.Exists(game));

        // Snel een andere Ryujinx open na de co-op: niets aanraken, en terugzetten zodra die dicht is.
        Fresh();
        Saved("""["D:\\spellen"]""", "off");
        Directory.CreateDirectory(Setup.ModTarget(data));
        File.WriteAllText(mods, """{"mods":[{"name":"botw-coop","path":"","enabled":true}]}""");
        void WriteProfiles() => File.WriteAllText(profiles, new JsonObject
        {
            ["profiles"] = new JsonArray(new JsonObject { ["user_id"] = OwnId, ["name"] = "Eigen spel" }, new JsonObject { ["user_id"] = CoopId, ["name"] = "Co-op" }),
            ["last_opened"] = CoopId,
        }.ToJsonString());
        WriteProfiles();
        (s.ProfileRestoreId, s.ProfileRestoreDataDir) = (OwnId, data);
        s.Save();
        RyujinxProfiles.RunningForTest = true;
        text = File.ReadAllText(config) + File.ReadAllText(mods) + File.ReadAllText(profiles);
        var log = new List<string>();
        var wait = Task.Run(() => RyujinxProfiles.RestoreWhenClosed(Settings.Load, x => { lock (log) log.Add(x); }, () => false));
        var early = wait.Wait(1500);
        check("andere Ryujinx open: niets aangepast, één melding", !early && text == File.ReadAllText(config) + File.ReadAllText(mods) + File.ReadAllText(profiles)
            && log.Count == 1 && log[0].Contains("zodra die dicht is"));
        RyujinxProfiles.RunningForTest = false;
        check("daarna alles terug: lijst, mod en profiel", wait.Wait(10000) && Dirs().SequenceEqual(new[] { @"D:\spellen" })
            && !(bool)JsonNode.Parse(File.ReadAllText(mods))["mods"][0]["enabled"] && RyujinxProfiles.LastOpened(data) == OwnId
            && Settings.Load().ProfileRestoreId == "" && !File.Exists(pending));

        // Launcher geopend terwijl Ryujinx open staat, en daarna gesloten: het hulpproces (pid 0) maakt het af.
        Fresh();
        s.Save();
        RyujinxProfiles.RunningForTest = true;
        text = File.ReadAllText(config);
        check("Ryujinx open bij de start: nog niets veranderd, wel onthouden", !Restore() && File.ReadAllText(config) == text && RyujinxSession.NeedsRestore(s));
        wait = Task.Run(() => RyujinxProfiles.WaitAndRestore(0));
        early = wait.Wait(1200);
        RyujinxProfiles.RunningForTest = false;
        check("launcher dicht: hersteld zodra Ryujinx dicht is, melding bij de volgende start", !early && wait.Wait(10000)
            && Dirs().SequenceEqual(new[] { Path.GetDirectoryName(game) }) && RyujinxSession.TakeListNotice() != null && RyujinxSession.TakeListNotice() == null);

        // De co-op-mod: buiten een sessie altijd uit, hoe hij ook stond; bij Spelen altijd aan.
        Console.WriteLine("co-op-mod alleen aan tijdens de co-op");
        Fresh(@"D:\spellen");
        var modDir = Setup.ModTarget(data);
        (bool On, string Path)? Mod()
        {
            var m = File.Exists(mods) ? JsonNode.Parse(File.ReadAllText(mods))["mods"].AsArray().FirstOrDefault(x => (string)x["name"] == "botw-coop") : null;
            return m == null ? null : ((bool)m["enabled"], (string)m["path"]);
        }
        check("mod niet geinstalleerd: niets te doen", !RyujinxSession.NeedsRestore(s) && Restore() && !File.Exists(mods));
        Directory.CreateDirectory(modDir);
        var said = new List<string>();
        check("eerste start van de nieuwe launcher: stond vanzelf aan, nu uit, met regel in het logboek", RyujinxSession.NeedsRestore(s)
            && RyujinxProfiles.RestoreIfPending(s, said.Add) && Mod() == (false, modDir) && said.Count == 1 && said[0].Contains("uitgezet"));
        text = File.ReadAllText(mods);
        said.Clear();
        check("daarna niets meer te doen", !RyujinxSession.NeedsRestore(s) && RyujinxProfiles.RestoreIfPending(s, said.Add) && File.ReadAllText(mods) == text && said.Count == 0);
        RyujinxSession.EnableCoopMod(data, true, null);
        check("Spelen: weer aan, en onthouden dat hij uit moet", Mod() == (true, modDir) && File.Exists(pending));
        check("na de sessie: uit", Restore() && Mod() == (false, modDir) && !File.Exists(pending));
        File.WriteAllText(mods, """{"mods":[{"name":"Ander","path":"D:\\x","enabled":true},{"name":"botw-coop","path":"D:\\oud\\botw-coop","enabled":true}],"extra":1}""");
        Saved(null, "on");
        check("stond vooraf aan (oude launcher): toch uit, met het goede pad; andere mods gelijk", Restore() && Mod() == (false, modDir)
            && JsonNode.Parse(File.ReadAllText(mods)) is var after && (bool)after["mods"][0]["enabled"] && (string)after["mods"][0]["path"] == @"D:\x" && (int)after["extra"] == 1);
        File.WriteAllText(mods, """{"mods":[{"name":"botw-coop","path":"D:\\oud\\botw-coop","enabled":false}]}""");
        check("uit, maar met een oud pad telt niet: Ryujinx zet hem dan aan", RyujinxSession.NeedsRestore(s) && Restore() && Mod() == (false, modDir));
        File.WriteAllText(mods, "{ kapot");
        RyujinxSession.EnableCoopMod(data, true, null);
        check("mods.json onleesbaar: niet overschreven, later opnieuw", !Restore() && File.ReadAllText(mods) == "{ kapot" && File.Exists(pending));
        File.Delete(mods);
        check("... en dan alsnog uit", Restore() && Mod() == (false, modDir));
        File.Delete(mods);
        RyujinxSession.EnableCoopMod(data, false, null);
        check("speler 2 op deze pc: zijn eigen map niet onthouden", !File.Exists(pending));
        Directory.Delete(modDir);
        var refused = false;
        try { RyujinxSession.EnableCoopMod(data, true, null); } catch (InvalidOperationException) { refused = true; }
        check("mod weg: het spel start niet", refused);
        check("net opnieuw gestart: de oude terugzetter doet niets", RyujinxProfiles.RestoreIfPending(s, null, () => true) && File.Exists(pending));

        Console.WriteLine("host weg");
        check("aantal vrienden uit relais.log", HostAway.Guests("10:00:00.000 GUESTS 1\r\n10:00:01.000 joueur 2 connecte\n10:00:02.000 GUESTS 0\n") == 0
            && HostAway.Guests("10:00:00.000 GUESTS 1\n") == 1 && HostAway.Guests("10:00:00.000 NICK GUESTS 5\n") == null && HostAway.Guests("") == null);
        check("launcher sluiten: vraag over de vriend, over het eigen spel, of niets", HostAway.CloseQuestion(1, true).Contains("vriend") && HostAway.CloseQuestion(1, false).Contains("vriend")
            && !HostAway.CloseQuestion(0, true).Contains("vriend") && HostAway.CloseQuestion(0, false) == null);
        check("met vier spelers: het gaat over alle drie de vrienden", HostAway.CloseQuestion(3, true).Contains("3 vrienden") && HostAway.GameClosedText(3).Contains("3 vrienden")
            && HostAway.GameClosedText(1).Contains("je vriend speelt"));
        check("uitleg bij de gast", HostAway.ClosedText.StartsWith("Het spel is gesloten omdat de host weg was."));
        check("Ryujinx sluiten: eerst twee keer vragen, dan pas stoppen", HostClose.Next(4, 0, 0, false) == HostClose.Step.Wait && HostClose.Next(5, 0, 0, false) == HostClose.Step.Ask
            && HostClose.Next(14, 0, 1, false) == HostClose.Step.Wait && HostClose.Next(15, 0, 1, false) == HostClose.Step.Ask && HostClose.Next(39, 0, 2, false) == HostClose.Step.Wait
            && HostClose.Next(40, 0, 2, false) == HostClose.Step.Stop);
        check("de mod schrijft nog: nooit stoppen", HostClose.Next(500, 480, 2, false) == HostClose.Step.Wait && HostClose.Next(510, 480, 2, false) == HostClose.Step.Stop);
        check("Ryujinx zelf geopend: alleen vragen", HostClose.Next(500, 0, 2, true) == HostClose.Step.Wait);
        {
            static System.Diagnostics.Process Stay() => System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("ping", "-n 120 localhost") { CreateNoWindow = true, UseShellExecute = false, RedirectStandardOutput = true });
            using System.Diagnostics.Process mine = Stay(), other = Stay(), busy = Stay();
            string told = null;
            new HostClose(mine) { Speed = 200 }.CloseAsync(false, x => told = x).Wait(10000);
            check("blijft het staan, dan sluit alleen de Ryujinx van de launcher", mine.WaitForExit(5000) && !other.HasExited && told != null);
            var started = new HostClose(busy) { Speed = 2000 };
            started.Feed("|I| Application LoadGuestApplication: Loading as NSP.");
            check("er is al een ander spel gestart: afblijven", started.CloseAsync(false, null).Wait(5000) && !busy.HasExited);
            check("al dicht: niets te doen", new HostClose(mine) { Speed = 200 }.CloseAsync(false, null).Wait(5000));
            other.Kill(); busy.Kill();
        }
        check("Windows sluit nu niet af", !HostAway.WindowsClosing);
        var plugin = Path.Combine(Path.GetDirectoryName(Here()), "..", "..", "plugin", "overlay", "source", "program", "host_wait.cpp");
        if (File.Exists(plugin))
            check("zelfde regel als in de mod", File.ReadAllText(plugin).Contains(HostAway.ClosedLine));

        Console.WriteLine("instellingen en twee keer openen");
        Fresh(@"D:\spellen");
        File.WriteAllText(Path.Combine(work, "launcher.json"), """{"Language":"nl"}""");
        var old = Settings.Load();
        check("oude instellingen zonder keuze: je vriend op de kaart", old.PartnerIcon && !old.LoadFailed);
        old.PartnerIcon = false;
        old.Save();
        check("keuze bewaard", !Settings.Load().PartnerIcon);
        var gameLog = Path.Combine(work, "proef.log");
        Setup.KeepPreviousLog(gameLog);   // nog geen log: niets te doen
        File.WriteAllText(gameLog, "een");
        Setup.KeepPreviousLog(gameLog);
        File.WriteAllText(gameLog, "twee");
        Setup.KeepPreviousLog(gameLog);
        check("log van de vorige keer blijft bewaard", File.ReadAllText(Path.Combine(work, "proef.vorige.log")) == "twee" && !File.Exists(gameLog));
        bool Claim(int ms) { var ok = false; var t = new Thread(() => ok = SingleLauncher.Claim(TimeSpan.FromMilliseconds(ms))); t.Start(); t.Join(); return ok; }
        using (var other = new Mutex(false, $"Local\\BotwCoopLauncher-open-{SingleLauncher.Key}"))
        {
            other.WaitOne();
            var second = Task.Run(() => Claim(20000));
            Thread.Sleep(300);
            SingleLauncher.Here();
            check("al open: de tweede stopt", !second.Result);
            second = Task.Run(() => Claim(20000));
            Thread.Sleep(1300);
            other.ReleaseMutex();
            check("de eerste sluit net (bijwerken): de nieuwe wacht en gaat open", second.Result);
        }
        Fresh(@"D:\spellen");
        using (var other = new Mutex(false, $"Local\\BotwCoopLauncher-open-{SingleLauncher.Key}"))
        {
            other.WaitOne();
            check("de eerste antwoordt niet: na de wachttijd toch open", Claim(1500));
            other.ReleaseMutex();
        }

        Fresh(@"D:\spellen");
        Directory.CreateDirectory(Path.GetDirectoryName(profiles));
        WriteProfiles();
        (s.ProfileRestoreId, s.ProfileRestoreDataDir) = (OwnId, data);
        s.Save();
        text = File.ReadAllText(profiles);
        File.WriteAllText(profiles, "{ kapot");
        check("profielen even onleesbaar: onthouden", !Restore() && Settings.Load().ProfileRestoreId == OwnId);
        File.WriteAllText(profiles, text);
        check("daarna alsnog teruggezet", Restore() && RyujinxProfiles.LastOpened(data) == OwnId);

        check("tweede Ryujinx: alleen die van een ander telt", RyujinxProfiles.Others(new[] { (1, "Ryujinx"), (2, "Ryujinx.Ava"), (3, "explorer"), (4, "ryujinx") }, 1, 4)
            .SequenceEqual(new[] { 2 }) && RyujinxProfiles.SecondOpenMessage("Co-op").Contains("« Co-op »"));

        RyujinxProfiles.RunningForTest = true;
        wait = Task.Run(() => RyujinxProfiles.RestoreWhenClosed(() => s, null, () => true));
        check("nieuwere sessie: de oude terugzetter stopt", wait.Wait(5000));
    }
}
