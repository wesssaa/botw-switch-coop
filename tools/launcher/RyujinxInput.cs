using System.Text.Json;
using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>
/// De besturing van Player 1 (of Handheld) in de instellingen van Ryujinx: lezen, een ander apparaat kiezen, knoppen omzetten.
/// Uit de bron van Ryujinx (1.3.3 tot en met Canary 1.4.18): input_config bepaalt de knoppen, player_input_assignments (vanaf
/// Canary 1.3.323) welke apparaten erbij horen. Andere spelers en onbekende velden blijven zoals ze zijn, en er wordt nooit
/// geschreven terwijl Ryujinx open is: die zet zijn eigen stand bij het sluiten terug.
/// </summary>
static class RyujinxInput
{
    // ---- de knoppen ----

    /// <summary>Een knop van de Switch: waar hij in input_config staat en hoe hij heet.</summary>
    public sealed record Slot(string Key, string Part, string Field, string Nl, string En)
    {
        public string Label => L.T(Nl, En);
    }

    const string LeftPad = "left_joycon", RightPad = "right_joycon", LeftStick = "left_joycon_stick", RightStick = "right_joycon_stick";

    static readonly Slot[] s_both =
    [
        new("A", RightPad, "button_a", "A", "A"), new("B", RightPad, "button_b", "B", "B"),
        new("X", RightPad, "button_x", "X", "X"), new("Y", RightPad, "button_y", "Y", "Y"),
        new("L", LeftPad, "button_l", "L", "L"), new("ZL", LeftPad, "button_zl", "ZL", "ZL"),
        new("R", RightPad, "button_r", "R", "R"), new("ZR", RightPad, "button_zr", "ZR", "ZR"),
        new("Minus", LeftPad, "button_minus", "Min (−)", "Minus (−)"), new("Plus", RightPad, "button_plus", "Plus (+)", "Plus (+)"),
        new("Up", LeftPad, "dpad_up", "Kruis omhoog", "D-pad up"), new("Down", LeftPad, "dpad_down", "Kruis omlaag", "D-pad down"),
        new("Left", LeftPad, "dpad_left", "Kruis links", "D-pad left"), new("Right", LeftPad, "dpad_right", "Kruis rechts", "D-pad right"),
        new("LeftClick", LeftStick, "stick_button", "Linker stick indrukken", "Press left stick"),
        new("RightClick", RightStick, "stick_button", "Rechter stick indrukken", "Press right stick"),
    ];
    static readonly Slot[] s_padOnly =
    [
        new("LeftStick", LeftStick, "joystick", "Linker stick", "Left stick"), new("RightStick", RightStick, "joystick", "Rechter stick", "Right stick"),
    ];
    static readonly Slot[] s_keysOnly =
    [
        new("LeftUp", LeftStick, "stick_up", "Linker stick omhoog", "Left stick up"), new("LeftDown", LeftStick, "stick_down", "Linker stick omlaag", "Left stick down"),
        new("LeftLeft", LeftStick, "stick_left", "Linker stick links", "Left stick left"), new("LeftRight", LeftStick, "stick_right", "Linker stick rechts", "Left stick right"),
        new("RightUp", RightStick, "stick_up", "Rechter stick omhoog", "Right stick up"), new("RightDown", RightStick, "stick_down", "Rechter stick omlaag", "Right stick down"),
        new("RightLeft", RightStick, "stick_left", "Rechter stick links", "Right stick left"), new("RightRight", RightStick, "stick_right", "Rechter stick rechts", "Right stick right"),
    ];

    public static readonly Slot[] PadSlots = [.. s_both, .. s_padOnly];
    public static readonly Slot[] KeySlots = [.. s_both, .. s_keysOnly];
    public static Slot[] SlotsOf(JsonObject entry) => IsKeyboard(entry) ? KeySlots : PadSlots;

    public const string Unbound = "Unbound";

    public static string Get(JsonObject entry, Slot slot) => Text((entry?[slot.Part] as JsonObject)?[slot.Field]) switch
    {
        null or "" => Unbound,
        "Back" => "Minus",   // andere namen voor dezelfde knop in Ryujinx
        "Start" => "Plus",
        var x => x,
    };

    internal static void Set(JsonObject entry, Slot slot, string value)
    {
        if (entry[slot.Part] is not JsonObject part)
            entry[slot.Part] = part = new JsonObject();
        part[slot.Field] = value;
    }

    /// <summary>
    /// Zet een knop om. Zat die knop of toets al ergens anders op, dan ruilen de twee, zodat er nooit iets zonder knop komt te zitten.
    /// Geeft de knop waarmee geruild is, of null.
    /// </summary>
    public static Slot Assign(JsonObject entry, Slot slot, string value)
    {
        var old = Get(entry, slot);
        if (old == value)
            return null;
        var stick = slot.Field == "joystick";
        var other = value == Unbound ? null : SlotsOf(entry).FirstOrDefault(s => s != slot && s.Field == "joystick" == stick && Get(entry, s) == value);
        if (other != null)
            Set(entry, other, old);
        Set(entry, slot, value);
        return other;
    }

    // ---- een nieuwe indeling ----

    static string Backend(bool sdl3) => sdl3 ? "GamepadSDL3" : "GamepadSDL2";

    /// <summary>De standaardknoppen van Ryujinx voor dit apparaat (InputConfigDefaults / InputViewModel.LoadDefaultConfiguration).</summary>
    public static JsonObject Default(PadDevice device, bool sdl3)
    {
        if (device.HasMouse)
            return KeyMouse.Layout();
        if (device.IsKeyboard)
            return new JsonObject
            {
                [LeftStick] = new JsonObject { ["stick_up"] = "W", ["stick_down"] = "S", ["stick_left"] = "A", ["stick_right"] = "D", ["stick_button"] = "F" },
                [RightStick] = new JsonObject { ["stick_up"] = "I", ["stick_down"] = "K", ["stick_left"] = "J", ["stick_right"] = "L", ["stick_button"] = "H" },
                [LeftPad] = new JsonObject
                {
                    ["button_minus"] = "Minus", ["button_l"] = "E", ["button_zl"] = "Q", ["button_sl"] = Unbound, ["button_sr"] = Unbound,
                    ["dpad_up"] = "Up", ["dpad_down"] = "Down", ["dpad_left"] = "Left", ["dpad_right"] = "Right",
                },
                [RightPad] = new JsonObject
                {
                    ["button_plus"] = "Plus", ["button_r"] = "U", ["button_zr"] = "O", ["button_sl"] = Unbound, ["button_sr"] = Unbound,
                    ["button_x"] = "C", ["button_b"] = "X", ["button_y"] = "V", ["button_a"] = "Z",
                },
                ["version"] = 1, ["backend"] = "WindowKeyboard", ["id"] = device.Id, ["name"] = "All keyboards",
                ["controller_type"] = "ProController", ["player_index"] = "Player1",
            };
        // Bij Nintendo klopt de letter; bij andere merken telt de plek (rechts = A), net als in Ryujinx.
        var nintendo = Nintendo(device);
        static JsonObject Stick(string joystick, string button) => new()
        {
            ["joystick"] = joystick, ["invert_stick_x"] = false, ["invert_stick_y"] = false, ["rotate90_cw"] = false, ["stick_button"] = button,
        };
        return new JsonObject
        {
            [LeftStick] = Stick("Left", "LeftStick"),
            [RightStick] = Stick("Right", "RightStick"),
            ["deadzone_left"] = 0.1, ["deadzone_right"] = 0.1, ["range_left"] = 1, ["range_right"] = 1, ["trigger_threshold"] = 0.5,
            ["motion"] = DefaultMotion(), ["rumble"] = DefaultRumble(), ["led"] = DefaultLed(),
            [LeftPad] = new JsonObject
            {
                ["button_minus"] = "Minus", ["button_l"] = "LeftShoulder", ["button_zl"] = "LeftTrigger", ["button_sl"] = "SingleLeftTrigger0", ["button_sr"] = "SingleRightTrigger0",
                ["dpad_up"] = "DpadUp", ["dpad_down"] = "DpadDown", ["dpad_left"] = "DpadLeft", ["dpad_right"] = "DpadRight",
            },
            [RightPad] = new JsonObject
            {
                ["button_plus"] = "Plus", ["button_r"] = "RightShoulder", ["button_zr"] = "RightTrigger", ["button_sl"] = "SingleLeftTrigger1", ["button_sr"] = "SingleRightTrigger1",
                ["button_x"] = nintendo ? "X" : "Y", ["button_b"] = nintendo ? "B" : "A", ["button_y"] = nintendo ? "Y" : "X", ["button_a"] = nintendo ? "A" : "B",
            },
            ["version"] = 1, ["backend"] = Backend(sdl3), ["id"] = device.Id, ["name"] = string.IsNullOrWhiteSpace(device.Name) ? "Controller" : device.Name,
            ["controller_type"] = "ProController", ["player_index"] = "Player1",
        };
    }

    static bool Nintendo(PadDevice device) =>
        device.Kind is PadKind.SwitchPro or PadKind.JoyCons || (device.Name ?? "").Contains("Nintendo") || PadDevice.TypeOf(device.Id).Contains("-057e-");

    /// <summary>De indeling van de gewone controller (<see cref="PadDevice.Plain"/>) op een echte zetten: dezelfde plek, ook als de letters anders staan.</summary>
    internal static void TakeLayout(JsonObject entry, JsonObject plain, PadDevice device)
    {
        foreach (var slot in PadSlots)
        {
            var value = Get(plain, slot);
            Set(entry, slot, !Nintendo(device) ? value : value switch { "A" => "B", "B" => "A", "X" => "Y", "Y" => "X", _ => value });
        }
        var (left, right) = DeadZone(plain);
        SetDeadZone(entry, true, left);
        SetDeadZone(entry, false, right);
        SetRumble(entry, Rumble(plain));
    }

    static JsonObject DefaultMotion() => new() { ["motion_backend"] = "GamepadDriver", ["sensitivity"] = 100, ["gyro_deadzone"] = 1, ["enable_motion"] = true };
    static JsonObject DefaultRumble() => new() { ["strong_rumble"] = 1, ["weak_rumble"] = 1, ["enable_rumble"] = false };
    static JsonObject DefaultLed() => new() { ["enable_led"] = false, ["turn_off_led"] = false, ["use_rainbow"] = false, ["led_color"] = 0 };

    // ---- losse instellingen ----

    /// <summary>Dode zone in procenten, links en rechts.</summary>
    public static (int Left, int Right) DeadZone(JsonObject entry) => (Percent(entry?["deadzone_left"]), Percent(entry?["deadzone_right"]));

    public static void SetDeadZone(JsonObject entry, bool left, int percent) => entry[left ? "deadzone_left" : "deadzone_right"] = Math.Clamp(percent, 0, 100) / 100.0;

    static int Percent(JsonNode node) => node is JsonValue v && v.TryGetValue(out double d) ? (int)Math.Round(Math.Clamp(d, 0, 1) * 100) : 10;

    public static bool Rumble(JsonObject entry) => RyujinxControllers.IsTrue((entry?["rumble"] as JsonObject)?["enable_rumble"]);

    public static void SetRumble(JsonObject entry, bool on)
    {
        if (entry["rumble"] is not JsonObject rumble)
            entry["rumble"] = rumble = DefaultRumble();
        rumble["enable_rumble"] = on;
    }

    /// <summary>Staat bewegen aan? De rest van motion (gevoeligheid, dode zone, CemuHook) blijft altijd zoals het is.</summary>
    public static bool Motion(JsonObject entry) => RyujinxControllers.IsTrue((entry?["motion"] as JsonObject)?["enable_motion"]);

    /// <summary>De beweging komt van een ander programma (CemuHook, bijvoorbeeld een telefoon): dan is een sensor in de controller niet nodig.</summary>
    public static bool MotionFromElsewhere(JsonObject entry) => Text((entry?["motion"] as JsonObject)?["motion_backend"]) == "CemuHook";

    public static void SetMotion(JsonObject entry, bool on)
    {
        if (entry["motion"] is not JsonObject motion)
            entry["motion"] = motion = DefaultMotion();
        motion["enable_motion"] = on;
    }

    // ---- lezen ----

    static string Text(JsonNode node) => node is JsonValue v && v.TryGetValue(out string s) ? s : null;

    public static bool IsKeyboard(JsonObject entry) => Text(entry?["backend"]) == "WindowKeyboard";
    public static bool HasMouse(JsonObject entry) => IsKeyboard(entry) && RyujinxControllers.IsTrue(entry[KeyMouse.Tag]);
    public static string IdOf(JsonObject entry) => HasMouse(entry) ? KeyMouse.Id : Text(entry?["id"]);

    /// <summary>De naam die Ryujinx bij een controller bewaart, zonder het volgnummer erachter. Alleen om te tonen.</summary>
    public static PadDevice DeviceOf(JsonObject entry)
    {
        if (entry == null || IdOf(entry) is not { Length: > 0 } id)
            return null;
        if (IsKeyboard(entry))
            return HasMouse(entry) ? PadDevice.KeyboardMouse : PadDevice.Keyboard;
        var name = System.Text.RegularExpressions.Regex.Replace(Text(entry["name"]) ?? "", @"\s*\(\d+\)$", "").TrimEnd('.', ' ');
        var type = PadDevice.TypeOf(id);
        var kind = id == "JoyConPair" || id.Contains('_') || name.Contains("Joy-Con (L/R)") ? PadKind.JoyCons
            : name.Contains("Joy-Con (L)") ? PadKind.JoyConLeft : name.Contains("Joy-Con (R)") ? PadKind.JoyConRight
            : type.Contains("-057e-") ? PadKind.SwitchPro : type.Contains("-054c-") ? PadKind.PlayStation
            : type.Contains("-045e-") || name.Contains("Xbox", StringComparison.OrdinalIgnoreCase) ? PadKind.Xbox : PadKind.Other;
        return new PadDevice(id, name, kind);
    }

    /// <summary>Dezelfde knoppen, dode zone en trillen? Ryujinx schrijft het bestand zelf soms net anders op, dat telt niet.</summary>
    public static bool SameLayout(JsonObject a, JsonObject b) => a != null && b != null && IsKeyboard(a) == IsKeyboard(b)
        && SlotsOf(a).All(s => Get(a, s) == Get(b, s)) && (IsKeyboard(a) || DeadZone(a) == DeadZone(b) && Rumble(a) == Rumble(b));

    static JsonObject Player(JsonObject root) => root?["input_config"] is not JsonArray all ? null
        : all.OfType<JsonObject>().FirstOrDefault(x => Text(x["player_index"]) == "Player1") ?? all.OfType<JsonObject>().FirstOrDefault(x => Text(x["player_index"]) == "Handheld");

    static JsonObject Assignment(JsonObject root, string player) =>
        (root?["player_input_assignments"] as JsonArray)?.OfType<JsonObject>().FirstOrDefault(x => Text(x["player_index"]) == player);

    /// <summary>Wat er nu geldt voor Zelda. Entry null = geen Player 1. Others = apparaten die er in Ryujinx ook bij mogen (« wisselen tijdens het spelen »).</summary>
    public sealed record Current(string File, bool ZeldaOnly, JsonObject Entry, List<string> Others)
    {
        public string Id => IdOf(Entry);

        /// <summary>Werkt er straks iets voor Player 1? Het toetsenbord is er altijd.</summary>
        public bool Works(IEnumerable<PadDevice> devices) => Entry != null && (IsKeyboard(Entry) || Others.Contains("0") || devices.Any(d => d.Id == Id || Others.Contains(d.Id)));
    }

    /// <summary>Null = de instellingen van Ryujinx zijn er niet of niet te lezen (dan wordt er ook niets geschreven).</summary>
    public static Current Read(string dataDir, string exe)
    {
        var (file, zeldaOnly) = RyujinxControllers.Effective(dataDir, exe);
        return RyujinxControllers.Read(file) is { } root && root["input_config"] is JsonArray ? Read(root, file, zeldaOnly, dataDir) : null;
    }

    static Current Read(JsonObject root, string file, bool zeldaOnly, string dataDir)
    {
        var entry = Player(root);
        var assignment = Assignment(root, Text(entry?["player_index"]));
        var swap = RyujinxControllers.IsTrue(assignment?["enable_dynamic_input_swap"]);
        var devices = (assignment?["devices"] as JsonArray)?.OfType<JsonObject>().ToList() ?? [];
        // Met wisselen aan gaat een opgeslagen profiel van Ryujinx voor input_config: dat zijn dan de echte knoppen.
        if (swap && devices.FirstOrDefault(d => Text(d["id"]) == IdOf(entry)) is { } own && Profile(dataDir, IsKeyboard(entry), Text(own["profile_name"])) is { } profile)
            entry = WithLayout(entry, profile);
        return new Current(file, zeldaOnly, entry, swap ? devices.Select(d => Text(d["id"])).Where(x => x != null).ToList() : []);
    }

    static JsonObject Profile(string dataDir, bool keyboard, string name)
    {
        if (string.IsNullOrWhiteSpace(name) || name.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0)
            return null;
        var found = RyujinxControllers.Read(Path.Combine(dataDir, "profiles", keyboard ? "keyboard" : "controller", name + ".json"));
        return found != null && IsKeyboard(found) == keyboard ? found : null;
    }

    static readonly string[] s_identity = ["version", "backend", "id", "name", "controller_type", "player_index", "enable_dynamic_gamepad_swap"];

    /// <summary>De knoppen en instellingen van layout, met het apparaat en de speler van entry.</summary>
    static JsonObject WithLayout(JsonObject entry, JsonObject layout)
    {
        var result = (JsonObject)layout.DeepClone();
        foreach (var key in s_identity)
            if (entry.TryGetPropertyValue(key, out var value))
                result[key] = value?.DeepClone();
        return result;
    }

    // ---- schrijven ----

    /// <summary>
    /// Zet entry op de plek van Player 1. Speler en soort (Pro Controller, Handheld, …) blijven die van nu. layoutChanged: de knoppen
    /// zijn in de launcher aangepast, dus een gekoppeld profiel van Ryujinx geldt niet meer (het profiel zelf blijft bestaan).
    /// </summary>
    /// <param name="later">Alleen bij toetsenbord en muis: controllers van de speler die tijdens het spelen mogen worden aangesloten,
    /// met de naam van hun profiel in Ryujinx. Dan staat « wisselen tijdens het spelen » aan.</param>
    /// <param name="swapOurs">Dat wisselen zette de launcher eerder zelf aan, dus mag hij het ook weer uitzetten.</param>
    /// <returns>Waar = wisselen staat nu aan door de launcher.</returns>
    public static bool Put(JsonObject root, JsonObject entry, bool layoutChanged, bool sdl3, IReadOnlyList<(string Id, string Profile)> later = null, bool swapOurs = false)
    {
        if (root["input_config"] is not JsonArray all)
            throw new InvalidOperationException(L.T("De instellingen van Ryujinx zijn niet te lezen.", "Ryujinx's settings cannot be read."));
        entry = (JsonObject)entry.DeepClone();
        entry.Remove(KeyMouse.Tag);
        var old = Player(root);
        var player = Text(old?["player_index"]) ?? "Player1";
        var type = Text(old?["controller_type"]);
        entry["player_index"] = player;
        entry["controller_type"] = player == "Handheld" ? "Handheld" : type is null or "JoyconLeft" or "JoyconRight" ? "ProController" : type;
        if (old != null && old.TryGetPropertyValue("enable_dynamic_gamepad_swap", out var swapping))
            entry["enable_dynamic_gamepad_swap"] = swapping?.DeepClone();
        if (!IsKeyboard(entry))
        {
            // Een onbekende backend maakt het hele bestand onleesbaar voor Ryujinx: altijd die van deze versie.
            entry["backend"] = Backend(sdl3);
            // Zonder deze delen kan een oudere Ryujinx vastlopen.
            foreach (var (key, make) in new (string, Func<JsonObject>)[] { ("motion", DefaultMotion), ("rumble", DefaultRumble), ("led", DefaultLed) })
                if (entry[key] is not JsonObject)
                    entry[key] = make();
        }
        if (old == null)
            all.Insert(0, entry);
        else
            all[all.IndexOf(old)] = entry;

        if (Assignment(root, player) is not { } assignment)
            return false;
        if (swapOurs)
            assignment["enable_dynamic_input_swap"] = false;
        if (assignment["devices"] is not JsonArray devices)
            assignment["devices"] = devices = new JsonArray();
        var id = IdOf(entry);
        var kind = IsKeyboard(entry) ? "Keyboard" : "Controller";
        var chosen = devices.OfType<JsonObject>().FirstOrDefault(d => Text(d["id"]) == id && Text(d["type"]) == kind);
        if (chosen != null)
            devices.Remove(chosen);
        else
            chosen = new JsonObject { ["type"] = kind, ["id"] = id, ["profile_name"] = null };
        if (layoutChanged)
            chosen["profile_name"] = null;
        var swap = RyujinxControllers.IsTrue(assignment["enable_dynamic_input_swap"]);
        if (!swap)
            devices.Clear();   // zonder wisselen hoort er precies een apparaat bij
        devices.Insert(0, chosen);
        if (swap || later is not { Count: > 0 })
            return false;
        assignment["enable_dynamic_input_swap"] = true;
        foreach (var (pad, profile) in later)
            devices.Add(new JsonObject { ["type"] = "Controller", ["id"] = pad, ["profile_name"] = profile });
        return true;
    }

    /// <summary>De apparaten die Ryujinx nu voor Player 1 heeft, of null als deze versie die lijst niet kent.</summary>
    public static List<string> Assigned(string dataDir, string exe)
    {
        var root = RyujinxControllers.Read(RyujinxControllers.Effective(dataDir, exe).Item1);
        return Assignment(root, Text(Player(root)?["player_index"])) is { } assignment
            ? (assignment["devices"] as JsonArray ?? []).OfType<JsonObject>().Select(d => Text(d["id"])).ToList() : null;
    }

    /// <summary>De knoppen van een controller als profiel van Ryujinx, met een eigen naam: andere profielen blijven af.</summary>
    public static string WriteProfile(string dataDir, JsonObject entry, int number)
    {
        var name = $"BOTW Coop {number}";
        var folder = Path.Combine(dataDir, "profiles", "controller");
        Directory.CreateDirectory(folder);
        RyujinxSession.WriteJson(Path.Combine(folder, name + ".json"), entry);
        return name;
    }

    /// <summary>Lezen, aanpassen en in een keer vervangen. Gooit als Ryujinx open is of het bestand niet te lezen is; dan is er niets veranderd.</summary>
    public static bool Save(string dataDir, string exe, JsonObject entry, bool layoutChanged, bool running, IReadOnlyList<(string Id, string Profile)> later = null, bool swapOurs = false)
    {
        if (running)
            throw new InvalidOperationException(RyujinxProfiles.AlreadyOpenMessage);
        var (file, _) = RyujinxControllers.Effective(dataDir, exe);
        var root = RyujinxControllers.Read(file) ?? throw new InvalidOperationException(L.T("De instellingen van Ryujinx zijn niet te lezen.", "Ryujinx's settings cannot be read."));
        var swaps = Put(root, entry, layoutChanged, Sdl3(exe), later, swapOurs);
        RyujinxSession.WriteJson(file, root);
        SettingsGuard.Chosen(file, "input_config", "player_input_assignments");
        return swaps;
    }

    /// <summary>Canary vanaf 1.3.206 heeft SDL3.dll naast de exe; daarvoor (ook 1.3.3) is het SDL2. Geen van beide: naar de versie kijken.</summary>
    public static bool Sdl3(string exe) => Sdl.Find(Path.GetDirectoryName(exe)) is { } dll ? Path.GetFileName(dll) == "SDL3.dll"
        : RyujinxLocator.VersionOf(exe) is { } v && v >= new Version(1, 3, 206);

    /// <summary>
    /// De id die deze controller krijgt als hij pas tijdens het spelen aangaat. Ryujinx zet er het laagste vrije nummer van gelijke
    /// controllers voor: de tweede van twee dezelfde (1-…) heet 0-… als hij alleen is, en wordt anders niet herkend.
    /// </summary>
    public static string LaterId(string id, IEnumerable<PadDevice> found)
    {
        if (id == null || !System.Text.RegularExpressions.Regex.IsMatch(id, @"^\d+-[0-9a-fA-F-]{36}$"))
            return id;   // toetsenbord of twee Joy-Cons samen
        var taken = found.Select(d => d.Id).ToHashSet();
        var type = PadDevice.TypeOf(id);
        var number = 0;
        while (taken.Contains($"{number}-{type}"))
            number++;
        return $"{number}-{type}";
    }

    // ---- wat doet de launcher vanzelf ----

    public enum Step { Nothing, Switch, Ask, Offer }

    /// <summary>
    /// Een andere controller voor Player 1? Vanzelf alleen een die de speler al heeft ingesteld: die staat in zijn lijst. Een
    /// onbekende wordt nooit vanzelf gekozen: die bieden we een keer aan. Is er nog nooit een controller ingesteld, dan een keer
    /// vragen waarmee hij speelt. Wisselen tussen de controllers uit de lijst doet <see cref="ControlsModel.FollowOrder"/>.
    /// </summary>
    /// <param name="own">De aangesloten controllers uit de lijst van de speler, in zijn volgorde.</param>
    /// <param name="before">De controllers van net, of null als de launcher net begint.</param>
    /// <param name="refused">Controllers waarvan de speler terug wilde naar iets anders: die nooit meer vanzelf.</param>
    /// <param name="asked">Deze combinatie is al eens gevraagd of met de hand gekozen.</param>
    /// <param name="any">Staat er iets in de lijst, ook als het nu uit staat?</param>
    /// <param name="auto">Het vinkje « Vanzelf overschakelen ».</param>
    public static (Step Step, PadDevice Device) Decide(Current current, IReadOnlyList<PadDevice> now, IReadOnlyList<PadDevice> own, IReadOnlyList<PadDevice> before,
        Func<PadDevice, bool> refused, bool asked, bool any, bool auto = true)
    {
        bool Can(PadDevice d) => !d.IsKeyboard && d.Usable && !refused(d) && d.Id != current.Id && !current.Others.Contains(d.Id);
        bool Added(PadDevice d) => before != null && before.All(b => b.Id != d.Id && !d.OtherConnection(b.Id));
        if (auto && (current.Entry == null || IsKeyboard(current.Entry))
            && own.FirstOrDefault(d => Can(d) && (Added(d) || !asked && (before == null || current.Entry == null))) is { } mine)
            return (Step.Switch, mine);
        var unknown = now.Where(d => Can(d) && !own.Contains(d)).ToList();
        if (asked || unknown.Count == 0)
            return (Step.Nothing, null);
        if (!any && !current.Others.Any(x => x != "0"))
            return before == null || current.Entry == null || unknown.Any(Added) ? (Step.Ask, null) : (Step.Nothing, null);
        return unknown.FirstOrDefault(d => before == null || Added(d)) is { } fresh ? (Step.Offer, fresh) : (Step.Nothing, null);
    }
}

/// <summary>
/// Wat de launcher over de besturing onthoudt, in WorkDir\besturing.json: per apparaat de laatste knoppen, wat er voor de laatste
/// wissel stond, en een keuze die moet wachten tot Ryujinx dicht is. Zo gaat een eigen indeling uit Ryujinx nooit verloren.
/// </summary>
sealed class ControlsMemory
{
    readonly JsonObject _root;
    readonly bool _busy;   // het bestand was niet te lezen: dan ook niet overschrijven

    static string FilePath => Path.Combine(Settings.WorkDir, "besturing.json");

    public ControlsMemory()
    {
        _root = RyujinxControllers.ReadOwn(FilePath, out _busy)
            ?? (!_busy && File.Exists(FilePath) ? SettingsBackup.Newest(SettingsBackup.Controls) : null) ?? new JsonObject();
        if (_root["per-model"] == null)
            JoinConnections();
    }

    /// <summary>
    /// Eenmalig, voor gegevens van voor V1.2: daar stond een controller met kabel en met Bluetooth apart in de lijst. Dat wordt een
    /// regel, en van de twee indelingen gaat een zelf aangepaste voor. Alle onthouden knoppen blijven staan.
    /// </summary>
    void JoinConnections()
    {
        _root["per-model"] = true;
        var order = Order;
        foreach (var model in order.GroupBy(d => d.Model).ToList())
        {
            // Twee keer dezelfde aansluiting zijn er echt twee.
            var cables = model.Count(d => d.Connection == "USB");
            var airs = model.Count(d => d.Connection == "Bluetooth");
            foreach (var extra in model.Where(d => d.Connection.Length > 0).TakeLast(Math.Min(cables, airs)))
                order.Remove(extra);
        }
        if (order.Count != Order.Count)
            _root["volgorde"] = Listed(order);
        var layouts = Part("knoppen");
        foreach (var same in layouts.Where(x => x.Value is JsonObject && PadDevice.ConnectionOf(x.Key).Length > 0).GroupBy(x => Place(x.Key)).Where(g => g.Count() > 1).ToList())
        {
            var own = same.LastOrDefault(x => RyujinxInput.DeviceOf((JsonObject)x.Value) is { } d && !RyujinxInput.SameLayout((JsonObject)x.Value, RyujinxInput.Default(d, true)));
            if (own.Value == null)
                continue;
            layouts.Remove(own.Key);
            layouts[own.Key] = own.Value;   // achteraan: die telt
        }
    }

    /// <summary>Het hoeveelste apparaat van welk model: gelijk voor kabel en Bluetooth.</summary>
    static string Place(string id) => PadDevice.TypeOf(id) == id ? id : id[..id.IndexOf('-')] + "-" + PadDevice.ModelOf(id);

    void Save()
    {
        if (_busy)
            return;
        Directory.CreateDirectory(Settings.WorkDir);
        RyujinxSession.WriteJson(FilePath, _root);
    }

    JsonObject Part(string name)
    {
        if (_root[name] is not JsonObject part)
            _root[name] = part = new JsonObject();
        return part;
    }

    /// <summary>De knoppen die dit apparaat had, met kabel of Bluetooth (de laatste telt), anders eentje van hetzelfde model, anders niets.</summary>
    public JsonObject LayoutFor(PadDevice device)
    {
        var layouts = Part("knoppen");
        if (device.IsKeyboard)
            return (layouts[device.Id] as JsonObject)?.DeepClone() as JsonObject;
        var same = layouts.LastOrDefault(x => x.Value is JsonObject && (x.Key == device.Id || device.OtherConnection(x.Key) && Place(x.Key) == Place(device.Id))).Value
            ?? layouts.LastOrDefault(x => x.Value is JsonObject && PadDevice.TypeOf(x.Key) == device.Type).Value
            ?? layouts.LastOrDefault(x => x.Value is JsonObject && PadDevice.ModelOf(x.Key) == device.Model).Value;
        if (same is not JsonObject found)
            return null;
        found = (JsonObject)found.DeepClone();
        found["id"] = device.Id;
        return found;
    }

    void Keep(JsonObject entry)
    {
        if (RyujinxInput.IdOf(entry) is not { Length: > 0 } id)
            return;
        var layouts = Part("knoppen");
        layouts.Remove(id);   // achteraan: de laatst gebruikte
        layouts[id] = entry.DeepClone();
        while (layouts.Count > 20)
            layouts.RemoveAt(0);
    }

    /// <summary>
    /// De knoppen van een apparaat waar je nu niet mee speelt. De keuze zelf, en alles in Ryujinx, blijft zoals het is; de knoppen
    /// gaan mee zodra je dat apparaat kiest.
    /// </summary>
    public void SetLayout(PadDevice device, JsonObject entry)
    {
        entry = (JsonObject)entry.DeepClone();
        entry["id"] = device.IsKeyboard ? PadDevice.Keyboard.Id : device.Id;
        // Net als bij een verse indeling (EntryFor): bewegen gaat alsnog aan zodra we zien dat er een sensor in zit.
        if (LayoutFor(device) == null && !device.IsKeyboard && !device.IsPlain && Motion == null && Sensor(device) == null)
            Remember("sensor-onzeker", device.Type, true);
        Keep(entry);
        Save();
    }

    /// <summary>
    /// De indeling voor een apparaat: de onthouden knoppen, anders de standaard. Bewegen: wat de speler koos, anders zoals het bij de
    /// onthouden knoppen stond, anders aan als er zeker een sensor in zit. Weten we dat nog niet, dan uit tot we hem zien.
    /// </summary>
    /// <param name="remember">Onwaar: alleen kijken, er wordt niets bewaard.</param>
    public JsonObject EntryFor(PadDevice device, bool sdl3, bool remember = true)
    {
        if (LayoutFor(device) is not { } entry || RyujinxInput.IsKeyboard(entry) != device.IsKeyboard)
        {
            var fresh = RyujinxInput.Default(device, sdl3);
            if (!device.IsKeyboard && !device.IsPlain && Part("knoppen")[PadDevice.PlainId] is JsonObject plain)
                RyujinxInput.TakeLayout(fresh, plain, device);
            if (!device.IsKeyboard && Sensor(device) != true)
            {
                RyujinxInput.SetMotion(fresh, false);
                if (Sensor(device) == null && remember)
                {
                    Remember("sensor-onzeker", device.Type, true);
                    Save();
                }
            }
            return WithMotion(fresh);
        }
        WithMotion(entry);
        if (!string.IsNullOrWhiteSpace(device.Name))
            entry["name"] = device.Name;
        return entry;
    }

    /// <summary>Bewegingsbesturing zoals de speler die koos, voor elke controller. Null = nooit gekozen.</summary>
    public bool? Motion => _root["beweging"] is JsonValue v && v.TryGetValue(out bool on) ? on : null;
    public void SetMotion(bool on) 
    {
        _root["beweging"] = on;
        Save();
        SettingsGuard.Chosen(FilePath, "beweging");
    }

    public JsonObject WithMotion(JsonObject entry)
    {
        if (Motion is { } on && !RyujinxInput.IsKeyboard(entry))
            RyujinxInput.SetMotion(entry, on);
        return entry;
    }

    /// <summary>Zit er een bewegingssensor in? Ook als hij nu uit staat, als we hem eerder zagen. Null = niet zeker.</summary>
    public bool? Sensor(PadDevice device) => device.IsKeyboard ? false : device.Motion ?? Seen(device.Type)
        ?? (_root["sensoren"] as JsonObject)?.Where(x => PadDevice.ModelOf("0-" + x.Key) == device.Model).Select(x => Seen(x.Key)).LastOrDefault();

    bool? Seen(string type) => (_root["sensoren"] as JsonObject)?[type] is JsonValue v && v.TryGetValue(out bool has) ? has : null;

    /// <summary>
    /// Onthoudt van deze controllers of ze een sensor hebben. Geeft de soorten waar bewegen alleen uit stond omdat we dat nog niet
    /// wisten, en die er wel een blijken te hebben; hun onthouden knoppen staan dan al goed.
    /// </summary>
    public HashSet<string> SeeSensors(IEnumerable<PadDevice> found)
    {
        var on = new HashSet<string>();
        var changed = false;
        foreach (var d in found.Where(d => !d.IsKeyboard && d.Motion != null))
        {
            var sensors = Part("sensoren");
            if (Seen(d.Type) != d.Motion)
            {
                sensors.Remove(d.Type);
                sensors[d.Type] = d.Motion;
                while (sensors.Count > 30)
                    sensors.RemoveAt(0);
                changed = true;
            }
            if (!Has(_root["sensor-onzeker"], d.Type))
                continue;
            Remember("sensor-onzeker", d.Type, false);
            changed = true;
            if (d.Motion != true || Motion == false)
                continue;
            on.Add(d.Type);
            foreach (var (id, layout) in Part("knoppen"))
                if (PadDevice.TypeOf(id) == d.Type && layout is JsonObject entry)
                    RyujinxInput.SetMotion(entry, true);
        }
        if (changed)
            Save();
        return on;
    }

    /// <summary>De laatste indeling die in Ryujinx zelf is gemaakt voor dit apparaat, of null.</summary>
    public JsonObject FromRyujinx(string id) => (_root["uit-ryujinx"] as JsonObject)?[id ?? ""]?.DeepClone() as JsonObject;

    /// <summary>Wat er voor de laatste keuze stond, voor « Terug ».</summary>
    public JsonObject Previous => _root["vorige"] as JsonObject;

    /// <summary>Een keuze die wacht tot Ryujinx dicht is.</summary>
    public (JsonObject Entry, bool LayoutChanged)? Waiting =>
        _root["wacht"] is JsonObject { } w && w["knoppen"] is JsonObject entry ? (entry, RyujinxControllers.IsTrue(w["aangepast"])) : null;

    public void SetWaiting(JsonObject entry, bool layoutChanged)
    {
        _root["wacht"] = entry == null ? null : new JsonObject { ["knoppen"] = entry.DeepClone(), ["aangepast"] = layoutChanged };
        Save();
    }

    /// <summary>Net voor het schrijven: de stand van nu bewaren. sameDevice: alleen het nummer verandert, dus « Terug » blijft wat het was.</summary>
    public void Before(JsonObject old, JsonObject next, bool sameDevice = false)
    {
        if (old != null)
        {
            // Anders dan wat de launcher hier het laatst zette: dan is het in Ryujinx gemaakt. Apart bewaren (« Zoals in Ryujinx »).
            if (RyujinxInput.IdOf(old) is { Length: > 0 } id && !RyujinxInput.SameLayout(old, Part("knoppen")[id] as JsonObject))
                Part("uit-ryujinx")[id] = old.DeepClone();
            Keep(old);
            if (!sameDevice && RyujinxInput.IdOf(old) != RyujinxInput.IdOf(next))
                _root["vorige"] = old.DeepClone();
        }
        Save();
    }

    public void After(JsonObject written)
    {
        Keep(written);
        _root["wacht"] = null;
        _root["muis-aan"] = RyujinxInput.HasMouse(written);
        Save();
    }

    // ---- toetsenbord en muis ----

    /// <summary>De muis doet mee zolang Player 1 op het toetsenbord staat.</summary>
    public bool MouseOn => RyujinxControllers.IsTrue(_root["muis-aan"]);

    /// <summary>Ryujinx weet niets van de muis: dat merkje zetten we er bij het lezen zelf op.</summary>
    public JsonObject Mark(JsonObject entry)
    {
        if (entry != null && MouseOn && RyujinxInput.IsKeyboard(entry))
            entry[KeyMouse.Tag] = true;
        return entry;
    }

    /// <summary>Nooit iets bewaard: de standaard, en zolang de toetsen in Ryujinx nog die van V1.2 zijn ook hier die van V1.2.</summary>
    public KeyMouse Mouse => MouseSaved is { } saved ? KeyMouse.From(saved)
        : LayoutFor(PadDevice.KeyboardMouse) is { } layout && !RyujinxInput.SameLayout(layout, KeyMouse.Layout()) ? KeyMouse.Old() : KeyMouse.Default();
    public JsonObject MouseSaved => _root["muis"] as JsonObject;
    /// <summary>Het overzicht van toetsenbord en muis in het spel.</summary>
    public KeyMouseHudPlace MouseHud => KeyMouseHudPlace.From(_root["overzicht"] as JsonObject);
    public void SetMouseHud(KeyMouseHudPlace place) { _root["overzicht"] = place.ToJson(); Save(); }
    /// <summary>Er is ooit een zijknop ingedrukt (<see cref="SideButtons"/>). Geen keuze van de speler, alleen iets wat we zagen.</summary>
    public bool SideSeen => RyujinxControllers.IsTrue(_root["zijknop-gezien"]);
    public void SetSideSeen() { _root["zijknop-gezien"] = true; Save(); }
    /// <summary>Het bestand was niet te lezen: dan ook niets vernieuwen.</summary>
    public bool Busy => _busy;

    public void SetMouse(KeyMouse mouse)
    {
        _root["muis"] = mouse.ToJson();
        Save();
        SettingsGuard.Chosen(FilePath, "muis");
    }

    /// <summary>« Wisselen tijdens het spelen » van Ryujinx staat aan door de launcher, niet door de speler.</summary>
    public bool SwapOurs => RyujinxControllers.IsTrue(_root["wissel-van-ons"]);
    public void SetSwapOurs(bool on)
    {
        if (SwapOurs == on)
            return;
        _root["wissel-van-ons"] = on;
        Save();
    }

    /// <summary>Welk toetsenbord de speler zelf koos, met of zonder muis; null = nog nooit gekozen.</summary>
    public bool? KeyboardWithMouse => _root["toetsenbord-met-muis"] is JsonValue v && v.TryGetValue(out bool on) ? on : null;
    public void SetKeyboardWithMouse(bool on)
    {
        _root["toetsenbord-met-muis"] = on;
        Save();
    }

    /// <summary>De vraag « Met toetsenbord en muis spelen? » komt maar een keer.</summary>
    public bool MouseAsked => RyujinxControllers.IsTrue(_root["muis-gevraagd"]);
    public void SetMouseAsked() { _root["muis-gevraagd"] = true; Save(); }

    // ---- eigen controllers, in volgorde van voorkeur ----

    /// <summary>De controllers die de speler gebruikt; de eerste die is aangesloten doet mee.</summary>
    public List<PadDevice> Order => (_root["volgorde"] as JsonArray ?? []).OfType<JsonObject>()
        .Where(x => x["id"] is JsonValue).Select(x => new PadDevice((string)x["id"], (string)x["naam"], Enum.TryParse<PadKind>((string)x["soort"], out var kind) ? kind : PadKind.Other)).ToList();

    public void SetOrder(IEnumerable<PadDevice> order)
    {
        _root["volgorde"] = Listed(order);
        Save();
    }

    static JsonArray Listed(IEnumerable<PadDevice> order) =>
        new(order.Take(8).Select(d => (JsonNode)new JsonObject { ["id"] = d.Id, ["naam"] = d.Name, ["soort"] = d.Kind.ToString() }).ToArray());

    // ---- wat de speler heeft gezegd ----

    static bool Has(JsonNode list, string text) => list is JsonArray a && a.Any(x => x is JsonValue v && v.TryGetValue(out string s) && s == text);

    void Remember(string name, string text, bool on)
    {
        var list = (_root[name] as JsonArray ?? []).Select(x => (string)x).Where(x => x != text).ToList();
        if (on)
            list.Add(text);
        _root[name] = new JsonArray(list.TakeLast(30).Select(x => (JsonNode)x).ToArray());
    }

    static string Key(IEnumerable<PadDevice> devices) => string.Join("|", devices.Where(d => !d.IsKeyboard).Select(d => d.Id).Order(StringComparer.Ordinal));

    IEnumerable<string> RefusedTypes(PadDevice device) => (_root["niet-vanzelf"] as JsonArray ?? []).Select(x => (string)x).Where(x => x == device.Type || PadDevice.ModelOf("0-" + x) == device.Model);

    public bool Refused(PadDevice device) => RefusedTypes(device).Any();
    public void SetRefused(PadDevice device, bool refused)
    {
        foreach (var type in RefusedTypes(device).ToList())
            Remember("niet-vanzelf", type, false);
        if (refused)
            Remember("niet-vanzelf", device.Type, true);
        Save();
    }

    public bool Asked(IEnumerable<PadDevice> devices) => Has(_root["gevraagd"], Key(devices));
    public void SetAsked(IEnumerable<PadDevice> devices) { Remember("gevraagd", Key(devices), true); Save(); }
}
