namespace BotwCoopLauncher;

/// <summary>
/// Het icoon van de launcher na een update. Windows onthoudt iconen per bestand, dus na het vervangen van de exe kan het oude (of
/// een leeg) icoon in beeld blijven. Verkenner krijgt daarom te horen welke bestanden veranderd zijn: alleen deze exe en de
/// eigen snelkoppelingen. Vroeger werd gevraagd om álle iconen opnieuw te lezen, en dan versprong het hele bureaublad.
/// </summary>
static class OwnIcon
{
    /// <summary>Deze exe en de snelkoppelingen in deze mappen die ernaar wijzen (bureaublad, startmenu, taakbalk).</summary>
    public static List<string> Files(IEnumerable<string> folders, string exe)
    {
        var found = new List<string> { exe };
        try
        {
            var shell = RyujinxShortcuts.NewShell();
            foreach (var file in RyujinxShortcuts.Links(folders))
            {
                try
                {
                    if (RyujinxShortcuts.Same((string)shell.CreateShortcut(file).TargetPath, exe))
                        found.Add(file);
                }
                catch (Exception) { }   // onleesbaar: overslaan
            }
        }
        catch (Exception) { }   // geen WScript op deze pc: dan alleen de exe
        return found;
    }

    /// <summary>Eén keer per nieuwe launcher-exe, op de achtergrond.</summary>
    public static Task RefreshAfterUpdate(Settings s, string exe)
    {
        var key = $"{Setup.LauncherVersion}|{File.GetLastWriteTimeUtc(exe).Ticks}";
        if (s.IconRefreshedFor == key)
            return Task.CompletedTask;
        s.IconRefreshedFor = key;
        s.Save();
        return Task.Run(() => Files(RyujinxShortcuts.Folders(), exe).ForEach(Setup.IconChanged));
    }
}
