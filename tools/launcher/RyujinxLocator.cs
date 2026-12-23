using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;

namespace BotwCoopLauncher;

/// <summary>
/// Zoekt de nieuwste Ryujinx die op de computer staat; de launcher biedt die aan (kiest niet zelf). Wie Ryujinx zelf bijwerkt in dezelfde map, houdt
/// hetzelfde pad (dat werkt vanzelf). Wie een nieuwe versie in een nieuwe map uitpakt (bijvoorbeeld
/// Documents\ryujinx-canary-1.4.12-win_x64), krijgt die aangeboden: de launcher zoekt naast de huidige map en in
/// Documenten, Downloads, Bureaublad en Programma's, en biedt de hoogste versie aan. Een "portable" Ryujinx (eigen
/// gegevensmap, dus zonder mod, profiel en saves) wordt nooit aangeboden.
/// </summary>
static class RyujinxLocator
{
    public static readonly string[] ExeNames = { "Ryujinx.exe", "Ryujinx.Ava.exe" };

    public static Version VersionOf(string exe)
    {
        try
        {
            var v = FileVersionInfo.GetVersionInfo(exe).FileVersion;
            if (!Version.TryParse(v, out var p))
                return new Version(0, 0);
            /* 1.4.12 en 1.4.12.0 gelijk maken. */
            return new Version(p.Major, p.Minor, Math.Max(p.Build, 0), Math.Max(p.Revision, 0));
        }
        catch
        {
            return new Version(0, 0);
        }
    }

    /// <summary>Een map "portable" naast de exe: dan staan saves, profielen en mods daar en niet in de gewone gegevensmap.</summary>
    public static bool IsPortable(string exe) => Directory.Exists(Path.Combine(Path.GetDirectoryName(exe) ?? "", "portable"));

    static IEnumerable<string> Roots(string current)
    {
        var home = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
        var roots = new List<string>
        {
            Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments),
            Path.Combine(home, "Downloads"),
            Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory),
            Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Programs"),
            Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles),
        };
        if (!string.IsNullOrEmpty(current))
        {
            /* ...\ryujinx-canary-1.4.8-win_x64\publish\Ryujinx.exe : de map waar de installaties naast elkaar staan. */
            var dir = Path.GetDirectoryName(current);
            for (var i = 0; i < 3 && !string.IsNullOrEmpty(dir); i++)
            {
                dir = Path.GetDirectoryName(dir);
                if (!string.IsNullOrEmpty(dir))
                    roots.Add(dir);
            }
        }
        return roots.Where(r => !string.IsNullOrEmpty(r) && Directory.Exists(r)).Distinct(StringComparer.OrdinalIgnoreCase);
    }

    /// <summary>
    /// Ryujinx-exe's in de mappen hierboven, tot twee mappen diep (map\Ryujinx.exe, map\publish\Ryujinx.exe), en waar de
    /// snelkoppelingen van de gebruiker naar wijzen.
    /// </summary>
    public static List<string> Candidates(string current)
    {
        var found = RyujinxShortcuts.Targets(RyujinxShortcuts.Folders());
        foreach (var root in Roots(current))
        {
            IEnumerable<string> dirs;
            try
            {
                dirs = Directory.EnumerateDirectories(root).Where(d => Path.GetFileName(d).Contains("ryujinx", StringComparison.OrdinalIgnoreCase)).ToList();
            }
            catch
            {
                continue;
            }
            foreach (var d in dirs.Prepend(root))
            {
                var places = new List<string> { d };
                try
                {
                    places.AddRange(Directory.EnumerateDirectories(d));
                }
                catch
                {
                }
                foreach (var p in places)
                    foreach (var name in ExeNames)
                    {
                        var exe = Path.Combine(p, name);
                        if (File.Exists(exe))
                            found.Add(Path.GetFullPath(exe));
                    }
            }
        }
        return found.Distinct(StringComparer.OrdinalIgnoreCase).ToList();
    }

    /// <summary>Een nieuwere Ryujinx dan de huidige (pad, versie), of null. Kiest zelf niets: de launcher vraagt het.</summary>
    public static (string Exe, Version Version, Version Current)? FindNewer(string current)
    {
        var best = PickNewest(current, null);
        if (string.Equals(best, current, StringComparison.OrdinalIgnoreCase) || string.IsNullOrEmpty(best))
            return null;
        var cur = !string.IsNullOrEmpty(current) && File.Exists(current) ? VersionOf(current) : new Version(0, 0);
        return (best, VersionOf(best), cur);
    }

    /// <summary>Het pad van de nieuwste Ryujinx; het huidige pad als er niets nieuwers is (of als het Eden is).</summary>
    public static string PickNewest(string current, Action<string> log)
    {
        if (!string.IsNullOrEmpty(current) && Eden.IsEdenExe(current))
            return current;
        var currentOk = !string.IsNullOrEmpty(current) && File.Exists(current);
        var currentVersion = currentOk ? VersionOf(current) : new Version(0, 0);
        /* Eigen build met een onleesbare versie: niets aanbieden (anders lijkt alles nieuwer). */
        if (currentOk && currentVersion == new Version(0, 0))
            return current;
        string best = null;
        var bestVersion = currentVersion;
        foreach (var exe in Candidates(current))
        {
            /* Een portable Ryujinx heeft zijn eigen gegevensmap (zonder mod, profiel en saves): nooit aanbieden. */
            if (IsPortable(exe))
                continue;
            var v = VersionOf(exe);
            if (v > bestVersion)
            {
                best = exe;
                bestVersion = v;
            }
        }
        if (best == null)
            return current;
        log?.Invoke(currentOk
            ? L.T($"Nieuwere Ryujinx gevonden: {currentVersion} -> {bestVersion} ({best}) is beschikbaar.", $"Newer Ryujinx found: {currentVersion} -> {bestVersion} ({best}) is available.")
            : L.T($"Ryujinx {bestVersion} gevonden: {best}", $"Ryujinx {bestVersion} found: {best}"));
        return best;
    }
}
