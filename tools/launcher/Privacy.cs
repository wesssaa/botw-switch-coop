using System.Text.RegularExpressions;

namespace BotwCoopLauncher;

/// <summary>
/// IP-adressen niet voluit in beeld (streamen, schermafbeeldingen delen): een adres als "a.b.c.d" wordt "a.b.•••.•••".
/// Geldt voor alles wat de launcher op het scherm zet: logboek, statusregel, meldingen, kop en consolevenster.
/// Het adres zelf (instellingen, botw-coop.txt) blijft ongewijzigd.
/// </summary>
static partial class Privacy
{
    // Bij het bouwen al uitgewerkt: met RegexOptions.Compiled kostte dit bij elke start 15 tot 30 ms.
    [GeneratedRegex(@"(?<![\d.])(\d{1,3})\.(\d{1,3})\.\d{1,3}\.\d{1,3}(?![\d.])")]
    private static partial Regex Ipv4();

    /// <summary>Elk IPv4-adres in de tekst verkort tot de eerste twee getallen.</summary>
    public static string Mask(string text) =>
        string.IsNullOrEmpty(text) ? text : Ipv4().Replace(text, "$1.$2.•••.•••");

    static readonly string Home = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);

    /// <summary>Voor bestanden die iemand doorstuurt: ook de gebruikersmap (met de Windows-naam) eruit.</summary>
    public static string MaskLog(string text)
    {
        text = Mask(text);
        return string.IsNullOrEmpty(text) || Home.Length < 4 ? text
            : text.Replace(Home, "%USERPROFILE%", StringComparison.OrdinalIgnoreCase)
                .Replace(Home.Replace('\\', '/'), "%USERPROFILE%", StringComparison.OrdinalIgnoreCase);
    }

    /// <summary>Logbestand regel voor regel kopieren, gemaskeerd.</summary>
    public static void CopyLog(Stream from, Stream to)
    {
        using var r = new StreamReader(from);
        using var w = new StreamWriter(to, new System.Text.UTF8Encoding(false));
        while (r.ReadLine() is { } line)
            w.WriteLine(MaskLog(line));
    }
}
