using System.Diagnostics;
using System.Drawing.Drawing2D;
using System.Drawing.Text;
using System.Runtime.InteropServices;

namespace BotwCoopLauncher;

/// <summary>
/// Na « Spelen »: "Zelda wordt geladen, je hoeft niets te doen". Ryujinx toont eerst een lege spellenlijst en daarna zijn eigen
/// laadscherm met menu's; dat leek alsof de speler nog iets moest kiezen. Dit venster ligt over die inhoud en gaat vanzelf weg
/// zodra het spel in beeld is. Het krijgt nooit de focus (toetsenbord en controller blijven bij Ryujinx), laat de bovenste
/// strook van Ryujinx vrij, en gaat opzij bij elke vraag of fout (<see cref="LoadingState"/>). Het draait op een eigen draad:
/// ook als de launcher het druk heeft, gaat het op tijd weg.
/// </summary>
sealed class LoadingWindow : Form
{
    [DllImport("user32.dll")] static extern bool SetWindowPos(IntPtr hwnd, IntPtr after, int x, int y, int w, int h, uint flags);
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern IntPtr GetWindow(IntPtr hwnd, int what);
    [DllImport("user32.dll")] static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);

    const int NoActivate = 0x08000000, ToolWindow = 0x80, WmMouseActivate = 0x21, MaNoActivate = 3, Previous = 3;
    const uint NoSize = 0x1, NoMove = 0x2, NoActivateFlag = 0x10;
    static readonly IntPtr TopMostAfter = new(-1), NotTopMostAfter = new(-2);
    static readonly Size PanelSize = new(640, 360);

    readonly Process _game;
    readonly LoadingState _state;
    readonly IntPtr _launcher;
    readonly Image _icon;
    readonly Action<string> _log;
    readonly Stopwatch _clock = Stopwatch.StartNew();
    readonly System.Windows.Forms.Timer _timer = new() { Interval = 30 };
    IntPtr _main;
    float _k, _spot;
    double _looked = -1, _moved;   // seconden: wanneer er voor het laatst gekeken en geschoven is
    bool _front, _aside, _closing;
    LoadingState.Verdict _verdict = LoadingState.Verdict.Show;
    Bitmap _still;   // alles wat niet beweegt
    LoadingState.Steps _stillStep;
    bool _stillSlow;
    Bitmap _old;     // de vorige stap, die er zacht uit loopt
    double _oldSince;
    const double StepFade = 0.25;

    /// <summary>Laat het laadvenster zien bij dit spel. Lukt dat niet, dan start het spel gewoon zonder.</summary>
    /// <param name="launcher">Venster van de launcher: tot Ryujinx er is, staat het laadvenster daar middenop.</param>
    public static Thread Open(Process game, IntPtr launcher, Action<string> log)
    {
        var state = LoadingState.Of(game);
        var pid = game.Id;
        var thread = new Thread(() =>
        {
            try
            {
                SetThreadDpiAwarenessContext(new IntPtr(-4));   // echte pixels, ook op een tweede scherm met een andere schaal
                using var own = Process.GetProcessById(pid);
                using var window = new LoadingWindow(own, state, launcher, log);
                Application.Run(window);
            }
            catch (Exception e)
            {
                log(L.T("Laadvenster niet getoond: ", "Loading window not shown: ") + e.Message);
            }
        }) { IsBackground = true, Name = "laadvenster" };
        thread.SetApartmentState(ApartmentState.STA);
        thread.Start();
        return thread;
    }

    LoadingWindow(Process game, LoadingState state, IntPtr launcher, Action<string> log)
    {
        (_game, _state, _launcher, _log) = (game, state, launcher, log);
        SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer | ControlStyles.Opaque, true);
        AutoScaleMode = AutoScaleMode.None;
        FormBorderStyle = FormBorderStyle.None;
        StartPosition = FormStartPosition.Manual;
        ShowInTaskbar = false;
        BackColor = Theme.Bg;
        Text = LoadingArt.Title;
        try
        {
            if (Setup.CachedGameIcon() is { } path)
                using (var file = new MemoryStream(File.ReadAllBytes(path)))
                using (var image = Image.FromStream(file))
                    _icon = new Bitmap(image);
        }
        catch (Exception)
        {
            // Zonder plaatje kan het ook.
        }
        _k = GameWindows.Exists(launcher) ? GameWindows.Scale(launcher) : 1f;
        var over = GameWindows.Exists(launcher) && !GameWindows.Hidden(launcher) ? GameWindows.Bounds(launcher) : Screen.PrimaryScreen!.WorkingArea;
        var size = new Size((int)(PanelSize.Width * _k), (int)(PanelSize.Height * _k));
        Bounds = new Rectangle(over.Left + (over.Width - size.Width) / 2, over.Top + (over.Height - size.Height) / 2, size.Width, size.Height);
        HandleCreated += (_, _) => Theme.RoundCorners(Handle);
        _ = Reveal.Attach(this);
        _timer.Tick += (_, _) => Safely(Tick);
        Shown += (_, _) => _timer.Start();
    }

    protected override bool ShowWithoutActivation => true;

    protected override CreateParams CreateParams
    {
        get
        {
            var cp = base.CreateParams;
            cp.ExStyle |= NoActivate | ToolWindow;
            return cp;
        }
    }

    protected override void WndProc(ref Message m)
    {
        if (m.Msg == WmMouseActivate)
        {
            m.Result = MaNoActivate;   // een klik haalt de focus nooit bij Ryujinx weg
            return;
        }
        base.WndProc(ref m);
    }

    /// <summary>Gaat er hier iets fout, dan is het venster weg en merkt het spel er niets van.</summary>
    void Safely(Action work)
    {
        try { work(); }
        catch (Exception e) { Done("fout: " + e.Message); }
    }

    void Tick()
    {
        if (_closing)
            return;
        var now = _clock.Elapsed.TotalSeconds;
        if (now - _looked >= 0.1)
        {
            _looked = now;
            if (!Look())
                return;
            Place();
        }
        // Rustig naar het volgende punt schuiven, nooit terug.
        var (from, to) = _state.Stretch;
        var goal = _spot < from ? from : to;
        _spot += (goal - _spot) * (1 - MathF.Pow(1 - (_spot < from ? 0.08f : 0.0012f), (float)(now - _moved) / 0.05f));
        _moved = now;
        if (!Visible)
            return;
        if (_old != null)
            Invalidate();
        else
            Invalidate(LoadingArt.Moving(ClientSize, _k));
    }

    /// <summary>Hoe staat het ervoor? Onwaar = het venster is dicht.</summary>
    bool Look()
    {
        _game.Refresh();
        if (_game.HasExited)
        {
            _state.Decide(new GameLook(true, false, false, false, default), _clock.Elapsed.TotalSeconds);
            Done(_state.Reason);
            return false;
        }
        var (main, question, picture) = GameWindows.Look(_game.Id, ignore: Handle);
        _main = main;
        var before = _verdict;
        _verdict = _state.Decide(new GameLook(false, main != IntPtr.Zero, question, picture, _game.TotalProcessorTime), _clock.Elapsed.TotalSeconds);
        if (_verdict == LoadingState.Verdict.Close)
        {
            Done(_state.Reason);
            return false;
        }
        if (_verdict == LoadingState.Verdict.Aside && before != _verdict)
            Tell($"Laadvenster even opzij na {_clock.Elapsed.TotalSeconds:0} s: {_state.Reason}");
        return true;
    }

    void Place()
    {
        var content = Rectangle.Empty;
        var hide = _verdict == LoadingState.Verdict.Aside;
        if (_main != IntPtr.Zero)
        {
            hide |= GameWindows.Hidden(_main);
            if (!hide)
            {
                content = GameWindows.Content(_main);
                hide = content.IsEmpty;   // te klein om iets te tonen
                _k = GameWindows.Scale(_main);
            }
        }
        if (hide != _aside)
        {
            _aside = hide;
            Visible = !hide;
            _front = false;
        }
        if (hide)
            return;
        if (!content.IsEmpty && content != Bounds)
            SetWindowPos(Handle, IntPtr.Zero, content.X, content.Y, content.Width, content.Height, NoActivateFlag | 0x4 /* volgorde niet */);
        Layer();
    }

    /// <summary>
    /// Precies boven Ryujinx: bovenaan als Ryujinx voor staat, anders er net boven in de stapel. Zo ligt het nooit over een ander
    /// programma waar de speler naartoe gaat, ook niet over de launcher zelf.
    /// </summary>
    void Layer()
    {
        var front = GetForegroundWindow();
        var top = _main == IntPtr.Zero ? front == _launcher : front != IntPtr.Zero && GameWindows.ProcessOf(front) == _game.Id;
        if (top)
        {
            if (!_front)
                SetWindowPos(Handle, TopMostAfter, 0, 0, 0, 0, NoSize | NoMove | NoActivateFlag);
            _front = true;
            return;
        }
        if (_front)
            SetWindowPos(Handle, NotTopMostAfter, 0, 0, 0, 0, NoSize | NoMove | NoActivateFlag);
        _front = false;
        // Voor Ryujinx er is: vlak achter het venster waar de speler nu mee bezig is.
        var above = _main == IntPtr.Zero ? front : GetWindow(_main, Previous);
        if (above != IntPtr.Zero && above != Handle && (_main != IntPtr.Zero || GetWindow(Handle, Previous) != above))
            SetWindowPos(Handle, above, 0, 0, 0, 0, NoSize | NoMove | NoActivateFlag);
    }

    void Tell(string text)
    {
        _log(text);
        _state.Note("[launcher] " + text);
    }

    void Done(string reason)
    {
        if (_closing)
            return;
        _closing = true;
        _timer.Stop();
        Tell($"Laadvenster weg na {_clock.Elapsed.TotalSeconds:0} s: {reason}");
        // Het spel is er: zacht overlopen. Bij een fout, een vraag of een klik op Verbergen is het venster meteen weg.
        if (_state.Step != LoadingState.Steps.Done || !Anim.On || !IsHandleCreated || !Visible)
        {
            Close();
            return;
        }
        Anim.Run(this, 200, at =>
        {
            if (at < 1)
                Anim.Alpha(Handle, 1 - at);
            else
                Close();
        });
    }

    protected override void OnMouseMove(MouseEventArgs e)
    {
        base.OnMouseMove(e);
        Cursor = LoadingArt.HideButton(ClientSize, _k).Contains(e.Location) ? Cursors.Hand : Cursors.Default;
    }

    protected override void OnMouseUp(MouseEventArgs e)
    {
        base.OnMouseUp(e);
        if (e.Button == MouseButtons.Left && LoadingArt.HideButton(ClientSize, _k).Contains(e.Location))
            Done("weggeklikt door de speler");
    }

    protected override void OnPaint(PaintEventArgs e) => Safely(() =>
    {
        var step = _state.Step;
        var slow = _clock.Elapsed.TotalSeconds > LoadingArt.SlowSeconds;
        if (_still == null || _still.Size != ClientSize || _stillStep != step || _stillSlow != slow)
        {
            var whole = _still != null;
            _old?.Dispose();
            _old = whole && _still.Size == ClientSize && Anim.On ? _still : null;
            if (_old == null)
                _still?.Dispose();
            _oldSince = _clock.Elapsed.TotalSeconds;
            _still = new Bitmap(ClientSize.Width, ClientSize.Height, System.Drawing.Imaging.PixelFormat.Format32bppPArgb);
            using (var g = Graphics.FromImage(_still))
                LoadingArt.DrawStill(g, ClientSize, _k, step, slow, _icon);
            (_stillStep, _stillSlow) = (step, slow);
            if (whole)
                Invalidate();   // er is meer veranderd dan het stuk dat nu getekend wordt
        }
        e.Graphics.CompositingMode = CompositingMode.SourceCopy;
        e.Graphics.InterpolationMode = InterpolationMode.NearestNeighbor;
        e.Graphics.DrawImage(_still, e.ClipRectangle, e.ClipRectangle, GraphicsUnit.Pixel);
        e.Graphics.CompositingMode = CompositingMode.SourceOver;
        if (_old != null)
        {
            var left = 1 - (float)((_clock.Elapsed.TotalSeconds - _oldSince) / StepFade);
            if (left > 0)
            {
                using var fade = new System.Drawing.Imaging.ImageAttributes();
                fade.SetColorMatrix(new System.Drawing.Imaging.ColorMatrix { Matrix33 = left });
                var c = e.ClipRectangle;
                e.Graphics.DrawImage(_old, c, c.X, c.Y, c.Width, c.Height, GraphicsUnit.Pixel, fade);
            }
            else
            {
                _old.Dispose();
                _old = null;
            }
        }
        LoadingArt.DrawMoving(e.Graphics, ClientSize, _k, _spot, (float)_clock.Elapsed.TotalSeconds);
    });

    protected override void Dispose(bool disposing)
    {
        if (disposing)
        {
            _timer.Dispose();
            _still?.Dispose();
            _old?.Dispose();
            _icon?.Dispose();
        }
        base.Dispose(disposing);
    }
}

/// <summary>
/// Hoe het laadvenster eruitziet: een route met drie punten (Ryujinx start, spel laadt, klaar) waar een markering rustig langs
/// loopt. Los van het venster, zodat --render-test het op elke schaal kan tekenen.
/// </summary>
static class LoadingArt
{
    /// <summary>Duurt het langer dan dit, dan zegt het venster dat dat ook gewoon mag.</summary>
    public const double SlowSeconds = 90;

    public static string Title => L.T("Zelda wordt geladen", "Loading Zelda");
    static string Line => L.T("Je hoeft niets te doen, het spel start vanzelf.", "You don't have to do anything, the game starts by itself.");
    static string Hint(bool slow) => slow
        ? L.T("Dit duurt wat langer dan normaal. Dat is niet erg: gewoon even wachten.", "This takes a bit longer than usual. That's fine, just wait a moment.")
        : L.T("Dit duurt meestal ongeveer een minuut.", "This usually takes about a minute.");
    static string[] StepNames => new[] { L.T("Ryujinx start", "Ryujinx starts"), L.T("Spel laadt", "Game loads"), L.T("Klaar", "Done") };
    static string Hide => L.T("Verbergen", "Hide");

    const float BlockWidth = 540, BlockHeight = 262;

    /// <summary>Linkerbovenhoek van het blok met tekst en route: midden in het venster.</summary>
    static PointF Origin(Size size, float k) => new((size.Width - BlockWidth * k) / 2, (size.Height - BlockHeight * k) / 2 + 6 * k);

    public static Rectangle HideButton(Size size, float k) =>
        new(size.Width - (int)(118 * k), (int)(12 * k), (int)(106 * k), (int)(30 * k));

    /// <summary>Het stuk waarin iets beweegt.</summary>
    public static Rectangle Moving(Size size, float k)
    {
        var o = Origin(size, k);
        return Rectangle.Round(new RectangleF(o.X - 16 * k, o.Y + 98 * k, (BlockWidth + 32) * k, 86 * k));
    }

    static Font Letter(string family, float px, float k) => new(family, px * k, FontStyle.Regular, GraphicsUnit.Pixel);

    static PointF[] Route(Size size, float k)
    {
        var o = Origin(size, k);
        float x0 = o.X + 50 * k, x1 = o.X + (BlockWidth - 50) * k, y = o.Y + 168 * k;
        var points = new PointF[61];
        for (int i = 0; i < points.Length; i++)
        {
            // Twee lage bogen, van punt naar punt.
            var t = i / 60f;
            points[i] = new PointF(x0 + (x1 - x0) * t, y - (float)Math.Abs(Math.Sin(t * 2 * Math.PI)) * 20 * k);
        }
        return points;
    }

    static PointF At(PointF[] route, float t)
    {
        var f = Math.Clamp(t, 0, 1) * (route.Length - 1);
        int i = Math.Min((int)f, route.Length - 2);
        f -= i;
        return new PointF(route[i].X + (route[i + 1].X - route[i].X) * f, route[i].Y + (route[i + 1].Y - route[i].Y) * f);
    }

    public static void DrawStill(Graphics g, Size size, float k, LoadingState.Steps step, bool slow, Image icon)
    {
        Theme.Smooth(g);
        g.TextRenderingHint = TextRenderingHint.AntiAliasGridFit;
        g.Clear(Theme.Bg);
        using (var glow = new LinearGradientBrush(new Rectangle(Point.Empty, size), Color.FromArgb(0x24, 0x36, 0x2E), Theme.Bg, LinearGradientMode.ForwardDiagonal))
            g.FillRectangle(glow, new Rectangle(Point.Empty, size));
        Hills(g, size, k);

        var o = Origin(size, k);
        var x = o.X;
        if (icon != null)
        {
            var card = new RectangleF(o.X, o.Y, 76 * k, 76 * k);
            using var shape = Theme.Round(card, 12 * k);
            var state = g.Save();
            g.SetClip(shape);
            g.DrawImage(icon, card);
            g.Restore(state);
            using var edge = new Pen(Color.FromArgb(60, Theme.Text), 1f);
            g.DrawPath(edge, shape);
            x = card.Right + 20 * k;
        }
        using var titleFont = Theme.Display(30f);
        using var title = Letter(titleFont.FontFamily.Name, 34, k);
        using var body = Letter("Segoe UI", 16, k);
        using var small = Letter("Segoe UI", 13, k);
        using var text = new SolidBrush(Theme.Text);
        using var soft = new SolidBrush(Color.FromArgb(0xCF, 0xD8, 0xCC));
        using var muted = new SolidBrush(Theme.Muted);
        g.DrawString(Title, title, text, x - 4 * k, o.Y + 2 * k);
        g.DrawString(Line, body, soft, new RectangleF(x - 2 * k, o.Y + 45 * k, o.X + BlockWidth * k - x + 20 * k, 26 * k));

        // De route: nog te gaan gestippeld, de drie punten met hun naam eronder.
        var route = Route(size, k);
        using (var dots = new Pen(Color.FromArgb(110, Theme.Text), 2f * k) { DashPattern = new[] { 2.2f, 2.6f } })
            g.DrawLines(dots, route);
        using var center = new StringFormat { Alignment = StringAlignment.Center };
        for (int i = 0; i < 3; i++)
        {
            var at = At(route, i / 2f);
            Dot(g, at, k, i <= (int)step ? Theme.Sheikah : Theme.Border);
            using var name = Letter("Segoe UI Semibold", 14, k);
            g.DrawString(StepNames[i], name, i == (int)step ? text : muted, new RectangleF(at.X - 90 * k, at.Y + 14 * k, 180 * k, 22 * k), center);
        }
        g.DrawString(Hint(slow), small, muted, new RectangleF(o.X, o.Y + 224 * k, BlockWidth * k, 22 * k), center);

        var hide = HideButton(size, k);
        using (var shape = Theme.Round(hide, 8 * k))
        using (var fill = new SolidBrush(Color.FromArgb(150, Theme.Surface2)))
        using (var edge = new Pen(Theme.Border, 1f))
        {
            g.FillPath(fill, shape);
            g.DrawPath(edge, shape);
        }
        using var middle = new StringFormat { Alignment = StringAlignment.Center, LineAlignment = StringAlignment.Center };
        g.DrawString(Hide + "  ✕", small, soft, hide, middle);
    }

    static void Dot(Graphics g, PointF at, float k, Color color)
    {
        using var back = new SolidBrush(Theme.Bg);
        using var fill = new SolidBrush(color);
        g.FillEllipse(back, at.X - 9 * k, at.Y - 9 * k, 18 * k, 18 * k);
        g.FillEllipse(fill, at.X - 6 * k, at.Y - 6 * k, 12 * k, 12 * k);
    }

    /// <summary>De afgelegde weg, de markering en een rustige kring eromheen.</summary>
    public static void DrawMoving(Graphics g, Size size, float k, float spot, float seconds)
    {
        Theme.Smooth(g);
        var route = Route(size, k);
        var at = At(route, spot);
        var done = route.Take(1 + (int)(Math.Clamp(spot, 0, 1) * (route.Length - 1))).Append(at).ToArray();
        using (var line = new Pen(Theme.Sheikah, 3f * k) { LineJoin = LineJoin.Round, EndCap = LineCap.Round })
            g.DrawLines(line, done);
        Dot(g, route[0], k, Theme.Sheikah);
        if (spot > 0.5f)
            Dot(g, At(route, 0.5f), k, Theme.Sheikah);

        var wave = seconds / 2.4f % 1f;
        var r = (6 + 16 * wave) * k;
        using (var ring = new Pen(Color.FromArgb((int)(150 * (1 - wave)), Theme.Accent), 2f * k))
            g.DrawEllipse(ring, at.X - r, at.Y - r * 0.6f, 2 * r, 1.2f * r);

        // Kaartmarkering, zachtjes op en neer.
        var bob = (float)Math.Sin(seconds * 2 * Math.PI / 2.4) * 2.5f * k;
        float p = 12 * k;
        var tip = new PointF(at.X, at.Y - 4 * k + bob);
        var middle = new PointF(tip.X, tip.Y - p * 1.9f);
        using var pin = new GraphicsPath();
        pin.AddArc(middle.X - p, middle.Y - p, 2 * p, 2 * p, 150, 240);
        pin.AddLine(middle.X + p * (float)Math.Cos(Math.PI / 6), middle.Y + p * 0.5f, tip.X, tip.Y);
        pin.CloseFigure();
        using var fill = new SolidBrush(Theme.Accent);
        using var edge = new Pen(Color.FromArgb(160, Theme.Bg), 1.4f * k);
        using var eye = new SolidBrush(Theme.Bg);
        g.FillPath(fill, pin);
        g.DrawPath(edge, pin);
        g.FillEllipse(eye, middle.X - 4.5f * k, middle.Y - 4.5f * k, 9 * k, 9 * k);
    }

    /// <summary>Hoogtelijnen op de achtergrond, net als in de kop van de launcher.</summary>
    static void Hills(Graphics g, Size size, float k)
    {
        using var pen = new Pen(Color.FromArgb(22, Theme.Text), 1f);
        void Hill(float cx, float cy, float r0, float step, int rings, float phase)
        {
            for (int ring = 0; ring < rings; ring++)
            {
                var points = new PointF[48];
                for (int i = 0; i < points.Length; i++)
                {
                    var t = i * Math.PI * 2 / points.Length;
                    var r = (r0 + ring * step) * k * (1 + 0.13 * Math.Sin(3 * t + phase + ring * 0.35) + 0.06 * Math.Sin(5 * t - phase * 1.7 + ring * 0.2));
                    points[i] = new PointF(cx + (float)(Math.Cos(t) * r * 1.35), cy + (float)(Math.Sin(t) * r * 0.8));
                }
                g.DrawClosedCurve(pen, points, 0.5f, FillMode.Alternate);
            }
        }
        Hill(size.Width * 0.92f, size.Height * 0.12f, 24, 26, 9, 0.6f);
        Hill(size.Width * 0.06f, size.Height * 0.98f, 30, 28, 8, 2.1f);
    }
}
