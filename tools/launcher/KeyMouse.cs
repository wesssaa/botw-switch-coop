using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>
/// Toetsenbord en muis, het deel dat niet in Ryujinx past: Ryujinx kent maar een toets per knop en geen muis als rechterstick.
/// De eerste toets van elke knop staat gewoon in input_config; de muis en een tweede toets stuurt <see cref="MouseFeed"/> naar de
/// mod op deze pc. Zonder vensters, zodat de test alles kan nalopen.
/// </summary>
sealed class KeyMouse
{
    /// <summary>Zo heet « Toetsenbord en muis » in de launcher. In Ryujinx is het gewoon het toetsenbord ("0").</summary>
    public const string Id = "muis";
    /// <summary>Merkje op een indeling in de launcher; gaat er voor Ryujinx weer af.</summary>
    public const string Tag = "_botwcoop_muis";

    public const string LeftButton = "MuisLinks", RightButton = "MuisRechts", MiddleButton = "MuisMidden", BackButton = "MuisAchter", ForwardButton = "MuisVoor";
    public static readonly string[] MouseInputs = [LeftButton, RightButton, MiddleButton, BackButton, ForwardButton];
    public static bool IsMouse(string input) => input?.StartsWith("Muis", StringComparison.Ordinal) == true;
    public static bool IsSide(string input) => input is BackButton or ForwardButton;

    public const int MinSpeed = 20, MaxSpeed = 300, MinAim = 10, MaxAim = 100;

    /// <summary>Wat de launcher zelf doorgeeft: muisknop of tweede toets, naar de knop van de Switch.</summary>
    public Dictionary<string, string> Extra { get; private init; } = [];
    /// <summary>Zijknoppen: ja, nee, of null = zelf kijken.</summary>
    public bool? Side { get; set; }
    public bool Invert { get; set; }
    public int Speed { get; set; } = 100;
    /// <summary>Met de boog gericht: dit deel van de snelheid.</summary>
    public int Aim { get; set; } = 50;
    // Niet op de pagina: af te stellen in besturing.json (mouse_rules.hpp, Tuning).
    public int DeadZone { get; private init; } = 20;
    public int TailMs { get; private init; } = 180;

    static Dictionary<string, string> DefaultExtra() => new()
    {
        [LeftButton] = "Y", [RightButton] = "ZR", [MiddleButton] = "RightClick", [BackButton] = "ZL", [ForwardButton] = "L",
        ["Enter"] = "A", ["Up"] = "Up", ["Down"] = "Down", ["Left"] = "Left", ["Right"] = "Right",
    };

    public static KeyMouse Default() => new() { Extra = DefaultExtra() };

    public KeyMouse Clone() => From(ToJson());

    /// <summary>
    /// De toetsen in Ryujinx zelf. U, O en het cijferblok zijn er voor als de muis er even niet is: dan kun je nog alles.
    /// Geen Ctrl: die maakt in Ryujinx met een letter erbij een sneltoets (Ctrl+R start het spel opnieuw). Geen Tab: die verzet
    /// in Ryujinx de keuze naar zijn menu, en dan drukt de spatie daar op een knop.
    /// </summary>
    public static JsonObject Layout()
    {
        var entry = RyujinxInput.Default(PadDevice.Keyboard, true);
        foreach (var (slot, key) in new[]
        {
            ("LeftUp", "W"), ("LeftDown", "S"), ("LeftLeft", "A"), ("LeftRight", "D"), ("X", "Space"), ("B", "ShiftLeft"), ("A", "E"), ("Y", "U"),
            ("ZL", "Q"), ("ZR", "O"), ("L", "F"), ("R", "R"), ("LeftClick", "C"), ("RightClick", "V"), ("Plus", "I"), ("Minus", "M"),
            ("Left", "Number1"), ("Up", "Number2"), ("Right", "Number3"), ("Down", "G"),
            ("RightUp", "Keypad8"), ("RightDown", "Keypad5"), ("RightLeft", "Keypad4"), ("RightRight", "Keypad6"),
        })
            RyujinxInput.Set(entry, SlotOf(slot), key);
        entry[Tag] = true;
        return entry;
    }

    public static RyujinxInput.Slot SlotOf(string key) => RyujinxInput.KeySlots.First(s => s.Key == key);

    // ---- bewaren ----

    static int Number(JsonNode node, int otherwise, int min, int max) => node is JsonValue v && v.TryGetValue(out int n) ? Math.Clamp(n, min, max) : otherwise;
    static bool? Bool(JsonNode node) => node is JsonValue v && v.TryGetValue(out bool on) ? on : null;

    public static KeyMouse From(JsonObject json)
    {
        if (json == null)
            return Default();
        var extra = json["knoppen"] is JsonObject all
            ? all.Where(x => x.Value is JsonValue v && v.TryGetValue(out string s) && RyujinxInput.KeySlots.Any(k => k.Key == s)
                    && (MouseInputs.Contains(x.Key) || !IsMouse(x.Key) && Refused(x.Key) == null))
                .ToDictionary(x => x.Key, x => (string)x.Value)
            : DefaultExtra();
        return new KeyMouse
        {
            Extra = extra, Side = Bool(json["zijknoppen"]), Invert = Bool(json["omkeren"]) ?? false, Speed = Number(json["snelheid"], 100, MinSpeed, MaxSpeed),
            Aim = Number(json["boog"], 50, MinAim, MaxAim), DeadZone = Number(json["dode-zone"], 20, 0, 60), TailMs = Number(json["nadraaien-ms"], 180, 30, 1000),
        };
    }

    public JsonObject ToJson() => new()
    {
        ["knoppen"] = new JsonObject(Extra.Select(x => KeyValuePair.Create(x.Key, (JsonNode)x.Value))), ["zijknoppen"] = Side, ["omkeren"] = Invert,
        ["snelheid"] = Speed, ["boog"] = Aim, ["dode-zone"] = DeadZone, ["nadraaien-ms"] = TailMs,
    };

    // ---- wat zit waar ----

    /// <summary>Alle toetsen en muisknoppen van een knop van de Switch: eerst de muis, dan de toets in Ryujinx, dan de rest.</summary>
    public List<string> InputsOf(JsonObject entry, string slot)
    {
        var mine = Extra.Where(x => x.Value == slot).Select(x => x.Key).ToList();
        var key = RyujinxInput.Get(entry, SlotOf(slot));
        return [.. MouseInputs.Where(mine.Contains), .. key == RyujinxInput.Unbound ? [] : new[] { key }, .. mine.Where(x => !IsMouse(x) && x != key)];
    }

    /// <summary>De knop van de Switch bij een toets of muisknop, of null.</summary>
    public string SlotAt(JsonObject entry, string input) => Extra.GetValueOrDefault(input)
        ?? (IsMouse(input) ? null : RyujinxInput.KeySlots.FirstOrDefault(s => RyujinxInput.Get(entry, s) == input)?.Key);

    /// <summary>Waarom deze toets niet kan, of null als hij mag.</summary>
    public static string Refused(string input) => input switch
    {
        "Escape" => L.T("Esc maakt de muis los en opent de vraag van Ryujinx om te stoppen.", "Esc releases the mouse and opens Ryujinx's question to stop."),
        "AltLeft" or "AltRight" => L.T("Alt maakt de muis los.", "Alt releases the mouse."),
        "ControlLeft" or "ControlRight" => L.T("Ctrl kan niet: Ctrl+R start het spel in Ryujinx opnieuw.", "Ctrl is not possible: Ctrl+R restarts the game in Ryujinx."),
        "Tab" => L.T("Tab kan niet: die springt in Ryujinx naar het menu.", "Tab is not possible: it jumps to the menu in Ryujinx."),
        "WinLeft" or "WinRight" or "Menu" => L.T("Die toets is van Windows.", "That key belongs to Windows."),
        _ when input.Length is 2 or 3 && input[0] == 'F' && char.IsDigit(input[1]) => L.T("De F-toetsen zijn van Ryujinx.", "The F keys belong to Ryujinx."),
        _ => null,
    };

    // ---- veranderen ----

    /// <summary>
    /// Zet een toets of muisknop op een knop van de Switch. replace = wat hij vervangt; null = de toets of muisknop die er al voor
    /// deze knop is, van dezelfde soort. Zat hij al ergens, dan krijgt die andere knop de oude terug (ruilen). Onwaar = kan niet:
    /// lopen gaat alleen met een toets.
    /// </summary>
    public bool Assign(JsonObject entry, string slot, string input, string replace = null)
    {
        var from = SlotAt(entry, input);
        if (IsMouse(input) && !CanExtra(slot))
            return false;
        if (replace != null && IsMouse(replace) != IsMouse(input))
            replace = null;   // een toets komt nooit in plaats van een muisknop of andersom, maar ernaast
        if (from == slot && replace == null || input == replace)
            return true;
        var old = replace ?? InputsOf(entry, slot).FirstOrDefault(x => IsMouse(x) == IsMouse(input));
        var mainFrom = from != null && !IsMouse(input) && RyujinxInput.Get(entry, SlotOf(from)) == input;
        var mainHere = old == null ? !IsMouse(input) && RyujinxInput.Get(entry, SlotOf(slot)) == RyujinxInput.Unbound : RyujinxInput.Get(entry, SlotOf(slot)) == old;
        void Remove(string x)
        {
            if (x != null)
                Extra.Remove(x);
        }
        Remove(input);
        Remove(old);
        if (mainFrom)
            RyujinxInput.Set(entry, SlotOf(from), RyujinxInput.Unbound);
        if (mainHere)
            RyujinxInput.Set(entry, SlotOf(slot), RyujinxInput.Unbound);
        Put(entry, slot, input, mainHere);
        if (from != null && from != slot && old != null)
            Put(entry, from, old, mainFrom);
        // Een toets die Ryujinx zelf kan, liefst daar: die werkt ook zonder de launcher.
        foreach (var s in new[] { slot, from }.OfType<string>().Distinct())
            if (RyujinxInput.Get(entry, SlotOf(s)) == RyujinxInput.Unbound && InputsOf(entry, s).FirstOrDefault(x => !IsMouse(x)) is { } key)
            {
                Extra.Remove(key);
                RyujinxInput.Set(entry, SlotOf(s), key);
            }
        return true;
    }

    void Put(JsonObject entry, string slot, string input, bool main)
    {
        if (main && !IsMouse(input))
            RyujinxInput.Set(entry, SlotOf(slot), input);
        else
            Extra[input] = slot;
    }

    // ---- naar de mod ----

    /// <summary>De bit van een knop in de Switch (nn::hid, HidNpadButton). De sticks kan de launcher niet geven: 0.</summary>
    public static uint Bit(string slot) => slot switch
    {
        "A" => 1, "B" => 1 << 1, "X" => 1 << 2, "Y" => 1 << 3, "LeftClick" => 1 << 4, "RightClick" => 1 << 5, "L" => 1 << 6, "R" => 1 << 7,
        "ZL" => 1 << 8, "ZR" => 1 << 9, "Plus" => 1 << 10, "Minus" => 1 << 11, "Left" => 1 << 12, "Up" => 1 << 13, "Right" => 1 << 14, "Down" => 1 << 15,
        _ => 0,
    };

    /// <summary>Kan dit ook met een muisknop of een tweede toets? Lopen niet: dat doet alleen Ryujinx.</summary>
    public static bool CanExtra(string slot) => Bit(slot) != 0;

    public uint Bits(Func<string, bool> down) => Extra.Aggregate(0u, (bits, x) => down(x.Key) ? bits | Bit(x.Value) : bits);

    /// <summary>De regel voor de mod (mouse_rules.hpp, ParseLine). De tellers lopen door en mogen rondgaan.</summary>
    public string Line(uint x, uint y, uint wheel, uint buttons, bool grabbed) =>
        $"M {x} {y} {wheel} {buttons:x} {(grabbed ? 1 : 0)} {Speed} {Aim} {DeadZone} {TailMs} {(Invert ? 1 : 0)}\n";
}
