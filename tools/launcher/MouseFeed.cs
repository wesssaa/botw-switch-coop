using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Text;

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
/// en Esc. Geen haken, er wordt niets bewaard en er gaat niets naar de server. Eigen draad, want het hoofdvenster heeft het soms druk.
/// </summary>
sealed class MouseFeed : IDisposable
{
    static MouseFeed s_current;
    static readonly object s_gate = new();

    /// <summary>De speler veranderde iets op de pagina Besturing: meteen gebruiken, ook tijdens het spelen.</summary>
    public static void Reload()
    {
        lock (s_gate)
            if (s_current != null)
                s_current._mouse = new ControlsMemory().Mouse;
    }

    /// <summary>Is er ooit een zijknop gezien, of zegt de muis dat hij ze heeft? Null = niet te zien.</summary>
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
    Process _game;
    Thread _thread;
    Window _window;
    Cover _cover;
    Socket _socket;
    System.Windows.Forms.Timer _timer;
    IntPtr _main;
    bool _question, _picture, _registered, _clicked, _clipped, _told;
    long _lookedAt, _sentAt;
    string _last = "";
    Point _absolute = new(int.MinValue, 0);

    public int Port => ((IPEndPoint)_listener.LocalEndpoint).Port;

    /// <param name="port">0 = een vrije poort (gewoon gebruik). Vast alleen voor de proef in launcher-test (MouseTry).</param>
    public MouseFeed(KeyMouse mouse, Action<string> log, int port = 0)
    {
        (_mouse, _log) = (mouse, log);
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
            _cover = new Cover();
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
    void Free(object sender, EventArgs e) => Clip(false, default);

    public void Dispose()
    {
        lock (s_gate)
            if (s_current == this)
                s_current = null;
        Clip(false, default);
        _timer?.Dispose();
        Register(false);
        _cover?.Dispose();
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
        var now = Environment.TickCount64;
        var front = GetForegroundWindow();
        if (now - _lookedAt >= 250 || front != _main && _hold.Held)
        {
            _lookedAt = now;
            // De eigen muisknop-stip hoort bij deze launcher, niet bij Ryujinx: die telt niet als vraag.
            (_main, _question, _picture) = GameWindows.Look(_game.Id);
        }
        var before = _main != IntPtr.Zero && front == _main;
        Register(before && _socket != null);
        var area = before ? GameWindows.Content(_main) : Rectangle.Empty;
        var playing = before && _socket != null && _picture && !_question && !area.IsEmpty && !GameWindows.Hidden(_main);
        var escape = before && (Down(0x12) || Down(0x1B));   // Alt, Esc
        _hold.Step(playing, escape, _clicked && area.Contains(Cursor.Position), _down.Count > 0);
        _clicked = false;
        Clip(_hold.Held, area);
        if (_hold.Held && !_told)
        {
            _told = true;
            _log?.Invoke(L.T("Toetsenbord en muis: de muis draait nu de camera. Alt of Esc maakt hem los, een klik in het spel pakt hem weer.",
                "Keyboard and mouse: the mouse now turns the camera. Alt or Esc releases it, a click in the game grabs it again."));
        }
        Send(now);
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
            _last = "";
        }
        catch (SocketException) { }
    }

    uint Buttons()
    {
        if (!_hold.Held)
            return 0;
        var mouse = _mouse;
        return mouse.Bits(input => KeyMouse.IsMouse(input) ? _hold.Buttons && (_down.Contains(input) || _since.TryGetValue(input, out var at) && Environment.TickCount64 - at < ShortestClickMs) : ControlNames.VirtualKey(input) is > 0 and var key && Down(key));
    }

    /// <summary>Alleen als er iets veranderde, en anders elke 0,1 s: dan weet de mod dat we er nog zijn.</summary>
    void Send(long now)
    {
        if (_socket == null)
            return;
        var line = _mouse.Line(_counts.X, _counts.Y, _counts.Wheel, Buttons(), _hold.Held);
        if (line == _last && now - _sentAt < 100)
            return;
        var bytes = Encoding.ASCII.GetBytes(line);
        try
        {
            if (_socket.Send(bytes) != bytes.Length)
                throw new SocketException();   // een halve regel: opnieuw verbinden
            (_last, _sentAt) = (line, now);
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
            if (_hold.Held && _absolute.X != int.MinValue)
                _counts.Move(at.X - _absolute.X, at.Y - _absolute.Y);
            _absolute = at;
        }
        else if (_hold.Held)
            _counts.Move(m.LastX, m.LastY);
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
            _down.Add(name);
            if (_hold.Buttons)
                _since[name] = Environment.TickCount64;
            _clicked = true;
        }
        if ((flags & up) != 0)
            _down.Remove(name);
    }

    /// <summary>
    /// Vast: de muis blijft op een punt in het midden van het beeld, op een stip van ons zelf. Die stip verbergt de muis en vangt de
    /// klikken op, zodat een dubbelklik niet het volledige scherm van Ryujinx omzet en niets het aanraakscherm raakt.
    /// </summary>
    void Clip(bool on, Rectangle area)
    {
        if (!on)
        {
            if (_clipped)
                ClipCursor(IntPtr.Zero);
            _clipped = false;
            if (_cover is { Visible: true })
                _cover.Hide();
            return;
        }
        var middle = new Point(area.X + area.Width / 2, area.Y + area.Height / 2);
        var spot = new Rectangle(middle.X - 2, middle.Y - 2, 5, 5);
        if (_cover.Bounds != spot)
            _cover.Bounds = spot;
        if (!_cover.Visible)
            _cover.Show();
        var clip = new RECT { Left = middle.X, Top = middle.Y, Right = middle.X + 1, Bottom = middle.Y + 1 };
        // Windows laat de muis bij elke wissel van venster weer vrij: dan opnieuw.
        if (!_clipped || !GetClipCursor(out var now) || now.Left != clip.Left || now.Top != clip.Top || now.Right != clip.Right || now.Bottom != clip.Bottom)
            ClipCursor(ref clip);
        _clipped = true;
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
            base.WndProc(ref m);   // ook bij WM_INPUT: Windows ruimt daar op
        }
    }

    /// <summary>De stip onder de vastgezette muis: bijna doorzichtig, neemt nooit de toetsen over.</summary>
    sealed class Cover : Form
    {
        static readonly Cursor s_none = Blank();

        public Cover()
        {
            FormBorderStyle = FormBorderStyle.None;
            StartPosition = FormStartPosition.Manual;
            ShowInTaskbar = false;
            TopMost = true;
            BackColor = Color.Black;
            Opacity = 0.01;
            Cursor = s_none;
            MinimumSize = MaximumSize = new Size(5, 5);
        }

        static Cursor Blank()
        {
            using var empty = new Bitmap(32, 32);
            return new Cursor(empty.GetHicon());
        }

        protected override bool ShowWithoutActivation => true;

        protected override CreateParams CreateParams
        {
            get
            {
                var p = base.CreateParams;
                p.ExStyle |= 0x08000000 | 0x80;   // neemt de focus niet, niet in Alt+Tab
                return p;
            }
        }

        protected override void WndProc(ref Message m)
        {
            if (m.Msg == 0x21)
            {
                m.Result = 3;   // WM_MOUSEACTIVATE: niet activeren
                return;
            }
            base.WndProc(ref m);
        }
    }

    // ---- Windows ----

    [StructLayout(LayoutKind.Sequential)] struct RECT { public int Left, Top, Right, Bottom; }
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
    [DllImport("user32.dll")] static extern bool ClipCursor(ref RECT rect);
    [DllImport("user32.dll")] static extern bool ClipCursor(IntPtr none);
    [DllImport("user32.dll")] static extern bool GetClipCursor(out RECT rect);
}
