using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>
/// Toetsenbord en muis, het deel dat niet in Ryujinx past: Ryujinx kent maar een toets per knop en geen muis als rechterstick.
/// De eerste toets van elke knop staat gewoon in input_config; de muis en een tweede toets stuurt <see cref="MouseFeed"/> naar de
/// mod op deze pc. Zonder vensters, zodat de test alles kan nalopen.
/// </summary>
sealed partial class KeyMouse
{
    /// <summary>Zo heet « Toetsenbord en muis » in de launcher. In Ryujinx is het gewoon het toetsenbord ("0").</summary>
    public const string Id = "muis";
    /// <summary>Merkje op een indeling in de launcher; gaat er voor Ryujinx weer af.</summary>
    public const string Tag = "_botwcoop_muis";

    public const string LeftButton = "MuisLinks", RightButton = "MuisRechts", MiddleButton = "MuisMidden", BackButton = "MuisAchter", ForwardButton = "MuisVoor";
    public static readonly string[] MouseInputs = [LeftButton, RightButton, MiddleButton, BackButton, ForwardButton];
    public static bool IsMouse(string input) => input?.StartsWith("Muis", StringComparison.Ordinal) == true;
    public static bool IsSide(string input) => input is BackButton or ForwardButton;

    /// <summary>
    /// Twee knoppen die de Switch niet heeft: de mod doet ze zelf. Bogen kiezen (vasthouden en scrollen) en whistle sprinten (fluiten
    /// vast en snel B, dan rent Link zonder uithoudingsvermogen). Ze staan nooit in Ryujinx, alleen hier.
    /// </summary>
    public const string Bows = "Bows", WhistleRun = "WhistleRun";
    public static bool IsOwn(string slot) => slot is Bows or WhistleRun;

    public const int MinSpeed = 20, MaxSpeed = 300, MinAim = 10, MaxAim = 100;
    /// <summary>2 = met bogen en whistle sprinten, 3 = met Tab voor het menu naast I (proef), 4 = alleen Tab, 5 = zijknoppen omgewisseld (voor = schild, achter = rune). Wat ouder is gaat een keer mee door <see cref="Renew"/>.</summary>
    public const int Newest = 5;
    public int Version { get; private init; } = Newest;

    /// <summary>Wat de launcher zelf doorgeeft: muisknop of tweede toets, naar de knop van de Switch.</summary>
    public Dictionary<string, string> Extra { get; private init; } = [];
    /// <summary>Zijknoppen: ja, nee, of null = zelf kijken.</summary>
    public bool? Side { get; set; }
    public bool Invert { get; set; }
    public int Speed { get; set; } = 100;
    /// <summary>Met de boog gericht: dit deel van de snelheid.</summary>
    public int Aim { get; set; } = 65;
    // Niet op de pagina: af te stellen in besturing.json (mouse_rules.hpp, Tuning).
    public int DeadZone { get; private init; } = 20;
    public int TailMs { get; private init; } = 180;

    static Dictionary<string, string> DefaultExtra() => new()
    {
        [LeftButton] = "Y", [RightButton] = "ZR", [MiddleButton] = "RightClick", [BackButton] = "L", [ForwardButton] = "ZL",
        ["Enter"] = "A", ["Up"] = "Up", ["Down"] = "Down", ["Left"] = "Left", ["Right"] = "Right",
        ["Number3"] = Bows, ["T"] = WhistleRun, [Tab] = "Plus",
    };

    /// <summary>
    /// Tab gaat altijd via de launcher, nooit via Ryujinx: daar verzet hij de keuze naar de menubalk, en dan drukt de spatie op een knop.
    /// Zolang de muis vast zit houdt <see cref="ReleaseKeys"/> hem daar weg.
    /// </summary>
    public const string Tab = "Tab";
    /// <summary>Kan alleen de launcher dit doorgeven, en Ryujinx niet?</summary>
    public static bool OnlyExtra(string input) => IsMouse(input) || input == Tab;

    /// <summary>De standaard van V1.2, om te zien of iemand zelf iets veranderde.</summary>
    static Dictionary<string, string> OldExtra() => new(DefaultExtra().Where(x => !IsOwn(x.Value) && x.Key != Tab)) { [BackButton] = "ZL", [ForwardButton] = "L" };
    /// <summary>De toetsen toen het menu nog op I zat.</summary>
    internal static JsonObject LayoutWithI()
    {
        var entry = Layout();
        RyujinxInput.Set(entry, SlotOf("Plus"), "I");
        return entry;
    }
    internal static JsonObject OldLayout()
    {
        var entry = LayoutWithI();
        RyujinxInput.Set(entry, SlotOf("Right"), "Number3");
        return entry;
    }
    internal static KeyMouse Old() => new() { Extra = OldExtra(), Aim = 50, Version = 1 };

    /// <summary>
    /// Van V1.2 naar nu. Wie nog precies de oude toetsen heeft, krijgt de nieuwe (3 = bogen, 4 = wapens, T = whistle sprinten). Wie zelf
    /// iets koos houdt alles, en krijgt de twee nieuwe knoppen erbij op een vrije toets. De snelheid met de boog gaat alleen mee als
    /// werkelijk alles nog standaard is. Het menu gaat van I naar Tab als het nog op de standaard staat.
    /// </summary>
    /// <param name="saved">Wat er in besturing.json over de muis staat, of null.</param>
    public static (JsonObject Layout, KeyMouse Mouse) Renew(JsonObject layout, JsonObject saved)
    {
        var mouse = saved == null ? Old() : From(saved);
        if (mouse.Version >= Newest)
            return (layout, mouse);
        layout = (JsonObject)layout.DeepClone();
        if (mouse.Version >= 2)
            return (layout, mouse.MenuOnTab(layout, mouse.Version).SidesTurned(mouse.Version));
        var usual = mouse.Extra.Count == OldExtra().Count && OldExtra().All(x => mouse.Extra.GetValueOrDefault(x.Key) == x.Value)
            && (RyujinxInput.SameLayout(layout, OldLayout()) || RyujinxInput.SameLayout(layout, LayoutWithI()) || RyujinxInput.SameLayout(layout, Layout()));
        var untouched = usual && mouse is { Speed: 100, Aim: 50, Invert: false, Side: null, DeadZone: 20, TailMs: 180 };
        if (usual)
            RyujinxInput.Set(layout, SlotOf("Right"), "Number4");
        var next = new KeyMouse
        {
            Extra = usual ? DefaultExtra() : new(mouse.Extra), Side = mouse.Side, Invert = mouse.Invert, Speed = mouse.Speed, Aim = untouched ? 65 : mouse.Aim,
            DeadZone = mouse.DeadZone, TailMs = mouse.TailMs, Changed = mouse.Changed,
        };
        foreach (var slot in new[] { Bows, WhistleRun })
            if (!next.Extra.ContainsValue(slot))
                next.Free(layout, slot);
        return (layout, next.MenuOnTab(layout, mouse.Version).SidesTurned(mouse.Version));
    }

    /// <summary>
    /// De twee zijknoppen omgewisseld: voor is schild, achter is rune. Alleen als ze allebei nog precies op de oude standaard staan; veranderde
    /// de speler er een, dan blijven ze allebei. Veranderde hij er een in een situatie, dan blijft ook daar alles zoals hij het kent.
    /// </summary>
    KeyMouse SidesTurned(int was)
    {
        if (was >= 5 || Extra.GetValueOrDefault(BackButton) != "ZL" || Extra.GetValueOrDefault(ForwardButton) != "L")
            return this;
        foreach (var own in Changed.Values.Where(x => x.ContainsKey(BackButton) || x.ContainsKey(ForwardButton)))
        {
            own.TryAdd(BackButton, "ZL");
            own.TryAdd(ForwardButton, "L");
        }
        (Extra[BackButton], Extra[ForwardButton]) = ("L", "ZL");
        return this;
    }

    /// <summary>
    /// Een toets voor het menu is genoeg: Tab in plaats van I. Alleen bij wie daar niets aan veranderde. Een andere toets, een tweede toets,
    /// een muisknop, of Tab voor iets anders: dan blijft alles zoals het is.
    /// </summary>
    KeyMouse MenuOnTab(JsonObject layout, int was)
    {
        var json = ToJson();
        json["versie"] = Newest;
        var next = From(json);
        if (was >= 4)
            return next;   // die koos zijn menutoets al met Tab erbij
        // In versie 3 hoorden I en Tab samen bij de standaard; daar is alleen I dus een eigen keuze.
        if (next.InputsOf(layout, "Plus") is var now && now.Contains("I") && now.All(x => x is "I" or Tab) && next.SlotAt(layout, Tab) is null or "Plus" && (was != 3 || now.Contains(Tab)))
        {
            next.Extra.Remove("I");
            RyujinxInput.Set(layout, SlotOf("Plus"), RyujinxInput.Unbound);
            next.Extra[Tab] = "Plus";
        }
        return next;
    }

    /// <summary>Zet een van onze eigen knoppen op de eerste toets die nog niets doet.</summary>
    void Free(JsonObject entry, string slot)
    {
        string[] keys = slot == Bows ? ["Number3", "Number4", "Number5", "Number6", "Z", "X", "B", "H"] : ["T", "X", "Z", "H", "Y", "B", "J", "K", "N"];
        if (keys.FirstOrDefault(k => SlotAt(entry, k) == null) is { } key)
            Extra[key] = slot;
    }

    /// <summary>De toetsen in Ryujinx zijn net veranderd (« Terug »). Zit een van onze knoppen nu op dezelfde toets, dan neemt die een vrije. Waar = veranderd.</summary>
    public bool Settle(JsonObject entry)
    {
        var taken = Extra.Where(x => IsOwn(x.Value) && RyujinxInput.KeySlots.Any(s => RyujinxInput.Get(entry, s) == x.Key)).ToList();
        foreach (var (key, _) in taken)
            Extra.Remove(key);
        foreach (var (_, slot) in taken)
            if (!Extra.ContainsValue(slot))
                Free(entry, slot);
        return taken.Count > 0;
    }

    public static KeyMouse Default() => new() { Extra = DefaultExtra() };

    public KeyMouse Clone() => From(ToJson());

    /// <summary>
    /// De toetsen in Ryujinx zelf. U, O en het cijferblok zijn er voor als de muis er even niet is: dan kun je nog alles.
    /// Geen Ctrl: die maakt in Ryujinx met een letter erbij een sneltoets (Ctrl+R start het spel opnieuw). Het menu
    /// staat hier leeg: dat is Tab, en die gaat via de launcher (<see cref="Tab"/>).
    /// </summary>
    public static JsonObject Layout()
    {
        var entry = RyujinxInput.Default(PadDevice.Keyboard, true);
        foreach (var (slot, key) in new[]
        {
            ("LeftUp", "W"), ("LeftDown", "S"), ("LeftLeft", "A"), ("LeftRight", "D"), ("X", "Space"), ("B", "ShiftLeft"), ("A", "E"), ("Y", "U"),
            ("ZL", "Q"), ("ZR", "O"), ("L", "F"), ("R", "R"), ("LeftClick", "C"), ("RightClick", "V"), ("Plus", RyujinxInput.Unbound), ("Minus", "M"),
            ("Left", "Number1"), ("Up", "Number2"), ("Right", "Number4"), ("Down", "G"),
            ("RightUp", "Keypad8"), ("RightDown", "Keypad5"), ("RightLeft", "Keypad4"), ("RightRight", "Keypad6"),
        })
            RyujinxInput.Set(entry, SlotOf(slot), key);
        entry[Tag] = true;
        return entry;
    }

    static readonly RyujinxInput.Slot[] s_own = [new(Bows, "", "", "Bogen kiezen", "Choose bows"), new(WhistleRun, "", "", "Whistle sprinten", "Whistle sprint")];
    public static RyujinxInput.Slot SlotOf(string key) => s_own.FirstOrDefault(s => s.Key == key) ?? RyujinxInput.KeySlots.First(s => s.Key == key);

    /// <summary>
    /// Vaste sneltoetsen van het venster van Ryujinx (MainWindow.axaml, nagekeken tot en met 21-12-2026; ze staan niet in Config.json).
    /// F9 wisselt tussen tv en handheld, F11 en Alt+Enter volledig scherm, Esc stoppen. Met Ctrl: A, B, C, M, O, R en S. Alt en Tab gaan naar
    /// de menubalk. Van deze toetsen blijven we af, behalve Tab en Esc: die houdt <see cref="ReleaseKeys"/> daar weg.
    /// </summary>
    public static readonly string[] RyujinxKeys = ["F9", "F11", "Escape", Tab, "AltLeft", "AltRight", "ControlLeft", "ControlRight"];

    // ---- bewaren ----

    static int Number(JsonNode node, int otherwise, int min, int max) => node is JsonValue v && v.TryGetValue(out int n) ? Math.Clamp(n, min, max) : otherwise;
    static bool? Bool(JsonNode node) => node is JsonValue v && v.TryGetValue(out bool on) ? on : null;

    public static KeyMouse From(JsonObject json)
    {
        if (json == null)
            return Default();
        var extra = json["knoppen"] is JsonObject all
            ? all.Where(x => x.Value is JsonValue v && v.TryGetValue(out string s) && (IsOwn(s) || RyujinxInput.KeySlots.Any(k => k.Key == s))
                    && (MouseInputs.Contains(x.Key) || !IsMouse(x.Key) && Refused(x.Key) == null))
                .ToDictionary(x => x.Key, x => (string)x.Value)
            : null;
        var version = Number(json["versie"], 1, 1, 1000);
        return new KeyMouse
        {
            Version = version, Extra = extra ?? (version < 2 ? OldExtra() : DefaultExtra()), Side = Bool(json["zijknoppen"]), Invert = Bool(json["omkeren"]) ?? false, Speed = Number(json["snelheid"], 100, MinSpeed, MaxSpeed),
            Aim = Number(json["boog"], version < 2 ? 50 : 65, MinAim, MaxAim), DeadZone = Number(json["dode-zone"], 20, 0, 60), TailMs = Number(json["nadraaien-ms"], 180, 30, 1000),
            Changed = ChangedFrom(json["situaties"] as JsonObject),
        };
    }

    public JsonObject ToJson()
    {
        var json = Common();
        if (Changed.Count > 0)
            json["situaties"] = ChangedToJson();
        return json;
    }

    JsonObject Common() => new()
    {
        ["knoppen"] = new JsonObject(Extra.Select(x => KeyValuePair.Create(x.Key, (JsonNode)x.Value))), ["zijknoppen"] = Side, ["omkeren"] = Invert,
        ["versie"] = Version, ["snelheid"] = Speed, ["boog"] = Aim, ["dode-zone"] = DeadZone, ["nadraaien-ms"] = TailMs,
    };

    // ---- wat zit waar ----

    /// <summary>Alle toetsen en muisknoppen van een knop van de Switch: eerst de muis, dan de toets in Ryujinx, dan de rest.</summary>
    public List<string> InputsOf(JsonObject entry, string slot)
    {
        var mine = Extra.Where(x => x.Value == slot).Select(x => x.Key).ToList();
        var key = RyujinxInput.Get(entry, SlotOf(slot));
        return [.. MouseInputs.Where(mine.Contains), .. key == RyujinxInput.Unbound ? [] : new[] { key }, .. mine.Where(x => !IsMouse(x) && x != key)];
    }

    /// <summary>De zijknoppen van een knop van de Switch.</summary>
    public IEnumerable<string> SidesOf(string slot) => new[] { BackButton, ForwardButton }.Where(b => Extra.GetValueOrDefault(b) == slot);

    /// <summary>De knop van de Switch bij een toets of muisknop, of null.</summary>
    public string SlotAt(JsonObject entry, string input) => Extra.GetValueOrDefault(input)
        ?? (IsMouse(input) ? null : RyujinxInput.KeySlots.FirstOrDefault(s => RyujinxInput.Get(entry, s) == input)?.Key);

    /// <summary>Waarom deze toets niet kan, of null als hij mag.</summary>
    public static string Refused(string input) => input switch
    {
        "Escape" => L.T("Esc maakt de muis los. Is hij al los, dan vraagt Ryujinx of je wilt stoppen.", "Esc releases the mouse. If it is already free, Ryujinx asks if you want to stop."),
        "AltLeft" or "AltRight" => L.T("Alt maakt de muis los.", "Alt releases the mouse."),
        "ControlLeft" or "ControlRight" => L.T("Ctrl kan niet: Ctrl+R start het spel in Ryujinx opnieuw.", "Ctrl is not possible: Ctrl+R restarts the game in Ryujinx."),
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
        if (!Can(input, slot))
            return false;
        if (replace != null && IsMouse(replace) != IsMouse(input))
            replace = null;   // een toets komt nooit in plaats van een muisknop of andersom, maar ernaast
        if (from == slot && replace == null || input == replace)
            return true;
        var old = replace ?? InputsOf(entry, slot).FirstOrDefault(x => IsMouse(x) == IsMouse(input));
        if (from != null && from != slot && old != null && !Can(old, from))
            return false;   // ruilen zou lopen op Tab zetten
        var mainFrom = from != null && !IsMouse(input) && RyujinxInput.Get(entry, SlotOf(from)) == input;
        var mainHere = !IsOwn(slot) && (old == null ? !IsMouse(input) && RyujinxInput.Get(entry, SlotOf(slot)) == RyujinxInput.Unbound : RyujinxInput.Get(entry, SlotOf(slot)) == old);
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
        foreach (var s in new[] { slot, from }.OfType<string>().Distinct().Where(s => !IsOwn(s)))
            if (RyujinxInput.Get(entry, SlotOf(s)) == RyujinxInput.Unbound && InputsOf(entry, s).FirstOrDefault(x => !OnlyExtra(x)) is { } key)
            {
                Extra.Remove(key);
                RyujinxInput.Set(entry, SlotOf(s), key);
            }
        return true;
    }

    void Put(JsonObject entry, string slot, string input, bool main)
    {
        if (main && !OnlyExtra(input))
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
        Bows => 0x10000, WhistleRun => 0x20000,   // afspraak met de mod: geen knoppen van de Switch
        _ => 0,
    };

    /// <summary>Kan dit ook met een muisknop of een tweede toets? Lopen niet: dat doet alleen Ryujinx.</summary>
    public static bool CanExtra(string slot) => Bit(slot) != 0;

    /// <summary>De muisknop zelf, naast wat hij in het spel doet: daarmee klikt de mod in de menu's. Afspraak met de mod.</summary>
    static uint MouseBit(string input) => input switch
    {
        LeftButton => 0x40000, RightButton => 0x80000, MiddleButton => 0x100000, BackButton => 0x200000, ForwardButton => 0x400000, _ => 0,
    };

    public uint Bits(Func<string, bool> down) => Extra.Where(x => down(x.Key)).Aggregate(0u, (bits, x) => bits | Bit(x.Value))
        | MouseInputs.Where(down).Aggregate(0u, (bits, x) => bits | MouseBit(x));

    /// <summary>De regel voor de mod (mouse_rules.hpp, ParseLine). De tellers lopen door en mogen rondgaan.</summary>
    public string Line(uint x, uint y, uint wheel, uint buttons, bool grabbed) =>
        $"M {x} {y} {wheel} {buttons:x} {(grabbed ? 1 : 0)} {Speed} {Aim} {DeadZone} {TailMs} {(Invert ? 1 : 0)}\n";

    /// <summary>De knop om ingedrukt te houden: linker stick is ja, rechter stick is nee. Liefst een toets: een wiel vasthouden is lastig. Null = geen.</summary>
    public string HoldInput(JsonObject entry, bool yes) => MainInput(entry, yes ? "LeftClick" : "RightClick");

    /// <summary>De ene toets die we bij een knop noemen: een toets als die er is, anders de muisknop. Null = geen.</summary>
    public string MainInput(JsonObject entry, string slot) => InputsOf(entry, slot) is var all && all.Find(x => !IsMouse(x)) is { } key ? key : all.FirstOrDefault();

    /// <summary>De regel « K ja nee » voor de teksten in het spel: elk hooguit 12 gewone tekens, « _ » voor een spatie (anders negeert de mod de hele regel), « - » als er geen is.</summary>
    public string HoldLine(JsonObject entry, bool physical) => $"K {Plain(HoldInput(entry, true), physical)} {Plain(HoldInput(entry, false), physical)}\n";

    internal static string Plain(string input, bool physical)
    {
        if (input == null)
            return "-";
        var name = input switch
        {
            LeftButton => L.T("Muis_links", "Left_mouse"), RightButton => L.T("Muis_rechts", "Right_mouse"), MiddleButton => L.T("Muiswiel", "Wheel"),
            BackButton => L.T("Zij_achter", "Side_back"), ForwardButton => L.T("Zij_voor", "Side_front"),
            _ when input.StartsWith("Keypad", StringComparison.Ordinal) => "Num_" + input[6..],
            _ => ControlNames.Of(PadKind.Keyboard, input, physical).Replace(' ', '_'),
        };
        static bool Fine(string s) => s.Length is > 0 and <= 12 && s != "-" && s.All(c => c is > ' ' and < (char)127);
        return Fine(name) ? name : input.StartsWith("Number", StringComparison.Ordinal) ? input[6..] : Fine(input) ? input : "?";
    }
}
