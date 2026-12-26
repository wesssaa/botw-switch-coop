namespace BotwCoopLauncher;

static class Program
{
    /// <summary>
    /// Options (essais) : --data-dir &lt;dossier de donnees Ryujinx&gt; (au lieu de celui detecte),
    /// --mod-zip &lt;archive locale&gt; (au lieu de la derniere release GitHub), --work-dir &lt;dossier&gt;
    /// (au lieu de %LOCALAPPDATA%\BotwCoop). Sans fenetre : --install-now --ryujinx &lt;exe&gt;
    /// --base &lt;nsp&gt; --update &lt;nsp&gt; [--guest &lt;adresse&gt;] [--password &lt;mdp&gt;] ; journal dans
    /// &lt;work-dir&gt;\install.log, code de sortie 0 si tout s'est bien passe. --update-if-needed :
    /// meme verification que le bouton « Jouer » (installe la derniere version si elle differe), sans lancer le jeu.
    /// --screenshot &lt;png&gt; [--page main|settings|log] : essai, enregistre la fenetre et ferme.
    /// --relay-test &lt;s&gt; : essai, lance le relais comme « Jouer » (hote) pendant s secondes.
    /// </summary>
    [STAThread]
    static int Main(string[] args)
    {
        // Net binnengehaald door de vorige launcher (SelfUpdate.WarmUp): alleen even starten.
        if (args is [SelfUpdate.WarmArg])
            return 0;
        if (LookOnly.On)
        {
            LookOnly.Prepare();
            if (args.Length > 0 && args[0] is not (ControllerScan.Option or BluetoothScan.Option or "--startup-timing"))
                args = [];
        }
        // Test: --startup-timing <bestand> : opstarttijd meten met het venster buiten beeld, daarna meteen sluiten.
        if (args.Length >= 2 && args[0] is "--startup-timing" or "--startup-timing-kort")
        {
            Probe.Short = args[0] == "--startup-timing-kort";
            Probe.TimingFile = Path.GetFullPath(args[1]);
            Probe.Mark("main");
            args = args[2..];
        }
        // Gewoon geopend: is er al een open, dan komt die naar voren. Anders meteen het beginscherm, en alles wat even duurt ernaast.
        var plain = !Probe.Active && (args.Length == 0 || args[0] is SelfUpdate.PlayArg or SelfUpdate.PlayGuiArg);
        if (plain && !SingleLauncher.Claim(TimeSpan.FromSeconds(15)))
            return 0;
        if (Probe.Active && Array.IndexOf(args, "--work-dir") is >= 0 and var at && at + 1 < args.Length)
            Settings.WorkDirOverride = Path.GetFullPath(args[at + 1]);
        if (plain || Probe.Active)
        {
            StartSplash.Open();
            MainForm.PrefetchIcon();
            MainForm.PrefetchAddresses();
        }
        // Test: --render-test <map> : venster, keuzelijst en besturing als PNG tekenen, zonder iets te tonen.
        if (args.Length >= 2 && args[0] == "--render-test")
            Anim.ForTest = false;   // altijd het eindbeeld
        if (args.Length >= 2 && args[0] == "--render-test")
            return Probe.Render(Path.GetFullPath(args[1]), args[2..]);
        // Hulpproces dat naar de controllers kijkt (ControllerScan): een kapotte driver raakt zo de launcher niet.
        if (args.Length > 0 && args[0] == ControllerScan.Option)
            return ControllerScan.Helper(args);
        if (args is [BluetoothScan.Option])
            return BluetoothScan.Helper();
        // Taal van de launcher (NL/EN-schakelaar), ook voor het partnerpaneel en de hulpprocessen.
        L.Use(Settings.Load().Language);
        // Hulpproces na het sluiten van de launcher: wacht tot het spel dicht is en zet het Ryujinx-profiel terug.
        if (args.Length == 2 && args[0] == "--restore-profile" && int.TryParse(args[1], out int gamePid))
            return RyujinxProfiles.WaitAndRestore(gamePid);
        // Zonder venster: welke Ryujinx de launcher zou kiezen (--find-ryujinx [huidig pad]).
        if (args.Length is 1 or 2 && args[0] == "--find-ryujinx")
        {
            var cur = args.Length == 2 ? args[1] : "";
            foreach (var c in RyujinxLocator.Candidates(cur))
                Console.WriteLine($"gevonden: {RyujinxLocator.VersionOf(c)}  {c}");
            Console.WriteLine("gekozen: " + RyujinxLocator.PickNewest(cur, m => Console.WriteLine("melding: " + m)));
            return 0;
        }
        // Zonder venster: Infinite Durability aan/uit zetten (--set-durability on|off [ryujinx-datamap]).
        if (args.Length is 2 or 3 && args[0] == "--set-durability" && args[1] is "on" or "off")
        {
            var st = new Settings { InfiniteDurability = args[1] == "on" };
            Durability.Apply(st, args.Length == 3 ? args[2] : st.RyujinxDataDir(), Console.WriteLine);
            return 0;
        }
        // Test: --game-test <seconden> <ryujinx-datamap> <on|off> : start het spel precies zoals SPELEN
        // (Ryujinx met --root-data-dir), wacht, en sluit Ryujinx weer. Uitvoer in <work-dir>\ryujinx.log.
        if (args.Length is 6 or 7 && args[0] == "--work-dir" && args[2] == "--game-test")
        {
            Settings.WorkDirOverride = Path.GetFullPath(args[1]);
            var st = Settings.Load();
            st.InfiniteDurability = args[5] == "on";
            st.EdenPartnerHud = false;
            var setup = new Setup(Console.WriteLine, _ => { });
            var game = setup.StartGame(st, Path.GetFullPath(args[4]), null, args.Length == 7 && args[6] == "gui");
            Console.WriteLine($"Ryujinx pid {game.Id}");
            ProfileGuard.Watch(st, Path.GetFullPath(args[4]), game, name => Console.WriteLine($"BEWAKING: ander profiel gekozen: {name}"));
            game.WaitForExit(int.Parse(args[3]) * 1000);
            if (!game.HasExited) { game.Kill(true); game.WaitForExit(10000); }
            Console.WriteLine("Ryujinx gesloten.");
            Thread.Sleep(3000);
            RyujinxProfiles.RestoreIfPending(st, Console.WriteLine);
            return 0;
        }
        if (args.Length > 0 && args[0] == "--partner-hud")
        {
            if (args.Length is < 3 or > 4 || !int.TryParse(args[1], out int pid) || pid <= 0
                || !ushort.TryParse(args[2], out ushort port) || port == 0)
                return 2;
            ApplicationConfiguration.Initialize();
            return PartnerHud.Run(pid, port, args.Length == 4 ? args[3] : "");
        }
        string dataDir = LookOnly.On ? LookOnly.DataDir : null, zip = null, ryujinx = null, baseNsp = null, update = null, guest = null, password = null;
        bool headless = false, updateOnly = false, rollback = false;
        string resume = null;
        string screenshot = null, page = "main", playTest = null;
        int relayTest = 0, langTest = 0;
        bool langTestUsed = false;
        for (int i = 0; i < args.Length; i++)
        {
            string Next() => i + 1 < args.Length ? args[++i] : "";
            switch (args[i])
            {
                case "--data-dir": dataDir = Next(); break;
                case "--mod-zip": zip = Next(); break;
                case "--work-dir": Settings.WorkDirOverride = Path.GetFullPath(Next()); break;
                case "--install-now": headless = true; break;
                case "--update-if-needed": headless = true; updateOnly = true; break;
                case "--rollback": headless = true; updateOnly = true; rollback = true; break;
                case "--screenshot": screenshot = Next(); break;
                case "--play-test": playTest = Next(); break;
                case SelfUpdate.PlayArg or SelfUpdate.PlayGuiArg: resume = args[i]; break;   // net bijgewerkt bij « Spelen »
                case "--page": page = Next(); break;
                case "--relay-test": relayTest = int.Parse(Next()); break;
                case "--lang-test": langTest = int.Parse(Next()); langTestUsed = true; break;
                case "--present-test":
                    // Essai : presentation Immediate posee puis remise dans le qt-config.ini d'un dossier Eden.
                    var presentDir = Next();
                    Eden.ApplyImmediatePresent(presentDir, Console.WriteLine);
                    Eden.RestorePresent(presentDir, Console.WriteLine);
                    return 0;
                case "--pack-logs":
                {
                    // Essai : archive des journaux dans le dossier donne (au lieu du Bureau).
                    var dir = Path.GetFullPath(Next());
                    Directory.CreateDirectory(dir);
                    Console.WriteLine(Setup.PackLogs(Settings.Load(), dir));
                    return 0;
                }
                case "--test-connection":
                {
                    // Essai : meme verification que le bouton « Tester » ; resultat dans test-connexion.log.
                    var (ok, message) = Setup.TestRelayAsync(Next()).GetAwaiter().GetResult();
                    Directory.CreateDirectory(Settings.WorkDir);
                    File.AppendAllText(Path.Combine(Settings.WorkDir, "test-connexion.log"), (ok ? "OK " : "ECHEC ") + message + Environment.NewLine);
                    return ok ? 0 : 2;
                }
                case "--ryujinx": ryujinx = Next(); break;
                case "--base": baseNsp = Next(); break;
                case "--update": update = Next(); break;
                case "--guest": guest = Next(); break;
                case "--password": password = Next(); break;
            }
        }
        // --work-dir kan een andere launcher.json aanwijzen: taal opnieuw lezen.
        L.Use(Settings.Load().Language);
        // Geen GitHub: zonder --mod-zip wordt het archief naast de launcher gebruikt.
        if (string.IsNullOrEmpty(zip))
            zip = Path.Combine(AppContext.BaseDirectory, Setup.LocalModZipName);
        else
            zip = Path.GetFullPath(zip);
        if (relayTest > 0)
            return RelayTest(relayTest);
        if (headless)
            return InstallHeadless(dataDir, zip, ryujinx, baseNsp, update, guest, password, updateOnly, rollback);
        // Al open? Dan komt dat venster naar voren. Niet voor de tests, die openen en sluiten zelf.
        if (!plain && Probe.TimingFile == null && screenshot == null && playTest == null && !langTestUsed && !SingleLauncher.Claim(TimeSpan.FromSeconds(15)))
            return 0;
        MainForm.StartBackup = Task.Run(() => SettingsBackup.OnStart(dataDir));
        // Eigen adressen (thuisnetwerk, VPN) alvast opzoeken terwijl het venster gebouwd wordt.
        MainForm.PrefetchAddresses();
        ApplicationConfiguration.Initialize();
        Probe.Mark("app-config");
        if (langTestUsed)
            // Test: een fout laat het proces vallen (exitcode) in plaats van een foutvenster te tonen.
            Application.SetUnhandledExceptionMode(UnhandledExceptionMode.ThrowException);
        bool full = false;
        while (true)
        {
            Probe.Mark("form-ctor-start");
            var form = new MainForm(dataDir, zip) { Resume = resume };
            if (full)
                form.Load += (_, _) => form.FullScreen = true;
            resume = null;   // eenmalig, niet weer na het wisselen van taal
            Probe.Mark("form-ctor-done");
            if (Probe.TimingFile != null)
                Probe.Attach(form);
            if (langTest-- > 0)
                // Test: snel van taal wisselen (dubbelklik), N keer achter elkaar; het venster komt telkens terug.
                form.Shown += (_, _) => form.DoubleClickOtherLanguageForTest();
            else if (langTest == -1 && langTestUsed)
                form.Shown += (_, _) => form.BeginInvoke(form.Close);
            if (playTest != null)
                form.Shown += async (_, _) => await form.RunPlayTestAsync(playTest == "gui", 40,
                    Path.Combine(Settings.WorkDir, $"play-test-{playTest}.log"));
            if (screenshot != null)
                // Essai : capture de la fenetre apres chargement (icone, captures), puis fermeture.
                form.Shown += async (_, _) => await form.SaveScreenshotAsync(screenshot, 6000, page);
            Application.Run(form);
            Probe.Mark("run-returned");
            // Andere taal gekozen met de NL/EN-schakelaar: het venster opnieuw opbouwen in die taal.
            if (!form.RestartForLanguage)
                return 0;
            L.Use(Settings.Load().Language);
            full = form.FullScreen;   // de maat en plek staan in de instellingen
        }
    }

    /// <summary>Essai : relais lance comme par « Jouer » (hote), garde N secondes, puis arrete ; journal relay-test.log.</summary>
    static int RelayTest(int seconds)
    {
        Directory.CreateDirectory(Settings.WorkDir);
        using var log = new StreamWriter(Path.Combine(Settings.WorkDir, "relay-test.log"), false) { AutoFlush = true };
        var s = Settings.Load();
        s.Host = true;
        try
        {
            var setup = new Setup(line => log.WriteLine(line), _ => { });
            using var relay = setup.StartRelay(s);
            Thread.Sleep(seconds * 1000);
            var stopped = Setup.StopRelay(relay);
            var save = Setup.ReadCoopSave();
            log.WriteLine($"sauvegarde : existe={save.Exists} progression={save.Progress} lune={save.MoonFlags} ({Setup.CoopSavePath})");
            return stopped ? 0 : 1;
        }
        catch (Exception e)
        {
            log.WriteLine("ERREUR : " + e);
            return 1;
        }
    }

    static int InstallHeadless(string dataDir, string zip, string ryujinx, string baseNsp, string update, string guest, string password, bool updateOnly,
        bool rollback = false)
    {
        Directory.CreateDirectory(Settings.WorkDir);
        var logPath = Path.Combine(Settings.WorkDir, "install.log");
        using var log = new StreamWriter(logPath, false) { AutoFlush = true };
        var s = Settings.Load();
        s.RyujinxExe = ryujinx ?? s.RyujinxExe;
        s.BaseNsp = baseNsp ?? s.BaseNsp;
        s.UpdateNsp = update ?? s.UpdateNsp;
        s.Host = guest == null ? (updateOnly ? s.Host : true) : false;
        s.RelayAddress = guest ?? (updateOnly ? s.RelayAddress : "");
        s.Password = password ?? (updateOnly ? s.Password : "");
        try
        {
            var setup = new Setup(line => log.WriteLine(line), p => log.WriteLine($"[{p} %]"));
            var options = new Setup.Options { Settings = s, DataDirOverride = dataDir, LocalModZip = zip };
            if (rollback)
                // Reglages gardes (updateOnly), version precedente reinstallee depuis son archive.
                log.WriteLine(setup.RollbackAsync(options).GetAwaiter().GetResult());
            else if (updateOnly)
                // Meme etape que le bouton « Jouer », sans lancer le jeu.
                log.WriteLine(setup.UpdateIfNeededAsync(options).GetAwaiter().GetResult() ? "MIS A JOUR" : "DEJA A JOUR");
            else
                setup.InstallAsync(options).GetAwaiter().GetResult();
            log.WriteLine("OK");
            return 0;
        }
        catch (Exception e)
        {
            log.WriteLine("ERREUR : " + e);
            return 1;
        }
    }
}
