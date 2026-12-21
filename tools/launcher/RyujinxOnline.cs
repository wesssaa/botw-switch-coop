using System;
using System.IO;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Text.Json;
using System.Threading.Tasks;

namespace BotwCoopLauncher;

/// <summary>
/// Vraagt online de nieuwste Ryujinx-versie op. De Ryubing-builds staan niet op GitHub maar op hun eigen
/// Forgejo-server git.ryujinx.app: canary in Ryubing/Canary, stable in projects/Ryubing. De launcher downloadt of
/// wisselt nooit zelf: hij vraagt alleen of de downloadpagina open mag. Geen persoonlijke gegevens in de request
/// (alleen een algemene User-Agent); fouten en offline worden stil genegeerd.
/// </summary>
static class RyujinxOnline
{
    const string Host = "https://git.ryujinx.app/";
    const string CanaryApi = Host + "api/v1/repos/Ryubing/Canary/releases/latest";
    const string StableApi = Host + "api/v1/repos/projects/Ryubing/releases/latest";

    /// <summary>Canary als de map van de huidige Ryujinx "canary" heet (ryujinx-canary-1.4.8-win_x64), anders stable.</summary>
    public static bool IsCanary(string exe) => exe.Contains("canary", StringComparison.OrdinalIgnoreCase);

    /// <summary>
    /// Nieuwere online release dan de huidige Ryujinx (kanaal, versie, releasepagina), of null: ook bij Eden, een
    /// onleesbare versie, geen internet of een fout.
    /// </summary>
    public static async Task<(string Channel, Version Version, Version Current, string Page)?> FindNewerAsync(string current)
    {
        try
        {
            if (string.IsNullOrEmpty(current) || !File.Exists(current) || Eden.IsEdenExe(current))
                return null;
            var cur = RyujinxLocator.VersionOf(current);
            if (cur == new Version(0, 0))
                return null;
            var canary = IsCanary(current);
            using var http = new HttpClient { Timeout = TimeSpan.FromSeconds(6) };
            http.DefaultRequestHeaders.UserAgent.Add(new ProductInfoHeaderValue("BotwCoopLauncher", "1.0"));
            http.DefaultRequestHeaders.Accept.Add(new MediaTypeWithQualityHeaderValue("application/json"));
            using var doc = JsonDocument.Parse(await http.GetStringAsync(canary ? CanaryApi : StableApi).ConfigureAwait(false));
            var root = doc.RootElement;
            if (root.TryGetProperty("draft", out var draft) && draft.ValueKind == JsonValueKind.True)
                return null;
            if (root.TryGetProperty("prerelease", out var pre) && pre.ValueKind == JsonValueKind.True)
                return null;
            var tag = root.GetProperty("tag_name").GetString()?.Trim().TrimStart('v', 'V') ?? "";
            if (!Version.TryParse(tag, out var p))
                return null;
            var online = new Version(p.Major, p.Minor, Math.Max(p.Build, 0), Math.Max(p.Revision, 0));
            if (online <= cur)
                return null;
            /* Alleen een pagina op de Ryujinx-server openen, nooit een ander adres uit het antwoord. */
            var page = root.TryGetProperty("html_url", out var url) ? url.GetString() : null;
            if (page == null || !page.StartsWith(Host, StringComparison.OrdinalIgnoreCase))
                page = canary ? Host + "Ryubing/Canary/releases" : Host + "projects/Ryubing/releases";
            return (canary ? "canary" : "stable", online, cur, page);
        }
        catch (Exception)
        {
            /* Offline, time-out of onverwacht antwoord: niets melden. */
            return null;
        }
    }
}
