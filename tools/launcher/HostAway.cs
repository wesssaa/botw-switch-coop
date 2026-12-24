using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text.RegularExpressions;

namespace BotwCoopLauncher;

/// <summary>
/// Een gast speelt niet verder zonder host: de mod zet zijn spel stil en sluit het na 5 minuten (plugin host_wait.cpp).
/// Hier de teksten en het lezen van het logboek: uitleg bij de gast, en een waarschuwing bij de host die weggaat.
/// </summary>
static class HostAway
{
    /// <summary>Begin van de regel die de mod schrijft vlak voordat hij het spel sluit. Zelfde tekst als in host_wait.cpp.</summary>
    public const string ClosedLine = "[botw-coop] host weg : 5 minuten voorbij";

    /// <summary>Het spel dat de mod net heeft gesloten (gezet door de draad die de uitvoer leest), of null.</summary>
    public static volatile Process Closed;

    public static string ClosedText => L.T("Het spel is gesloten omdat de host weg was.\n\nIs de host er weer? Klik dan op « Spelen ».",
        "The game was closed because the host was gone.\n\nIs the host back? Then click « Play ».");

    /// <summary>Hoeveel vrienden er meedoen volgens deze regels van relais.log (GUESTS, relay.py), of null als er niets over staat.</summary>
    public static int? Guests(string lines)
    {
        var last = Regex.Matches(lines, @"^\S+ GUESTS (\d{1,3})\r?$", RegexOptions.Multiline).LastOrDefault();
        return last == null ? null : int.Parse(last.Groups[1].Value);
    }

    /// <summary>De vraag als de host de launcher sluit, of null als er niets te waarschuwen is.</summary>
    public static string CloseQuestion(int guests, bool gameRunning) =>
        guests > 0 ? L.T("Je vriend speelt nog mee. Als je de launcher sluit, stopt de server en kan je vriend niet verder.\n\nToch sluiten?",
                "Your friend is still playing. If you close the launcher, the server stops and your friend cannot continue.\n\nClose anyway?")
        : gameRunning ? L.T("Het spel draait nog. Als je de launcher sluit, stopt de server en speel je niet meer samen.\n\nToch sluiten?",
                "The game is still running. If you close the launcher, the server stops and you no longer play together.\n\nClose anyway?")
        : null;

    public static string GameClosedText => L.T(
        "Je spel is dicht, maar je vriend speelt nog mee. Zonder jou kan je vriend niet verder: het spel staat daar stil en sluit na 5 minuten.\n\nWil je verder spelen? Klik dan op « Spelen ».",
        "Your game is closed, but your friend is still playing. Your friend cannot continue without you: their game pauses and closes after 5 minutes.\n\nWant to keep playing? Then click « Play ».");

    [DllImport("user32.dll")]
    static extern int GetSystemMetrics(int index);

    /// <summary>Windows sluit af of de gebruiker meldt zich af (SM_SHUTTINGDOWN): dan geen vragen meer.</summary>
    public static bool WindowsClosing => GetSystemMetrics(0x2000) != 0;
}
