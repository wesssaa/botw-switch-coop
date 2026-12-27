using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>
/// Welk plaatje hoort bij elke knop van de Switch op het apparaat van deze speler? De mod (icon_rules.hpp) tekent het. Zonder vensters,
/// zodat de test alles kan nalopen. Weten we iets niet zeker, dan staat die knop er niet bij en blijft het plaatje van het spel.
/// </summary>
static class ButtonIcons
{
    /// <summary>De knoppen waar een druk van kan komen; de mod kent ze onder deze namen.</summary>
    static readonly (string Name, string Slot)[] s_buttons =
    [
        ("A", "A"), ("B", "B"), ("X", "X"), ("Y", "Y"), ("L", "L"), ("R", "R"), ("ZL", "ZL"), ("ZR", "ZR"), ("P", "Plus"), ("M", "Minus"),
        ("LSp", "LeftClick"), ("RSp", "RightClick"), ("Du", "Up"), ("Dd", "Down"), ("Dl", "Left"), ("Dr", "Right"),
    ];

    /// <summary>Wat de mod zelf doet, zonder knop op de Switch: bogen kiezen en whistle sprinten. Alleen met toetsenbord en muis; een oudere mod slaat deze namen over.</summary>
    static readonly (string Name, string Slot)[] s_own = [("BW", KeyMouse.Bows), ("WR", KeyMouse.WhistleRun)];

    // ---- controller ----

    /// <summary>De regel « I pad … ». Zonder iets erachter: laat alles zoals het spel het tekent.</summary>
    public static string Pad(JsonObject entry)
    {
        var line = new StringBuilder("I pad");
        if (RyujinxInput.DeviceOf(entry) is { IsKeyboard: false } device && device.Kind is not PadKind.Other && device.Usable)
            foreach (var (name, slot) in s_buttons)
                if (PadIcon(device.Kind, slot, RyujinxInput.Get(entry, RyujinxInput.PadSlots.First(s => s.Key == slot))) is { } icon)
                    line.Append(' ').Append(name).Append('=').Append(icon);
        return line.ToString();
    }

    /// <summary>Vorm, plek en tekst; null als het plaatje van het spel al klopt, of als we deze knop niet kennen.</summary>
    static string PadIcon(PadKind kind, string slot, string value)
    {
        var (ps, xbox) = (kind == PadKind.PlayStation, kind == PadKind.Xbox);
        var nintendo = !ps && !xbox;
        if (nintendo && value == slot || value == slot switch
            {
                "LeftClick" => "LeftStick", "RightClick" => "RightStick", "Up" => "DpadUp", "Down" => "DpadDown", "Left" => "DpadLeft", "Right" => "DpadRight",
                "L" when nintendo => "LeftShoulder", "R" when nintendo => "RightShoulder", "ZL" when nintendo => "LeftTrigger", "ZR" when nintendo => "RightTrigger",
                _ => null,
            })
            return null;
        return value switch
        {
            // Op een Nintendo-controller telt de letter, op de andere heet de onderste knop in Ryujinx altijd A.
            "A" => ps ? "rd@cross" : xbox ? "rdA" : "rrA",
            "B" => ps ? "rr@circle" : xbox ? "rrB" : "rdB",
            "X" => ps ? "rl@square" : xbox ? "rlX" : "ruX",
            "Y" => ps ? "ru@tri" : xbox ? "ruY" : "rlY",
            "LeftShoulder" => ps ? "s-L1" : xbox ? "s-LB" : "s-L",
            "RightShoulder" => ps ? "s-R1" : xbox ? "s-RB" : "s-R",
            "LeftTrigger" => ps ? "s-L2" : xbox ? "s-LT" : "s-ZL",
            "RightTrigger" => ps ? "s-R2" : xbox ? "s-RT" : "s-ZR",
            "Plus" => nintendo ? "r-+" : "r-@menu",
            "Minus" => nintendo ? "r--" : xbox ? "r-@view" : "r-@share",
            "LeftStick" => ps ? "r-L3" : "r-LS",
            "RightStick" => ps ? "r-R3" : "r-RS",
            "DpadUp" => "k-@up", "DpadDown" => "k-@down", "DpadLeft" => "k-@left", "DpadRight" => "k-@right",
            "Guide" => ps ? "r-PS" : "r-HOME",
            "Touchpad" => "s-PAD",
            "Misc1" => ps ? "r-MIC" : null,
            "Paddle1" or "Paddle2" or "Paddle3" or "Paddle4" => "s-P" + value[^1],
            "SingleLeftTrigger0" or "SingleLeftTrigger1" => "s-SL",
            "SingleRightTrigger0" or "SingleRightTrigger1" => "s-SR",
            _ => null,
        };
    }

    // ---- toetsenbord en muis ----

    /// <summary>De regel « I kb … ».</summary>
    /// <param name="mouse">Null = alleen het toetsenbord.</param>
    /// <param name="side">Heeft de muis zijknoppen?</param>
    /// <param name="steer">De linkerstick stuurt alleen (motor): dan hoort bij de stick links en rechts, want gas en remmen zijn knoppen.</param>
    public static string Keys(JsonObject entry, KeyMouse mouse, bool side, bool physical, bool steer = false)
    {
        var line = new StringBuilder("I kb");
        void Add(string name, string icon)
        {
            if (icon != null)
                line.Append(' ').Append(name).Append('=').Append(icon);
        }
        string Main(string slot) => MainOf(entry, mouse, side, slot);
        foreach (var (name, slot) in s_buttons.Concat(s_own))
        {
            var main = Main(slot);
            Add(name, KeyIcon(main, physical));
            // Ook op een zijknop: ZL2=m-@m4 naast ZL=k-Q. Een oudere mod slaat dat woord over.
            if (side && main != null && !KeyMouse.IsSide(main) && mouse?.SidesOf(slot).FirstOrDefault() is { } also)
                Add(name + "2", KeyIcon(also, physical));
        }

        // Sticks en kruis: een kant op, links en rechts, op en neer, of alles tegelijk.
        void Directions(string name, string prefix, bool sides, bool ups)
        {
            var keys = new[] { "Up", "Left", "Down", "Right" }.Select(d => KeyText(Main(prefix + d), physical)).ToArray();
            if (prefix.Length > 0)   // het kruis staat al bij de knoppen
                for (var i = 0; i < 4; i++)
                    Add(name + "uldr"[i], keys[i] == null ? null : "k-" + keys[i]);
            string Join(params int[] at)
            {
                var some = at.Select(i => keys[i]).ToArray();
                if (some.All(k => k?.Length == 1))
                    return "k-" + string.Join(some.Length == 2 && !some.All(k => char.IsLetter(k[0])) ? "/" : "", some);   // AD, maar 1/4 : « 14 » leest als een getal
                return some.Length == 2 && some.All(k => k?.Length == 4 && k.StartsWith("NUM", StringComparison.Ordinal)) ? "k-NUM" + some[0][3] + some[1][3] : null;
            }
            Add(name, keys.SequenceEqual(["@up", "@left", "@down", "@right"]) ? "k-@arrows" : (steer && prefix == "Left" ? Join(1, 3) : null) ?? Join(0, 1, 2, 3));
            if (sides)
                Add(name + "h", Join(1, 3));
            if (ups)
                Add(name + "v", Join(0, 2));
        }
        Directions("LS", "Left", true, false);
        if (mouse == null)
            Directions("RS", "Right", true, true);
        else
        {
            foreach (var name in new[] { "RS", "RSu", "RSd", "RSl", "RSr", "RSh", "RSv" })
                Add(name, "m-@mouse");   // met de muis kijk je rond
            Directions("MRS", "Right", true, true);   // in een menu niet: Link draaien is daar een toets (icon_rules.hpp, InMenu)
        }
        Directions("D", "", true, true);
        return line.ToString();
    }

    /// <summary>De toets of muisknop die we laten zien: een zijknop alleen als er niets anders is.</summary>
    static string MainOf(JsonObject entry, KeyMouse mouse, bool side, string slot) =>
        InputsOf(entry, mouse, slot).Where(x => side || !KeyMouse.IsSide(x)).OrderBy(x => KeyMouse.IsSide(x)).FirstOrDefault();

    /// <summary>De regel « P … »: waar de toets van elke knop op het toetsenbord zit (scancode), voor de tekening in het spel. Null = geen enkele toets.</summary>
    public static string Places(JsonObject entry, KeyMouse mouse, bool side, bool physical)
    {
        var line = new StringBuilder("P");
        var sticks = new[] { ("LS", "Left"), ("RS", "Right") }.Take(mouse == null ? 2 : 1).SelectMany(s => new[] { "Up", "Down", "Left", "Right" }.Select(d => (s.Item1 + char.ToLowerInvariant(d[0]), s.Item2 + d)));
        foreach (var (name, slot) in s_buttons.Concat(sticks).Concat(s_own))
            if (MainOf(entry, mouse, side, slot) is { } input && !KeyMouse.IsMouse(input) && ControlNames.PlaceOf(input, physical) is > 0 and var place)
                line.Append(' ').Append(name).Append('=').Append(place);
        return line.Length > 1 ? line.ToString() : null;
    }

    /// <summary>Alle toetsen en muisknoppen van een knop van de Switch, de duidelijkste eerst.</summary>
    static List<string> InputsOf(JsonObject entry, KeyMouse mouse, string slot) => mouse != null ? mouse.InputsOf(entry, slot)
        : RyujinxInput.Get(entry, KeyMouse.SlotOf(slot)) is var key && key != RyujinxInput.Unbound ? [key] : [];

    static string KeyIcon(string input, bool physical) => input switch
    {
        null => null,
        KeyMouse.LeftButton => "m-@ml", KeyMouse.RightButton => "m-@mr", KeyMouse.MiddleButton => "m-@mm", KeyMouse.BackButton => "m-@m4", KeyMouse.ForwardButton => "m-@m5",
        _ => KeyText(input, physical) is { } text ? "k-" + text : null,
    };

    /// <summary>Alles wat de mod kan tekenen (icon_draw.hpp, Letter).</summary>
    const string Drawable = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-=+,./\\;'[]`*";

    static string KeyText(string key, bool physical)
    {
        if (key is null or RyujinxInput.Unbound)
            return null;
        var text = key switch
        {
            "ShiftLeft" or "ShiftRight" => "@shift", "Space" => "@space", "Enter" or "KeypadEnter" => "@enter", "BackSpace" => "@back", "Tab" => "@tab", "CapsLock" => "@caps",
            "Up" => "@up", "Down" => "@down", "Left" => "@left", "Right" => "@right",
            "ControlLeft" or "ControlRight" => "CTRL", "AltLeft" or "AltRight" => "ALT", "WinLeft" or "WinRight" => "WIN", "Menu" => "MENU", "Escape" => "ESC",
            "Insert" => "INS", "Delete" => "DEL", "Home" => "HOME", "End" => "END", "PageUp" => "PGUP", "PageDown" => "PGDN",
            "NumLock" => "NUM", "ScrollLock" => "SCRL", "Pause" => "PAUSE",
            "KeypadDivide" => "NUM/", "KeypadMultiply" => "NUM*", "KeypadSubtract" => "NUM-", "KeypadAdd" => "NUM+", "KeypadDecimal" => "NUM.",
            _ when key.StartsWith("Keypad", StringComparison.Ordinal) => "NUM" + key[6..],
            _ => ControlNames.Of(PadKind.Keyboard, key, physical).ToUpperInvariant(),
        };
        return text.Length > 0 && (text[0] == '@' || text.Length <= 5 && text.All(Drawable.Contains)) ? text : null;
    }

    // ---- samen ----

    /// <summary>Wat deze speler nu heeft: de regels voor de mod, en de toetsen en muisknoppen die iets doen in het spel.</summary>
    public sealed record Picture(string[] Lines, string[] Inputs);

    /// <summary>Null = niet te lezen; dan verandert er niets.</summary>
    public static Picture Read(string dataDir, string exe, bool sideButtons)
    {
        if (RyujinxInput.Read(dataDir, exe) is not { Entry: { } entry } now)
            return null;
        var memory = new ControlsMemory();
        memory.Mark(entry);
        if (!RyujinxInput.IsKeyboard(entry))
            return new([Pad(entry)], []);
        var mouse = RyujinxInput.HasMouse(entry) ? memory.Mouse : null;
        var (side, physical) = (mouse?.Side ?? sideButtons, ControlNames.PhysicalKeys(RyujinxLocator.VersionOf(exe)));
        var lines = new List<string> { Keys(entry, mouse, side, physical) };
        // Doet Ryujinx tijdens het spelen een controller mee, dan wisselen de plaatjes mee.
        if (memory.Order.FirstOrDefault(d => d.Usable && now.Others.Contains(d.Id)) is { } pad)
            lines.Add(Pad(memory.EntryFor(pad, RyujinxInput.Sdl3(exe), remember: false)));
        // Als laatste: een oudere mod kent deze regel niet, en de I-regels moeten bij elkaar blijven.
        if (Places(entry, mouse, side, physical) is { } places)
            lines.Add(places);
        // Per situatie dezelfde regels met « S n » ervoor; een oudere mod slaat ze over. Zonder muis is er geen verbinding, dus ook geen situatie.
        if (mouse != null)
            foreach (var s in Situations.Own)
            {
                var (own, with) = mouse.Under(entry, s);
                lines.Add($"S{(int)s} {Keys(own, with, side, physical, s == Situation.Motor)}");
                if (Places(own, with, side, physical) is { } there)
                    lines.Add($"S{(int)s} {there}");
            }
        return new([.. lines], [.. RyujinxInput.KeySlots.SelectMany(s => InputsOf(entry, mouse, s.Key)).Concat(mouse?.Extra.Keys ?? Enumerable.Empty<string>()).Concat(mouse?.Changed.Values.SelectMany(x => x.Keys) ?? []).Distinct()]);
    }
}

/// <summary>
/// Vertelt de mod op deze pc (127.0.0.1) welke knopplaatjes kloppen, en of er nu een toets of muisknop van het spel is ingedrukt: zo ziet
/// de mod of je net met het toetsenbord of met een controller speelt. Kijkt alleen naar die toetsen, alleen terwijl het spel vooraan
/// staat; er wordt niets bewaard en er gaat niets naar de server.
/// </summary>
sealed class IconFeed : IDisposable
{
    const int StepMs = 20, AliveMs = 1000, LookMs = 2000;

    readonly TcpListener _listener;
    readonly Func<ButtonIcons.Picture> _read;
    volatile bool _stop;
    ButtonIcons.Picture _picture;
    int[] _keys = [];

    public int Port => ((IPEndPoint)_listener.LocalEndpoint).Port;

    public IconFeed(Func<ButtonIcons.Picture> read, int port = 0)
    {
        _read = read;
        Look();
        _listener = new TcpListener(IPAddress.Loopback, port);
        _listener.Start(1);
    }

    public static IconFeed For(string dataDir, string exe) => new(() => ButtonIcons.Read(dataDir, exe, SideButtons.Known()));

    public void Start(Process game)
    {
        var own = Process.GetProcessById(game.Id);
        new Thread(() => Run(() => own.HasExited, () => GetWindowThreadProcessId(GetForegroundWindow(), out var pid) != 0 && pid == own.Id)) { IsBackground = true, Name = "knopplaatjes" }.Start();
    }

    public void Dispose()
    {
        _stop = true;
        _listener.Stop();
    }

    /// <summary>De instellingen kunnen tijdens het spelen veranderen, hier of in Ryujinx. Waar = er is iets nieuws.</summary>
    bool Look()
    {
        try
        {
            if (_read() is not { } now || _picture != null && now.Lines.SequenceEqual(_picture.Lines) && now.Inputs.SequenceEqual(_picture.Inputs))
                return false;
            _picture = now;
            _keys = [.. now.Inputs.Select(KeyOf).Where(k => k > 0)];
            return true;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidOperationException or System.Text.Json.JsonException) { return false; }   // net bezig met schrijven
    }

    static int KeyOf(string input) => input switch
    {
        KeyMouse.LeftButton => 1, KeyMouse.RightButton => 2, KeyMouse.MiddleButton => 4, KeyMouse.BackButton => 5, KeyMouse.ForwardButton => 6,
        _ => ControlNames.VirtualKey(input),
    };

    internal void Run(Func<bool> ended, Func<bool> front, Func<int, bool> down = null)
    {
        down ??= key => (GetAsyncKeyState(key) & 0x8000) != 0;
        Socket socket = null;
        var (looked, sent, told, last) = (Environment.TickCount64, 0L, 0L, false);
        try
        {
            for (; !_stop && !ended(); Thread.Sleep(StepMs))
            {
                var now = Environment.TickCount64;
                var fresh = false;
                if (_listener.Pending())
                {
                    socket?.Dispose();
                    socket = _listener.AcceptSocket();
                    socket.NoDelay = true;
                    socket.SendTimeout = 500;
                    fresh = true;
                }
                if (now - looked >= LookMs)
                {
                    looked = now;
                    fresh |= Look();
                }
                if (socket == null)
                    continue;
                var pressed = _keys.Length > 0 && front() && _keys.Any(down);
                if (!fresh && pressed == last && now - sent < AliveMs)
                    continue;
                (last, sent) = (pressed, now);
                // Elke seconde alles opnieuw: onder Ryujinx kan de mod iets missen (speltest 27-12-2026, de regel met de toetsen kwam niet aan).
                var all = _picture != null && (fresh || now - told >= AliveMs);
                if (all)
                    told = now;
                var text = (all ? string.Concat(_picture.Lines.Select(l => l + "\n")) : "") + (pressed ? "T 1\n" : "T 0\n");
                try
                {
                    socket.Send(Encoding.ASCII.GetBytes(text));
                }
                catch (SocketException)
                {
                    socket.Dispose();   // de mod verbindt vanzelf opnieuw
                    socket = null;
                }
            }
        }
        catch (Exception e) when (e is SocketException or ObjectDisposedException or InvalidOperationException) { }   // gestopt
        finally
        {
            socket?.Dispose();
            _listener.Stop();
        }
    }

    [DllImport("user32.dll")] static extern short GetAsyncKeyState(int key);
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr hwnd, out int pid);
}
