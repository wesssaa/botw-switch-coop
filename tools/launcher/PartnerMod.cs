using System.Text;
using System.Text.RegularExpressions;

namespace BotwCoopLauncher;

/// <summary>Antwoord van de server (Setup.TestRelayAsync). Mod is null als de server geen modversie noemt.</summary>
public sealed record ServerInfo(bool Ok, string Message, int Protocol = 0, string Mod = null, bool HasModField = false)
{
    public void Deconstruct(out bool ok, out string message) => (ok, message) = (Ok, Message);
}

/// <summary>
/// Vergelijkt de mod van de twee spelers. De server noemt zijn modversie in HELLO (relay.py, 5e veld); de launcher van de
/// gast stuurt de eigen versie bij het testen van de verbinding (MOD), en de server zet die in relais.log (MODVERSION),
/// waar de launcher van de host haar leest. Alleen om te tonen: nooit iets op grond van deze tekst uitvoeren.
/// </summary>
static class PartnerMod
{
    public enum Diff { Same, MineOlder, TheirsOlder, Other }

    /// <summary>Zelfde regel als in relay.py: geen spaties of vreemde tekens uit het netwerk in beeld.</summary>
    public static bool IsVersion(string s) => s != null && s != "-" && Regex.IsMatch(s, @"\A[A-Za-z0-9._-]{1,40}\z");

    public static Diff Compare(string mine, string theirs)
    {
        if (string.Equals(mine, theirs, StringComparison.OrdinalIgnoreCase))
            return Diff.Same;
        var a = SelfUpdate.Number(mine);
        var b = SelfUpdate.Number(theirs);
        if (a != null && a == b && a.Major > 0)
            return Diff.Same;   // "v1.1" en "v1.1-nl.10.1" zijn dezelfde versie
        return a == null || b == null || a == b ? Diff.Other : a < b ? Diff.MineOlder : Diff.TheirsOlder;
    }

    /// <summary>Protocol van de eigen geïnstalleerde mod (0 = onbekend) en of die zelf een modversie in HELLO zet.</summary>
    public static (int Protocol, bool Announces) Own()
    {
        try
        {
            var text = File.ReadAllText(Path.Combine(Setup.Work, "mod", "scripts", "relay.py"));
            var m = Regex.Match(text, @"^PROTOCOL_VERSION = (\d+)", RegexOptions.Multiline);
            return (m.Success ? int.Parse(m.Groups[1].Value) : 0, text.Contains("MODVERSION", StringComparison.Ordinal));
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            return (0, false);
        }
    }

    /// <summary>De eigen mod tegenover die van de host.</summary>
    public static Diff Compare(string mine, ServerInfo server, (int Protocol, bool Announces) own)
    {
        if (server.Mod != null)
            return Compare(mine, server.Mod);
        if (own.Protocol > 0 && server.Protocol != own.Protocol)
            return server.Protocol < own.Protocol ? Diff.TheirsOlder : Diff.MineOlder;
        // Zelfde protocol, maar de server kent het veld nog niet en de eigen mod wel: die van de host is ouder.
        return own.Announces && !server.HasModField ? Diff.TheirsOlder : Diff.Same;
    }

    /// <summary>Naam voor de speler; niet genoemd wordt "onbekend".</summary>
    public static string Short(string version) => version == null ? L.T("versie onbekend", "version unknown") : SelfUpdate.Show(version);

    /// <summary>Wat er aan de hand is en wat te doen, gezien vanuit de gast.</summary>
    public static string GuestText(Diff diff, string mine, string host)
    {
        var both = L.T($"(jij {Short(mine)}, host {Short(host)})", $"(you {Short(mine)}, host {Short(host)})");
        return diff switch
        {
            Diff.MineOlder => L.T($"Jouw mod is ouder dan die van de host {both}. Werk je mod bij.",
                $"Your mod is older than the host's {both}. Update your mod."),
            Diff.TheirsOlder => L.T($"De mod van de host is ouder {both}. De host moet het spel en de launcher sluiten, de launcher opnieuw openen en bijwerken, of jouw bestand {Setup.LocalModZipName} naast de launcher zetten.",
                $"The host's mod is older {both}. The host must close the game and the launcher, open the launcher again and update, or put your {Setup.LocalModZipName} next to the launcher."),
            Diff.Other => L.T($"Jullie hebben niet dezelfde mod {both}. Zet op elke pc hetzelfde bestand {Setup.LocalModZipName} naast de launcher en klik op « Spelen ».",
                $"You do not have the same mod {both}. Put the same {Setup.LocalModZipName} next to the launcher on every PC and click « Play »."),
            _ => "",
        };
    }

    /// <summary>Hetzelfde voor de host, kort (statusregel).</summary>
    public static string HostText(Diff diff, string mine, string guest)
    {
        var both = L.T($"(jij {Short(mine)}, vriend {Short(guest)})", $"(you {Short(mine)}, friend {Short(guest)})");
        return diff switch
        {
            Diff.MineOlder => L.T($"Jouw mod is ouder {both} · sluit spel en launcher, open de launcher en werk bij",
                $"Your mod is older {both} · close game and launcher, reopen the launcher and update"),
            Diff.TheirsOlder => L.T($"De mod van je vriend is ouder {both} · laat je vriend bijwerken",
                $"Your friend's mod is older {both} · ask your friend to update"),
            Diff.Other => L.T($"Niet dezelfde mod {both} · gebruik op elke pc hetzelfde modarchief",
                $"Not the same mod {both} · use the same mod archive on every PC"),
            _ => "",
        };
    }

    /// <summary>Laatste modversie van een gast in deze regels van relais.log, of null.</summary>
    public static string GuestVersion(string lines)
    {
        var last = Regex.Matches(lines, @"^\S+ MODVERSION (\S+)\r?$", RegexOptions.Multiline).LastOrDefault();
        return last != null && IsVersion(last.Groups[1].Value) ? last.Groups[1].Value : null;
    }

    /// <summary>De nieuwe hele regels van relais.log vanaf <paramref name="offset"/>, of null.</summary>
    public static string ReadLog(string logPath, ref long offset)
    {
        try
        {
            using var f = new FileStream(logPath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            if (f.Length <= offset)
                return null;
            f.Position = offset;
            var data = new byte[Math.Min(f.Length - offset, 1 << 20)];
            var n = f.ReadAtLeast(data, data.Length, false);
            if (n == 0)
                return null;
            var end = Array.LastIndexOf(data, (byte)'\n', n - 1) + 1;
            if (end == 0)
            {
                if (n == 1 << 20)
                    offset += n;   // geen logboekregel: overslaan
                return null;
            }
            offset += end;
            return Encoding.UTF8.GetString(data, 0, end);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            return null;
        }
    }
}
