using System.Diagnostics;
using System.IO.Compression;
using System.Net.Http.Headers;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace BotwCoopLauncher;

/// <summary>
/// Zoekt online de nieuwste canary van Ryujinx en zet die, alleen na een Ja van de speler, klaar. De Ryubing-builds staan
/// niet op GitHub maar op hun eigen Forgejo-server git.ryujinx.app, canary in Ryubing/Canary. Canary wordt ook aangeboden
/// aan wie nu stable of een oude versie heeft, en aan wie nog geen Ryujinx heeft. Na de Ja (MainForm.OfferOnlineRyujinx) doet <see cref="InstallAsync"/>:
/// - ryujinx-canary-versie-win_x64.zip (of win_arm64) downloaden, alleen via https van ryujinx.app, ook na omleidingen;
/// - grootte vergelijken met de API en de SHA-256 in het logboek zetten (de server geeft zelf geen SHA-256 om mee te vergelijken);
/// - Windows Defender laten scannen: vindt die iets, dan wordt er nooit iets geïnstalleerd. Staat Defender uit omdat er een andere
///   virusscanner actief is, dan beslist de speler (Ja/Nee, standaard Nee); kan hij om een andere reden niet scannen, dan niets;
/// - uitpakken in een nieuwe map naast de oude Ryujinx. De oude blijft staan. Sleutels, firmware, profielen en saves staan
///   in %APPDATA%\Ryujinx en gelden dus meteen ook voor de nieuwe.
/// Heeft de huidige Ryujinx een map "portable" (saves en profielen naast Ryujinx.exe), dan worden alleen de programmabestanden
/// ernaast vervangen (<see cref="ReplaceProgram"/>); de oude gaan naar een map "oude-ryujinx-versie". De map portable zelf
/// wordt niet aangeraakt: saves worden nooit gekopieerd of verplaatst. De launcher opent nooit een downloadpagina.
/// Geen persoonlijke gegevens in de requests (alleen een algemene User-Agent).
/// </summary>
static class RyujinxOnline
{
    /// <summary>Nieuwere canary dan de huidige Ryujinx (<paramref name="Current"/> 0.0 = onleesbare versie of nog geen Ryujinx).</summary>
    public sealed record Release(Version Version, Version Current, string FileName, string Url, long Size);

    /// <summary>
    /// <paramref name="Other"/>: naam van de andere, actieve virusscanner waardoor Defender niet kon kijken; null als Defender wel
    /// gekeken heeft of om een andere reden niet kon scannen.
    /// </summary>
    public sealed record ScanResult(bool Clean, string Output, string Other = null);

    const string Repo = "Ryubing/Canary";
    /// <summary>Ruim boven de echte grootte (38 MB, uitgepakt 105 MB); beschermt de schijf tegen een verkeerd bestand.</summary>
    const long MaxZip = 500L << 20, MaxUnpacked = 2L << 30;

#if UPDATE_TEST
    // Alleen in tools/launcher-test (nepserver op 127.0.0.1); de gewone build kent deze velden niet.
    public static string Host;
    public static Func<Uri, bool> Allowed;
    public static Func<string, Version> VersionOf;
    public static Func<string, bool> Running;
    public static Func<string, ScanResult> Scan;
    public static TimeSpan StallLimit = TimeSpan.FromSeconds(60);
    public static string Programs;
    const int RenameWait = 10;
#else
    const string Host = "https://git.ryujinx.app/";
    static bool Allowed(Uri url) => IsOfficial(url);
    static Version VersionOf(string exe) => RyujinxLocator.VersionOf(exe);
    static bool Running(string exe) => RyujinxProfiles.RyujinxRunning(exe);
    static ScanResult Scan(string path) => DefenderScan(path);
    /// <summary>Zo lang mag een download stilstaan; daarna een fout.</summary>
    static readonly TimeSpan StallLimit = TimeSpan.FromSeconds(60);
    static string Programs => Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Programs");
    const int RenameWait = 500;
#endif

    /// <summary>Alleen https op de servers van Ryujinx zelf (ryujinx.app en wat eronder valt).</summary>
    public static bool IsOfficial(Uri url) => url.Scheme == Uri.UriSchemeHttps && url.IsDefaultPort && url.UserInfo.Length == 0
        && (url.IdnHost.Equals("ryujinx.app", StringComparison.OrdinalIgnoreCase) || url.IdnHost.EndsWith(".ryujinx.app", StringComparison.OrdinalIgnoreCase));

    static string Platform => RuntimeInformation.OSArchitecture switch
    {
        Architecture.X64 => "win_x64",
        Architecture.Arm64 => "win_arm64",
        _ => null,
    };

    /// <summary>GET met omleidingen die elk eerst gecontroleerd worden.</summary>
    static async Task<HttpResponseMessage> GetAsync(HttpClient http, string address)
    {
        var url = new Uri(address);
        for (int hop = 0; hop < 5; hop++)
        {
            if (!Allowed(url))
                throw new InvalidDataException(L.T($"Download geweigerd: {url.Host} is geen server van Ryujinx.", $"Download refused: {url.Host} is not a Ryujinx server."));
            var resp = await http.GetAsync(url, HttpCompletionOption.ResponseHeadersRead).ConfigureAwait(false);
            if ((int)resp.StatusCode is not (301 or 302 or 303 or 307 or 308) || resp.Headers.Location == null)
            {
                try { return resp.EnsureSuccessStatusCode(); }
                catch { resp.Dispose(); throw; }
            }
            url = new Uri(url, resp.Headers.Location);
            resp.Dispose();
        }
        throw new InvalidDataException(L.T("Download geweigerd: te veel omleidingen.", "Download refused: too many redirects."));
    }

    static HttpClient NewHttp(TimeSpan timeout)
    {
        var http = new HttpClient(new HttpClientHandler { AllowAutoRedirect = false, UseCookies = false }) { Timeout = timeout };
        http.DefaultRequestHeaders.UserAgent.Add(new ProductInfoHeaderValue("BotwCoopLauncher", "1.0"));
        return http;
    }

    /// <summary>
    /// De nieuwste canary als die nieuwer is dan de huidige Ryujinx of als er nog geen is (leeg of verdwenen pad). Null: er is
    /// niets nieuwers, of het is Eden. Is de server niet te bereiken of klopt het antwoord niet, dan volgt een fout.
    /// </summary>
    public static async Task<Release> LatestAsync(string current)
    {
        if (Eden.IsEdenExe(current ?? "") || Platform == null)
            return null;
        var cur = File.Exists(current) ? VersionOf(current) : new Version(0, 0);
        using var http = NewHttp(TimeSpan.FromSeconds(8));
        using var resp = await GetAsync(http, Host + $"api/v1/repos/{Repo}/releases/latest").ConfigureAwait(false);
        using var limit = new CancellationTokenSource(TimeSpan.FromSeconds(8));
        var text = await resp.Content.ReadAsStringAsync(limit.Token).ConfigureAwait(false);
        // Een webpagina in plaats van gegevens: de botcontrole van de server (die krijgt een browsernaam als User-Agent, onze
        // eigen naam gewoonlijk niet) of een inlogpagina van een wifinetwerk.
        if (text.TrimStart().StartsWith('<'))
            throw new InvalidDataException(L.T("De server van Ryujinx stuurde een webpagina in plaats van gegevens. Dat is meestal tijdelijk, of je wifi vraagt eerst om in te loggen. Probeer het over een paar minuten opnieuw.",
                "The Ryujinx server sent a web page instead of data. This is usually temporary, or your Wi-Fi asks you to log in first. Try again in a few minutes."));
        try
        {
            using var doc = JsonDocument.Parse(text);
            var root = doc.RootElement;
            foreach (var flag in new[] { "draft", "prerelease" })
                if (root.TryGetProperty(flag, out var f) && f.ValueKind == JsonValueKind.True)
                    return null;
            var tag = root.GetProperty("tag_name").GetString() ?? "";
            if (!Regex.IsMatch(tag, @"\A[0-9]+(\.[0-9]+){1,3}\z") || !Version.TryParse(tag, out var p))
                throw new FormatException();
            var online = new Version(p.Major, p.Minor, Math.Max(p.Build, 0), Math.Max(p.Revision, 0));
            if (online <= cur)
                return null;
            var name = $"ryujinx-canary-{tag}-{Platform}.zip";
            foreach (var a in root.GetProperty("assets").EnumerateArray())
            {
                if (a.GetProperty("name").GetString() != name)
                    continue;
                var url = a.GetProperty("browser_download_url").GetString() ?? "";
                var size = a.GetProperty("size").GetInt64();
                if (url.StartsWith(Host + Repo + "/releases/download/", StringComparison.Ordinal) && size is > 0 and <= MaxZip)
                    return new Release(online, cur, name, url, size);
            }
            throw new FormatException();
        }
        catch (Exception e) when (e is JsonException or FormatException or KeyNotFoundException or InvalidOperationException)
        {
            throw new InvalidDataException(L.T("De server van Ryujinx gaf een antwoord dat de launcher niet vertrouwt of niet begrijpt.",
                "The Ryujinx server gave an answer that the launcher does not trust or understand."), e);
        }
    }

    /// <summary>
    /// Downloadt (bij een storing vanzelf nog twee keer), controleert en pakt de canary uit. Geeft het pad van de nieuwe
    /// Ryujinx.exe; de aanroeper zet de keuze om. Bij een fout blijft er niets achter en werkt de oude nog.
    /// </summary>
    /// <param name="installUnscanned">
    /// Defender staat uit door een andere virusscanner (de naam): toch installeren? Bij Nee gebeurt er niets en is het antwoord null.
    /// </param>
    public static async Task<string> InstallAsync(Release release, string current, Action<int> progress, Action<string> log, Func<string, bool> installUnscanned)
    {
        if (Running(current))
            throw new InvalidOperationException(RyujinxProfiles.AlreadyOpenMessage);
        var dir = Path.Combine(Settings.WorkDir, "ryujinx-download");
        try
        {
            Directory.CreateDirectory(dir);
            var zip = Path.Combine(dir, release.FileName);
            log(L.T($"{release.FileName} downloaden ({release.Size >> 20} MB)…", $"Downloading {release.FileName} ({release.Size >> 20} MB)…"));
            await Net.RetryAsync(async () => { await DownloadAsync(release, zip, progress).ConfigureAwait(false); return true; }, log).ConfigureAwait(false);
            log(L.T("Bron: ", "Source: ") + release.Url);
            log($"SHA-256 {release.FileName}: {SelfUpdate.FileSha256(zip)}");
            log(L.T("Windows Defender scant de download…", "Windows Defender is scanning the download…"));
            var scan = Scan(zip);
            if (!scan.Clean)
                log("Defender: " + scan.Output);
            if (!scan.Clean && scan.Other != null)
            {
                if (!installUnscanned(scan.Other))
                {
                    log(L.T("Niet geïnstalleerd: je koos Nee.", "Not installed: you chose No."));
                    return null;
                }
                log(L.T($"Zonder scan van Defender geïnstalleerd, op jouw keuze ({scan.Other} is actief). Uitpakken…", $"Installing without a Defender scan, as you chose ({scan.Other} is active). Unpacking…"));
            }
            else if (!scan.Clean)
            {
                throw new InvalidDataException(L.T("Windows Defender vond iets in de download of kon hem niet scannen. Er is niets geïnstalleerd. Wat Defender zei, staat in het logboek.",
                    "Windows Defender found something in the download or could not scan it. Nothing was installed. What Defender said is in the log."));
            }
            else
            {
                log(L.T("Windows Defender vond niets. Uitpakken…", "Windows Defender found nothing. Unpacking…"));
            }
            if (!File.Exists(current) || !RyujinxLocator.IsPortable(current))
                return KeepLocalConfig(current, Unpack(zip, release.Version, Parents(current)), log);
            // In de map van Ryujinx zelf uitpakken: dan is vervangen alleen hernoemen, op dezelfde schijf.
            var fresh = Unpack(zip, release.Version, new[] { Path.GetDirectoryName(Path.GetFullPath(current)) });
            return ReplaceProgram(fresh, current, release.Current, log);
        }
        finally
        {
            try { Directory.Delete(dir, true); } catch (Exception) { }
        }
    }

    /// <summary>
    /// Staat er een Config.json naast de oude Ryujinx, dan gebruikt die dat bestand in plaats van dat in de gegevensmap. Zonder
    /// kopie ervan zou de nieuwe Ryujinx met heel andere instellingen beginnen.
    /// </summary>
    static string KeepLocalConfig(string current, string fresh, Action<string> log)
    {
        if (!File.Exists(current) || fresh == null)
            return fresh;
        var own = Path.Combine(Path.GetDirectoryName(Path.GetFullPath(current))!, "Config.json");
        var next = Path.Combine(Path.GetDirectoryName(fresh)!, "Config.json");
        if (File.Exists(own) && !File.Exists(next))
        {
            File.Copy(own, next);
            log(L.T("Je instellingen van Ryujinx zijn meegenomen.", "Your Ryujinx settings were carried over."));
        }
        return fresh;
    }

    static async Task DownloadAsync(Release release, string dest, Action<int> progress)
    {
        try
        {
            using var http = NewHttp(StallLimit);
            using var resp = await GetAsync(http, release.Url).ConfigureAwait(false);
            using var stall = new CancellationTokenSource(StallLimit);
            await using var src = await resp.Content.ReadAsStreamAsync().ConfigureAwait(false);
            await using var dst = File.Create(dest);
            var buf = new byte[81920];
            long done = 0;
            int n;
            while ((n = await src.ReadAsync(buf, stall.Token).ConfigureAwait(false)) > 0)
            {
                stall.CancelAfter(StallLimit);
                if ((done += n) > release.Size)
                    break;
                await dst.WriteAsync(buf.AsMemory(0, n)).ConfigureAwait(false);
                progress?.Invoke((int)(done * 100 / release.Size));
            }
            if (done != release.Size)
                throw new IOException(L.T("Controle mislukt: het gedownloade bestand heeft niet de grootte die de server opgeeft.",
                    "Check failed: the downloaded file does not have the size given by the server."));
        }
        catch (OperationCanceledException)
        {
            throw new IOException(L.T("De download staat stil. Controleer je internet en probeer het opnieuw.",
                "The download has stalled. Check your internet connection and try again."));
        }
    }

    /// <summary>
    /// Waar de nieuwe map mag komen: naast de map van de huidige Ryujinx (...\ryujinx-canary-1.4.8-win_x64\publish\Ryujinx.exe),
    /// en anders, als dat niet mag (Program Files), in de programmamap van de gebruiker. RyujinxLocator zoekt op beide plekken.
    /// </summary>
    static IEnumerable<string> Parents(string current)
    {
        if (File.Exists(current))
        {
            var home = Path.GetDirectoryName(Path.GetFullPath(current));
            if (string.Equals(Path.GetFileName(home), "publish", StringComparison.OrdinalIgnoreCase))
                home = Path.GetDirectoryName(home);
            var parent = Path.GetDirectoryName(home);
            if (!string.IsNullOrEmpty(parent))
                yield return parent;
        }
        yield return Programs;
    }

    /// <summary>
    /// Ryujinx met een map "portable": de nieuwe programmabestanden komen op de plek van de oude, en de oude gaan naar een map
    /// "oude-ryujinx-versie" ernaast. Alleen bestanden die in de nieuwe versie zitten worden verplaatst; portable en al het andere
    /// blijft precies zo staan. Lukt één stap niet, dan gaat alles terug.
    /// </summary>
    static string ReplaceProgram(string fresh, string current, Version old, Action<string> log)
    {
        var source = Path.GetDirectoryName(fresh)!;
        var home = Path.GetDirectoryName(Path.GetFullPath(current))!;
        var name = $"oude-ryujinx-{old}";
        var backup = Path.Combine(home, name);
        for (int i = 2; Directory.Exists(backup) || File.Exists(backup); i++)
            backup = Path.Combine(home, $"{name}-{i}");
        var unpacked = Path.GetFileName(source).Equals("publish", StringComparison.OrdinalIgnoreCase) ? Path.GetDirectoryName(source)! : source;
        var done = new List<(string From, string To)>();
        void Move(string from, string to)
        {
            Rename(from, to);
            done.Add((from, to));
        }
        try
        {
            Directory.CreateDirectory(backup);
            foreach (var entry in Directory.GetFileSystemEntries(source))
            {
                var target = Path.Combine(home, Path.GetFileName(entry));
                if (File.Exists(target) || Directory.Exists(target))
                    Move(target, Path.Combine(backup, Path.GetFileName(entry)));
                Move(entry, target);
            }
            if (!Path.GetFileName(current).Equals(Path.GetFileName(fresh), StringComparison.OrdinalIgnoreCase))
                Move(current, Path.Combine(backup, Path.GetFileName(current)));   // de oude exe had een andere naam
        }
        catch
        {
            for (int i = done.Count - 1; i >= 0; i--)
                Rename(done[i].To, done[i].From);
            Directory.Delete(backup);   // leeg: alles is terug
            throw;
        }
        finally
        {
            try { Directory.Delete(unpacked, true); } catch (Exception) { }
        }
        log(L.T($"De oude programmabestanden staan in {backup}. De map portable is niet aangeraakt.", $"The old program files are in {backup}. The portable folder was not touched."));
        return Path.Combine(home, Path.GetFileName(fresh));
    }

    /// <summary>Verplaatsen op dezelfde schijf; even volhouden als de virusscanner nog in de bestanden kijkt.</summary>
    static void Rename(string from, string to)
    {
        for (int attempt = 0; ; attempt++)
        {
            try
            {
                if (Directory.Exists(from))
                    Directory.Move(from, to);
                else
                    File.Move(from, to);
                return;
            }
            catch (Exception e) when (attempt < 10 && e is (IOException or UnauthorizedAccessException))
            {
                Thread.Sleep(RenameWait);
            }
        }
    }

    /// <summary>Pakt uit in een tijdelijke map en geeft die pas na alle controles haar echte naam. Een bestaande map blijft heel.</summary>
    public static string Unpack(string zip, Version version, IEnumerable<string> parents)
    {
        string half = null, parent = null;
        Exception refused = null;
        foreach (var p in parents)
        {
            try
            {
                half = Path.Combine(p, "botwcoop-" + Guid.NewGuid().ToString("N"));
                Directory.CreateDirectory(half);
                parent = p;
                break;
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException)
            {
                refused = e;
            }
        }
        if (parent == null)
            throw new IOException(L.T("Geen map gevonden waar de nieuwe Ryujinx mag staan.", "No folder found where the new Ryujinx can be placed."), refused);
        try
        {
            Extract(zip, half);
            var exe = new[] { Path.Combine("publish", "Ryujinx.exe"), "Ryujinx.exe" }.FirstOrDefault(x => File.Exists(Path.Combine(half, x)));
            if (exe == null || RyujinxLocator.IsPortable(Path.Combine(half, exe)) || VersionOf(Path.Combine(half, exe)) != version)
                throw new InvalidDataException(L.T("De download bevat niet de verwachte Ryujinx.", "The download does not contain the expected Ryujinx."));
            var name = $"ryujinx-canary-{version.ToString(version.Revision > 0 ? 4 : 3)}-{Platform}";
            var target = Path.Combine(parent, name);
            for (int i = 2; Directory.Exists(target) || File.Exists(target); i++)
                target = Path.Combine(parent, $"{name}-{i}");
            Rename(half, target);
            return Path.Combine(target, exe);
        }
        catch
        {
            try { Directory.Delete(half, true); } catch (Exception) { }
            throw;
        }
    }

    /// <summary>Uitpakken zonder iets buiten <paramref name="dir"/> te schrijven, en met een grens aan de grootte.</summary>
    static void Extract(string zip, string dir)
    {
        var root = Path.GetFullPath(dir) + Path.DirectorySeparatorChar;
        long left = MaxUnpacked;
        var buf = new byte[81920];
        using var archive = ZipFile.OpenRead(zip);
        foreach (var entry in archive.Entries)
        {
            var name = entry.FullName.Replace('\\', '/');
            var parts = name.TrimEnd('/').Split('/');
            var path = Path.GetFullPath(Path.Combine(dir, name));
            if (parts.Any(x => x.Trim(' ', '.').Length == 0 || x.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0)
                || !path.StartsWith(root, StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException(L.T("De download is geweigerd: er zit een bestand in met een onveilig pad.", "The download was refused: it contains a file with an unsafe path."));
            if (name.EndsWith('/'))
            {
                Directory.CreateDirectory(path);
                continue;
            }
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            using var src = entry.Open();
            using var dst = new FileStream(path, FileMode.CreateNew);
            int n;
            while ((n = src.Read(buf)) > 0)
            {
                if ((left -= n) < 0)
                    throw new InvalidDataException(L.T("De download is geweigerd: uitgepakt is hij te groot.", "The download was refused: it is too large when unpacked."));
                dst.Write(buf, 0, n);
            }
        }
    }

    // ----- Windows Defender -----

    static string DefenderExe()
    {
        using var key = Microsoft.Win32.Registry.LocalMachine.OpenSubKey(@"SOFTWARE\Microsoft\Windows Defender");
        return new[] { key?.GetValue("InstallLocation") as string, Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "Windows Defender") }
            .Where(x => !string.IsNullOrEmpty(x)).Select(x => Path.Combine(x, "MpCmdRun.exe")).FirstOrDefault(File.Exists);
    }

    /// <summary>
    /// Laat Defender een bestand scannen. Schoon is alleen code 0; code 2 is iets gevonden of niet kunnen scannen. Dat laatste
    /// geldt alleen als Defender echt niet draait (<see cref="CouldNotScan"/>). -DisableRemediation: ook in de zip kijken en ook als de map
    /// van scannen is uitgesloten.
    /// </summary>
    public static ScanResult DefenderScan(string path)
    {
        try
        {
            var exe = DefenderExe();
            if (exe == null)
                return CouldNotScan(L.T("niet gevonden op deze pc", "not found on this PC"), DefenderRunning(), ActiveAntivirus());
            var start = new ProcessStartInfo(exe) { UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true };
            foreach (var arg in new[] { "-Scan", "-ScanType", "3", "-File", path, "-DisableRemediation" })
                start.ArgumentList.Add(arg);
            using var p = Process.Start(start)!;
            var output = p.StandardOutput.ReadToEndAsync();
            if (!p.WaitForExit(TimeSpan.FromMinutes(5)))
            {
                p.Kill(true);
                return new(false, L.T("de scan duurde te lang", "the scan took too long"));
            }
            var text = Regex.Replace(output.GetAwaiter().GetResult(), @"\s+", " ").Trim();
            if (text.Length > 600)
                text = text[..600] + "…";
            text = $"code {p.ExitCode}: {text}";
            return p.ExitCode == 0 ? new(true, text) : CouldNotScan(text, DefenderRunning(), ActiveAntivirus());
        }
        catch (Exception e)
        {
            return new(false, e.Message);
        }
    }

    /// <summary>
    /// Niet schoon. Alleen als Defender niet draait, niets over een bedreiging zegt en een andere virusscanner actief is, mag de
    /// speler zelf kiezen (Other); bij elke twijfel blijft het een weigering.
    /// </summary>
    public static ScanResult CouldNotScan(string output, bool defenderRunning, string other) =>
        new(false, output, defenderRunning || output.Contains("threat", StringComparison.OrdinalIgnoreCase) || string.IsNullOrWhiteSpace(other) ? null : other.Trim());

    static bool DefenderRunning()
    {
        var engine = Process.GetProcessesByName("MsMpEng");
        foreach (var p in engine)
            p.Dispose();
        return engine.Length > 0;
    }

    /// <summary>Virusscanners die bij Windows Beveiliging zijn aangemeld, en of ze aan staan. Leeg als dat niet te lezen is.</summary>
    public static List<(string Name, bool On)> Antivirus()
    {
        var found = new List<(string, bool)>();
        try
        {
            dynamic locator = Activator.CreateInstance(Type.GetTypeFromProgID("WbemScripting.SWbemLocator", true)!)!;
            foreach (dynamic product in locator.ConnectServer(".", @"root\SecurityCenter2").ExecQuery("SELECT displayName, productState FROM AntiVirusProduct"))
                found.Add(((string)product.displayName, ((int)product.productState & 0xF000) == 0x1000));
        }
        catch (Exception) { /* niet te lezen: dan geen keuze aanbieden */ }
        return found;
    }

    static string ActiveAntivirus() => Antivirus().Where(x => x.On && !x.Name.Contains("Defender", StringComparison.OrdinalIgnoreCase)).Select(x => x.Name).FirstOrDefault();
}
