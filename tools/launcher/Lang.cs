namespace BotwCoopLauncher;

/// <summary>
/// Taal van de launcher: Nederlands (standaard) of Engels. Gekozen met de NL/EN-schakelaar onderaan het venster en
/// bewaard in launcher.json (Settings.Language). Elke tekst staat er in beide talen: L.T("Nederlands", "English").
/// </summary>
static class L
{
    /// <summary>Waar als de launcher Engels spreekt.</summary>
    public static bool En { get; private set; }

    public const string Dutch = "nl";
    public const string English = "en";

    /// <summary>Zet de taal ("nl" of "en"; iets anders = Nederlands).</summary>
    public static void Use(string language) =>
        En = string.Equals(language?.Trim(), English, StringComparison.OrdinalIgnoreCase);

    /// <summary>De tekst in de gekozen taal.</summary>
    public static string T(string nl, string en) => En ? en : nl;
}
