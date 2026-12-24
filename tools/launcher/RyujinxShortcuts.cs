namespace BotwCoopLauncher;

/// <summary>
/// Snelkoppelingen van deze gebruiker naar Ryujinx (bureaublad, startmenu, taakbalk). Na het bijwerken staat de nieuwe
/// Ryujinx in een eigen map, en een oude snelkoppeling opent dan nog steeds de oude (die weer om een update vraagt). Na een Ja
/// laat de launcher ze naar de gekozen Ryujinx wijzen; argumenten zoals --application-id blijven staan.
/// Blijft altijd zoals het is: een Ryujinx met een map "portable" of een eigen --root-data-dir (andere saves), een programma met
/// een andere naam (zoals "Start Ryujinx.exe"), een even nieuwe of nieuwere Ryujinx, en een schijf die er nu niet is.
/// Er worden nooit mappen van Ryujinx veranderd of verwijderd.
/// </summary>
static class RyujinxShortcuts
{
    /// <summary>Wat er te doen is: oude snelkoppelingen, en of er nog geen snelkoppeling naar Ryujinx zelf is.</summary>
    public sealed record Plan(List<string> Old, bool NoneYet)
    {
        public bool Empty => Old.Count == 0 && !NoneYet;

        /// <summary>Regel voor in de Ja/Nee-vraag; leeg als er niets te doen is.</summary>
        public string Sentence()
        {
            if (Empty)
                return "";
            var names = string.Join(", ", Old.Take(4).Select(x => $"« {Path.GetFileNameWithoutExtension(x)} »").Distinct()) + (Old.Count > 4 ? ", …" : "");
            var old = Old.Count == 0 ? "" : Old.Count == 1
                ? L.T($"Je snelkoppeling {names} opent dan ook deze versie.", $"Your shortcut {names} then opens this version too.")
                : L.T($"Je {Old.Count} snelkoppelingen ({names}) openen dan ook deze versie.", $"Your {Old.Count} shortcuts ({names}) then open this version too.");
            var made = !NoneYet ? "" : L.T("Er komt een snelkoppeling « Ryujinx » op je bureaublad.", "A shortcut « Ryujinx » is added to your desktop.");
            return $"{old} {made}".Trim();
        }
    }

    static readonly Plan Nothing = new(new List<string>(), false);

    public static string Desktop => Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory);

    /// <summary>Alleen mappen van deze gebruiker. In Quick Launch staat ook wat aan de taakbalk is vastgemaakt.</summary>
    public static string[] Folders() => new[]
    {
        Desktop,
        Environment.GetFolderPath(Environment.SpecialFolder.StartMenu),
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), @"Microsoft\Internet Explorer\Quick Launch"),
    };

    internal static dynamic NewShell() => Activator.CreateInstance(Type.GetTypeFromProgID("WScript.Shell", throwOnError: true)!)!;

    internal static IEnumerable<string> Links(IEnumerable<string> folders)
    {
        var all = new EnumerationOptions { RecurseSubdirectories = true, IgnoreInaccessible = true, AttributesToSkip = FileAttributes.ReparsePoint };
        // Bureaublad: niet in gewone mappen erop kijken (dat kunnen er veel zijn).
        var top = new EnumerationOptions { IgnoreInaccessible = true };
        return folders.Where(Directory.Exists)
            .SelectMany(x => Directory.EnumerateFiles(x, "*.lnk", string.Equals(x, Desktop, StringComparison.OrdinalIgnoreCase) ? top : all));
    }

    /// <param name="exe">De gekozen Ryujinx; mag er nog niet zijn (leeg), dan telt alleen <paramref name="version"/>.</param>
    /// <param name="portable">De gekozen Ryujinx heeft een map portable, dus andere saves: dan is er niets te doen.</param>
    public static Plan Find(IEnumerable<string> folders, string exe, Version version, bool portable)
    {
        if (portable)
            return Nothing;
        try
        {
            var old = new List<string>();
            var general = false;
            var shell = NewShell();
            foreach (var file in Links(folders))
            {
                string target, args;
                try
                {
                    var link = shell.CreateShortcut(file);
                    target = (string)link.TargetPath;
                    args = (string)link.Arguments;
                }
                catch (Exception) { continue; }   // onleesbaar: laten staan
                var chosen = !string.IsNullOrEmpty(exe) && Same(target, exe);
                if (!chosen && !IsOld(target, args, version))
                    continue;
                if (!chosen)
                    old.Add(file);
                general |= string.IsNullOrWhiteSpace(args);
            }
            return new Plan(old, !general);
        }
        catch (Exception) { return Nothing; }   // geen WScript (uitgezet op deze pc): niets aanbieden
    }

    /// <summary>
    /// Ryujinx-programma's waar een snelkoppeling van de gebruiker naar wijst: zo vindt de launcher ook een nieuwere die op een
    /// andere plek staat dan de gewone mappen (RyujinxLocator). Met een eigen --root-data-dir telt niet.
    /// </summary>
    public static List<string> Targets(IEnumerable<string> folders)
    {
        var found = new List<string>();
        try
        {
            var shell = NewShell();
            foreach (var file in Links(folders))
            {
                try
                {
                    var link = shell.CreateShortcut(file);
                    var target = (string)link.TargetPath;
                    if (IsRyujinx(target, (string)link.Arguments) && File.Exists(target))
                        found.Add(target);
                }
                catch (Exception) { }   // onleesbaar: overslaan
            }
        }
        catch (Exception) { }   // geen WScript op deze pc
        return found;
    }

    /// <summary>Ryujinx zelf, met de gewone gegevensmap?</summary>
    static bool IsRyujinx(string target, string args) => !string.IsNullOrEmpty(target)
        && RyujinxLocator.ExeNames.Contains(Path.GetFileName(target), StringComparer.OrdinalIgnoreCase)
        && !(args ?? "").Split(' ').Any(x => x is "-r" or "--root-data-dir");

    internal static bool Same(string a, string b)
    {
        try { return string.Equals(Path.GetFullPath(a), Path.GetFullPath(b), StringComparison.OrdinalIgnoreCase); }
        catch (Exception) { return false; }
    }

    /// <summary>Wijst dit naar een oudere of verdwenen Ryujinx met de gewone gegevensmap? Bij twijfel nee.</summary>
    static bool IsOld(string target, string args, Version version)
    {
        if (!IsRyujinx(target, args) || RyujinxLocator.IsPortable(target))
            return false;
        if (!File.Exists(target))
            return Directory.Exists(Path.GetPathRoot(target));   // anders zit de schijf er nu niet in
        var v = VersionOf(target);
        return v != new Version(0, 0) && v < version;
    }

    /// <summary>
    /// Voert het plan uit. Van elke snelkoppeling gaat eerst een kopie naar snelkoppelingen-oud\datum in de map van de launcher;
    /// klopt het resultaat niet, dan wordt die kopie teruggezet. Een fout houdt de rest niet tegen.
    /// </summary>
    public static void Apply(Plan plan, string exe, string desktop, Action<string> log)
    {
        if (plan.Empty)
            return;
        var backup = Path.Combine(Settings.WorkDir, "snelkoppelingen-oud", $"{DateTime.Now:yyyy-MM-dd_HH-mm-ss}");
        for (int i = 0; i < plan.Old.Count; i++)
        {
            var file = plan.Old[i];
            var name = Path.GetFileNameWithoutExtension(file);
            try
            {
                Directory.CreateDirectory(backup);
                var copy = Path.Combine(backup, $"{i + 1} {Path.GetFileName(file)}");
                File.Copy(file, copy, true);
                try
                {
                    Repoint(file, exe);
                }
                catch
                {
                    File.Copy(copy, file, true);
                    throw;
                }
                log(L.T($"Snelkoppeling « {name} » opent nu de gekozen Ryujinx.", $"Shortcut « {name} » now opens the chosen Ryujinx."));
            }
            catch (Exception e)
            {
                log(L.T($"Snelkoppeling « {name} » niet aangepast: ", $"Shortcut « {name} » not changed: ") + e.Message);
            }
        }
        if (!plan.NoneYet)
            return;
        try
        {
            var path = Path.Combine(desktop, "Ryujinx.lnk");
            for (int i = 2; File.Exists(path); i++)   // die wijst naar iets dat we met rust laten
                path = Path.Combine(desktop, $"Ryujinx {i}.lnk");
            Setup.WriteShortcut(path, exe);
            log(L.T($"Snelkoppeling « {Path.GetFileNameWithoutExtension(path)} » staat op je bureaublad.", $"Shortcut « {Path.GetFileNameWithoutExtension(path)} » is on your desktop."));
        }
        catch (Exception e)
        {
            log(L.T("Snelkoppeling niet gemaakt: ", "Shortcut not created: ") + e.Message);
        }
    }

    static void Repoint(string file, string exe)
    {
        var link = NewShell().CreateShortcut(file);
        var target = (string)link.TargetPath;
        var args = (string)link.Arguments;
        var icon = (string)link.IconLocation ?? "";
        if (icon.StartsWith(target + ",", StringComparison.OrdinalIgnoreCase))
            link.IconLocation = exe + icon[target.Length..];
        // Een eigen werkmap van de gebruiker blijft; alleen die van de oude Ryujinx gaat mee.
        var work = (string)link.WorkingDirectory;
        link.TargetPath = exe;
        link.WorkingDirectory = Same(work, Path.GetDirectoryName(target)) ? Path.GetDirectoryName(exe) : work;
        link.Save();
        var check = NewShell().CreateShortcut(file);
        if (!Same((string)check.TargetPath, exe) || (string)check.Arguments != args)
            throw new IOException(L.T("Windows bewaarde hem niet goed; de oude is teruggezet.", "Windows did not save it correctly; the old one was put back."));
    }

#if UPDATE_TEST
    public static Func<string, Version> VersionOf;
#else
    static Version VersionOf(string exe) => RyujinxLocator.VersionOf(exe);
#endif
}
