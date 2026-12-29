namespace BotwCoopLauncher;

/// <summary>
/// Samen-functies: staan altijd aan, er is geen keuze meer (wens van de gebruiker, 22-12-2026). Oude keuzes in launcher.json
/// tellen niet. De regels =1 blijven in botw-coop.txt, want een oudere mod heeft nachtvijanden standaard uit.
/// </summary>
static class Together
{
    static readonly string[] Keys =
    {
        "tree_fall", "fires_placed", "raft", "night_enemies", "far_jump", "partner_enemy_safe", "rune_share", "share_armor", "share_rupees",
        "minigames",   // de mod laat ze zonder deze regel uit (config.hpp, g_Minigames)
    };

    public static readonly string[] Lines = Keys.Select(x => x + "=1").ToArray();

    /// <summary>Een regel van een samen-functie in botw-coop.txt, ook een oude =0 (om te vervangen).</summary>
    public static bool IsLine(string line) => Keys.Any(x => line.StartsWith(x + "=", StringComparison.Ordinal));
}
