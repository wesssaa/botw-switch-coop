using System.Runtime.InteropServices;
using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>Wat het overzicht moet laten zien. Twee keer hetzelfde is niets te doen.</summary>
sealed record KeyMouseHudShown(KeyMouse Mouse, JsonObject Entry, bool Physical, bool Side, string Hotkey, Rectangle Game, KeyMouseHudPlace Place, bool Loose = false, Situation Situation = Situation.Normal)
{
    public bool En { get; } = L.En;
}

/// <summary>
/// Het overzicht zelf: een venstertje boven het spel. Met de muis vast in het spel gaat elke klik erdoorheen, met de muis los kun je het
/// vastpakken en slepen. Het krijgt nooit de focus en staat niet in de taakbalk of in Alt+Tab.
/// Slepen kost bijna niets: verplaatsen tekent niet, en aan een hoek trekken rekt de tekening die er al is. Pas bij loslaten wordt hij op
/// de nieuwe maat getekend. Plek, maat en beeld gaan in een keer naar Windows, dus er is nooit een half beeld te zien.
/// </summary>
sealed class KeyMouseHud : Form
{
    const byte Alpha = 219;   // 86 %

    readonly Canvas _sharp = new(), _stretched = new();
    KeyMouseHudShown _shown;
    KeyMouseHudArt _art;
    int _percent = 100;   // zo groot staat hij nu, ook als er meer gevraagd was dan er past
    object _fitted, _drawn;
    Canvas _on;           // wat er nu in het venster staat
    bool _loose;

    Point? _grab;         // hier pakte de muis hem vast
    Point? _corner;       // de hoek die de speler vast heeft: -1 is links of boven, 1 is rechts of onder
    Rectangle _start;     // zo stond hij toen
    Point? _raw;          // waar de muis hem heen trekt, ook als hij daar niet past
    double _ratio = 1;    // zoveel groter dan de tekening
    bool _moved;

    public KeyMouseHud()
    {
        FormBorderStyle = FormBorderStyle.None;
        StartPosition = FormStartPosition.Manual;
        AutoScaleMode = AutoScaleMode.None;
        ShowInTaskbar = false;
        TopMost = true;
        Text = L.T("Overzicht toetsenbord en muis", "Keyboard and mouse overview");
        Cursor = Cursors.SizeAll;
    }

    /// <summary>De speler liet los: hier staat het nu, en zo groot.</summary>
    public event Action<KeyMouseHudPlace> Placed;
    public bool Dragging => _grab != null;
    bool Busy => Dragging || _raw != null;

    /// <summary>Wat er te zien is. Voor de draad van de muis, die hier nooit op wacht.</summary>
    public sealed record Look(Rectangle Bounds, bool Visible, bool Loose, bool Dragging)
    {
        /// <summary>Is deze klik voor het overzicht?</summary>
        public bool Takes(Point p) => Dragging || Loose && Visible && Bounds.Contains(p);
    }
    volatile Look _look = new(default, false, false, false);
    public Look Seen => _look;
    void Saw() => _look = new(Bounds, Visible, _loose, Dragging);

    /// <summary>Hooguit een keer per beeld van het scherm. De test meet zonder te wachten.</summary>
    internal bool PaceForTest = true;

    // ---- laten zien ----

    /// <summary>In beeld. Tekent alleen opnieuw als er iets veranderde, en nooit tijdens het slepen.</summary>
    public void Put(KeyMouseHudShown shown)
    {
        var place = Busy ? _shown.Place : shown.Place;
        _shown = shown with { Place = place };
        Loosen(shown.Loose);   // stopt het slepen als de muis weer vast is
        if (!Busy)
            Settle();
    }

    public void Away()
    {
        Release();
        if (Visible)
            Hide();
        Saw();
    }

    object Key(KeyMouseHudPlace place) => (_shown.Mouse, _shown.Side, _shown.En, _shown.Game.Size, _shown.Situation, place.Percent, place.Free);

    /// <summary>Scherp, op zijn plek.</summary>
    void Settle()
    {
        var (game, place) = (_shown.Game, _shown.Place);
        if (!Key(place).Equals(_fitted))
            ((_art, _percent), _fitted) = (Fitting(place), Key(place));
        // Een groot gekozen overzicht mag meer dan de helft van het beeld zijn; op zijn gewone maat niet.
        var usual = Math.Min(1, 100.0 / _percent);
        if (place.Free == null && (_art.Size.Width * usual > game.Width || _art.Size.Height * usual > game.Height / 2))
        {
            Away();   // een heel klein venster: het spel gaat voor
            return;
        }
        var want = (_shown.Mouse, _shown.Side, _shown.En, game.Size, _shown.Situation, _percent, _loose);
        if (!want.Equals(_drawn))
        {
            using (var picture = _art.Draw(_loose))
                _sharp.Load(picture);
            _stretched.Forget();
            (_drawn, _on) = (want, null);
        }
        Present(new Rectangle(place.At(game, _art.Size, Screens(game)), _art.Size));
        if (!Visible)
            Show();
        Saw();
    }

    /// <summary>De tekening op de gekozen maat, of zo groot als er past. Kleiner dan 100 % wordt hij daar nooit door.</summary>
    (KeyMouseHudArt, int) Fitting(KeyMouseHudPlace place)
    {
        var s = _shown;
        var (percent, screens) = (place.Percent, Screens(s.Game));
        for (; ; )
        {
            var art = new KeyMouseHudArt(s.Mouse, s.Entry, s.Physical, s.Side, s.Hotkey, s.Game.Width, s.Situation, percent);
            if (percent <= 100 || place.Fits(s.Game, art.Size, screens) is var fits && fits >= 1)
                return (art, percent);
            percent = Math.Max(100, Math.Min(percent - 1, (int)(percent * fits)));
        }
    }

    /// <summary>Alle schermen zonder taakbalk; vult het spel een scherm, dan telt dat helemaal.</summary>
    static Rectangle[] Screens(Rectangle game) => [.. Screen.AllScreens.Select(s => game.Contains(s.WorkingArea) ? s.Bounds : s.WorkingArea)];

    /// <summary>De tekening hier neerzetten, uitgerekt als dit een andere maat is.</summary>
    void Present(Rectangle to)
    {
        var from = to.Size == _sharp.Size ? _sharp : _stretched;
        if (from == _stretched && _stretched.Size != to.Size)
        {
            _stretched.Stretch(_sharp, to.Size);
            _on = null;
        }
        if (_on == from && Bounds == to)
            return;
        var (at, size, zero) = (to.Location, to.Size, Point.Empty);
        var blend = new Blend { Alpha = Alpha };
        var ok = _on == from && Size == to.Size
            ? UpdateLayeredWindow(Handle, IntPtr.Zero, ref at, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero, 0, IntPtr.Zero, 0)
            : UpdateLayeredWindow(Handle, IntPtr.Zero, ref at, ref size, from.Dc, ref zero, 0, ref blend, 2);
        _on = ok ? from : null;   // mislukt: de volgende keer helemaal
        UpdateBounds();
    }

    // ---- slepen ----

    /// <summary>Waar = de muis is los en mag het overzicht vastpakken. Onwaar = alle klikken gaan er weer doorheen.</summary>
    void Loosen(bool on)
    {
        if (_loose == on)
            return;
        _loose = on;
        if (!on)
            Drop();
        if (IsHandleCreated)
            _ = SetWindowLongW(Handle, -20, GetWindowLongW(Handle, -20) & ~0x20 | (on ? 0 : 0x20));
    }

    internal void Grab(Point at)
    {
        if (!_loose || _art == null)
            return;
        Release();
        (_grab, _corner, _start, _ratio, _moved, Capture) = (at, CornerAt(at), Bounds, 1, false, true);
        Saw();
    }

    /// <summary>Welke hoek hier zit, of null.</summary>
    Point? CornerAt(Point at)
    {
        var near = KeyMouseHudArt.CornerOf(Size);
        int Side(int from, int length) => from < near ? -1 : from >= length - near ? 1 : 0;
        return Bounds.Contains(at) && new Point(Side(at.X - Left, Width), Side(at.Y - Top, Height)) is { X: not 0, Y: not 0 } corner ? corner : null;
    }

    internal void Pull(Point at)
    {
        if (_grab is not { } from || at == from && !_moved)
            return;
        var step = new Size(at.X - from.X, at.Y - from.Y);
        if (_corner is { } corner)
            Stretch(corner, step);
        else
            Move(_start.Location + step);
    }

    /// <summary>Zoveel verder: de sneltoets is ingedrukt en de muis beweegt.</summary>
    public void Nudge(Size step)
    {
        if (_art == null || !Visible || Dragging || step.IsEmpty)
            return;
        if (_raw == null)
            (_start, _ratio, _corner) = (Bounds, 1, null);
        Move((_raw ?? Location) + step);
    }

    new void Move(Point to)
    {
        // Aan de rand van een scherm blijft hij hangen tot hij voor de helft op het volgende staat.
        var screens = Screens(_shown.Game);
        var (all, half) = (screens.Aggregate(Rectangle.Union), Size / 2);
        _raw = to = new Point(Math.Clamp(to.X, all.X - half.Width, all.Right - half.Width), Math.Clamp(to.Y, all.Y - half.Height, all.Bottom - half.Height));
        Frame(new Rectangle(_shown.Place.Near(to, _shown.Game, Size, screens), Size));
    }

    /// <summary>De vastgepakte hoek gaat met de muis mee, de hoek ertegenover blijft staan, en de verhouding blijft gelijk.</summary>
    void Stretch(Point corner, Size step)
    {
        var (place, screens) = (_shown.Place, Screens(_shown.Game));
        var ratio = Math.Max((_start.Width + step.Width * corner.X) / (double)_start.Width, (_start.Height + step.Height * corner.Y) / (double)_start.Height);
        var most = Math.Min(KeyMouseHudPlace.Most / _art.Real, Math.Max(place.Fits(_shown.Game, _start.Size, screens), 100 / _art.Real));
        _ratio = Math.Max(Math.Min(ratio, most), Math.Min(1, _art.Least / _art.Real));
        var size = new Size((int)Math.Round(_start.Width * _ratio), (int)Math.Round(_start.Height * _ratio));
        Frame(new Rectangle(place.Near(Anchored(corner, size), _shown.Game, size, screens), size));
    }

    Point Anchored(Point corner, Size size) => new(corner.X < 0 ? _start.Right - size.Width : _start.Left, corner.Y < 0 ? _start.Bottom - size.Height : _start.Top);

    void Frame(Rectangle to)
    {
        _moved = true;
        Present(to);
        Saw();
        if (PaceForTest)
            _ = DwmFlush();   // meer dan een keer per beeld ziet niemand; wat de muis intussen doet komt in een keer
    }

    internal void Drop()
    {
        if (_grab == null)
            return;
        (_grab, Capture) = (null, false);
        Release();
    }

    /// <summary>Losgelaten, van de muis of van de sneltoets: scherp tekenen en doorgeven waar het staat.</summary>
    public void Release()
    {
        if (_grab != null)
        {
            Drop();
            return;
        }
        var (raw, corner, moved) = (_raw, _corner, _moved);
        (_raw, _corner, _moved) = (null, null, false);
        if (!moved)
        {
            Saw();
            return;
        }
        var (place, game, screens) = (_shown.Place, _shown.Game, Screens(_shown.Game));
        if (corner is { } held)
        {
            var percent = Math.Clamp((int)Math.Round(_art.Real * _ratio), KeyMouseHudPlace.Least, KeyMouseHudPlace.Most);
            (_art, _percent) = Fitting(place with { Percent = percent });
            place = (place with { Percent = _percent }).To(Anchored(held, _art.Size), game, _art.Size, screens);
            _fitted = Key(place);
        }
        else if (raw is { } at)
            place = place.To(at, game, Size, screens);
        _shown = _shown with { Place = place };
        Settle();
        Placed?.Invoke(place);
    }

    protected override void OnMouseDown(MouseEventArgs e)
    {
        base.OnMouseDown(e);
        if (e.Button == MouseButtons.Left)
            Grab(Cursor.Position);
    }

    protected override void OnMouseMove(MouseEventArgs e)
    {
        base.OnMouseMove(e);
        if (!Dragging)
            Cursor = CornerAt(Cursor.Position) is { } c ? c.X == c.Y ? Cursors.SizeNWSE : Cursors.SizeNESW : Cursors.SizeAll;
        Pull(Cursor.Position);
    }

    protected override void OnMouseUp(MouseEventArgs e)
    {
        base.OnMouseUp(e);
        if (e.Button == MouseButtons.Left)
            Drop();
    }

    protected override void OnMouseCaptureChanged(EventArgs e)
    {
        base.OnMouseCaptureChanged(e);
        if (!Capture)
            Drop();
    }

    // ---- het venster ----

    protected override bool ShowWithoutActivation => true;

    protected override CreateParams CreateParams
    {
        get
        {
            var p = base.CreateParams;
            p.ExStyle |= (_loose ? 0 : 0x20) | 0x80 | 0x80000 | 0x08000000;   // klikken gaan erdoor, geen taakbalk, eigen beeld, geen focus
            return p;
        }
    }

    protected override void OnPaint(PaintEventArgs e) { }
    protected override void OnPaintBackground(PaintEventArgs e) { }

    protected override void WndProc(ref Message m)
    {
        if (m.Msg is 0x84 or 0x21)
        {
            m.Result = m.Msg == 0x84 ? _loose ? 1 : -1 : 3;   // WM_NCHITTEST: niet hier, of bij een losse muis wel; WM_MOUSEACTIVATE: niet activeren
            return;
        }
        if (m.Msg == 0x2E0)
            return;   // WM_DPICHANGED: de maat komt van het spelbeeld, niet van het scherm
        base.WndProc(ref m);
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
        {
            _sharp.Dispose();
            _stretched.Dispose();
        }
        base.Dispose(disposing);
    }

    /// <summary>Een beeld in het geheugen dat Windows zo kan overnemen. Groeit alleen: tijdens het trekken wordt er niet steeds nieuw geheugen gevraagd.</summary>
    internal sealed class Canvas : IDisposable
    {
        IntPtr _bitmap, _old, _bits;
        Size _room;
        public IntPtr Dc { get; private set; }
        public Size Size { get; private set; }

        void Take(Size size)
        {
            Size = size;
            if (size.Width <= _room.Width && size.Height <= _room.Height)
                return;
            Dispose();
            Size = size;
            _room = new Size(Math.Max(size.Width, _room.Width) * 3 / 2, Math.Max(size.Height, _room.Height) * 3 / 2);   // ruim: dan hoeft het bij het trekken zelden opnieuw
            var info = new BitmapInfo { Bytes = 40, Width = _room.Width, Height = -_room.Height, Planes = 1, Bits = 32 };
            Dc = CreateCompatibleDC(IntPtr.Zero);
            _bitmap = CreateDIBSection(Dc, ref info, 0, out _bits, IntPtr.Zero, 0);
            if (_bitmap == IntPtr.Zero)
                throw new InvalidOperationException("overzicht: geen beeldgeheugen");
            _old = SelectObject(Dc, _bitmap);
        }

        public void Load(Bitmap picture)
        {
            Take(picture.Size);
            var data = picture.LockBits(new Rectangle(Point.Empty, picture.Size), System.Drawing.Imaging.ImageLockMode.ReadOnly, System.Drawing.Imaging.PixelFormat.Format32bppPArgb);
            var row = new byte[picture.Width * 4];
            for (int y = 0; y < picture.Height; y++)
            {
                Marshal.Copy(data.Scan0 + y * data.Stride, row, 0, row.Length);
                Marshal.Copy(row, 0, _bits + y * _room.Width * 4, row.Length);
            }
            picture.UnlockBits(data);
        }

        /// <summary>Wat erin staat telt niet meer; het geheugen blijft.</summary>
        public void Forget() => Size = Size.Empty;

        public void Stretch(Canvas from, Size size)
        {
            Take(size);
            const int Halftone = 4, Copy = 0xCC0020;
            _ = SetStretchBltMode(Dc, Halftone);
            _ = StretchBlt(Dc, 0, 0, size.Width, size.Height, from.Dc, 0, 0, from.Size.Width, from.Size.Height, Copy);
        }

        public void Dispose()
        {
            if (Dc == IntPtr.Zero)
                return;
            SelectObject(Dc, _old);
            DeleteObject(_bitmap);
            DeleteDC(Dc);
            (Dc, Size) = (IntPtr.Zero, Size.Empty);
        }
    }

    [StructLayout(LayoutKind.Sequential)] struct Blend { public byte Op, Flags, Alpha, Format; }
    [StructLayout(LayoutKind.Sequential)] struct BitmapInfo { public int Bytes, Width, Height; public short Planes, Bits; public int Compression, Image, X, Y, Used, Important, Colors; }

    [DllImport("user32.dll")] static extern int GetWindowLongW(IntPtr hwnd, int index);
    [DllImport("user32.dll")] static extern int SetWindowLongW(IntPtr hwnd, int index, int value);
    [DllImport("user32.dll")] static extern bool UpdateLayeredWindow(IntPtr hwnd, IntPtr screen, ref Point at, ref Size size, IntPtr source, ref Point from, int key, ref Blend blend, int flags);
    [DllImport("user32.dll")] static extern bool UpdateLayeredWindow(IntPtr hwnd, IntPtr screen, ref Point at, IntPtr size, IntPtr source, IntPtr from, int key, IntPtr blend, int flags);
    [DllImport("dwmapi.dll")] static extern int DwmFlush();
    [DllImport("gdi32.dll")] static extern IntPtr CreateCompatibleDC(IntPtr dc);
    [DllImport("gdi32.dll")] static extern IntPtr CreateDIBSection(IntPtr dc, ref BitmapInfo info, int usage, out IntPtr bits, IntPtr section, int offset);
    [DllImport("gdi32.dll")] static extern IntPtr SelectObject(IntPtr dc, IntPtr item);
    [DllImport("gdi32.dll")] static extern bool DeleteObject(IntPtr item);
    [DllImport("gdi32.dll")] static extern bool DeleteDC(IntPtr dc);
    [DllImport("gdi32.dll")] static extern int SetStretchBltMode(IntPtr dc, int mode);
    [DllImport("gdi32.dll")] static extern bool StretchBlt(IntPtr to, int x, int y, int w, int h, IntPtr from, int fx, int fy, int fw, int fh, int how);
}

/// <summary>
/// Het overzicht op zijn eigen draad. De draad van de muis zegt alleen wat er te zien moet zijn en hoeveel het opschuift, en wacht nooit:
/// tekenen, slepen en bewaren kan de camera dus niet ophouden.
/// </summary>
sealed class KeyMouseHudHost : IDisposable
{
    readonly object _gate = new();
    readonly Func<KeyMouseHudPlace> _place;
    readonly Action<KeyMouseHudPlace> _placed, _save;
    readonly Thread _thread;
    KeyMouseHud _hud;
    KeyMouseHudShown _want, _last;
    long _at;
    Size _nudge;
    bool _release, _keep, _quit, _woken;

    /// <param name="place">De plek van dit moment: die kan intussen op de pagina Besturing veranderd zijn.</param>
    /// <param name="placed">Versleept. Komt van de draad van het overzicht.</param>
    /// <param name="save">Bewaren, ook op die draad.</param>
    public KeyMouseHudHost(Func<KeyMouseHudPlace> place, Action<KeyMouseHudPlace> placed, Action<KeyMouseHudPlace> save)
    {
        (_place, _placed, _save) = (place, placed, save);
        _thread = new Thread(Run) { IsBackground = true, Name = "overzicht" };
        _thread.SetApartmentState(ApartmentState.STA);
        _thread.Start();
    }

    KeyMouseHud.Look Seen => _hud?.Seen;
    public bool Visible => Seen?.Visible == true;
    public bool Takes(Point p) => Seen?.Takes(p) == true;

    /// <summary>Dit moet er te zien zijn, null = niets. Verandert er niets, dan kost het niets; elke seconde kijkt hij na of de schermen er nog zijn.</summary>
    public void Show(KeyMouseHudShown shown, long now)
    {
        if (Equals(shown, _last) && now - _at < 1000)
            return;
        (_last, _at) = (shown, now);
        Tell(() => _want = shown);
    }

    /// <summary>Zoveel opschuiven, met de sneltoets ingedrukt.</summary>
    public void Nudge(Size step)
    {
        if (!step.IsEmpty)
            Tell(() => _nudge += step);
    }

    /// <summary>De sneltoets is los.</summary>
    public void Release() => Tell(() => _release = true);
    /// <summary>De plek van dit moment bewaren.</summary>
    public void Save() => Tell(() => _keep = true);

    void Tell(Action what)
    {
        lock (_gate)
        {
            what();
            Wake();
        }
    }

    /// <summary>Hooguit een melding tegelijk: wat er tijdens het tekenen bijkomt gaat in een keer mee.</summary>
    void Wake()
    {
        if (_woken || _hud is not { IsHandleCreated: true } hud)
            return;
        _woken = true;
        hud.BeginInvoke(Work);
    }

    void Run()
    {
        using var hud = new KeyMouseHud();
        hud.Placed += place =>
        {
            _placed(place);
            _save(_place());
        };
        _ = hud.Handle;
        lock (_gate)
        {
            _hud = hud;
            Wake();
        }
        Application.Run();
        lock (_gate)
            _hud = null;
    }

    void Work()
    {
        KeyMouseHudShown want;
        Size nudge;
        bool release, keep, quit;
        lock (_gate)
        {
            (want, nudge, release, keep, quit) = (_want, _nudge, _release, _keep, _quit);
            (_nudge, _release, _keep, _woken) = (Size.Empty, false, false, false);
        }
        _hud.Nudge(nudge);
        if (release)
            _hud.Release();
        if (want == null || quit)
            _hud.Away();
        else if (_place() is { } place)
            _hud.Put(want with { Place = place });   // nooit een plek van voor het loslaten
        if (keep)
            _save(_place());
        if (quit)
            Application.ExitThread();
    }

    public void Dispose()
    {
        Tell(() => _quit = true);
        _thread.Join(1000);
    }
}
