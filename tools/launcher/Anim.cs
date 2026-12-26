using System.Diagnostics;
using System.Runtime.InteropServices;

namespace BotwCoopLauncher;

/// <summary>
/// Alle bewegingen van de launcher: kort, op de klok (een trage pc slaat beelden over in plaats van langer te doen) en nooit in de
/// weg. Wat je aanklikt is er meteen; alleen hoe het eruitziet loopt er zacht achteraan. Staan animaties uit in Windows
/// (Instellingen, Toegankelijkheid), dan staat alles direct goed.
/// </summary>
static class Anim
{
    /// <summary>Kleur van een knop of vakje; indrukken gaat sneller.</summary>
    public const int HoverMs = 120, PressMs = 50;
    /// <summary>Van pagina of onderdeel wisselen, en een venster dat verschijnt.</summary>
    public const int PageMs = 150, AppearMs = 140;

    /// <summary>Tests: altijd aan of altijd uit. Null = zoals Windows staat.</summary>
    internal static bool? ForTest;

    static long s_asked = -10000;
    static bool s_on;

    public static bool On
    {
        get
        {
            if (ForTest is { } test)
                return test;
            if (Environment.TickCount64 - s_asked > 1000)
            {
                s_on = StartSplash.Animations() && !SystemInformation.TerminalServerSession;
                s_asked = Environment.TickCount64;
            }
            return s_on;
        }
    }

    /// <summary>Snel weg, zacht tot stilstand.</summary>
    public static double Ease(double at) => 1 - Math.Pow(1 - Math.Clamp(at, 0, 1), 3);

    public static Color Mix(Color from, Color to, double at)
    {
        // Doorzichtig heeft geen eigen kleur: dan telt alleen die van de andere kant.
        if (from.A == 0)
            from = Color.FromArgb(0, to);
        if (to.A == 0)
            to = Color.FromArgb(0, from);
        int Part(int a, int b) => (int)Math.Round(a + (b - a) * at);
        return Color.FromArgb(Part(from.A, to.A), Part(from.R, to.R), Part(from.G, to.G), Part(from.B, to.B));
    }

    // ---- De klok: een per draad met vensters, en alleen zolang er iets beweegt. ----

    /// <summary>Een beweging die loopt.</summary>
    public sealed class Move
    {
        internal Control Owner;
        internal Action<double> Frame;
        internal long Start;
        internal int Ms;
        public bool Running { get; internal set; }
        public void Stop() => Running = false;
    }

    [ThreadStatic] static List<Move> t_moves;
    [ThreadStatic] static Dictionary<Control, long> t_painting;
    [ThreadStatic] static System.Windows.Forms.Timer t_timer;

    /// <summary>Elke beeldslag <paramref name="frame"/> met hoe ver het is (0 tot 1, de laatste keer precies 1).</summary>
    public static Move Run(Control owner, int ms, Action<double> frame)
    {
        var move = new Move { Owner = owner, Frame = frame, Ms = ms, Start = Stopwatch.GetTimestamp(), Running = true };
        (t_moves ??= new()).Add(move);
        Tick();
        return move;
    }

    /// <summary>Deze knop zo lang opnieuw laten tekenen.</summary>
    internal static void Repaint(Control owner, int ms)
    {
        var until = Environment.TickCount64 + ms;
        t_painting ??= new();
        if (!t_painting.TryGetValue(owner, out var known) || known < until)
            t_painting[owner] = until;
        Tick();
    }

    static void Tick()
    {
        if (t_timer == null)
        {
            t_timer = new System.Windows.Forms.Timer { Interval = 10 };   // Windows maakt er 10 tot 16 ms van
            t_timer.Tick += (_, _) => Step();
        }
        t_timer.Start();
    }

    /// <summary>Een beeldslag. Gaat er een stuk, dan staat die beweging stil en niet de launcher.</summary>
    internal static void Step()
    {
        if (t_moves != null)
        {
            foreach (var move in t_moves.ToArray())
            {
                if (!move.Running || move.Owner is { IsDisposed: true })
                {
                    move.Running = false;
                    continue;
                }
                var at = Math.Min(1, Stopwatch.GetElapsedTime(move.Start).TotalMilliseconds / move.Ms);
                if (at >= 1)
                    move.Running = false;
                move.Frame(at);
            }
            t_moves.RemoveAll(m => !m.Running);
        }
        if (t_painting != null)
        {
            var now = Environment.TickCount64;
            foreach (var (owner, until) in t_painting.ToArray())
            {
                if (now >= until || owner.IsDisposed)
                    t_painting.Remove(owner);
                if (!owner.IsDisposed)
                    owner.Invalidate();
            }
        }
        if (t_moves is not { Count: > 0 } && t_painting is not { Count: > 0 })
            t_timer?.Stop();
    }

    // ---- Vensters ----

    [DllImport("user32.dll", EntryPoint = "GetWindowLongW")] static extern int GetWindowLong(IntPtr hwnd, int index);
    [DllImport("user32.dll", EntryPoint = "SetWindowLongW")] static extern int SetWindowLong(IntPtr hwnd, int index, int value);
    [DllImport("user32.dll")] static extern bool SetLayeredWindowAttributes(IntPtr hwnd, int key, byte alpha, int flags);
    [DllImport("user32.dll")] static extern bool RedrawWindow(IntPtr hwnd, IntPtr rect, IntPtr region, uint flags);

    const int ExStyle = -20, Layered = 0x80000;

    /// <summary>Hoe dekkend een heel venster is (0 tot 1). Mag vanaf elke draad.</summary>
    public static void Alpha(IntPtr hwnd, double alpha)
    {
        var style = GetWindowLong(hwnd, ExStyle);
        if ((style & Layered) == 0)
            SetWindowLong(hwnd, ExStyle, style | Layered);
        SetLayeredWindowAttributes(hwnd, 0, (byte)Math.Round(255 * Math.Clamp(alpha, 0, 1)), 2);
    }

    /// <summary>Zo begint een venster dat zacht verschijnt: meteen al te lezen.</summary>
    public const double Faint = 0.35;

    /// <summary>Een venster zacht laten verschijnen; je kunt er direct in klikken.</summary>
    public static void Appear(Control window) =>
        Run(window, AppearMs, at => { if (window.IsHandleCreated) Alpha(window.Handle, Faint + (1 - Faint) * Ease(at)); });

    /// <summary>
    /// Iets veranderen (pagina, onderdeel, lijst) en het oude beeld er zacht uit laten lopen. Het nieuwe staat er meteen en is ook
    /// meteen te bedienen: het oude ligt er als plaatje overheen, in een eigen venstertje waar je doorheen klikt.
    /// </summary>
    public static void Over(Control area, Action change)
    {
        var form = area.FindForm();
        if (t_over || !On || form is not { Visible: true, IsHandleCreated: true } || form.WindowState == FormWindowState.Minimized
            || !area.Visible || area.Width <= 0 || area.Height <= 0)
        {
            change();
            return;
        }
        t_ghost?.Dispose();
        t_ghost = null;
        Ghost ghost = null;
        t_over = true;
        try
        {
            try
            {
                // Onder een melding die er al staat, boven het venster zelf. Windows 11 rondt de onderhoeken van het venster af.
                ghost = new Ghost(form, new Reveal.Sheet(area.Handle, area.ClientSize), area.PointToScreen(Point.Empty),
                    form.OwnedForms.LastOrDefault(f => f.Visible && f.IsHandleCreated)?.Handle ?? IntPtr.Zero, area == form ? -20 : 0);
            }
            catch (Exception e) when (e is System.ComponentModel.Win32Exception or ExternalException or OutOfMemoryException) { }   // dan zonder beweging
            change();
            if (ghost != null)
                RedrawWindow(area.Handle, IntPtr.Zero, IntPtr.Zero, 0x80 | 0x100 /* alles nu tekenen, ook wat erin staat */);
        }
        catch
        {
            ghost?.Dispose();
            throw;
        }
        finally
        {
            t_over = false;
        }
        if (ghost == null)
            return;
        t_ghost = ghost;
        FadeOut(ghost, form, PageMs);
    }

    [ThreadStatic] static bool t_over;
    [ThreadStatic] static Ghost t_ghost;

    /// <summary>Een lijst of paneel dat nu dichtgaat: weg is het meteen, alleen het beeld loopt nog even uit.</summary>
    public static void Leave(Control area)
    {
        if (!On || !area.IsHandleCreated || !area.Visible || area.Width <= 0 || area.Height <= 0)
            return;
        Ghost ghost;
        try { ghost = new Ghost(null, new Reveal.Sheet(area.Handle, area.ClientSize), area.PointToScreen(Point.Empty), IntPtr.Zero, 8); }
        catch (Exception e) when (e is System.ComponentModel.Win32Exception or ExternalException or OutOfMemoryException) { return; }
        FadeOut(ghost, null, HoverMs);
    }

    static void FadeOut(Ghost ghost, Control owner, int ms) => Run(owner, ms, at =>
    {
        if (at >= 1)
            ghost.Dispose();
        else
            ghost.Show(1 - Ease(at));
    });

    // ---- Het hoofdvenster dat zich opnieuw opbouwt (andere taal, instellingen teruggezet) ----

    [DllImport("dwmapi.dll")] static extern int DwmGetWindowAttribute(IntPtr hwnd, int what, out Edges value, int size);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr hwnd, out Edges value);
    [StructLayout(LayoutKind.Sequential)] struct Edges { public int Left, Top, Right, Bottom; }

    [ThreadStatic] static Ghost t_held;

    /// <summary>Dit venster gaat dicht en komt zo terug: het beeld blijft staan tot <see cref="Release"/>.</summary>
    public static void Hold(Form form)
    {
        Release();
        if (!On || Probe.Active || ForTest != null || !form.Visible || form.WindowState == FormWindowState.Minimized)
            return;
        // Op een scherm met een andere schaal kloppen de maten niet: dan zonder.
        if (DwmGetWindowAttribute(form.Handle, 9 /* de zichtbare rand */, out var r, Marshal.SizeOf<Edges>()) != 0 || !GetWindowRect(form.Handle, out var w)
            || r.Left < w.Left || r.Top < w.Top || r.Right > w.Right || r.Bottom > w.Bottom || w.Right - w.Left - (r.Right - r.Left) > 40)
            return;
        try
        {
            using var picture = new Bitmap(r.Right - r.Left, r.Bottom - r.Top, System.Drawing.Imaging.PixelFormat.Format32bppRgb);
            using (var g = Graphics.FromImage(picture))
                g.CopyFromScreen(r.Left, r.Top, 0, 0, picture.Size);
            t_held = new Ghost(null, new Reveal.Sheet(picture), new Point(r.Left, r.Top), IntPtr.Zero, form.WindowState == FormWindowState.Normal ? 16 : 0);
        }
        catch (Exception e) when (e is System.ComponentModel.Win32Exception or ExternalException or OutOfMemoryException or ArgumentException) { }   // dan zonder beweging
    }

    /// <summary>Het nieuwe venster staat er: het oude beeld zacht weg. Mag altijd.</summary>
    public static void Release()
    {
        if (t_held is { } held)
            FadeOut(held, null, PageMs);
        t_held = null;
    }

    /// <summary>Het oude beeld van een stuk venster, in een eigen doorklikbaar venstertje erboven.</summary>
    sealed class Ghost : NativeWindow, IDisposable
    {
        [StructLayout(LayoutKind.Sequential, Pack = 1)] struct Blend { public byte Op, Flags, Alpha, Format; }

        [DllImport("user32.dll")] static extern bool UpdateLayeredWindow(IntPtr hwnd, IntPtr screen, IntPtr at, ref Size size, IntPtr source, ref Point from, int key, ref Blend blend, int flags);
        [DllImport("user32.dll")] static extern bool SetWindowPos(IntPtr hwnd, IntPtr after, int x, int y, int w, int h, uint flags);
        [DllImport("user32.dll")] static extern int SetWindowRgn(IntPtr hwnd, IntPtr region, bool redraw);
        [DllImport("gdi32.dll")] static extern IntPtr CreateRoundRectRgn(int left, int top, int right, int bottom, int w, int h);
        [DllImport("gdi32.dll")] static extern IntPtr CreateCompatibleDC(IntPtr dc);
        [DllImport("gdi32.dll")] static extern IntPtr SelectObject(IntPtr dc, IntPtr what);
        [DllImport("gdi32.dll")] static extern bool DeleteDC(IntPtr dc);

        const int ToolWindow = 0x80, NoActivate = 0x08000000, ClickThrough = 0x20, TopMost = 0x8;

        readonly Form _form;
        readonly Reveal.Sheet _picture;

        /// <param name="form">Het venster waar het bij hoort; verschuift dat, dan is het beeld weg. Null = los, bovenop alles.</param>
        /// <param name="round">Ronde hoeken in pixels; onder nul: alleen de onderste twee. Alleen op Windows 11.</param>
        public Ghost(Form form, Reveal.Sheet picture, Point at, IntPtr above, int round)
        {
            _form = form;
            _picture = picture;
            try
            {
                CreateHandle(new CreateParams
                {
                    Caption = "", Parent = form?.Handle ?? IntPtr.Zero, X = at.X, Y = at.Y, Width = _picture.Size.Width, Height = _picture.Size.Height,
                    Style = unchecked((int)0x80000000), ExStyle = Layered | ToolWindow | NoActivate | ClickThrough | (form == null ? TopMost : 0),
                });
                if (Probe.Active || ForTest != null)
                    Theme.Cloak(Handle, true);
                if (round != 0 && Environment.OSVersion.Version.Build >= 22000)
                    SetWindowRgn(Handle, CreateRoundRectRgn(0, round < 0 ? -40 : 0, _picture.Size.Width + 1, _picture.Size.Height + 1, Math.Abs(round), Math.Abs(round)), false);
                Show(1);
                SetWindowPos(Handle, above, 0, 0, 0, 0, 0x1 | 0x2 | 0x10 | 0x40 /* tonen, zonder focus */);
            }
            catch
            {
                Dispose();
                throw;
            }
            if (form == null)
                return;
            form.Move += Gone;
            form.SizeChanged += Gone;
        }

        /// <summary>Zo dekkend (0 tot 1). Na Dispose gebeurt er niets meer.</summary>
        public void Show(double alpha)
        {
            if (Handle == IntPtr.Zero)
                return;
            var dc = CreateCompatibleDC(IntPtr.Zero);
            var old = SelectObject(dc, _picture.Bitmap);
            var (size, from) = (_picture.Size, Point.Empty);
            var blend = new Blend { Alpha = (byte)Math.Round(255 * alpha) };
            UpdateLayeredWindow(Handle, IntPtr.Zero, IntPtr.Zero, ref size, dc, ref from, 0, ref blend, 2);
            SelectObject(dc, old);
            DeleteDC(dc);
        }

        void Gone(object sender, EventArgs e) => Dispose();

        public void Dispose()
        {
            if (_form != null)
            {
                _form.Move -= Gone;
                _form.SizeChanged -= Gone;
            }
            if (Handle != IntPtr.Zero)
                DestroyHandle();
            _picture.Dispose();
        }
    }
}

/// <summary>
/// Een getal dat zacht naar zijn doel loopt. Gewoon aanroepen bij het tekenen: <see cref="To"/> geeft de stand van nu en zorgt dat
/// de knop blijft tekenen tot het zover is. De eerste keer, en als er niets te zien is, staat het meteen goed.
/// </summary>
sealed class Glide(Control owner, int ms = Anim.HoverMs)
{
    float _from, _target;
    long _start;
    int _ms = ms;
    bool _set;

    float Now => _from + (_target - _from) * (float)Anim.Ease(Stopwatch.GetElapsedTime(_start).TotalMilliseconds / _ms);

    public float To(float target)
    {
        if (!_set || !Anim.On || !owner.IsHandleCreated || !owner.Visible)
        {
            (_set, _from, _target) = (true, target, target);
            return target;
        }
        if (target != _target)
        {
            (_from, _target, _start, _ms) = (Now, target, Stopwatch.GetTimestamp(), ms);
            Anim.Repaint(owner, _ms + 1);
        }
        return Now;
    }
}

/// <summary>Tekst die verandert: de nieuwe komt zacht op. Geeft de kleur om hem nu mee te tekenen.</summary>
sealed class Fresh(Control owner)
{
    string _text;
    long _start;

    public Color Ink(string text, Color ink, Color back)
    {
        if (_text != text)
        {
            var first = _text == null || !Anim.On || !owner.IsHandleCreated || !owner.Visible;
            (_text, _start) = (text, first ? 0 : Stopwatch.GetTimestamp());
            if (!first)
                Anim.Repaint(owner, Anim.PageMs + 1);
        }
        return _start == 0 ? ink : Anim.Mix(back, ink, 0.25 + 0.75 * Anim.Ease(Stopwatch.GetElapsedTime(_start).TotalMilliseconds / Anim.PageMs));
    }
}

/// <summary>Een kleur die zacht verandert; zie <see cref="Glide"/>.</summary>
sealed class Tint(Control owner, int ms = Anim.HoverMs)
{
    Color _from, _target;
    long _start;
    int _ms = ms;
    bool _set;

    Color Now => Anim.Mix(_from, _target, Anim.Ease(Stopwatch.GetElapsedTime(_start).TotalMilliseconds / _ms));

    /// <param name="quick">Ander tempo voor deze overgang, zoals bij indrukken.</param>
    public Color To(Color target, int quick = 0)
    {
        if (!_set || !Anim.On || !owner.IsHandleCreated || !owner.Visible)
        {
            (_set, _from, _target) = (true, target, target);
            return target;
        }
        if (target.ToArgb() != _target.ToArgb())
        {
            (_from, _target, _start, _ms) = (Now, target, Stopwatch.GetTimestamp(), quick > 0 ? quick : ms);
            Anim.Repaint(owner, _ms + 1);
        }
        return Now;
    }
}
