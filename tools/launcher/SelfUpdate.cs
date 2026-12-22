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
/// Geen persoonlijke gegevens in de requests (alleen een algemene User-Agent). Offline of fout: stil niets.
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

    /// <summary>"v1.0.0-rc.5-nl.7.6" geeft 7.6 (het deel na "-nl."), anders null.</summary>
    public static Version NlVersion(string tag)
    {
        var m = Regex.Match(tag ?? "", @"-nl\.(\d+(?:\.\d+){0,3})");
        if (!m.Success)
            return null;
        var t = m.Groups[1].Value;
        if (!t.Contains('.'))
            t += ".0";
        return Version.TryParse(t, out var v) ? v : null;
    }

    /// <summary>Is <paramref name="online"/> nieuwer dan <paramref name="local"/>? Onbekende vorm: alleen bij verschil.</summary>
    public static bool IsNewerMod(string online, string local)
    {
        if (string.IsNullOrEmpty(online))
            return false;
        if (string.IsNullOrEmpty(local) || local == "local")
            return true;
        var a = NlVersion(online);
        var b = NlVersion(local);
        if (a != null && b != null)
            return a > b;
        return !string.Equals(online, local, StringComparison.OrdinalIgnoreCase);
    }

#if UPDATE_TEST
    // Alleen in tools/launcher-test (nep-release op 127.0.0.1); de gewone build kent deze velden niet.
    public static string ApiUrl, DownloadPrefix, OwnExe;
    public static TimeSpan StallLimit = TimeSpan.FromSeconds(60);
#else
    const string ApiUrl = $"https://api.github.com/repos/{Repo}/releases/latest";
    const string DownloadPrefix = $"https://github.com/{Repo}/releases/download/";
    static string OwnExe => Environment.ProcessPath ?? Path.Combine(AppContext.BaseDirectory, ExeAsset);
    /// <summary>Zo lang mag een download stilstaan; daarna een fout (anders blijft de launcher eindeloos bezig).</summary>
    static readonly TimeSpan StallLimit = TimeSpan.FromSeconds(60);
#endif

    static bool FromRepo(string url) => url != null && url.StartsWith(DownloadPrefix, StringComparison.Ordinal);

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

    /// <summary>Nieuwste release, of null (geen release, privé depot, offline, fout).</summary>
    public static async Task<Info> CheckAsync(string localModVersion)
    {
        try
        {
            using var http = NewHttp(TimeSpan.FromSeconds(8));
            using var req = new HttpRequestMessage(HttpMethod.Get, ApiUrl);
            req.Headers.Accept.Add(new MediaTypeWithQualityHeaderValue("application/vnd.github+json"));
            using var resp = await http.SendAsync(req).ConfigureAwait(false);
            if (!resp.IsSuccessStatusCode)
                return null;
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
                if (!FromRepo(url))
                    continue;
                if (name.Equals(ZipAsset, StringComparison.OrdinalIgnoreCase)) (info.ZipUrl, zipDigest) = (url, Digest(a));
                else if (name.Equals(ExeAsset, StringComparison.OrdinalIgnoreCase)) (info.ExeUrl, exeDigest) = (url, Digest(a));
                else if (name.Equals(InfoAsset, StringComparison.OrdinalIgnoreCase)) (infoUrl, infoDigest) = (url, Digest(a));
            }
            if (infoUrl == null)
                return null; // zonder update.json geen controle mogelijk: niets aanbieden
            var infoBytes = await http.GetByteArrayAsync(infoUrl).ConfigureAwait(false);
            if (!Agrees(infoDigest, Convert.ToHexString(SHA256.HashData(infoBytes))))
            {
                info.Refused = true;
                return info;
            }
            using (var text = new StreamReader(new MemoryStream(infoBytes)))
            using (var j = JsonDocument.Parse(await text.ReadToEndAsync().ConfigureAwait(false)))
            {
                var r = j.RootElement;
                info.ModVersion = r.TryGetProperty("mod", out var m) ? m.GetString() ?? "" : "";
                info.ZipSha = r.TryGetProperty("zip_sha256", out var zs) ? zs.GetString() : null;
                info.ExeSha = r.TryGetProperty("exe_sha256", out var es) ? es.GetString() : null;
                if (r.TryGetProperty("launcher", out var l) && Version.TryParse(l.GetString(), out var lv))
                    info.LauncherVersion = lv;
            }
            if (!Agrees(zipDigest, info.ZipSha) || !Agrees(exeDigest, info.ExeSha))
            {
                info.Refused = true;
                return info;
            }
            info.NewerMod = info.ZipUrl != null && !string.IsNullOrEmpty(info.ZipSha) && IsNewerMod(info.ModVersion, localModVersion);
            info.NewerLauncher = info.ExeUrl != null && !string.IsNullOrEmpty(info.ExeSha) && info.LauncherVersion != null
                && info.LauncherVersion > Setup.LauncherVersion;
            return info;
        }
        catch (Exception)
        {
            return null;
        }
    }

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
                throw new InvalidDataException(L.T("Controle mislukt: het gedownloade bestand klopt niet (SHA-256).",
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
    public static async Task<string> UpdateModAsync(Info info, string localZip, Action<int> progress)
    {
        var tmp = localZip + ".download";
        await DownloadAsync(info.ZipUrl, info.ZipSha, tmp, progress).ConfigureAwait(false);
        var v = Setup.ZipVersion(tmp);
        if (v == null || v == "local")
        {
            File.Delete(tmp);
            throw new InvalidDataException(L.T("Het gedownloade modarchief is geen geldig archief.", "The downloaded mod archive is not valid."));
        }
        // Kopie en dan in één keer vervangen: ook bij afbreken staat er altijd een heel archief naast de launcher.
        if (File.Exists(localZip))
            File.Copy(localZip, localZip + ".oud", true);
        File.Move(tmp, localZip, true);
        return v;
    }

    /// <summary>
    /// Vervangt de launcher: de draaiende exe wordt hernoemd naar .oud (dat mag op Windows), de nieuwe komt ervoor in de
    /// plaats. Geeft het pad van de nieuwe exe terug; de aanroeper start hem en sluit af.
    /// </summary>
    public static async Task<string> UpdateLauncherAsync(Info info, Action<int> progress)
    {
        var exe = OwnExe;
        var tmp = exe + ".download";
        await DownloadAsync(info.ExeUrl, info.ExeSha, tmp, progress).ConfigureAwait(false);
        var old = exe + ".oud";
        if (File.Exists(old))
            File.Delete(old);
        File.Move(exe, old);
        try
        {
            File.Move(tmp, exe);
        }
        catch
        {
            File.Move(old, exe); // terugzetten: de launcher moet blijven werken
            throw;
        }
        return exe;
    }

    /// <summary>Halve downloads van een eerdere keer opruimen.</summary>
    public static void CleanLeftovers(string localZip)
    {
        foreach (var f in new[] { localZip + ".download", OwnExe + ".download" })
        {
            try { if (File.Exists(f)) File.Delete(f); } catch (Exception) { }
        }
    }

    public static void Restart(string exe)
    {
        Process.Start(new ProcessStartInfo(exe) { UseShellExecute = false, WorkingDirectory = Path.GetDirectoryName(exe) });
    }
}
