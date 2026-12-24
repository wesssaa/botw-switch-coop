using System.Diagnostics;
using System.Net.Http.Headers;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace BotwCoopLauncher;

/// <summary>
/// Updates van de Nederlandse versie via GitHub-releases. De launcher kijkt bij het starten naar de nieuwste release
/// van <see cref="Repo"/> en vraagt (Ja/Nee) of hij die mag binnenhalen. Bij Ja:
/// - het modarchief botw-coop-mod-nl.zip naast de launcher wordt vervangen (de oude wordt .oud);
/// - is de launcher zelf nieuwer, dan wordt BotwCoopLauncher.exe vervangen (de oude wordt .oud) en herstart hij.
/// Downloads komen alleen uit de releases van dat ene depot en worden gecontroleerd met de SHA-256 uit update.json. Die
/// moet ook gelijk zijn aan de digest die GitHub zelf bij elk bestand van de release geeft; anders wordt er niets aangeboden.
/// Geeft de API van GitHub geen antwoord (bijvoorbeeld 403: te veel aanvragen vanaf dit adres), dan leest de launcher
/// update.json rechtstreeks uit de nieuwste release. Er gaat nooit een website open.
/// Geen persoonlijke gegevens in de requests (alleen een algemene User-Agent).
/// </summary>
static class SelfUpdate
{
    /// <summary>Depot met de releases (assets: botw-coop-mod-nl.zip, BotwCoopLauncher.exe, update.json). Moet openbaar zijn.</summary>
    public const string Repo = "wesssaa/botw-switch-coop";
    const string ZipAsset = "botw-coop-mod-nl.zip";
    const string ExeAsset = "BotwCoopLauncher.exe";
    const string InfoAsset = "update.json";

    public sealed class Info
    {
        public string Tag = "";
        public string ModVersion = "";
        public Version LauncherVersion;
        public string ZipUrl, ExeUrl, ZipSha, ExeSha;
        /// <summary>Eerste regels van de releasetekst, als platte tekst (<see cref="PlainNotes"/>); leeg = geen tekst.</summary>
        public string Notes = "";
        public bool NewerMod, NewerLauncher;
        /// <summary>De SHA-256 uit update.json en de digest van GitHub spreken elkaar tegen: niets downloaden.</summary>
        public bool Refused;
        /// <summary>De mod van deze release is ouder dan <see cref="MinMod"/>: niet ophalen.</summary>
        public bool TooOld;
    }

    /// <summary>SHA-256 die GitHub zelf bij een bestand van de release geeft ("digest": "sha256:..."), of null.</summary>
    static string Digest(JsonElement asset) =>
        asset.TryGetProperty("digest", out var d) && d.ValueKind == JsonValueKind.String
            && d.GetString().StartsWith("sha256:", StringComparison.OrdinalIgnoreCase) ? d.GetString()[7..] : null;

    static bool Agrees(string digest, string sha) =>
        digest == null || string.IsNullOrWhiteSpace(sha) || digest.Equals(sha.Trim(), StringComparison.OrdinalIgnoreCase);

    static HttpClient NewHttp(TimeSpan timeout)
    {
        var http = new HttpClient { Timeout = timeout };
        http.DefaultRequestHeaders.UserAgent.Add(new ProductInfoHeaderValue("BotwCoopLauncher", Setup.LauncherVersion.ToString()));
        return http;
    }

    /// <summary>
    /// Nummer om mee te vergelijken. "v1.1" en "v1.1.2" geven 1.1.0 en 1.1.2; een staart als "-nl.10.1" telt daar niet mee (die
    /// is er alleen voor launchers tot en met 0.99.4, zie make-release-nl.ps1). De oude namen "v1.0.0-rc.5-nl.7.14" geven
    /// 0.7.14, dus altijd ouder dan 1.1. Iets anders: null.
    /// </summary>
    public static Version Number(string name)
    {
        name = name?.Trim() ?? "";
        static int N(Group g) => g.Success ? int.Parse(g.Value) : 0;
        var m = Regex.Match(name, @"\Av?([1-9]\d{0,3})\.(\d{1,4})(?:\.(\d{1,4}))?(?:-nl\.[\d.]+)?\z", RegexOptions.IgnoreCase);
        if (m.Success)
            return new Version(N(m.Groups[1]), N(m.Groups[2]), N(m.Groups[3]), 0);
        m = Regex.Match(name, @"-nl\.(\d{1,4})(?:\.(\d{1,4}))?(?:\.(\d{1,4}))?");
        return m.Success ? new Version(0, N(m.Groups[1]), N(m.Groups[2]), N(m.Groups[3])) : null;
    }

    /// <summary>Naam voor de speler: "V1.1" (of "V0.7.14" voor een oude). Zonder nummer blijft de tekst zoals hij is.</summary>
    public static string Show(string name) => Number(name) is { } v ? Show(v) : name;

    public static string Show(Version v)
    {
        var text = $"V{v.Major}.{v.Minor}";
        if (v.Build > 0 || v.Revision > 0)
            text += $".{v.Build}";
        return v.Revision > 0 ? text + $".{v.Revision}" : text;
    }

    /// <summary>Is <paramref name="online"/> nieuwer dan <paramref name="local"/>? Onbekende vorm: alleen bij verschil.</summary>
    public static bool IsNewerMod(string online, string local)
    {
        if (string.IsNullOrEmpty(online))
            return false;
        if (string.IsNullOrEmpty(local) || local == "local")
            return true;
        var a = Number(online);
        var b = Number(local);
        if (a != null && b != null)
            return a > b;
        return !string.Equals(online, local, StringComparison.OrdinalIgnoreCase);
    }

#if UPDATE_TEST
    // Alleen in tools/launcher-test (nep-release op 127.0.0.1); de gewone build kent deze velden niet.
    public static string MinMod = "v1.0.0-rc.5-nl.7.1", TempFolder;
    public static string ApiUrl, LatestFiles, ReleaseUrl, OwnExe;
    const int RenameWait = 10;
    public static TimeSpan StallLimit = TimeSpan.FromSeconds(60);
#else
    /// <summary>Oudste mod waar deze launcher mee klopt. Ophogen als de launcher iets nodig heeft dat pas in een nieuwere mod zit.</summary>
    public const string MinMod = "v1.0.0-rc.5-nl.7.14";
    static string TempFolder => Path.GetTempPath();
    // Op het vaste nummer van het depot en niet op de naam: dan blijft bijwerken werken als het depot ooit een andere naam
    // krijgt. (De launcher van nl.7.7 keek op naam naar een depot dat niet openbaar is en vindt daarom nooit iets.)
    const string ApiUrl = "https://api.github.com/repositories/1506161729/releases/latest";
    const string LatestFiles = $"https://github.com/{Repo}/releases/latest/download/";
    const string ReleaseUrl = @"\Ahttps://github\.com/[\w.-]+/[\w.-]+/releases/download/";
    const int RenameWait = 500;
    static string OwnExe => Environment.ProcessPath ?? Path.Combine(AppContext.BaseDirectory, ExeAsset);
    /// <summary>Zo lang mag een download stilstaan; daarna een fout (anders blijft de launcher eindeloos bezig).</summary>
    static readonly TimeSpan StallLimit = TimeSpan.FromSeconds(60);
#endif

    static bool FromRelease(string url) => url != null && Regex.IsMatch(url, ReleaseUrl);

    /// <summary>
    /// Releasetekst (Markdown) als korte platte tekst voor het vraagvenster: geen opmaak, links of HTML, hoogstens
    /// 6 regels van 90 tekens; "…" als er iets is weggelaten.
    /// </summary>
    public static string PlainNotes(string body)
    {
        const int maxLines = 6, maxLength = 90;
        var text = body ?? "";
        if (text.Length > 4000)
            text = text[..4000];
        text = Regex.Replace(text, @"<!--.*?-->|</?[A-Za-z][^<>\n]*>", "", RegexOptions.Singleline);
        text = Regex.Replace(text, @"!?\[([^\[\]]*)\]\([^()]*\)", "$1");
        text = text.Replace("**", "").Replace("__", "").Replace("`", "");
        var lines = new List<string>();
        foreach (var raw in text.Split('\n'))
        {
            var line = Regex.Replace(raw, @"[\p{C}\s]+", " ").Trim();
            line = Regex.Replace(line, @"^(#+|>)\s*", "");
            line = Regex.Replace(line, @"^[-*+]\s+", "• ");
            if (line.Trim('-', '*', '_', '=', ' ', '•').Length == 0)
                continue;   // leeg of alleen een streep
            if (lines.Count == maxLines)
            {
                lines.Add("…");
                break;
            }
            lines.Add(line.Length > maxLength ? line[..(maxLength - 1)].TrimEnd() + "…" : line);
        }
        return string.Join("\n", lines);
    }

    /// <summary>De nieuwste release. Een fout als GitHub niet te bereiken is of het antwoord niet klopt.</summary>
    public static async Task<Info> LatestAsync(string localModVersion)
    {
        using var http = NewHttp(TimeSpan.FromSeconds(8));
        try
        {
            return await FromApiAsync(http, localModVersion).ConfigureAwait(false);
        }
        catch (Exception first)
        {
            try
            {
                return await FromFilesAsync(http, localModVersion).ConfigureAwait(false);
            }
            catch (Exception second)
            {
                // Zonder internet falen ze allebei hetzelfde; anders zegt de tweede fout (de site zelf) het meest.
                throw second is HttpRequestException { StatusCode: System.Net.HttpStatusCode.NotFound } ? first : second;
            }
        }
    }

    /// <summary>
    /// Bij « Spelen »: kijken zonder de speler op te houden. Null als het niet binnen <paramref name="limit"/> lukt (geen
    /// internet, GitHub traag of een fout): dan begint het spel gewoon.
    /// </summary>
    public static async Task<Info> QuickLatestAsync(string localModVersion, TimeSpan limit)
    {
        var check = Task.Run(() => LatestAsync(localModVersion));
        _ = check.ContinueWith(t => _ = t.Exception, TaskContinuationOptions.OnlyOnFaulted);   // te laat en mislukt: niemand kijkt nog
        try { return await check.WaitAsync(limit).ConfigureAwait(false); }
        catch (Exception) { return null; }
    }

    /// <summary>Bij « Spelen » alleen opnieuw kijken als de vorige keer langer dan een paar minuten geleden is.</summary>
    public static bool CheckDue(DateTime last, DateTime now) => now - last > TimeSpan.FromMinutes(5) || now < last;

    static async Task<Info> FromApiAsync(HttpClient http, string localModVersion)
    {
        using var req = new HttpRequestMessage(HttpMethod.Get, ApiUrl);
        req.Headers.Accept.Add(new MediaTypeWithQualityHeaderValue("application/vnd.github+json"));
        using var resp = await http.SendAsync(req).ConfigureAwait(false);
        resp.EnsureSuccessStatusCode();
        using var doc = JsonDocument.Parse(await resp.Content.ReadAsStringAsync().ConfigureAwait(false));
        var root = doc.RootElement;
        var info = new Info { Tag = root.GetProperty("tag_name").GetString() ?? "" };
        if (root.TryGetProperty("body", out var body) && body.ValueKind == JsonValueKind.String)
            info.Notes = PlainNotes(body.GetString());
        string infoUrl = null, infoDigest = null, zipDigest = null, exeDigest = null;
        foreach (var a in root.GetProperty("assets").EnumerateArray())
        {
            var name = a.GetProperty("name").GetString() ?? "";
            var url = a.GetProperty("browser_download_url").GetString();
            if (!FromRelease(url))
                continue;
            if (name.Equals(ZipAsset, StringComparison.OrdinalIgnoreCase)) (info.ZipUrl, zipDigest) = (url, Digest(a));
            else if (name.Equals(ExeAsset, StringComparison.OrdinalIgnoreCase)) (info.ExeUrl, exeDigest) = (url, Digest(a));
            else if (name.Equals(InfoAsset, StringComparison.OrdinalIgnoreCase)) (infoUrl, infoDigest) = (url, Digest(a));
        }
        if (infoUrl == null)   // zonder update.json geen controle mogelijk: niets aanbieden
            throw new InvalidDataException(L.T("De nieuwste versie op GitHub is niet compleet.", "The newest version on GitHub is not complete."));
        var infoBytes = await http.GetByteArrayAsync(infoUrl).ConfigureAwait(false);
        if (!Agrees(infoDigest, Convert.ToHexString(SHA256.HashData(infoBytes))))
        {
            info.Refused = true;
            return info;
        }
        ReadInfo(info, infoBytes);
        if (!Agrees(zipDigest, info.ZipSha) || !Agrees(exeDigest, info.ExeSha))
        {
            info.Refused = true;
            return info;
        }
        return Compare(info, localModVersion);
    }

    /// <summary>
    /// Zonder API: de bestanden van de nieuwste release hebben vaste adressen. Er is dan geen releasetekst en geen digest van
    /// GitHub; de SHA-256 uit update.json wordt gewoon gecontroleerd.
    /// </summary>
    static async Task<Info> FromFilesAsync(HttpClient http, string localModVersion)
    {
        var info = new Info { ZipUrl = LatestFiles + ZipAsset, ExeUrl = LatestFiles + ExeAsset };
        ReadInfo(info, await http.GetByteArrayAsync(LatestFiles + InfoAsset).ConfigureAwait(false));
        info.Tag = info.ModVersion;
        return Compare(info, localModVersion);
    }

    static void ReadInfo(Info info, byte[] json)
    {
        using var text = new StreamReader(new MemoryStream(json));
        using var j = JsonDocument.Parse(text.ReadToEnd());
        var r = j.RootElement;
        info.ModVersion = r.TryGetProperty("mod", out var m) ? m.GetString() ?? "" : "";
        info.ZipSha = r.TryGetProperty("zip_sha256", out var zs) ? zs.GetString() : null;
        info.ExeSha = r.TryGetProperty("exe_sha256", out var es) ? es.GetString() : null;
        if (r.TryGetProperty("launcher", out var l) && Version.TryParse(l.GetString(), out var lv))
            info.LauncherVersion = lv;
    }

    static Info Compare(Info info, string localModVersion)
    {
        info.TooOld = IsNewerMod(MinMod, info.ModVersion);
        info.NewerMod = !info.TooOld && info.ZipUrl != null && !string.IsNullOrEmpty(info.ZipSha) && IsNewerMod(info.ModVersion, localModVersion);
        info.NewerLauncher = info.ExeUrl != null && !string.IsNullOrEmpty(info.ExeSha) && info.LauncherVersion != null
            && info.LauncherVersion > Setup.LauncherVersion;
        return info;
    }

    /// <summary>
    /// Waarom er in de map van de launcher niets opgehaald kan worden, of null als het kan. Uit een zipprogramma gestart staat
    /// de launcher in een tijdelijke map: die wordt later gewist, met alles wat ernaast staat.
    /// </summary>
    public static string FolderProblem(string localZip)
    {
        var folder = Path.GetDirectoryName(Path.GetFullPath(localZip));
        var temp = Path.TrimEndingDirectorySeparator(Path.GetFullPath(TempFolder)) + Path.DirectorySeparatorChar;
        if ((folder + Path.DirectorySeparatorChar).StartsWith(temp, StringComparison.OrdinalIgnoreCase))
            return L.T("De launcher is gestart vanuit een zipbestand of een tijdelijke map. Windows wist die map later weer.\n\n"
                    + @"Sluit de launcher, zet BotwCoopLauncher.exe in een gewone map, bijvoorbeeld C:\BOTW Coop, en start hem daar.",
                "The launcher was started from inside a zip file or a temporary folder. Windows deletes that folder later.\n\n"
                    + @"Close the launcher, put BotwCoopLauncher.exe in a normal folder, for example C:\BOTW Coop, and start it there.");
        try
        {
            using (new FileStream(localZip + ".download", FileMode.Create, FileAccess.Write, FileShare.None, 1, FileOptions.DeleteOnClose)) { }
            return null;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            return L.T($"De launcher mag geen bestanden zetten in zijn eigen map:\n{folder}\n\n"
                    + @"Sluit de launcher, zet BotwCoopLauncher.exe in een gewone map, bijvoorbeeld C:\BOTW Coop, en start hem daar.",
                $"The launcher is not allowed to put files in its own folder:\n{folder}\n\n"
                    + @"Close the launcher, put BotwCoopLauncher.exe in a normal folder, for example C:\BOTW Coop, and start it there.");
        }
    }

    /// <summary>
    /// Het modarchief ontbreekt: haalt dat van de nieuwste release op en zet het naast de launcher. Er staat nooit een half
    /// archief. Een InvalidOperationException betekent dat opnieuw proberen niet helpt; de tekst zegt wat er wel moet gebeuren.
    /// </summary>
    /// <param name="installed">Al geïnstalleerde versie (of leeg): een oudere wordt niet opgehaald.</param>
    public static async Task<string> FetchMissingModAsync(string localZip, string installed, Action<int> progress, Action<string> log = null)
    {
        if (FolderProblem(localZip) is { } problem)
            throw new InvalidOperationException(problem);
        var info = await Net.RetryAsync(() => LatestAsync(null), log).ConfigureAwait(false);
        if (info.Refused)
            throw new InvalidOperationException(RefusedText(info));
        if (info.TooOld || IsNewerMod(installed, info.ModVersion))
            throw new InvalidOperationException(TooOldText(info, info.TooOld ? MinMod : installed));
        if (!info.NewerMod)
            throw new InvalidDataException(L.T("De nieuwste versie op GitHub is niet compleet.", "The newest version on GitHub is not complete."));
        return await UpdateModAsync(info, localZip, progress, log).ConfigureAwait(false);
    }

    public static string RefusedText(Info info) =>
        L.T($"Versie {Show(info.Tag)} is niet gedownload: de controlegetallen (SHA-256) kloppen niet met elkaar. Zeg dit tegen de host.",
            $"Version {Show(info.Tag)} was not downloaded: its checksums (SHA-256) do not match each other. Tell the host about this.");

    public static string TooOldText(Info info, string needed) =>
        L.T($"De nieuwste mod op GitHub ({Show(info.ModVersion)}) is ouder dan deze launcher nodig heeft ({Show(needed)}). Vraag de host om het bestand {ZipAsset} en zet het naast de launcher.",
            $"The newest mod on GitHub ({Show(info.ModVersion)}) is older than this launcher needs ({Show(needed)}). Ask the host for the file {ZipAsset} and put it next to the launcher.");

    public static string FileSha256(string path)
    {
        using var f = File.OpenRead(path);
        return Convert.ToHexString(SHA256.HashData(f));
    }

    /// <summary>Download naar <paramref name="dest"/> en controleer de SHA-256; bij een fout wordt het bestand verwijderd.</summary>
    public static async Task DownloadAsync(string url, string sha, string dest, Action<int> progress)
    {
        try
        {
            // De tijdslimiet van HttpClient geldt hier alleen tot het antwoord begint; daarna bewaakt « stall » elke stap.
            using var http = NewHttp(StallLimit);
            using var resp = await http.GetAsync(url, HttpCompletionOption.ResponseHeadersRead).ConfigureAwait(false);
            resp.EnsureSuccessStatusCode();
            var total = resp.Content.Headers.ContentLength ?? 0;
            using var stall = new CancellationTokenSource(StallLimit);
            await using (var src = await resp.Content.ReadAsStreamAsync().ConfigureAwait(false))
            await using (var dst = File.Create(dest))
            {
                var buf = new byte[81920];
                long done = 0;
                int n;
                while ((n = await src.ReadAsync(buf, stall.Token).ConfigureAwait(false)) > 0)
                {
                    stall.CancelAfter(StallLimit);
                    await dst.WriteAsync(buf.AsMemory(0, n)).ConfigureAwait(false);
                    done += n;
                    if (total > 0)
                        progress?.Invoke((int)(done * 100 / total));
                }
            }
            if (!FileSha256(dest).Equals(sha.Trim(), StringComparison.OrdinalIgnoreCase))
                throw new IOException(L.T("Controle mislukt: het gedownloade bestand klopt niet (SHA-256).",
                    "Check failed: the downloaded file does not match (SHA-256)."));
        }
        catch (Exception e)
        {
            try { File.Delete(dest); } catch (Exception) { }
            if (e is OperationCanceledException)
                throw new IOException(L.T("De download staat stil. Controleer je internet en probeer het opnieuw.",
                    "The download has stalled. Check your internet connection and try again."));
            throw;
        }
    }

    /// <summary>Vervangt het modarchief. Geeft de nieuwe versie terug.</summary>
    public static async Task<string> UpdateModAsync(Info info, string localZip, Action<int> progress, Action<string> log = null)
    {
        var tmp = localZip + ".download";
        await Net.RetryAsync(async () => { await DownloadAsync(info.ZipUrl, info.ZipSha, tmp, progress).ConfigureAwait(false); return true; }, log).ConfigureAwait(false);
        var v = Setup.ZipVersion(tmp);
        if (v == null || v == "local")
        {
            File.Delete(tmp);
            throw new InvalidDataException(L.T("Het gedownloade modarchief is geen geldig archief.", "The downloaded mod archive is not valid."));
        }
        // Kopie en dan in één keer vervangen: ook bij afbreken staat er altijd een heel archief naast de launcher.
        if (File.Exists(localZip))
            File.Copy(localZip, localZip + ".oud", true);
        Rename(tmp, localZip);
        return v;
    }

    /// <summary>
    /// Vervangt de launcher: de draaiende exe wordt hernoemd naar .oud (dat mag op Windows), de nieuwe komt ervoor in de
    /// plaats. Geeft het pad van de nieuwe exe terug; de aanroeper start hem en sluit af.
    /// </summary>
    public static async Task<string> UpdateLauncherAsync(Info info, Action<int> progress, Action<string> log = null)
    {
        var exe = OwnExe;
        var tmp = exe + ".download";
        await Net.RetryAsync(async () => { await DownloadAsync(info.ExeUrl, info.ExeSha, tmp, progress).ConfigureAwait(false); return true; }, log).ConfigureAwait(false);
        var old = exe + ".oud";
        try
        {
            File.Delete(old);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            old = $"{exe}.oud-{DateTime.Now:yyyyMMddHHmmss}";   // de vorige draait nog; CleanLeftovers ruimt hem later op
        }
        Rename(exe, old);
        try
        {
            Rename(tmp, exe);
        }
        catch
        {
            Rename(old, exe); // terugzetten: de launcher moet blijven werken
            throw;
        }
        s_old = old;
        WarmUp(exe);
        return exe;
    }

    /// <summary>Optie: starten en meteen weer stoppen, zonder venster.</summary>
    public const string WarmArg = "--warm";

    /// <summary>
    /// Windows houdt een nieuwe exe de eerste keer dat hij start ongeveer 5 seconden op, soms de tweede keer ook (gemeten 24-12-2026),
    /// en de speler ziet dan niets. Nu gebeurt dat terwijl het oude venster er nog staat. Lukt het niet, dan maakt dat niets uit.
    /// </summary>
    static void WarmUp(string exe)
    {
        try
        {
            for (int i = 0; i < 3; i++)
            {
                var clock = Stopwatch.StartNew();
                using var p = Process.Start(new ProcessStartInfo(exe, WarmArg) { UseShellExecute = false, CreateNoWindow = true });
                if (!p.WaitForExit(15000))
                    p.Kill();
                if (clock.ElapsedMilliseconds < 2000)
                    break;
            }
        }
        catch (Exception) { }   // de echte start meldt het als er iets mis is
    }

    static string s_old;   // de launcher van voor de update

    /// <summary>De nieuwe launcher is weg of start niet (virusscanner): de oude terugzetten, zodat er altijd een werkende staat.</summary>
    public static void RestoreOld(string exe)
    {
        if (s_old == null || !File.Exists(s_old))
            return;
        File.Move(s_old, exe, true);
        s_old = null;
    }

    /// <summary>Hernoemen (over een bestaand bestand heen); even volhouden als de virusscanner er nog in kijkt.</summary>
    static void Rename(string from, string to)
    {
        for (int attempt = 0; ; attempt++)
        {
            try
            {
                File.Move(from, to, true);
                return;
            }
            catch (Exception e) when (attempt < 10 && (Net.Temporary(e) || e is UnauthorizedAccessException))
            {
                Thread.Sleep(RenameWait);
            }
        }
    }

    /// <summary>Halve downloads van een eerdere keer opruimen.</summary>
    public static void CleanLeftovers(string localZip)
    {
        foreach (var f in new[] { localZip + ".download", OwnExe + ".download" })
        {
            try { if (File.Exists(f)) File.Delete(f); } catch (Exception) { }
        }
        try
        {
            foreach (var f in Directory.GetFiles(Path.GetDirectoryName(OwnExe)!, Path.GetFileName(OwnExe) + ".oud-*"))
                File.Delete(f);
        }
        catch (Exception) { /* draait nog: volgende keer */ }
    }

    /// <summary>Opties waarmee de bijgewerkte launcher na het openen doorgaat met « Spelen » of « Ryujinx openen ».</summary>
    public const string PlayArg = "--play", PlayGuiArg = "--play-gui";

    /// <summary>Start de nieuwe launcher met dezelfde opties (--work-dir en zo), zodat hij dezelfde instellingen gebruikt.</summary>
    /// <param name="then">Extra optie voor de nieuwe launcher (doorgaan met spelen), of null.</param>
    public static void Restart(string exe, string then = null)
    {
        var start = new ProcessStartInfo(exe) { UseShellExecute = false, WorkingDirectory = Path.GetDirectoryName(exe) };
        foreach (var arg in Environment.GetCommandLineArgs().Skip(1).Where(a => a is not (PlayArg or PlayGuiArg)))
            start.ArgumentList.Add(arg);
        if (then != null)
            start.ArgumentList.Add(then);
        Process.Start(start);
    }
}
