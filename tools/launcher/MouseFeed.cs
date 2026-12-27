using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>
/// Wanneer zit de muis vast in het spel? Zonder Windows erbij, zodat de test alles kan nalopen. Vast = de muis draait de camera.
/// Alt of Esc maakt hem los, een klik in het spelbeeld pakt hem weer, en die ene klik telt niet als slag. Een venster van Ryujinx
/// ervoor (typen, een vraag) of een ander programma: altijd los.
/// </summary>
sealed class MouseHold
{
    bool _wanted = true, _swallow;
    public bool Held { get; private set; }

    /// <param name="playing">Het spelbeeld staat vooraan, er is geen vraag van Ryujinx en de mod luistert.</param>
    /// <param name="escape">Alt of Esc is ingedrukt.</param>
    /// <param name="clicked">Er is net geklikt terwijl de muis op het spelbeeld stond.</param>
    /// <param name="anyDown">Er is nog een muisknop ingedrukt.</param>
    public void Step(bool playing, bool escape, bool clicked, bool anyDown)
    {
        if (escape)
            _wanted = false;
        else if (playing && clicked && !Held)
            _wanted = _swallow = true;
        var held = playing && _wanted;
        if (held && !Held && anyDown)
            _swallow = true;   // vastgepakt met een knop al ingedrukt: ook geen slag
        Held = held;
        if (!anyDown)
            _swallow = false;
    }

    /// <summary>Tellen de muisknoppen mee?</summary>
    public bool Buttons => Held && !_swallow;
}

/// <summary>
/// De klik die het spelvenster naar voren haalt. De muis wordt pas gelezen als het spel vooraan staat, dus die klik komt daar nooit binnen;
/// hier telt hij toch als « pak de muis ». Hij gaat nooit als knop naar het spel, dus Link slaat er niet door.
/// Een klik op de titelbalk of op een ander venster telt niet. Zonder Windows erbij, zodat de test alles kan nalopen.
/// </summary>
sealed class FrontClick
{
    const int WaitMs = 1000;   // zolang mag het naar voren komen duren
    bool _down, _front;
    long? _at;

    /// <param name="front">Het spelvenster staat vooraan.</param>
    /// <param name="down">Er is een muisknop ingedrukt.</param>
    /// <param name="onGame">Staat de muis op het spelbeeld, zonder ander venster ertussen? Alleen gevraagd bij een nieuwe klik.</param>
    /// <returns>Waar = pak de muis nu.</returns>
    public bool Step(bool front, bool playing, bool down, Func<bool> onGame, long now)
    {
        if (down && !_down && !(front && _front))   // ook als het venster al voor staat voor we keken
            _at = onGame() ? now : null;
        (_down, _front) = (down, front);
        if (now - _at > WaitMs)
            _at = null;
        if (!playing || _at == null)
            return false;
        _at = null;
        return true;
    }
}

/// <summary>De tellers van de muis. Alles loopt door: een gemiste regel kost niets.</summary>
sealed class MouseCounts
{
    public uint X { get; private set; }
    public uint Y { get; private set; }
    public uint Wheel { get; private set; }
    int _part;

    public void Move(int dx, int dy) { unchecked { X += (uint)dx; Y += (uint)dy; } }

    /// <summary>120 is een tik, omlaag is negatief. Een wiel dat in kleine stapjes meldt telt op tot een hele tik.</summary>
    public void Turn(int delta)
    {
        if (Math.Sign(delta) == -Math.Sign(_part))
            _part = 0;
        _part += delta;
        for (; _part >= 120; _part -= 120)
            unchecked { Wheel--; }
        for (; _part <= -120; _part += 120)
            unchecked { Wheel++; }
    }
}

/// <summary>
/// Leest de muis voor « Toetsenbord en muis » en geeft hem door aan de mod, alleen op deze pc (127.0.0.1). Leest alleen terwijl het
/// spelvenster vooraan staat: de muis met Raw Input, en van het toetsenbord alleen de paar tweede toetsen uit de indeling plus Alt
/// en Esc (zie <see cref="ReleaseKeys"/>). Staat er iets anders voor, dan alleen of er op het spelbeeld geklikt wordt (zie <see cref="FrontClick"/>). Geen haken, er wordt niets bewaard en er gaat niets naar de server. Eigen draad, want het hoofdvenster heeft het soms druk.
/// </summary>
sealed class MouseFeed : IDisposable
{
    static MouseFeed s_current;
    static readonly object s_gate = new();

    /// <summary>De speler veranderde iets op de pagina Besturing: meteen gebruiken, ook tijdens het spelen.</summary>
    public static void Reload()
    {
        lock (s_gate)
            if (s_current is { } feed)
            {
                var memory = new ControlsMemory();
                (feed._mouse, feed._place) = (memory.Mouse, memory.MouseHud);
            }
    }

    /// <summary>Zegt een van de muizen dat hij vijf knoppen of meer heeft? Null = niet te zien. Alleen een aanwijzing, zie <see cref="BotwCoopLauncher.SideButtons"/>.</summary>
    public static bool? SideButtons()
    {
        try
        {
            uint count = 0, size = (uint)Marshal.SizeOf<RAWINPUTDEVICELIST>();
            if (GetRawInputDeviceList(null, ref count, size) == uint.MaxValue || count == 0)
                return null;
            var list = new RAWINPUTDEVICELIST[count];
            var got = GetRawInputDeviceList(list, ref count, size);
            if (got == uint.MaxValue)
                return null;
            var mice = false;
            foreach (var d in list.Take((int)got).Where(d => d.Type == 0))
            {
                var info = new RID_DEVICE_INFO { Size = (uint)Marshal.SizeOf<RID_DEVICE_INFO>() };
                var bytes = info.Size;
                if (GetRawInputDeviceInfoW(d.Device, 0x2000000B, ref info, ref bytes) is 0 or uint.MaxValue)
                    continue;
                mice = true;
                if (info.MouseButtons >= 5)
                    return true;
            }
            return mice ? false : null;
        }
        catch (EntryPointNotFoundException) { return null; }
    }

    readonly TcpListener _listener;
    readonly Action<string> _log;
    readonly MouseHold _hold = new();
    readonly MouseCounts _counts = new();
    readonly HashSet<string> _down = new();   // muisknoppen
    readonly Dictionary<string, long> _since = new();
    /// <summary>Een vlugge klik duurt minstens zo lang: bij 30 beelden per seconde mist het spel hem anders soms.</summary>
    const int ShortestClickMs = 70;
    volatile KeyMouse _mouse;
    readonly JsonObject _layout;   // de toetsen waarmee Ryujinx nu draait
    readonly bool _physical;
    string _holdLine;        // regel K: de knoppen voor ja en nee
    string _holdSent;
    readonly SituationReader _situation = new();   // wat de mod meldt
    (KeyMouse From, Situation Situation, JsonObject Entry, KeyMouse Mouse) _under;
    (KeyMouse, bool) _holdFor;
    Process _game;
    Thread _thread;
    Window _window;
    HiddenPointer _pointer;
    ReleaseKeys _keys;
    readonly EscapeRule _rule = new();
    bool _escape, _menu;   // Esc of Tab kwam als sneltoets binnen
    KeyMouseHudHost _hud;   // op een eigen draad
    bool _nudged;           // de sneltoets verplaatst het overzicht
    readonly FrontClick _frontClick = new();
    readonly KeyMouseHudKey _hudKey = new();
    readonly (string Name, int Key) _hotkey;
    volatile KeyMouseHudPlace _place;   // null = geen overzicht (proef)
    Socket _socket;
    System.Windows.Forms.Timer _timer;
    IntPtr _main;
    bool _question, _picture, _registered, _clicked, _told;
    long _lookedAt, _sentAt, _holdAt;
    string _last = "";
    Point _absolute = new(int.MinValue, 0);

    public int Port => ((IPEndPoint)_listener.LocalEndpoint).Port;

    /// <param name="port">0 = een vrije poort (gewoon gebruik). Vast alleen voor de proef in launcher-test (MouseTry).</param>
    /// <param name="layout">De toetsen in Ryujinx; null = de standaard.</param>
    public MouseFeed(KeyMouse mouse, Action<string> log, int port = 0, JsonObject layout = null, bool physical = true, KeyMouseHudPlace place = null, JsonObject config = null)
    {
        (_mouse, _log, _layout, _physical) = (mouse, log, layout ?? KeyMouse.Layout(), physical);
        (_place, _hotkey) = (place, KeyMouseHudKey.Pick(config));
        _listener = new TcpListener(IPAddress.Loopback, port);
        _listener.Start(1);
    }

    public void Start(Process game)
    {
        _game = Process.GetProcessById(game.Id);
        lock (s_gate)
            s_current = this;
        _thread = new Thread(Run) { IsBackground = true, Name = "muis" };
        _thread.SetApartmentState(ApartmentState.STA);
        _thread.Start();
    }

    void Run()
    {
        AppDomain.CurrentDomain.ProcessExit += Free;
        try
        {
            _window = new Window(this);
            _pointer = new HiddenPointer(_log);
            _keys = new ReleaseKeys(_window.Handle, _log);
            _hud = _place == null ? null : new KeyMouseHudHost(() => _place, at => Place(p => at with { On = p.On }), Keep);
            _timer = new System.Windows.Forms.Timer { Interval = 10 };
            _timer.Tick += (_, _) => Tick();
            _timer.Start();
            Application.Run();
        }
        finally
        {
            AppDomain.CurrentDomain.ProcessExit -= Free;
            Dispose();
        }
    }

    /// <summary>Nooit een muis achterlaten die niet meer weg kan.</summary>
    void Free(object sender, EventArgs e) => HiddenPointer.Release();

    public void Dispose()
    {
        lock (s_gate)
            if (s_current == this)
                s_current = null;
        Clip(false, default);
        _timer?.Dispose();
        Register(false);
        _pointer?.Dispose();
        _keys?.Dispose();
        _hud?.Dispose();
        _window?.DestroyHandle();
        _socket?.Dispose();
        _listener.Stop();
        _game?.Dispose();
    }

    // ---- elke 10 tot 15 ms ----

    void Tick()
    {
        if (_game.HasExited)
        {
            _timer.Stop();
            Clip(false, default);
            Application.ExitThread();
            return;
        }
        Accept();
        Listen();
        var current = Now();
        var now = Environment.TickCount64;
        var front = GetForegroundWindow();
        if (now - _lookedAt >= 250 || front != _main && _hold.Held)
        {
            _lookedAt = now;
            // De eigen stip (HiddenPointer) hoort bij deze launcher, niet bij Ryujinx: die telt niet als vraag.
            (_main, _question, _picture) = GameWindows.Look(_game.Id);
        }
        var before = _main != IntPtr.Zero && front == _main;
        Register(before && _socket != null);
        var area = before ? GameWindows.Content(_main) : Rectangle.Empty;
        var playing = before && _socket != null && _picture && !_question && !area.IsEmpty && !GameWindows.Hidden(_main);
        var (alt, esc) = (before && Down(0x12), before && (Down(0x1B) || _escape));
        if (_rule.KeepMenuShut(alt))
            ReleaseKeys.KeepMenuShut();
        _clicked |= _frontClick.Step(before, playing, Down(1) || Down(2) || Down(4), () => OnGame(Cursor.Position), now);
        // Een klik op het overzicht is om het te slepen, niet om de muis weer vast te pakken.
        _hold.Step(playing, alt || esc, _menu || _clicked && area.Contains(Cursor.Position) && _hud?.Takes(Cursor.Position) != true, _down.Count > 0);
        _clicked = _escape = _menu = false;
        _keys.Take(_rule.Step(before, _hold.Held, esc, now));
        // Ook met de muis los: Tab pakt hem dan weer vast en opent het menu. Anders deed Tab daar niets, en sprong Ryujinx naar zijn menubalk.
        _keys.TakeTab(playing && current.Mouse.Extra.ContainsKey(KeyMouse.Tab));
        _keys.TakeOverview(_hold.Held && _hud != null ? _hotkey.Key : 0);
        Clip(_hold.Held, area);
        Overview(playing, area, now);
        if (_hold.Held && !_told)
        {
            _told = true;
            _log?.Invoke(L.T("Toetsenbord en muis: de muis draait nu de camera. Alt of Esc maakt hem los, een klik in het spel pakt hem weer.",
                "Keyboard and mouse: the mouse now turns the camera. Alt or Esc releases it, a click in the game grabs it again."));
        }
        Send(now);
    }

    /// <summary>De indeling van dit moment: Normaal, of die van de situatie die de mod meldt.</summary>
    (JsonObject Entry, KeyMouse Mouse) Now()
    {
        var mouse = _mouse;
        if (_under.From != mouse || _under.Situation != _situation.Now)
        {
            var (entry, own) = mouse.Under(_layout, _situation.Now);
            _under = (mouse, _situation.Now, entry, own);
        }
        return (_under.Entry, _under.Mouse);
    }

    /// <summary>Wat de mod terugzegt. Verbinding weg: dan weer Normaal.</summary>
    void Listen()
    {
        if (_socket == null)
        {
            _situation.Fresh();
            return;
        }
        try
        {
            while (_socket.Available > 0)
            {
                var bytes = new byte[256];
                var got = _socket.Receive(bytes);
                if (got <= 0)
                    break;
                _situation.Take(Encoding.ASCII.GetString(bytes, 0, got));
            }
        }
        catch (SocketException) { }   // het sturen merkt vanzelf dat de verbinding weg is
    }

    /// <summary>Het overzicht van de knoppen: alleen als het spel vooraan staat en loopt.</summary>
    void Overview(bool playing, Rectangle area, long now)
    {
        if (_hud == null || _place is not { } place)
            return;
        var did = _hudKey.Step(playing, playing && Down(_hotkey.Key), place.On && _hud.Visible, now);
        if (_nudged && !_hudKey.Holds)
        {
            _nudged = false;
            _hud.Release();
        }
        if (did == KeyMouseHudKey.Did.Toggle)
        {
            place = Place(p => p with { On = !p.On });
            _hud.Save();
        }
        var (entry, mouse) = Now();
        _hud.Show(playing && place.On ? new(mouse, entry, _physical, BotwCoopLauncher.SideButtons.Shown(mouse), _hotkey.Name, area, place, !_hold.Held && !_hudKey.Holds, _situation.Now) : null, now);
    }

    /// <summary>De plek veranderen. Dat kan van drie kanten: de sneltoets, het slepen (eigen draad) en de pagina Besturing.</summary>
    KeyMouseHudPlace Place(Func<KeyMouseHudPlace, KeyMouseHudPlace> how)
    {
        lock (s_gate)
            return _place = how(_place);
    }

    /// <summary>Bewaren. Is het bestand net bezet, dan blijft de plek in het geheugen en gaat hij de volgende keer mee.</summary>
    static void Keep(KeyMouseHudPlace place)
    {
        try { new ControlsMemory().SetMouseHud(place); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
    }

    /// <summary>Staat de muis hier echt op het spelbeeld, zonder ander venster ertussen?</summary>
    bool OnGame(Point p) => _main != IntPtr.Zero && GetAncestor(WindowFromPoint(p), 2) == _main && GameWindows.Content(_main).Contains(p);

    void Turned(int dx, int dy)
    {
        if (_hudKey.Holds)
        {
            _nudged = true;
            _hud.Nudge(_hudKey.Move(dx, dy));
        }
        else if (_hold.Held)
            _counts.Move(dx, dy);
    }

    void Accept()
    {
        try
        {
            if (!_listener.Pending())
                return;
            var socket = _listener.AcceptSocket();
            _socket?.Dispose();
            _socket = socket;
            _socket.NoDelay = true;
            _socket.Blocking = false;
            _socket.SendBufferSize = 4096;
            (_last, _holdSent) = ("", null);
            _situation.Fresh();
        }
        catch (SocketException) { }
    }

    bool Pressing(string input)
    {
        bool Just(string input) => _since.TryGetValue(input, out var at) && Environment.TickCount64 - at < ShortestClickMs;
        return KeyMouse.IsMouse(input) ? _hold.Buttons && (_down.Contains(input) || Just(input)) : Just(input) || ControlNames.VirtualKey(input) is > 0 and var key && Down(key);
    }

    /// <summary>
    /// In een situatie stuurt de launcher alles wat ingedrukt is, met de situatie erbij; anders alleen de muis en de tweede toetsen, en doet Ryujinx de rest.
    /// Met de muis los altijd dat laatste, zonder iets ingedrukt: er kan niets blijven hangen.
    /// </summary>
    string Line()
    {
        var (entry, mouse) = Now();
        if (!_hold.Held || _situation.Now == Situation.Normal)
            return mouse.Line(_counts.X, _counts.Y, _counts.Wheel, (_hold.Held ? mouse.Bits(Pressing) : 0) | KeyMouse.KnowsSituations, _hold.Held);
        var (buttons, sticks) = mouse.Pressed(entry, Pressing);
        return mouse.Line(_counts.X, _counts.Y, _counts.Wheel, buttons | KeyMouse.KnowsSituations, _situation.Now, sticks);
    }

    /// <summary>De knoppen voor ja en nee, van deze situatie en in deze taal.</summary>
    string HoldLine()
    {
        var (entry, mouse) = Now();
        if (_holdFor != (mouse, L.En))
            (_holdFor, _holdLine) = ((mouse, L.En), mouse.HoldLine(entry, _physical));
        return _holdLine;
    }

    /// <summary>Alleen als er iets veranderde, en anders elke 0,1 s: dan weet de mod dat we er nog zijn.</summary>
    void Send(long now)
    {
        if (_socket == null)
            return;
        var (line, hold) = (Line(), HoldLine());
        var tell = hold != _holdSent || now - _holdAt >= 1000;   // elke seconde opnieuw: onder Ryujinx kan de mod een keer iets missen
        if (line == _last && now - _sentAt < 100 && !tell)
            return;
        var bytes = Encoding.ASCII.GetBytes(tell ? hold + line : line);
        try
        {
            if (_socket.Send(bytes) != bytes.Length)
                throw new SocketException();   // een halve regel: opnieuw verbinden
            (_last, _sentAt, _holdSent) = (line, now, hold);
            if (tell)
                _holdAt = now;
        }
        catch (SocketException e) when (e.SocketErrorCode == SocketError.WouldBlock) { }   // straks: de tellers lopen door
        catch (SocketException)
        {
            _socket.Dispose();
            _socket = null;
        }
    }

    static bool Down(int key) => (GetAsyncKeyState(key) & 0x8000) != 0;

    // ---- de muis ----

    void Register(bool on)
    {
        if (on == _registered || _window == null)
            return;
        const uint InputSink = 0x100, Remove = 1;
        var device = new[] { new RAWINPUTDEVICE { UsagePage = 1, Usage = 2, Flags = on ? InputSink : Remove, Target = on ? _window.Handle : IntPtr.Zero } };
        if (!RegisterRawInputDevices(device, 1, (uint)Marshal.SizeOf<RAWINPUTDEVICE>()))
            return;
        _registered = on;
        _down.Clear();   // loslaten zien we dan niet
    }

    void OnInput(IntPtr handle)
    {
        var size = (uint)Marshal.SizeOf<RAWINPUT>();
        if (GetRawInputData(handle, 0x10000003, out var raw, ref size, (uint)Marshal.SizeOf<RAWINPUTHEADER>()) is 0 or uint.MaxValue || raw.Header.Type != 0)
            return;
        var m = raw.Mouse;
        const ushort Absolute = 1, WheelBit = 0x400;
        if ((m.Flags & Absolute) != 0)
        {
            // Extern bureaublad en tekentabletten geven een plek (0 tot 65535) in plaats van een stap.
            var screen = SystemInformation.VirtualScreen;
            var at = new Point((int)(m.LastX * (long)screen.Width / 65535), (int)(m.LastY * (long)screen.Height / 65535));
            if (_absolute.X != int.MinValue)
                Turned(at.X - _absolute.X, at.Y - _absolute.Y);
            _absolute = at;
        }
        else
            Turned(m.LastX, m.LastY);
        if (_hold.Held && (m.ButtonFlags & WheelBit) != 0)
            _counts.Turn((short)m.ButtonData);

        var swapped = SystemInformation.MouseButtonsSwapped;
        Button(m.ButtonFlags, 0x1, 0x2, swapped ? KeyMouse.RightButton : KeyMouse.LeftButton);
        Button(m.ButtonFlags, 0x4, 0x8, swapped ? KeyMouse.LeftButton : KeyMouse.RightButton);
        Button(m.ButtonFlags, 0x10, 0x20, KeyMouse.MiddleButton);
        Button(m.ButtonFlags, 0x40, 0x80, KeyMouse.BackButton);
        Button(m.ButtonFlags, 0x100, 0x200, KeyMouse.ForwardButton);
        if (_hold.Held && Environment.TickCount64 != _sentAt)
            Send(Environment.TickCount64);   // niet op de klok wachten: hooguit een keer per ms
    }

    void Button(ushort flags, int down, int up, string name)
    {
        if ((flags & down) != 0)
        {
            if (KeyMouse.IsSide(name))
                BotwCoopLauncher.SideButtons.Press();
            _down.Add(name);
            if (_hold.Buttons)
                _since[name] = Environment.TickCount64;
            _clicked = true;
        }
        if ((flags & up) != 0)
            _down.Remove(name);
    }

    /// <summary>Vast: de muis blijft op een punt in het midden van het beeld, zonder aanwijzer. Los: alles terug.</summary>
    void Clip(bool on, Rectangle area)
    {
        if (on)
            _pointer.Hide(new Point(area.X + area.Width / 2, area.Y + area.Height / 2), Environment.TickCount64);
        else if (_pointer != null)
            _pointer.Show();
    }

    /// <summary>Een onzichtbaar venster dat alleen de meldingen van de muis krijgt.</summary>
    sealed class Window : NativeWindow
    {
        readonly MouseFeed _feed;
        public Window(MouseFeed feed)
        {
            _feed = feed;
            CreateHandle(new CreateParams { Parent = new IntPtr(-3) });
        }

        protected override void WndProc(ref Message m)
        {
            if (m.Msg == 0xFF)
                _feed.OnInput(m.LParam);
            if (m.Msg == ReleaseKeys.HotkeyMessage)
            {
                if (ReleaseKeys.IsTab(m.WParam))
                    (_feed._since[KeyMouse.Tab], _feed._menu) = (Environment.TickCount64, true);
                else if (ReleaseKeys.IsEscape(m.WParam))
                    _feed._escape = true;
            }
            base.WndProc(ref m);   // ook bij WM_INPUT: Windows ruimt daar op
        }
    }

    // ---- Windows ----

    [StructLayout(LayoutKind.Sequential)] struct RAWINPUTDEVICE { public ushort UsagePage, Usage; public uint Flags; public IntPtr Target; }
    [StructLayout(LayoutKind.Sequential)] struct RAWINPUTHEADER { public uint Type, Size; public IntPtr Device, WParam; }
    [StructLayout(LayoutKind.Sequential)] struct RAWMOUSE
    {
        public ushort Flags, Padding, ButtonFlags, ButtonData;
        public uint RawButtons;
        public int LastX, LastY;
        public uint Extra;
    }
    [StructLayout(LayoutKind.Sequential)] struct RAWINPUT { public RAWINPUTHEADER Header; public RAWMOUSE Mouse; }
    [StructLayout(LayoutKind.Sequential)] struct RAWINPUTDEVICELIST { public IntPtr Device; public uint Type; }
    [StructLayout(LayoutKind.Sequential, Size = 32)] struct RID_DEVICE_INFO { public uint Size, Type, MouseId, MouseButtons; }

    internal static int RawSizeForTest => Marshal.SizeOf<RAWMOUSE>() * 1000 + Marshal.SizeOf<RAWINPUTHEADER>();

    [DllImport("user32.dll", SetLastError = true)] static extern bool RegisterRawInputDevices(RAWINPUTDEVICE[] devices, uint count, uint size);
    [DllImport("user32.dll")] static extern uint GetRawInputData(IntPtr input, uint command, out RAWINPUT data, ref uint size, uint headerSize);
    [DllImport("user32.dll")] static extern uint GetRawInputDeviceList([Out] RAWINPUTDEVICELIST[] list, ref uint count, uint size);
    [DllImport("user32.dll")] static extern uint GetRawInputDeviceInfoW(IntPtr device, uint command, ref RID_DEVICE_INFO data, ref uint size);
    [DllImport("user32.dll")] static extern short GetAsyncKeyState(int key);
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern IntPtr WindowFromPoint(Point p);
    [DllImport("user32.dll")] static extern IntPtr GetAncestor(IntPtr hwnd, int what);
}
