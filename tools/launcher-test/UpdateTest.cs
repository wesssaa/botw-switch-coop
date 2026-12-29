using System.IO.Compression;
using System.Net;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using BotwCoopLauncher;

// Test van het bijwerken via GitHub, zonder venster en zonder internet: een nep-release op 127.0.0.1 en bestanden in
// een eigen tijdelijke map (na afloop weg). Raakt launcher.json, Ryujinx en de echte launcher niet aan.
// Gebruik:  dotnet run -c Release --project tools\launcher-test      (code 0 = alles goed)
// Met  -- --echte-ryujinx <lege map>  haalt hij één keer de echte canary op in die map (Defender-scan, niets starten).
// Met  -- --snelkoppelingen <Ryujinx.exe>  toont hij alleen wat de launcher op deze pc zou aanbieden (leest, wijzigt niets).
static class UpdateTest
{
    const string OldMod = "v1.0.0-rc.5-nl.7.8", NewMod = "v1.0.0-rc.5-nl.7.9";
    const string OldExe = "oude launcher", NewExe = "nieuwe launcher";
    static int s_ok, s_bad;
    static string s_dir, s_zip, s_exe;

    /// <summary>Wat de nep-server aanbiedt; elke test begint met een kloppende release en maakt er één ding stuk aan.</summary>
    sealed class Offer
    {
        public string Mod = NewMod, Launcher = "9.0.0", Body = "- Nieuw";
        public byte[] Zip = MakeZip(NewMod), Exe = Encoding.UTF8.GetBytes(NewExe);
        public bool Digests = true, LieInDigest, LieInExeDigest, LieInInfoDigest, OtherHost, Moved, Files;
        public int ApiStatus = 200, Broken;
        public Action<string, byte[], NetworkStream> Send = (_, data, stream) => stream.Write(data);
    }

    static Offer s_offer;

    internal static string ProjectDir([System.Runtime.CompilerServices.CallerFilePath] string file = null) => Path.GetDirectoryName(file);

    static int Main(string[] args)
    {
        if (args.Length > 0 && args[0] == ControllerScan.Option)
            return ControllerScan.Helper(args);   // de test start zichzelf als hulpproces, net als de launcher
        if (args is [BluetoothScan.Option])
            return BluetoothScan.Helper();
        if (args.Length > 0 && args[0] == HostGoneTest.Option)
            return HostGoneTest.Fake();
        if (args.Length == 2 && args[0] == WindowTest.Option)
            return WindowTest.Play(args[1]);
        if (args is [PointerTest.Option])
            return PointerTest.Real();
        if (args is [EscapeTest.Option])
            return EscapeTest.Real();
        if (args.Length >= 2 && args[0] == MouseTry.Option)
            return MouseTry.Run(args);
        if (args.Length == 2 && args[0] == "--echte-ryujinx")
            return RyujinxOnlineTest.RealAsync(Path.GetFullPath(args[1])).GetAwaiter().GetResult();
        if (args.Length == 2 && args[0] == "--snelkoppelingen")
            return RyujinxSetupTest.Look(args[1]);
        // --deel bijwerken|besturing|vensters|groot : een deel van de tests, zodat ze naast elkaar kunnen. Zonder: alles.
        var only = args is ["--deel", var name] ? name : null;
        if (only is not (null or "bijwerken" or "besturing" or "vensters" or "groot"))
            return 2;
        bool Part(string part) => only == null || only == part;
        s_dir = Path.Combine(Path.GetTempPath(), "botwcoop-updatetest-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(s_dir);
        Settings.WorkDirOverride = Path.Combine(s_dir, "werk");
        s_zip = Path.Combine(s_dir, "botw-coop-mod-nl.zip");
        s_exe = Path.Combine(s_dir, "BotwCoopLauncher.exe");
        var server = new TcpListener(IPAddress.Loopback, 0);
        server.Start();
        var root = $"http://127.0.0.1:{((IPEndPoint)server.LocalEndpoint).Port}/";
        SelfUpdate.ApiUrl = root + "latest";
        SelfUpdate.LatestFiles = root + "nieuwste/";
        SelfUpdate.ReleaseUrl = @"\A" + System.Text.RegularExpressions.Regex.Escape(root) + "[a-z-]+/releases/download/";
        SelfUpdate.OwnExe = s_exe;
        SelfUpdate.TempFolder = Path.Combine(s_dir, "tijdelijk");
        SelfUpdate.StallLimit = TimeSpan.FromSeconds(2);
        _ = Task.Run(() => Serve(server, root));
        try
        {
            if (Part("bijwerken"))
                RunAsync().GetAwaiter().GetResult();
            if (Part("bijwerken"))
                First();
            if (Part("besturing"))
                Controls();
            if (Part("vensters"))
                Windows();
            if (Part("groot"))
                WindowTest.Run(Check, Path.Combine(s_dir, "venster"));
            if (Part("bijwerken"))
                RyujinxOnlineTest.RunAsync(Check, s_dir).GetAwaiter().GetResult();
        }
        catch (Exception e)
        {
            Check("onverwachte fout: " + e, false);
        }
        finally
        {
            server.Stop();
            Directory.Delete(s_dir, true);
        }
        Console.WriteLine($"{s_ok} goed, {s_bad} fout");
        return s_bad == 0 ? 0 : 1;

        static void First()
        {
            Check("geen Ryujinx gekozen telt niet als open", RyujinxProfiles.RyujinxRunning("") == RyujinxProfiles.RyujinxRunning());
            PartnerModTest.RunAsync(Check, s_dir).GetAwaiter().GetResult();
            TogetherTest.Run(Check, s_dir);
            ProfileSetupTest.Run(Check, s_dir);
            // Een venster maken zet een berichtenlus-context op deze draad; zonder lus zou elke await daarna blijven hangen.
            SynchronizationContext.SetSynchronizationContext(null);
            NewGameTest.Run(Check, s_dir);
            SettingsBackupTest.Run(Check, s_dir);
            KeepSettingsTest.RunAsync(Check, s_dir).GetAwaiter().GetResult();
            SaveBackupTest.Run(Check, s_dir);
            PerformanceTest.Run(Check, s_dir);
            RyujinxSetupTest.Run(Check, s_dir);
        }

        static void Controls()
        {
            ControlsTest.Run(Check, s_dir);
            GameListTest.Run(Check, s_dir);
            HostGoneTest.Run(Check, s_dir);
            RelayStartTest.Run(Check, s_dir).GetAwaiter().GetResult();
        }

        static void Windows()
        {
            SynchronizationContext.SetSynchronizationContext(null);   // zie First
            WordsTest.Run(Check, Path.Combine(s_dir, "woorden"));
            StartScreenTest.Run(Check, Path.Combine(s_dir, "beginscherm"));
            AnimTest.Run(Check);
            PartnerHudPanelTest.Run(Check, Path.Combine(s_dir, "vriend-in-beeld"));
        }
    }

    static async Task RunAsync()
    {
        var info = await Case("alles nieuwer", new Offer());
        Check("mod en launcher aangeboden", info is { NewerMod: true, NewerLauncher: true, Refused: false });
        Check("mod bijgewerkt", await SelfUpdate.UpdateModAsync(info, s_zip, null) == NewMod && Setup.ZipVersion(s_zip) == NewMod);
        Check("oude mod bewaard als .oud", Setup.ZipVersion(s_zip + ".oud") == OldMod);
        Check("launcher bijgewerkt", await SelfUpdate.UpdateLauncherAsync(info, null) == s_exe && File.ReadAllText(s_exe) == NewExe);
        Check("oude launcher bewaard als .oud", File.ReadAllText(s_exe + ".oud") == OldExe);
        Check("geen halve downloads", NoLeftovers());

        await SelfUpdate.UpdateLauncherAsync(info, null);
        Check("nog een keer bijwerken lukt ook", File.ReadAllText(s_exe) == NewExe && File.ReadAllText(s_exe + ".oud") == NewExe);

        info = await Case("alleen mod nieuwer", new Offer { Launcher = Setup.LauncherVersion.ToString() });
        Check("alleen mod aangeboden", info is { NewerMod: true, NewerLauncher: false });

        info = await Case("alleen launcher nieuwer", new Offer { Mod = OldMod, Zip = MakeZip(OldMod) });
        Check("alleen launcher aangeboden", info is { NewerMod: false, NewerLauncher: true });

        info = await Case("niets nieuwer", new Offer { Mod = OldMod, Zip = MakeZip(OldMod), Launcher = "0.1.0" });
        Check("niets aangeboden", info is { NewerMod: false, NewerLauncher: false, Refused: false });

        info = await Case("release zonder digest", new Offer { Digests = false });
        Check("aangeboden op grond van update.json", info is { NewerMod: true, NewerLauncher: true });

        info = await Case("digest en update.json verschillen", new Offer { LieInDigest = true });
        Check("geweigerd", info is { Refused: true, NewerMod: false, NewerLauncher: false });

        info = await Case("digest van de launcher verschilt", new Offer { LieInExeDigest = true });
        Check("geweigerd", info is { Refused: true, NewerMod: false, NewerLauncher: false });

        info = await Case("update.json zelf klopt niet", new Offer { LieInInfoDigest = true });
        Check("geweigerd", info is { Refused: true, NewerMod: false, NewerLauncher: false });

        info = await Case("bestanden van een ander adres", new Offer { OtherHost = true });
        Check("niets aangeboden", info == null);

        info = await Case("trage download die wel doorloopt", new Offer
        {
            Send = (name, data, stream) =>
            {
                // Samen langer dan StallLimit, maar nooit zo lang stil.
                for (int i = 0, part = data.Length / 6 + 1; i < data.Length; i += part)
                {
                    stream.Write(data, i, Math.Min(part, data.Length - i));
                    if (name == "botw-coop-mod-nl.zip")
                        Thread.Sleep(600);
                }
            },
        });
        Check("lukt", await SelfUpdate.UpdateModAsync(info, s_zip, null) == NewMod);

        info = await Case("verkeerde inhoud (hash)", new Offer
        {
            Send = (name, data, stream) =>
            {
                var bad = (byte[])data.Clone();
                if (name != "latest" && name != "update.json")
                    bad[0] ^= 1;
                stream.Write(bad);
            },
        });
        await RefusesBoth<IOException>(info);

        info = await Case("afgebroken download", new Offer
        {
            Send = (name, data, stream) => stream.Write(data, 0, name is "latest" or "update.json" ? data.Length : data.Length / 2),
        });
        await RefusesBoth<IOException>(info);

        info = await Case("download staat stil", new Offer
        {
            Send = (name, data, stream) =>
            {
                var whole = name is "latest" or "update.json";
                stream.Write(data, 0, whole ? data.Length : data.Length / 2);
                stream.Flush();
                if (!whole)
                    Thread.Sleep(8000);
            },
        });
        var clock = System.Diagnostics.Stopwatch.StartNew();
        await Refuses<IOException>("mod", () => SelfUpdate.UpdateModAsync(info, s_zip, null));
        Check("door de eigen tijdslimiet, niet doordat de server ophangt", clock.Elapsed < TimeSpan.FromSeconds(12));   // drie pogingen van 2 s; de server hangt pas na 8 s op
        Untouched();

        info = await Case("goede hash, maar geen modarchief", new Offer { Zip = Encoding.UTF8.GetBytes("geen zip") });
        await Refuses<InvalidDataException>("mod", () => SelfUpdate.UpdateModAsync(info, s_zip, null));
        Untouched();

        info = await Case("GitHub geeft 403 (te veel aanvragen)", new Offer { ApiStatus = 403, Files = true });
        Check("toch aangeboden, uit de bestanden van de release", info is { NewerMod: true, NewerLauncher: true, Tag: NewMod, Notes: "" });
        Check("en bijgewerkt", await SelfUpdate.UpdateModAsync(info, s_zip, null) == NewMod && await SelfUpdate.UpdateLauncherAsync(info, null) == s_exe && File.ReadAllText(s_exe) == NewExe);

        info = await Case("GitHub geeft 403 en de bestanden zijn er ook niet", new Offer { ApiStatus = 403 });
        Check("niets aangeboden, met uitleg", info == null && Net.Explain(s_error).Contains("Wacht een paar minuten"));

        info = await Case("depot heeft een andere naam gekregen", new Offer { Moved = true });
        Check("nog steeds aangeboden", info is { NewerMod: true, NewerLauncher: true });

        info = await Case("eerst twee keer stuk, dan goed", new Offer());
        s_offer.Broken = 2;
        var tries = new List<string>();
        Check("vanzelf opnieuw geprobeerd", await SelfUpdate.UpdateLauncherAsync(info, null, tries.Add) == s_exe && File.ReadAllText(s_exe) == NewExe && tries.Count == 2);
        Check("geen halve downloads", NoLeftovers());

        info = await Case("de vorige .oud is nog in gebruik", new Offer());
        File.WriteAllText(s_exe + ".oud", "nog ouder");
        using (File.Open(s_exe + ".oud", FileMode.Open, FileAccess.Read, FileShare.Read))
            Check("toch bijgewerkt", await SelfUpdate.UpdateLauncherAsync(info, null) == s_exe && File.ReadAllText(s_exe) == NewExe
                && Directory.GetFiles(s_dir, "*.oud-*").Select(File.ReadAllText).SequenceEqual(new[] { OldExe }));
        File.Delete(s_exe);   // zoals een virusscanner na het vervangen kan doen
        SelfUpdate.RestoreOld(s_exe);
        Check("nieuwe weg: de oude komt terug", File.ReadAllText(s_exe) == OldExe);

        info = await Case("de launcher zelf zit op slot", new Offer());
        using (File.Open(s_exe, FileMode.Open, FileAccess.Read, FileShare.Read))
            await Refuses<IOException>("launcher", () => SelfUpdate.UpdateLauncherAsync(info, null));
        Check("oude launcher staat er nog", File.ReadAllText(s_exe) == OldExe);

        Console.WriteLine("oude launcher vervangen door deze (zelfde plek of een andere map)");
        Directory.CreateDirectory(Settings.WorkDir);
        var json = Path.Combine(Settings.WorkDir, "launcher.json");
        // De velden die nl.7.5 schreef (launcher 0.95.0), met verzonnen waarden.
        File.WriteAllText(json, """
            { "RyujinxExe": "D:\\spel\\Ryujinx.exe", "BaseNsp": "D:\\spel\\a.nsp", "UpdateNsp": "D:\\spel\\b.nsp", "Host": false, "RelayAddress": "192.0.2.7",
              "Password": "testwoord", "PlayerNickname": "Speler", "RyujinxProfile": "proefprofiel", "InstalledVersion": "v1.0.0-rc.5-nl.7.5", "UseVpn": true, "Pvp": true, "OnbekendVeld": 1 }
            """);
        var old = Settings.Load();
        Check("adres, wachtwoord, naam, profiel en paden blijven", old is { Host: false, RelayAddress: "192.0.2.7", Password: "testwoord", PlayerNickname: "Speler",
            RyujinxProfile: "proefprofiel", UseVpn: true, RyujinxExe: @"D:\spel\Ryujinx.exe", UpdateNsp: @"D:\spel\b.nsp", FriendlyFire: false, LoadFailed: false });
        Check("bestaand bestand zonder taal blijft Nederlands", old.Language == L.Dutch);
        old.Language = L.English;
        old.Save();
        Check("gekozen Engels blijft", Settings.Load().Language == L.English);
        old.Language = L.Dutch;
        old.Save();
        Check("gekozen Nederlands blijft", Settings.Load().Language == L.Dutch);
        File.WriteAllText(json, "{ stuk");
        Check("kapot bestand: zoals het was", Settings.Load() is { LoadFailed: true, Language: L.Dutch });
        File.Delete(json);
        var first = Settings.Load();
        Check("lege instellingenmap: Engels, en dat blijft na opslaan", first is { Language: L.English, LoadFailed: false });
        first.Save();
        Check("ook de volgende keer", Settings.Load().Language == L.English);
        File.Delete(json);
        await Case("zonder modarchief ernaast (alleen de exe vervangen)", new Offer());
        info = await Latest(null);
        Check("modarchief aangeboden", info is { NewerMod: true });

        await MissingModAsync();
        await NamesAsync();
        await WhenPlayingAsync();

        Console.WriteLine("uitleg bij fouten");
        Check("virusscanner", Net.Explain(new IOException("x", unchecked((int)0x800700E1))).Contains("virusscanner") && !Net.Temporary(new IOException("x", unchecked((int)0x800700E1))));
        Check("geen schrijfrecht", Net.Explain(new UnauthorizedAccessException()).Contains(@"C:\BOTW Coop"));
        Check("geen internet", Net.Explain(new HttpRequestException("x")).Contains("internet"));

        await Case("restant van een vorige keer", new Offer());
        File.WriteAllText(s_zip + ".download", "half");
        File.WriteAllText(s_exe + ".download", "half");
        SelfUpdate.CleanLeftovers(s_zip);
        Check("opgeruimd", NoLeftovers());
        Untouched();

        Console.WriteLine("tekst van de release");
        Check("leeg", SelfUpdate.PlainNotes(null) == "" && SelfUpdate.PlainNotes(" \r\n---\n") == "");
        Check("opmaak weg", SelfUpdate.PlainNotes("## Nieuw\r\n\r\n- **Vet** en `code`\n* [link](http://x.y/z) <b>html</b>\n<!-- weg\nook -->1.5 * 2")
            == "Nieuw\n• Vet en code\n• link html\n1.5 * 2");
        Check("kleiner dan en groter dan blijven staan", SelfUpdate.PlainNotes("Ping < 50 ms\nKaart\nwas > 200 ms") == "Ping < 50 ms\nKaart\nwas > 200 ms");
        var lines = SelfUpdate.PlainNotes(string.Join("\n", Enumerable.Repeat(new string('a', 500), 50))).Split('\n');
        Check("hoogstens 6 regels van 90 tekens en \"…\"", lines.Length == 7 && lines.Take(6).All(l => l.Length == 90 && l.EndsWith('…')) && lines[6] == "…");
        info = await Case("tekst komt mee", new Offer { Body = "# Kop\n- punt" });
        Check("in het aanbod", info.Notes == "Kop\n• punt");
    }

    const string V11 = "v1.1-nl.10.1", V12 = "v1.2-nl.11.1", V13 = "v1.3-nl.12.1", V14 = "v1.4-nl.13.1", V714 = "v1.0.0-rc.5-nl.7.14";

    /// <summary>Gewone versienamen (V1.1) naast de oude (v1.0.0-rc.5-nl.7.14).</summary>
    static async Task NamesAsync()
    {
        Console.WriteLine("versienamen");
        foreach (var (name, shown) in new[] { (V14, "V1.4"), (V13, "V1.3"), (V12, "V1.2"), (V11, "V1.1"), ("v1.1", "V1.1"), ("v1.1.0", "V1.1"), ("V1.2.3", "V1.2.3"), ("v1.10-nl.10.10", "V1.10"), (V714, "V0.7.14"),
            ("v1.0.0-rc.5-nl.6", "V0.6"), ("v1.0.0-rc.5-nl.7.11.1", "V0.7.11.1"), ("local", "local"), ("v1.0.0-rc.5", "v1.0.0-rc.5"), ("", ""), (null, null) })
            Check($"{name ?? "null"} heet {shown ?? "null"}", SelfUpdate.Show(name) == shown);
        Check("launcher 1.1.0.0 heet V1.1", SelfUpdate.Show(new Version(1, 1, 0, 0)) == "V1.1" && SelfUpdate.Show(new Version(0, 99, 4, 0)) == "V0.99.4");
        var order = new[] { "v1.0.0-rc.5-nl.6", OldMod, "v1.0.0-rc.5-nl.7.10", V714, "v1.0.0-rc.5-nl.99.9", V11, "v1.1.1", V12, "v1.2.1-nl.11.1.1", V13, V14, "v1.10", "v2.0" };
        Check("volgorde", Enumerable.Range(0, order.Length).All(i => Enumerable.Range(0, order.Length).All(j => SelfUpdate.IsNewerMod(order[i], order[j]) == i > j)));
        Check("met en zonder staart is gelijk", !SelfUpdate.IsNewerMod("v1.1", V11) && !SelfUpdate.IsNewerMod(V11, "v1.1.0")
            && PartnerMod.Compare("v1.1", V11) == PartnerMod.Diff.Same && PartnerMod.Compare(V714, V11) == PartnerMod.Diff.MineOlder && PartnerMod.Compare(V11, V714) == PartnerMod.Diff.TheirsOlder);
        Check("deze launcher heet V1.4 en hoort bij V1.4", File.ReadAllText(Path.Combine(ProjectDir(), "..", "launcher", "BotwCoopLauncher.csproj")).Contains("<Version>1.4.0</Version>") && SelfUpdate.Show(new Version(1, 4, 0, 0)) == "V1.4" && SelfUpdate.Show(V14) == "V1.4");
        Check("naam past in het bericht aan de server", PartnerMod.IsVersion(V11) && PartnerMod.IsVersion(V12) && PartnerMod.IsVersion(V13) && PartnerMod.IsVersion(V14));
        Check("launcher 1.1.0 is nieuwer dan 0.99.4 en niet nieuwer dan zichzelf", Version.Parse("1.1.0") > new Version(0, 99, 4, 0) && !(Version.Parse("1.1.0") > new Version(1, 1, 0, 0)));

        // Zo vergelijken de launchers van nl.7.11 en nl.7.14 (niet aanpassen: die staan bij spelers).
        static Version Old(string x)
        {
            var m = System.Text.RegularExpressions.Regex.Match(x, @"-nl\.(\d+(?:\.\d+){0,3})");
            return m.Success ? Version.Parse(m.Groups[1].Value.Contains('.') ? m.Groups[1].Value : m.Groups[1].Value + ".0") : null;
        }
        Check("oude launchers vinden V1.1 nieuwer dan nl.7.14, en V1.2, V1.3 en V1.4 telkens nieuwer", Old(V11) > Old(V714) && Old(V12) > Old(V11) && Old("v1.2.1-nl.11.1.1") > Old(V12) && Old(V13) > Old("v1.2.1-nl.11.1.1") && Old(V14) > Old(V13) && Old("v1.1") == null);

        var info = await Case("V1.1 aanbieden aan nl.7.14", new Offer { Mod = V11, Zip = MakeZip(V11), Launcher = Setup.LauncherVersion.ToString(3) });
        info = await Latest(V714);
        Check("mod wel, eigen launcher niet nog eens", info is { NewerMod: true, NewerLauncher: false });
        Check("bijgewerkt", await SelfUpdate.UpdateModAsync(info, s_zip, null) == V11 && Setup.ZipVersion(s_zip) == V11);
        Check("daarna niets meer", await Latest(V11) is { NewerMod: false, NewerLauncher: false });

        // Bewaarde versies: van oud naar nieuw, en terug te zetten.
        var s = new Settings();
        File.WriteAllBytes(s_zip, MakeZip(V714));
        Setup.RememberInstalledZip(s, s_zip, V714);
        s.InstalledVersion = V714;
        File.WriteAllBytes(s_zip, MakeZip(V11));
        Setup.RememberInstalledZip(s, s_zip, V11);
        s.InstalledVersion = V11;
        Check("vorige versie bewaard met de oude naam", s.PreviousVersion == V714 && Setup.CanRollback(s) && Setup.ZipVersion(s.PreviousModZip) == V714);
        Setup.RememberInstalledZip(s, s.PreviousModZip, V714);   // dit doet terugzetten
        Check("terug naar de oude: de nieuwe blijft bewaard", s.PreviousVersion == V11 && Setup.ZipVersion(s.PreviousModZip) == V11 && Setup.ZipVersion(s.InstalledModZip) == V714);
    }

    /// <summary>Kort online kijken bij « Spelen »: nooit ophouden, en alleen als het nodig is.</summary>
    static async Task WhenPlayingAsync()
    {
        var limit = TimeSpan.FromSeconds(1);
        await Case("bij Spelen: er is iets nieuws", new Offer());
        Check("gevonden", await SelfUpdate.QuickLatestAsync(OldMod, TimeSpan.FromSeconds(8)) is { NewerMod: true, NewerLauncher: true });
        await Case("bij Spelen: GitHub geeft een fout", new Offer { ApiStatus = 503 });
        Check("geen fout, gewoon spelen", await SelfUpdate.QuickLatestAsync(OldMod, limit) == null);
        await Case("bij Spelen: GitHub is traag", new Offer { Send = (_, data, stream) => { Thread.Sleep(5000); stream.Write(data); } });
        var clock = System.Diagnostics.Stopwatch.StartNew();
        Check("wacht niet langer dan de grens", await SelfUpdate.QuickLatestAsync(OldMod, limit) == null && clock.Elapsed < TimeSpan.FromSeconds(3));
        var now = new DateTime(2026, 1, 1, 12, 0, 0);
        Check("alleen als de vorige keer lang genoeg geleden is", SelfUpdate.CheckDue(default, now) && SelfUpdate.CheckDue(now.AddMinutes(-6), now)
            && !SelfUpdate.CheckDue(now.AddMinutes(-2), now) && SelfUpdate.CheckDue(now.AddHours(1), now));
        var o = new Setup.Options { Settings = new Settings { InstalledVersion = V714 }, LocalModZip = s_zip };
        File.WriteAllBytes(s_zip, MakeZip(V11));
        Check("andere versie klaar: bijwerken", Setup.NeedsUpdate(o));
        o.Settings.HoldVersion = true;
        Check("teruggezet: niet bijwerken", !Setup.NeedsUpdate(o));
        o.Settings = new Settings { InstalledVersion = V11 };
        Check("zelfde versie: niet bijwerken", !Setup.NeedsUpdate(o));
        var kept = s_zip + ".bewaard";
        File.Copy(s_zip, kept, true);
        o.Settings.InstalledModZip = kept;
        Check("zelfde versie en zelfde inhoud: niet bijwerken", !Setup.NeedsUpdate(o));
        File.AppendAllText(kept, "x");
        Check("zelfde versie, andere inhoud: bijwerken", Setup.ZipVersion(kept) == V11 && Setup.NeedsUpdate(o));
        o.Settings.HoldVersion = true;
        Check("andere inhoud, maar teruggezet: niet bijwerken", !Setup.NeedsUpdate(o));
        File.Delete(kept);
    }

    /// <summary>Alleen de exe gedownload: het modarchief ontbreekt en wordt zelf opgehaald.</summary>
    static async Task MissingModAsync()
    {
        Task<string> Fetch(string installed = "", string zip = null) => SelfUpdate.FetchMissingModAsync(zip ?? s_zip, installed, null);
        async Task Only(string name, Offer offer)
        {
            await Case("alleen de exe: " + name, offer);
            File.Delete(s_zip);
        }
        void Nothing() => Check("geen (half) archief achtergelaten", !File.Exists(s_zip) && !File.Exists(s_zip + ".oud") && NoLeftovers());
        async Task Says(string what, string part, Func<Task> work)
        {
            try { await work(); Check(what, false); }
            catch (InvalidOperationException e) { Check(what, e.Message.Contains(part)); }
        }

        await Only("ophalen", new Offer());
        Check("archief staat er en klopt", await Fetch() == NewMod && Setup.ZipVersion(s_zip) == NewMod && NoLeftovers());

        await Only("de API van GitHub doet het niet", new Offer { ApiStatus = 403, Files = true });
        Check("toch opgehaald", await Fetch() == NewMod && Setup.ZipVersion(s_zip) == NewMod);

        await Only("geen internet", new Offer { ApiStatus = 503 });
        await Refuses<HttpRequestException>("mod", () => Fetch());
        Nothing();

        await Only("verkeerde inhoud", new Offer());
        s_offer.Broken = 9;
        await Refuses<IOException>("mod", () => Fetch());
        Nothing();

        await Only("controlegetallen spreken elkaar tegen", new Offer { LieInDigest = true });
        await Says("geweigerd met uitleg", "SHA-256", () => Fetch());
        Nothing();

        await Only("mod online te oud voor deze launcher", new Offer());
        var min = SelfUpdate.MinMod;
        SelfUpdate.MinMod = "v1.0.0-rc.5-nl.7.10";
        await Says("geweigerd met uitleg", "V0.7.10", () => Fetch());
        Check("ook niet als gewone update aangeboden", await Latest(OldMod) is { NewerMod: false, TooOld: true });
        SelfUpdate.MinMod = NewMod;
        Check("precies de oudste die mag: wel", await Fetch() == NewMod);
        SelfUpdate.MinMod = min;
        File.Delete(s_zip);
        await Says("ouder dan wat er al staat: niet terug", "V0.7.12", () => Fetch("v1.0.0-rc.5-nl.7.12"));
        Nothing();

        await Only("gestart vanuit een zipprogramma", new Offer());
        var inZip = Path.Combine(SelfUpdate.TempFolder, "Temp1_x.zip", "botw-coop-mod-nl.zip");
        Directory.CreateDirectory(Path.GetDirectoryName(inZip)!);
        await Says("uitleg: eerst in een gewone map zetten", "zipbestand", () => Fetch(zip: inZip));
        Check("niets gedownload", Directory.GetFiles(Path.GetDirectoryName(inZip)!).Length == 0);

        Console.WriteLine("alleen de exe: map waar je niet mag schrijven");
        Directory.CreateDirectory(s_zip + ".download");   // hetzelfde effect: het bestand kan niet gemaakt worden
        await Says("uitleg met de map erbij", s_dir, () => Fetch());
        Directory.Delete(s_zip + ".download");
        Check("daarna kan het wel", SelfUpdate.FolderProblem(s_zip) == null && NoLeftovers());

        Console.WriteLine("wanneer het archief nodig is om te spelen");
        var data = Path.Combine(s_dir, "nepdata");
        var o = new Setup.Options { Settings = new Settings { Host = false }, DataDirOverride = data, LocalModZip = s_zip };
        Check("nog niets geïnstalleerd: ja", Setup.NeedsArchive(o));
        o.Settings.InstalledVersion = NewMod;
        Check("mod weg uit de emulator: ja", Setup.NeedsArchive(o));
        var exefs = Path.Combine(Setup.ModTarget(data), "exefs");
        Directory.CreateDirectory(exefs);
        File.WriteAllText(Path.Combine(exefs, "subsdk9"), "nep");
        Check("mod staat goed: nee", !Setup.NeedsArchive(o));
        o.Settings.InstallPending = true;
        Check("installatie afgebroken: ja", Setup.NeedsArchive(o));
        File.WriteAllBytes(s_zip, MakeZip(OldMod));
        Check("zip met de hand ernaast gezet: nee", !Setup.NeedsArchive(o));
    }

    /// <summary>Zet de oude mod en launcher klaar en vraagt de nep-release op.</summary>
    static async Task<SelfUpdate.Info> Case(string name, Offer offer)
    {
        Console.WriteLine(name);
        foreach (var file in Directory.GetFiles(s_dir))
            File.Delete(file);
        File.WriteAllBytes(s_zip, MakeZip(OldMod));
        File.WriteAllText(s_exe, OldExe);
        s_offer = offer;
        return await Latest(OldMod);
    }

    static async Task<SelfUpdate.Info> Latest(string mod)
    {
        try { return await SelfUpdate.LatestAsync(mod); }
        catch (Exception e) { s_error = e; return null; }
    }

    static Exception s_error;

    static async Task RefusesBoth<T>(SelfUpdate.Info info) where T : Exception
    {
        await Refuses<T>("mod", () => SelfUpdate.UpdateModAsync(info, s_zip, null));
        await Refuses<T>("launcher", () => SelfUpdate.UpdateLauncherAsync(info, null));
        Untouched();
    }

    static async Task Refuses<T>(string what, Func<Task> update) where T : Exception
    {
        try
        {
            await update();
            Check(what + " geweigerd", false);
        }
        catch (Exception e)
        {
            Check($"{what} geweigerd ({e.GetType().Name})", e is T);
        }
    }

    static void Untouched() => Check("oude bestanden heel, geen halve downloads",
        Setup.ZipVersion(s_zip) == OldMod && File.ReadAllText(s_exe) == OldExe && NoLeftovers());

    static bool NoLeftovers() => Directory.GetFiles(s_dir, "*.download").Length == 0;

    static void Check(string what, bool ok)
    {
        Console.WriteLine((ok ? "  OK   " : "  FOUT ") + what);
        if (ok) s_ok++; else s_bad++;
    }

    static byte[] MakeZip(string version)
    {
        using var ms = new MemoryStream();
        using (var zip = new ZipArchive(ms, ZipArchiveMode.Create, true))
        using (var w = new StreamWriter(zip.CreateEntry("VERSION").Open()))
            w.Write(version);
        return ms.ToArray();
    }

    static string Sha(byte[] data) => Convert.ToHexString(SHA256.HashData(data));

    static void Serve(TcpListener server, string root)
    {
        while (true)
        {
            TcpClient client;
            try { client = server.AcceptTcpClient(); }
            catch (Exception) { return; }   // test klaar
            // Eigen draad: een slapend antwoord houdt dan geen andere verbinding op.
            var thread = new Thread(() =>
            {
                using (client)
                {
                    try { Answer(client.GetStream(), root); }
                    catch (IOException) { /* de launcher heeft opgehangen */ }
                }
            }) { IsBackground = true };
            thread.Start();
        }
    }

    static void Answer(NetworkStream stream, string root)
    {
        var reader = new StreamReader(stream, Encoding.ASCII, false, 1024, true);
        var url = (reader.ReadLine() ?? "").Split(' ').ElementAtOrDefault(1) ?? "";
        var name = url.Split('/').Last();
        while (!string.IsNullOrEmpty(reader.ReadLine())) { }
        var o = s_offer;
        var infoJson = JsonSerializer.SerializeToUtf8Bytes(new { mod = o.Mod, launcher = o.Launcher, zip_sha256 = Sha(o.Zip), exe_sha256 = Sha(o.Exe) });
        var data = name switch
        {
            "latest" => Latest(o, infoJson, root),
            "update.json" => infoJson,
            "botw-coop-mod-nl.zip" => o.Zip,
            "BotwCoopLauncher.exe" => o.Exe,
            _ => Array.Empty<byte>(),
        };
        var status = name == "latest" ? o.ApiStatus : url.StartsWith("/nieuwste/") && !o.Files ? 404 : 200;
        if (status != 200)
            data = Array.Empty<byte>();
        else if (name is "botw-coop-mod-nl.zip" or "BotwCoopLauncher.exe" && o.Broken-- > 0)
            (data = (byte[])data.Clone())[0] ^= 1;
        stream.Write(Encoding.ASCII.GetBytes($"HTTP/1.1 {status} X\r\nContent-Length: {data.Length}\r\nConnection: close\r\n\r\n"));
        o.Send(name, data, stream);
    }

    static byte[] Latest(Offer o, byte[] infoJson, string root)
    {
        object Asset(string name, byte[] data, bool lie) => new
        {
            name,
            browser_download_url = root + (o.OtherHost ? "elders/" : o.Moved ? "nieuwe-naam/releases/download/" : "depot/releases/download/") + name,
            digest = o.Digests ? "sha256:" + (lie ? new string('0', 64) : Sha(data).ToLowerInvariant()) : null,
        };
        return JsonSerializer.SerializeToUtf8Bytes(new
        {
            tag_name = o.Mod,
            body = o.Body,
            assets = new[]
            {
                Asset("botw-coop-mod-nl.zip", o.Zip, o.LieInDigest), Asset("BotwCoopLauncher.exe", o.Exe, o.LieInExeDigest),
                Asset("update.json", infoJson, o.LieInInfoDigest),
            },
        });
    }
}
