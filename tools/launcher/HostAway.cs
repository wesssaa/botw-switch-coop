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
    public static volatile HostClose Closed;

    /// <summary>Blijft in de launcher staan tot de speler weer op Spelen klikt.</summary>
    public static string ClosedStatus => L.T("Het spel is gesloten omdat de host weg was · klik op « Spelen » als de host er weer is",
        "The game was closed because the host was gone · click « Play » once the host is back");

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
        guests > 1 ? L.T($"Er spelen nog {guests} vrienden mee. Als je de launcher sluit, stopt de server en kunnen zij niet verder.\n\nToch sluiten?",
                $"{guests} friends are still playing. If you close the launcher, the server stops and they cannot continue.\n\nClose anyway?")
        : guests > 0 ? L.T("Je vriend speelt nog mee. Als je de launcher sluit, stopt de server en kan je vriend niet verder.\n\nToch sluiten?",
                "Your friend is still playing. If you close the launcher, the server stops and your friend cannot continue.\n\nClose anyway?")
        : gameRunning ? L.T("Het spel draait nog. Als je de launcher sluit, stopt de server en speel je niet meer samen.\n\nToch sluiten?",
                "The game is still running. If you close the launcher, the server stops and you no longer play together.\n\nClose anyway?")
        : null;

    public static string GameClosedText(int guests) => guests > 1 ? L.T(
        $"Je spel is dicht, maar er spelen nog {guests} vrienden mee. Zonder jou kunnen zij niet verder: het spel staat daar stil en sluit na 5 minuten.\n\nWil je verder spelen? Klik dan op « Spelen ».",
        $"Your game is closed, but {guests} friends are still playing. They cannot continue without you: their game pauses and closes after 5 minutes.\n\nWant to keep playing? Then click « Play ».")
        : L.T(
        "Je spel is dicht, maar je vriend speelt nog mee. Zonder jou kan je vriend niet verder: het spel staat daar stil en sluit na 5 minuten.\n\nWil je verder spelen? Klik dan op « Spelen ».",
        "Your game is closed, but your friend is still playing. Your friend cannot continue without you: their game pauses and closes after 5 minutes.\n\nWant to keep playing? Then click « Play ».");

    [DllImport("user32.dll")]
    static extern int GetSystemMetrics(int index);

    /// <summary>Windows sluit af of de gebruiker meldt zich af (SM_SHUTTINGDOWN): dan geen vragen meer.</summary>
    public static bool WindowsClosing => GetSystemMetrics(0x2000) != 0;
}

/// <summary>
/// De mod heeft het spel gesloten (en daarvoor opgeslagen). Het venster van Ryujinx kan dan blijven staan, soms met de vraag of je
/// echt wilt stoppen. Eerst twee keer netjes vragen om te sluiten; pas als het spel aantoonbaar stil is, Ryujinx stoppen. Alleen het
/// proces dat de launcher zelf startte.
/// </summary>
sealed class HostClose(Process game)
{
    public enum Step { Wait, Ask, Stop }

    public const double AskAfter = 5, AskAgainAfter = 15, StopAfter = 40, Quiet = 30, GiveUpAfter = 600;

    public Process Game { get; } = game;
    readonly Stopwatch _since = Stopwatch.StartNew();
    double _lastLine;
    volatile bool _otherGame;

    /// <summary>Test: de tijd sneller laten lopen.</summary>
    internal double Speed = 1;
    double Now => _since.Elapsed.TotalSeconds * Speed;

    /// <summary>Elke regel van Ryujinx na het sluiten. Komt er nog een van de mod, dan leeft het spel nog (en slaat misschien op).</summary>
    public void Feed(string line)
    {
        if (line.Contains("[botw-coop]", StringComparison.Ordinal))
            Interlocked.Exchange(ref _lastLine, Now);
        else if (line.Contains("LoadGuestApplication", StringComparison.Ordinal))
            _otherGame = true;
    }

    /// <summary>Wat er nu moet gebeuren. <paramref name="gui"/>: de speler opende Ryujinx zelf, dan alleen vragen.</summary>
    public static Step Next(double since, double lastLine, int asked, bool gui) =>
        asked == 0 && since >= AskAfter || asked == 1 && since >= AskAgainAfter ? Step.Ask
        : !gui && asked >= 2 && since >= StopAfter && since - lastLine >= Quiet ? Step.Stop : Step.Wait;

    public async Task CloseAsync(bool gui, Action<string> log)
    {
        try
        {
            for (int asked = 0; !Game.HasExited && !_otherGame && Now < GiveUpAfter; await Task.Delay(Speed > 1 ? 10 : 500))
                switch (Next(Now, Volatile.Read(ref _lastLine), asked, gui))
                {
                    case Step.Ask:
                        asked++;
                        Game.Refresh();   // het venster van nu, niet dat van het begin
                        Game.CloseMainWindow();
                        break;
                    case Step.Stop:
                        log?.Invoke(L.T("Ryujinx bleef openstaan nadat het spel gesloten was: afgesloten.", "Ryujinx stayed open after the game was closed: shut down."));
                        Game.Kill(true);
                        return;
                }
        }
        catch (Exception e) when (e is InvalidOperationException or System.ComponentModel.Win32Exception) { }   // net gesloten
    }
}
