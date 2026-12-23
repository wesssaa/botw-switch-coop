using System.Net;

namespace BotwCoopLauncher;

/// <summary>
/// Gedeeld door de twee downloaders (SelfUpdate en RyujinxOnline): vanzelf opnieuw proberen bij een tijdelijke fout, en
/// een fout uitleggen in gewone taal. De launcher opent nooit een website, ook niet na een fout.
/// </summary>
static class Net
{
#if UPDATE_TEST
    public static TimeSpan RetryDelay = TimeSpan.FromMilliseconds(20);
#else
    static readonly TimeSpan RetryDelay = TimeSpan.FromSeconds(2);
#endif
    const int Attempts = 3;

    // HRESULT's van Windows: virus gevonden (0x800700E1), geweigerd door de virusscanner (0x800700E2), schijf vol (0x70, 0x27).
    static bool Virus(Exception e) => (uint)e.HResult is 0x800700E1 or 0x800700E2;
    static bool DiskFull(Exception e) => (uint)e.HResult is 0x80070070 or 0x80070027;

    /// <summary>Kan hetzelfde een paar tellen later wel lukken? Een weigering (adres, virus, rechten) niet.</summary>
    public static bool Temporary(Exception e) => e switch
    {
        HttpRequestException { StatusCode: { } code } => (int)code >= 500 || code == HttpStatusCode.RequestTimeout,
        HttpRequestException or OperationCanceledException => true,
        FileNotFoundException or DirectoryNotFoundException or PathTooLongException => false,
        IOException => !Virus(e) && !DiskFull(e),
        _ => false,
    };

    /// <summary>Doet het werk, en bij een tijdelijke fout vanzelf nog twee keer.</summary>
    public static async Task<T> RetryAsync<T>(Func<Task<T>> work, Action<string> log = null)
    {
        for (int attempt = 1; ; attempt++)
        {
            try
            {
                return await work().ConfigureAwait(false);
            }
            catch (Exception e) when (attempt < Attempts && Temporary(e))
            {
                log?.Invoke(Explain(e) + L.T($" Poging {attempt + 1} van {Attempts}…", $" Attempt {attempt + 1} of {Attempts}…"));
            }
            await Task.Delay(RetryDelay * attempt).ConfigureAwait(false);
        }
    }

    /// <summary>De fout als hele zin, met wat de speler eraan kan doen.</summary>
    public static string Explain(Exception e)
    {
        if (Virus(e))
            return L.T("Je virusscanner hield het bestand tegen. Kijk in de meldingen van je virusscanner wat er precies staat.",
                "Your antivirus blocked the file. Check its notifications to see exactly what it says.");
        if (DiskFull(e))
            return L.T("De schijf is vol. Maak wat ruimte vrij.", "The disk is full. Free up some space.");
        return e switch
        {
            HttpRequestException { StatusCode: HttpStatusCode.Forbidden or HttpStatusCode.TooManyRequests } =>
                L.T("De server laat even geen nieuwe aanvragen toe. Wacht een paar minuten.", "The server does not accept new requests right now. Wait a few minutes."),
            HttpRequestException { StatusCode: { } code } => L.T($"De server gaf een fout ({(int)code}).", $"The server returned an error ({(int)code})."),
            HttpRequestException or OperationCanceledException => L.T("Geen verbinding met de server. Controleer je internet.", "No connection to the server. Check your internet."),
            UnauthorizedAccessException => L.T("Windows laat de launcher in deze map geen bestanden schrijven. Sluit programma's die de map gebruiken, of zet de map op een gewone plek, bijvoorbeeld C:\\BOTW Coop.",
                "Windows does not let the launcher write files in this folder. Close programs that use the folder, or move the folder to a normal place, for example C:\\BOTW Coop."),
            _ => e.Message,
        };
    }
}
