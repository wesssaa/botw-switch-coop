namespace BotwCoopLauncher;

/// <summary>
/// De kleur van elke speler, dezelfde als in het spel (plugin/overlay/source/program/players.hpp) : P1 (de host) blauw, P2 rood,
/// P3 groen, P4 geel. tools/test_player_colors.py kijkt of alle lijsten gelijk zijn.
/// </summary>
static class PlayerColors
{
    static readonly int[] Rgb = { 0x4a9eff, 0xff4a42, 0x4ad760, 0xffd92e };

    /// <param name="number">Spelernummer, 1 tot en met 4.</param>
    public static Color Of(int number) => Color.FromArgb(unchecked((int)0xFF000000) | Rgb[number - 1]);
}
