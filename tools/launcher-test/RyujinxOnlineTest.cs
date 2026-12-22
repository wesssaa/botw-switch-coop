using System.IO.Compression;
using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using BotwCoopLauncher;

// Ryujinx bijwerken naar de nieuwste canary (RyujinxOnline.cs) met een nepserver op 127.0.0.1, nep-zips en een nep-Ryujinx
// (een tekstbestand met een versienummer) in de tijdelijke map van de test. De echte Ryujinx wordt niet gelezen of gestart.
static class RyujinxOnlineTest
{
    static readonly string s_platform = RuntimeInformation.OSArchitecture == Architecture.Arm64 ? "win_arm64" : "win_x64";
    static Action<string, bool> s_check;
    static string s_root, s_old, s_file, s_host;
    static byte[] s_zip;
    // Per proef om te zetten.
    static string s_tag, s_asset, s_assetHost, s_redirect;
    static long? s_size;
    static int s_send, s_scans;
    static bool s_prerelease;
    static readonly List<string> s_requests = new(), s_log = new();

    public static async Task RunAsync(Action<string, bool> check, string dir)
    {
        Console.WriteLine("Ryujinx canary");
        s_check = check;
        foreach (var (url, ok) in new[]
        {
            ("https://git.ryujinx.app/a.zip", true), ("https://ryujinx.app/a.zip", true), ("http://git.ryujinx.app/a.zip", false),
            ("https://git.ryujinx.app.kwaad.example/a.zip", false), ("https://kwaadryujinx.app/a.zip", false),
            ("https://git.ryujinx.app@kwaad.example/a.zip", false), ("https://git.ryujinx.app:8443/a.zip", false), ("ftp://git.ryujinx.app/a.zip", false),
        })
            check($"{(ok ? "wel" : "niet")} van Ryujinx: {url}", RyujinxOnline.IsOfficial(new Uri(url)) == ok);

        var server = new TcpListener(IPAddress.Loopback, 0);
        server.Start();
        s_host = $"http://127.0.0.1:{((IPEndPoint)server.LocalEndpoint).Port}/";
        RyujinxOnline.Host = s_host;
        RyujinxOnline.Allowed = u => u.AbsoluteUri.StartsWith(s_host, StringComparison.Ordinal);
        RyujinxOnline.VersionOf = exe => Version.TryParse(File.ReadAllText(exe), out var v) ? v : new Version(0, 0);
        RyujinxOnline.StallLimit = TimeSpan.FromSeconds(2);
        _ = Task.Run(() => Serve(server));
        s_root = Path.Combine(dir, "ryu");
        RyujinxOnline.Programs = Path.Combine(s_root, "Programs");
        try
        {
            await Cases();
        }
        finally
        {
            server.Stop();
        }
    }

    /// <summary>Eén keer echt: de nieuwste canary van git.ryujinx.app in een eigen map, met de code van de launcher. Start niets.</summary>
    public static async Task<int> RealAsync(string dir)
    {
        Settings.WorkDirOverride = Path.Combine(dir, "werk");
        RyujinxOnline.Host = "https://git.ryujinx.app/";
        RyujinxOnline.Allowed = RyujinxOnline.IsOfficial;
        RyujinxOnline.VersionOf = RyujinxLocator.VersionOf;
        RyujinxOnline.Running = _ => false;
        RyujinxOnline.Scan = RyujinxOnline.DefenderScan;
        RyujinxOnline.Programs = Path.Combine(dir, "Programs");
        var release = await RyujinxOnline.LatestAsync("");
        Console.WriteLine($"{release.FileName}  {release.Size} bytes");
        var exe = await RyujinxOnline.InstallAsync(release, "", null, Console.WriteLine, _ => false);
        Console.WriteLine($"{exe}  versie {RyujinxLocator.VersionOf(exe)}");
        return 0;
    }

    static async Task Cases()
    {
        Reset();
        var release = await Latest(s_old);
        s_check("nieuwere canary gevonden vanaf een oude versie", release is { Version: var v, Current: var c } && v == new Version(1, 4, 18, 0) && c == new Version(1, 3, 3, 0));
        var exe = await RyujinxOnline.InstallAsync(release, s_old, null, s_log.Add, Ask);
        s_check("nieuwe map naast de oude", exe == Path.Combine(s_root, $"ryujinx-canary-1.4.18-{s_platform}", "publish", "Ryujinx.exe") && File.ReadAllText(exe) == "1.4.18.0");
        s_check("oude Ryujinx staat er nog", File.ReadAllText(s_old) == "1.3.3.0");
        s_check("SHA-256 in het logboek, een keer gescand", s_log.Any(x => x.EndsWith(Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(s_zip)))) && s_scans == 1);
        s_check("download opgeruimd", !Directory.Exists(Path.Combine(Settings.WorkDir, "ryujinx-download")));
        s_check("alleen een algemene User-Agent, geen cookies of naam van de pc", s_requests.Count == 2 && s_requests.All(r => r.Contains("User-Agent: BotwCoopLauncher/1.0\n")
            && !r.Contains("Cookie", StringComparison.OrdinalIgnoreCase) && !r.Contains(Environment.UserName, StringComparison.OrdinalIgnoreCase) && !r.Contains(Environment.MachineName, StringComparison.OrdinalIgnoreCase)));
        s_check("bestaande map blijft heel, nieuwe naam", await RyujinxOnline.InstallAsync(release, s_old, null, s_log.Add, Ask) is var again && again.Contains(s_platform + "-2") && File.Exists(exe));

        Reset();
        s_redirect = s_host + "elders.zip";
        s_check("omleiding binnen Ryujinx mag", File.Exists(await RyujinxOnline.InstallAsync(await Latest(s_old), s_old, null, s_log.Add, Ask)));

        foreach (var (what, current) in new[] { ("zelfde versie", "1.4.18.0"), ("al nieuwer", "1.5.0.0") })
        {
            Reset();
            File.WriteAllText(s_old, current);
            s_check(what + ": niets aangeboden", await Latest(s_old) == null);
        }
        Reset();
        File.WriteAllText(s_old, "eigen build");
        s_check("onleesbare versie: wel aangeboden, als 0.0", await Latest(s_old) is { Current: { Major: 0, Minor: 0 } });
        await NothingOffered("prerelease", () => s_prerelease = true);
        await NothingOffered("vreemd versienummer", () => s_tag = "1.4.18/../x");
        await NothingOffered("geen bestand voor deze pc", () => s_asset = "ryujinx-canary-1.4.18-linux_x64.tar.gz");
        await NothingOffered("bestand op een andere host", () => s_assetHost = "https://kwaad.example/");
        await NothingOffered("bestand te groot", () => s_size = 1L << 40);
        s_check("Eden: niets aangeboden", await Latest(Path.Combine(s_root, "eden.exe")) == null);

        await Refused("omleiding naar een andere host", () => s_redirect = "https://kwaad.example/x.zip");
        await Refused("eindeloos omgeleid", () => s_redirect = "zelf");
        await Refused("grootte klopt niet (te klein)", () => s_size = s_zip.Length + 1);
        await Refused("grootte klopt niet (te groot)", () => s_size = s_zip.Length - 1);
        await Refused("download breekt af", () => s_send = s_zip.Length / 2);
        await Refused("download staat stil", () => s_send = -1);
        await Refused("Defender vindt iets of kan niet scannen", () => RyujinxOnline.Scan = _ => new(false, "code 2: nep"));
        s_check("... en dat staat in het logboek", s_log.Contains("Defender: code 2: nep"));
        s_check("... zonder iets te vragen", s_asked == null);
        await Refused("Defender vindt iets, ook met een andere virusscanner", () =>
        {
            s_answer = true;
            RyujinxOnline.Scan = _ => RyujinxOnline.CouldNotScan("code 2: found 1 threats", false, "Andere Scanner");
        });
        s_check("... zonder iets te vragen", s_asked == null);
        s_check("Defender draait: nooit een vraag", RyujinxOnline.CouldNotScan("code 2: fout", true, "Andere Scanner").Other == null);
        s_check("geen andere virusscanner actief: nooit een vraag", RyujinxOnline.CouldNotScan("code 2: fout", false, null).Other == null);
        foreach (var answer in new[] { false, true })
        {
            Reset();
            s_answer = answer;
            RyujinxOnline.Scan = _ => RyujinxOnline.CouldNotScan("code 2: Failed with hr = 0x800106ba", false, "Andere Scanner");
            var before = Tree();
            var got = await RyujinxOnline.InstallAsync(await Latest(s_old), s_old, null, s_log.Add, Ask);
            s_check($"Defender uit door een andere virusscanner, antwoord {(answer ? "Ja: geïnstalleerd" : "Nee: niets veranderd")}",
                s_asked == "Andere Scanner" && (answer ? File.Exists(got) : got == null && Tree() == before) && !Directory.Exists(Path.Combine(Settings.WorkDir, "ryujinx-download")));
        }
        var known = RyujinxOnline.Antivirus();
        Console.WriteLine("  (Windows meldt: " + string.Join(", ", known.Select(x => $"{x.Name} {(x.On ? "aan" : "uit")}")) + ")");
        s_check("lijst van virusscanners is te lezen", known.Count > 0);
        await Refused("kapotte zip", () => s_zip = Encoding.ASCII.GetBytes("dit is geen zip"));
        await Refused("halve zip", () => s_zip = s_zip[..(s_zip.Length / 2)]);
        foreach (var bad in new[] { "../kwaad.txt", "publish/../../kwaad.txt", "..\\kwaad.txt", "C:/kwaad.txt", "/kwaad.txt", "publish/a.txt:kwaad", "publish/.. /kwaad.txt" })
            await Refused("onveilig pad " + bad, () => s_zip = Zip(("publish/Ryujinx.exe", "1.4.18.0"), (bad, "x")));
        await Refused("andere versie in de zip", () => s_zip = Zip(("publish/Ryujinx.exe", "1.4.17.0")));
        await Refused("geen Ryujinx.exe in de zip", () => s_zip = Zip(("publish/iets.txt", "x")));
        await Refused("map portable in de zip", () => s_zip = Zip(("publish/Ryujinx.exe", "1.4.18.0"), ("publish/portable/x", "x")));
        await Refused("Ryujinx staat open", () => RyujinxOnline.Running = _ => true);
        s_check("... en er is niets gedownload", s_requests.Count == 1);
        Reset();
        s_broken = 2;
        s_check("twee keer afgebroken, derde keer goed", File.Exists(await RyujinxOnline.InstallAsync(await Latest(s_old), s_old, null, s_log.Add, Ask)) && s_log.Count(x => x.Contains("Poging")) == 2);

        // Nog helemaal geen Ryujinx: leeg pad, of een pad dat niet meer bestaat.
        foreach (var none in new[] { "", null, Path.Combine(s_root, "weg", "Ryujinx.exe") })
        {
            Reset();
            var first = await Latest(none);
            s_check($"geen Ryujinx ({none ?? "null"}): opgehaald in de programmamap", first is { Current: { Major: 0, Minor: 0 } }
                && await RyujinxOnline.InstallAsync(first, none, null, s_log.Add, Ask) == Path.Combine(RyujinxOnline.Programs, $"ryujinx-canary-1.4.18-{s_platform}", "publish", "Ryujinx.exe"));
        }
        Reset();
        s_down = true;
        s_check("server onbereikbaar: een fout met uitleg, geen stilte", await Latest(s_old) == null && s_error is HttpRequestException && Net.Explain(s_error).Contains("503"));

        Reset();
        s_html = true;
        s_check("webpagina in plaats van gegevens: duidelijke melding", await Latest(s_old) == null && s_error is InvalidDataException && s_error.Message.Contains("webpagina"));

        // Map portable: alleen het programma vervangen.
        Reset();
        var home = Path.GetDirectoryName(s_old);
        var save = Path.Combine(home, "portable", "bis", "user", "save", "1");
        Directory.CreateDirectory(Path.GetDirectoryName(save));
        File.WriteAllText(save, "nep-save");
        File.WriteAllText(Path.Combine(home, "eigen.txt"), "blijft");
        File.WriteAllText(Path.Combine(home, "LICENSE.txt"), "oud");
        var savedAt = File.GetLastWriteTimeUtc(save);
        using (File.Open(Path.Combine(home, "portable", "bis", "user", "save", "1"), FileMode.Open, FileAccess.Read, FileShare.None))   // op slot: aanraken zou falen
            exe = await RyujinxOnline.InstallAsync(await Latest(s_old), s_old, null, s_log.Add, Ask);
        s_check("portable: nieuwe versie op dezelfde plek", exe == s_old && File.ReadAllText(exe) == "1.4.18.0" && File.ReadAllText(Path.Combine(home, "LICENSE.txt")).StartsWith("xxx"));
        s_check("portable: save en andere bestanden niet aangeraakt", File.ReadAllText(save) == "nep-save" && File.GetLastWriteTimeUtc(save) == savedAt && File.ReadAllText(Path.Combine(home, "eigen.txt")) == "blijft");
        s_check("portable: oude programma bewaard, verder niets extra", File.ReadAllText(Path.Combine(home, "oude-ryujinx-1.3.3.0", "Ryujinx.exe")) == "1.3.3.0" && Directory.GetDirectories(home).Length == 2);
        await Refused("portable, met een programmabestand op slot", () =>
        {
            Directory.CreateDirectory(Path.Combine(home, "portable"));
            s_lock = File.Open(s_old, FileMode.Open, FileAccess.Read, FileShare.Read);
        });
        s_lock.Dispose();

        Reset();
        var zip = Path.Combine(s_root, "los.zip");
        File.WriteAllBytes(zip, s_zip);
        var other = Path.Combine(s_root, "andere plek");
        s_check("mag het niet naast de oude, dan op de tweede plek", RyujinxOnline.Unpack(zip, new Version(1, 4, 18, 0), new[] { zip, other }).StartsWith(other));
    }

    static bool s_answer;
    static string s_asked;
    static bool Ask(string other) { s_asked = other; return s_answer; }

    static Exception s_error;
    static FileStream s_lock;
    static int s_broken;
    static bool s_down, s_html;

    static async Task<RyujinxOnline.Release> Latest(string current)
    {
        try { return await RyujinxOnline.LatestAsync(current); }
        catch (Exception e) { s_error = e; return null; }
    }

    static void Reset()
    {
        (s_broken, s_down, s_html) = (0, false, false);
        if (Directory.Exists(s_root))
            Directory.Delete(s_root, true);
        s_old = Path.Combine(s_root, "ryujinx-1.3.3-win_x64", "publish", "Ryujinx.exe");
        Directory.CreateDirectory(Path.GetDirectoryName(s_old));
        File.WriteAllText(s_old, "1.3.3.0");
        File.WriteAllText(Path.Combine(s_root, "eden.exe"), "1.0.0.0");
        s_zip = Zip(("publish/", null), ("publish/LICENSE.txt", new string('x', 5000)), ("publish/Ryujinx.exe", "1.4.18.0"));
        s_tag = "1.4.18";
        s_file = s_asset = $"ryujinx-canary-1.4.18-{s_platform}.zip";
        s_assetHost = s_host;
        (s_size, s_redirect, s_send, s_scans, s_prerelease) = (null, null, 0, 0, false);
        RyujinxOnline.Scan = _ => { s_scans++; return new(true, ""); };
        (s_answer, s_asked) = (false, null);
        RyujinxOnline.Running = _ => false;
        lock (s_requests)
            s_requests.Clear();
        s_log.Clear();
    }

    static async Task NothingOffered(string what, Action change)
    {
        Reset();
        change();
        s_check(what + ": niets aangeboden", await Latest(s_old) == null);
    }

    /// <summary>Wel aangeboden, maar bij het installeren geweigerd, zonder iets achter te laten.</summary>
    static async Task Refused(string what, Action change)
    {
        Reset();
        change();
        var before = Tree();
        var release = await Latest(s_old);
        string error = null;
        try { await RyujinxOnline.InstallAsync(release, s_old, null, s_log.Add, Ask); }
        catch (Exception e) when (release != null) { error = e.GetType().Name; }
        s_check($"{what}: geweigerd ({error}), niets achtergebleven", error != null && Tree() == before && !Directory.Exists(Path.Combine(Settings.WorkDir, "ryujinx-download"))
            && !File.Exists(@"C:\kwaad.txt"));
    }

    static string Tree() => string.Join("|", Directory.GetFileSystemEntries(Path.GetDirectoryName(s_root), "*", SearchOption.AllDirectories)
        .Where(x => !x.StartsWith(Settings.WorkDir)).Order());

    static byte[] Zip(params (string Name, string Text)[] files)
    {
        using var ms = new MemoryStream();
        using (var zip = new ZipArchive(ms, ZipArchiveMode.Create, true))
            foreach (var (name, text) in files)
            {
                using var w = new StreamWriter(zip.CreateEntry(name).Open());
                w.Write(text ?? "");
            }
        return ms.ToArray();
    }

    static void Serve(TcpListener server)
    {
        while (true)
        {
            TcpClient client;
            try { client = server.AcceptTcpClient(); }
            catch (Exception) { return; }   // test klaar
            new Thread(() =>
            {
                using (client)
                {
                    try { Answer(client.GetStream()); }
                    catch (IOException) { /* de launcher heeft opgehangen */ }
                }
            }) { IsBackground = true }.Start();
        }
    }

    static void Answer(NetworkStream stream)
    {
        var reader = new StreamReader(stream, Encoding.ASCII, false, 1024, true);
        var request = new StringBuilder();
        for (string line; !string.IsNullOrEmpty(line = reader.ReadLine());)
            request.Append(line).Append('\n');
        var path = request.ToString().Split(' ').ElementAtOrDefault(1) ?? "";
        lock (s_requests)
            s_requests.Add(request.ToString());
        void Head(string status, long length, string extra = "") =>
            stream.Write(Encoding.ASCII.GetBytes($"HTTP/1.1 {status}\r\nContent-Length: {length}\r\nConnection: close\r\n{extra}\r\n"));
        if (s_down)
        {
            Head("503 X", 0);
        }
        else if (s_html)
        {
            var page = Encoding.ASCII.GetBytes("<!doctype html><title>Even controleren</title>");
            Head("200 OK", page.Length);
            stream.Write(page);
        }
        else if (path == "/api/v1/repos/Ryubing/Canary/releases/latest")
        {
            var json = JsonSerializer.SerializeToUtf8Bytes(new
            {
                tag_name = s_tag, draft = false, prerelease = s_prerelease,
                assets = new[] { new { name = s_asset, size = s_size ?? s_zip.Length, browser_download_url = $"{s_assetHost}Ryubing/Canary/releases/download/{s_tag}/{s_asset}" } },
            });
            Head("200 OK", json.Length);
            stream.Write(json);
        }
        else if (s_redirect != null && path != "/elders.zip")
        {
            Head("302 Found", 0, $"Location: {(s_redirect == "zelf" ? path : s_redirect)}\r\n");
        }
        else if (path == "/elders.zip" || path == $"/Ryubing/Canary/releases/download/{s_tag}/{s_file}")
        {
            Head("200 OK", s_zip.Length);
            stream.Write(s_zip, 0, s_broken-- > 0 ? 10 : s_send == 0 ? s_zip.Length : s_send < 0 ? s_zip.Length / 2 : s_send);
            stream.Flush();
            if (s_send < 0)
                Thread.Sleep(5000);
        }
        else
        {
            Head("404 Not Found", 0);
        }
    }
}
