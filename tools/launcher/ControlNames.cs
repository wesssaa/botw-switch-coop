using System.Runtime.InteropServices;

namespace BotwCoopLauncher;

/// <summary>Knoppen en toetsen zoals ze op het apparaat staan, bij de namen die Ryujinx in zijn instellingen gebruikt.</summary>
static class ControlNames
{
    /// <summary>Wat er bij een knop komt te staan: "LB", "Kruisje", "Spatie", …</summary>
    public static string Of(PadKind kind, string value, bool physicalKeys) => value switch
    {
        RyujinxInput.Unbound => L.T("(niets)", "(nothing)"),
        _ => kind == PadKind.Keyboard ? Key(value, physicalKeys) : Button(kind, value),
    };

    static string Button(PadKind kind, string value)
    {
        var xbox = kind == PadKind.Xbox;
        var ps = kind == PadKind.PlayStation;
        var nintendo = kind is PadKind.SwitchPro or PadKind.JoyCons or PadKind.JoyConLeft or PadKind.JoyConRight;
        return value switch
        {
            "A" when ps => L.T("Kruisje", "Cross"),
            "B" when ps => L.T("Rondje", "Circle"),
            "X" when ps => L.T("Vierkantje", "Square"),
            "Y" when ps => L.T("Driehoekje", "Triangle"),
            "LeftShoulder" => ps ? "L1" : xbox ? "LB" : "L",
            "RightShoulder" => ps ? "R1" : xbox ? "RB" : "R",
            "LeftTrigger" => ps ? "L2" : xbox ? "LT" : nintendo ? "ZL" : "L2",
            "RightTrigger" => ps ? "R2" : xbox ? "RT" : nintendo ? "ZR" : "R2",
            "Minus" => ps ? "Share / Create" : nintendo ? L.T("Min (−)", "Minus (−)") : xbox ? "View" : "Select",
            "Plus" => ps ? "Options" : nintendo ? "Plus (+)" : xbox ? "Menu" : "Start",
            "LeftStick" => L.T("Links drukken", "Press left"),
            "RightStick" => L.T("Rechts drukken", "Press right"),
            "DpadUp" => L.T("Kruis omhoog", "D-pad up"),
            "DpadDown" => L.T("Kruis omlaag", "D-pad down"),
            "DpadLeft" => L.T("Kruis links", "D-pad left"),
            "DpadRight" => L.T("Kruis rechts", "D-pad right"),
            "Guide" => ps ? L.T("PS-knop", "PS button") : xbox ? L.T("Xbox-knop", "Xbox button") : "Home",
            "Misc1" => ps ? L.T("Microfoonknop", "Mute button") : nintendo ? L.T("Opnameknop", "Capture button") : L.T("Extra knop", "Extra button"),
            "Touchpad" => "Touchpad",
            "Paddle1" or "Paddle2" or "Paddle3" or "Paddle4" => L.T("Achterknop ", "Back button ") + value[^1],
            "SingleLeftTrigger0" => L.T("SL links", "Left SL"),
            "SingleRightTrigger0" => L.T("SR links", "Left SR"),
            "SingleLeftTrigger1" => L.T("SL rechts", "Right SL"),
            "SingleRightTrigger1" => L.T("SR rechts", "Right SR"),
            "Left" => L.T("Linker stick", "Left stick"),
            "Right" => L.T("Rechter stick", "Right stick"),
            _ => value,
        };
    }

    // ---- toetsen ----

    /// <summary>Vanaf Canary 1.3.304 bedoelt Ryujinx de plek op het toetsenbord (Amerikaanse namen), daarvoor de letter.</summary>
    public static bool PhysicalKeys(Version version) => version == null || version >= new Version(1, 3, 304);

    [DllImport("user32.dll")]
    static extern uint MapVirtualKeyW(uint code, uint mapType);

    // Scancode -> naam in Ryujinx; +0x100 = « extended ».
    static readonly Dictionary<int, string> s_keys = Build();
    static readonly Dictionary<string, int> s_codes = s_keys.GroupBy(x => x.Value).ToDictionary(g => g.Key, g => g.First().Key);

    static Dictionary<int, string> Build()
    {
        var keys = new Dictionary<int, string>
        {
            [1] = "Escape", [11] = "Number0", [12] = "Minus", [13] = "Plus", [14] = "BackSpace", [15] = "Tab", [26] = "BracketLeft", [27] = "BracketRight",
            [28] = "Enter", [0x11C] = "KeypadEnter", [29] = "ControlLeft", [0x11D] = "ControlRight", [39] = "Semicolon", [40] = "Quote", [41] = "Tilde",
            [42] = "ShiftLeft", [43] = "BackSlash", [51] = "Comma", [52] = "Period", [53] = "Slash", [0x135] = "KeypadDivide", [54] = "ShiftRight", [0x136] = "ShiftRight",
            [55] = "KeypadMultiply", [56] = "AltLeft", [0x138] = "AltRight", [57] = "Space", [58] = "CapsLock", [69] = "Pause", [0x145] = "NumLock", [70] = "ScrollLock",
            [71] = "Keypad7", [72] = "Keypad8", [73] = "Keypad9", [74] = "KeypadSubtract", [75] = "Keypad4", [76] = "Keypad5", [77] = "Keypad6", [78] = "KeypadAdd",
            [79] = "Keypad1", [80] = "Keypad2", [81] = "Keypad3", [82] = "Keypad0", [83] = "KeypadDecimal", [86] = "Grave", [87] = "F11", [88] = "F12",
            [0x147] = "Home", [0x148] = "Up", [0x149] = "PageUp", [0x14B] = "Left", [0x14D] = "Right", [0x14F] = "End", [0x150] = "Down", [0x151] = "PageDown",
            [0x152] = "Insert", [0x153] = "Delete", [0x15B] = "WinLeft", [0x15C] = "WinRight", [0x15D] = "Menu",
        };
        void Row(int first, string names)
        {
            for (int i = 0; i < names.Length; i++)
                keys[first + i] = names[i].ToString();
        }
        Row(16, "QWERTYUIOP");
        Row(30, "ASDFGHJKL");
        Row(44, "ZXCVBNM");
        for (int i = 1; i <= 9; i++)
            keys[i + 1] = "Number" + i;
        for (int i = 1; i <= 10; i++)
            keys[58 + i] = "F" + i;
        return keys;
    }

    static readonly Dictionary<int, string> s_logical = new()
    {
        [0xC0] = "Grave", [0xBD] = "Minus", [0xBB] = "Plus", [0xDB] = "BracketLeft", [0xDD] = "BracketRight", [0xBA] = "Semicolon",
        [0xDE] = "Quote", [0xBC] = "Comma", [0xBE] = "Period", [0xBF] = "Slash", [0xE2] = "BackSlash",
    };

    static bool Typing(int code) => code is >= 2 and <= 13 or >= 16 and <= 27 or >= 30 and <= 41 or 43 or >= 44 and <= 53 or 86;

    /// <summary>De naam in Ryujinx bij een WM_KEYDOWN, of null als Ryujinx die toets niet kent.</summary>
    public static string FromMessage(int virtualKey, long lParam, bool physical)
    {
        int code = (int)(lParam >> 16) & 0x1FF;
        if (!physical && Typing(code))
            return virtualKey is >= 'A' and <= 'Z' ? ((char)virtualKey).ToString() : virtualKey is >= '0' and <= '9' ? "Number" + (char)virtualKey
                : s_logical.GetValueOrDefault(virtualKey);
        var name = s_keys.GetValueOrDefault(code);
        return !physical && name == "Enter" ? "KeypadEnter" : name;   // die twee haalde de oude Ryujinx niet uit elkaar
    }

    static readonly Dictionary<string, int> s_virtual = new();

    /// <summary>De toets van Windows bij een naam van Ryujinx, op de plek van dit toetsenbord. 0 = onbekend.</summary>
    public static int VirtualKey(string name)
    {
        lock (s_virtual)
        {
            if (!s_virtual.TryGetValue(name, out var key))
                s_virtual[name] = key = !s_codes.TryGetValue(name, out var code) ? 0
                    : (int)MapVirtualKeyW((uint)(code >= 0x100 ? 0xE000 | code & 0xFF : code), 3);
            return key;
        }
    }

    /// <summary>De plek van een toets op dit toetsenbord (scancode, extended is +256), of 0. Een oude Ryujinx bedoelt letters: dan de plek van die letter.</summary>
    public static int PlaceOf(string name, bool physical)
    {
        if (!s_codes.TryGetValue(name, out var code))
            return 0;
        if (physical || !Typing(code))
            return code;
        var key = name.Length == 1 ? name[0] : name.StartsWith("Number", StringComparison.Ordinal) ? name[6] : s_logical.FirstOrDefault(x => x.Value == name).Key;
        return key == 0 ? code : (int)MapVirtualKeyW((uint)key, 0);
    }

    static string Key(string value, bool physical)
    {
        // Bij plekken: tonen wat er op dit toetsenbord op die plek staat (op AZERTY is « Q » dus A).
        if (physical && s_codes.TryGetValue(value, out var code) && Typing(code)
            && (char)(MapVirtualKeyW(MapVirtualKeyW((uint)code, 1), 2) & 0xFFFF) is > ' ' and var c)
            return char.ToUpperInvariant(c).ToString();
        return value switch
        {
            "Up" => L.T("Pijl omhoog", "Arrow up"),
            "Down" => L.T("Pijl omlaag", "Arrow down"),
            "Left" => L.T("Pijl links", "Arrow left"),
            "Right" => L.T("Pijl rechts", "Arrow right"),
            "Space" => L.T("Spatie", "Space"),
            "ShiftLeft" => L.T("Shift links", "Left Shift"),
            "ShiftRight" => L.T("Shift rechts", "Right Shift"),
            "ControlLeft" => L.T("Ctrl links", "Left Ctrl"),
            "ControlRight" => L.T("Ctrl rechts", "Right Ctrl"),
            "AltLeft" => L.T("Alt links", "Left Alt"),
            "AltRight" => L.T("Alt rechts", "Right Alt"),
            "WinLeft" or "WinRight" => L.T("Windows-toets", "Windows key"),
            "Minus" => "-",
            "Plus" => "=",
            "BracketLeft" => "[",
            "BracketRight" => "]",
            "Semicolon" => ";",
            "Quote" => "'",
            "Comma" => ",",
            "Period" => ".",
            "Slash" => "/",
            "BackSlash" => "\\",
            "Tilde" or "Grave" => "`",
            "BackSpace" => "Backspace",
            _ when value.StartsWith("Number", StringComparison.Ordinal) => value[6..],
            _ when value.StartsWith("Keypad", StringComparison.Ordinal) => L.T("Cijferblok ", "Keypad ") + value[6..] switch
            {
                "Divide" => "/", "Multiply" => "*", "Subtract" => "-", "Add" => "+", "Decimal" => ".", var x => x,
            },
            _ => value,
        };
    }
}
