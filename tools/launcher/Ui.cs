using System.ComponentModel;
using System.Drawing.Drawing2D;
using System.Runtime.InteropServices;

namespace BotwCoopLauncher;

/// <summary>Couleurs et polices du launcher (theme sombre).</summary>
static class Theme
{
    // "Twee reizigers, één kaart": bos in de schemering, mos, korstmos; gletsjerblauw = jij, kampvuur = je vriend.
    public static readonly Color Bg = Color.FromArgb(0x14, 0x1B, 0x17);          // bos in de schemering
    public static readonly Color Surface = Color.FromArgb(0x1C, 0x25, 0x20);     // mos
    public static readonly Color Surface2 = Color.FromArgb(0x25, 0x30, 0x2A);    // velden
    public static readonly Color Border = Color.FromArgb(0x35, 0x42, 0x3A);
    public static readonly Color Text = Color.FromArgb(0xE9, 0xED, 0xE4);        // korstmos
    public static readonly Color Muted = Color.FromArgb(0x93, 0xA0, 0x96);
    public static readonly Color Accent = Color.FromArgb(0xF2, 0xA6, 0x5A);      // kampvuur: je vriend, Spelen
    public static readonly Color AccentHover = Color.FromArgb(0xF7, 0xBC, 0x7E);
    public static readonly Color AccentText = Color.FromArgb(0x24, 0x16, 0x08);
    public static readonly Color Sheikah = Color.FromArgb(0x7F, 0xC8, 0xE8);     // gletsjerblauw: jij, focus
    public static readonly Color Ok = Color.FromArgb(0x8F, 0xD1, 0x8A);
    public static readonly Color Warn = Color.FromArgb(0xF2, 0xC2, 0x5A);
    public static readonly Color Danger = Color.FromArgb(0xE0, 0x70, 0x5F);

    /// <summary>Test (--render-test --scale): tekenen alsof Windows op een andere schaal staat. In normaal gebruik 1.</summary>
    public static float TestZoom = 1;
    [ThreadStatic] static float t_zoom;
    /// <summary>In een groot venster is alles van de launcher groter (MainForm.FitWindow). Alleen op de draad van dat venster: het laadvenster heeft zijn eigen maat.</summary>
    public static float Zoom { get => t_zoom == 0 ? 1 : t_zoom; set => t_zoom = value; }
    [System.Runtime.InteropServices.DllImport("uxtheme.dll", CharSet = System.Runtime.InteropServices.CharSet.Unicode)]
    static extern int SetWindowTheme(IntPtr window, string app, string ids);
    /// <summary>Donkere schuifbalken van Windows; zodra het onderdeel bestaat.</summary>
    public static void DarkBars(Control c) => _ = SetWindowTheme(c.Handle, "DarkMode_Explorer", null);

    /// <summary>Schaal van Windows voor dit onderdeel (1 = 100 %).</summary>
    public static float Scale(Control c) => c.DeviceDpi / 96f * TestZoom * Zoom * LayoutPanel.SqueezeOf(c);

    [ThreadStatic] static float t_squeeze;
    static float Squeeze => t_squeeze == 0 ? 1 : t_squeeze;
    /// <summary>Letters voor een tekening die iets kleiner staat dan de rest (LayoutPanel.Squeeze), zolang dit niet is opgeruimd.</summary>
    public static Squeezed In(float squeeze) => new(squeeze);
    public readonly struct Squeezed : IDisposable
    {
        readonly float _before;
        public Squeezed(float now) => (_before, t_squeeze) = (t_squeeze, now);
        public void Dispose() => t_squeeze = _before;
    }

    public static Font Font(float size, FontStyle style = FontStyle.Regular, bool semibold = false) =>
        new(semibold ? "Segoe UI Semibold" : "Segoe UI", size * TestZoom * Zoom * Squeeze, style, GraphicsUnit.Point);

    // Per lettertype één keer nagaan of het bestaat (vroeger: de lijst van alle geïnstalleerde lettertypen bij het
    // opstarten, dat kostte tientallen ms op een pc met veel lettertypen).
    static readonly Dictionary<string, bool> Installed = new(StringComparer.OrdinalIgnoreCase);

    static bool IsInstalled(string name)
    {
        lock (Installed)
        {
            if (!Installed.TryGetValue(name, out var found))
            {
                try
                {
                    using var family = new FontFamily(name);
                    found = string.Equals(family.Name, name, StringComparison.OrdinalIgnoreCase);
                }
                catch (ArgumentException)
                {
                    found = false;   // niet geïnstalleerd
                }
                Installed[name] = found;
            }
            return found;
        }
    }

    /// <summary>
    /// Wegwijzerletter voor titel en knoppen: Bahnschrift (standaard in Windows 10/11), anders Segoe UI.
    /// </summary>
    public static Font Display(float size, bool bold = true, bool condensed = false)
    {
        var name = "Bahnschrift" + (bold ? " SemiBold" : "") + (condensed ? " Condensed" : "");
        if (IsInstalled(name))
            return new Font(name, size * TestZoom * Zoom * Squeeze, FontStyle.Regular, GraphicsUnit.Point);
        return Font(size, bold ? FontStyle.Bold : FontStyle.Regular);
    }

    public static GraphicsPath Round(RectangleF r, float radius)
    {
        var p = new GraphicsPath();
        var d = Math.Min(radius * 2, Math.Min(r.Width, r.Height));
        if (d <= 0.5f)
        {
            p.AddRectangle(r);
            return p;
        }
        p.AddArc(r.X, r.Y, d, d, 180, 90);
        p.AddArc(r.Right - d, r.Y, d, d, 270, 90);
        p.AddArc(r.Right - d, r.Bottom - d, d, d, 0, 90);
        p.AddArc(r.X, r.Bottom - d, d, d, 90, 90);
        p.CloseFigure();
        return p;
    }

    public static void Smooth(Graphics g)
    {
        g.SmoothingMode = SmoothingMode.AntiAlias;
        g.InterpolationMode = InterpolationMode.HighQualityBicubic;
        g.PixelOffsetMode = PixelOffsetMode.HighQuality;
    }

    /// <summary>Barre de titre sombre (Windows 10 2004+ / 11 ; ignore ailleurs).</summary>
    public static void DarkTitleBar(IntPtr hwnd)
    {
        try
        {
            int on = 1;
            DwmSetWindowAttribute(hwnd, 20, ref on, sizeof(int));
        }
        catch (Exception)
        {
            // Pas de DWM : barre de titre normale.
        }
    }

    /// <summary>
    /// Venster onzichtbaar maken terwijl Windows het wel gewoon tekent (DWMWA_CLOAK), of weer zichtbaar. Onwaar = kan hier niet.
    /// </summary>
    public static bool Cloak(IntPtr hwnd, bool on)
    {
        try
        {
            int value = on ? 1 : 0;
            return DwmSetWindowAttribute(hwnd, 13, ref value, sizeof(int)) >= 0;
        }
        catch (Exception)
        {
            return false;   // geen DWM
        }
    }

    /// <summary>Ronde hoeken zoals gewone vensters (Windows 11; ignore ailleurs).</summary>
    public static void RoundCorners(IntPtr hwnd)
    {
        try
        {
            int round = 2;
            DwmSetWindowAttribute(hwnd, 33, ref round, sizeof(int));
        }
        catch (Exception)
        {
            // geen DWM
        }
    }

    /// <summary>Wachten tot wat er getekend is ook echt bij Windows is aangekomen.</summary>
    public static void Flush()
    {
        try
        {
            GdiFlush();
            DwmFlush();
        }
        catch (Exception)
        {
            // geen DWM
        }
    }

    [DllImport("gdi32.dll")]
    static extern bool GdiFlush();

    [DllImport("dwmapi.dll")]
    static extern int DwmFlush();

    [DllImport("dwmapi.dll")]
    static extern int DwmSetWindowAttribute(IntPtr hwnd, int attr, ref int value, int size);
}

/// <summary>Controle dessine par nos soins, double tampon.</summary>
abstract class Painted : Control
{
    protected Painted()
    {
        SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer
                 | ControlStyles.ResizeRedraw | ControlStyles.SupportsTransparentBackColor, true);
    }

    protected override void WndProc(ref Message m)
    {
        if (m.Msg is not (0xF or 0x317 or 0x318))   // tekenen: WM_PAINT, WM_PRINT, WM_PRINTCLIENT
        {
            base.WndProc(ref m);
            return;
        }
        using (Theme.In(LayoutPanel.SqueezeOf(this)))
            base.WndProc(ref m);
    }
}

/// <summary>Bouton plat arrondi : principal (or), secondaire, discret ou danger.</summary>
sealed class FlatButton : Painted
{
    public enum Kinds { Primary, Secondary, Ghost, DangerGhost, Segment }
    /// <summary>Segmenten die tegen elkaar staan vormen één schakelaar: alleen de buitenste hoeken zijn rond.</summary>
    public enum Joins { None, Left, Middle, Right }
    public Kinds Kind = Kinds.Secondary;
    public Joins Join = Joins.None;
    public bool Selected;
    public float Radius = 8;
    /// <summary>Knop van een uitklapdeel (FoldOut): pijltje omlaag (dicht) of omhoog (open). Null = gewone knop.</summary>
    public bool? Unfolded;
    bool _hover, _down;
    readonly Tint _fill, _ink;
    readonly Glide _mark, _arrow;

    public FlatButton()
    {
        (_fill, _ink, _mark, _arrow) = (new(this), new(this), new(this, Anim.PageMs), new(this, Anim.PageMs));
        Cursor = Cursors.Hand;
        Font = Theme.Display(10.5f);
        TabStop = true;
    }

    internal void ClickForTest() => OnClick(EventArgs.Empty);

    // Toetsenbord: Tab erheen, Enter of spatie klikt.
    protected override void OnKeyDown(KeyEventArgs e)
    {
        if (e.KeyCode is Keys.Enter or Keys.Space && Enabled)
        {
            e.Handled = true;
            OnClick(EventArgs.Empty);
        }
        base.OnKeyDown(e);
    }
    protected override bool IsInputKey(Keys keyData) => keyData is Keys.Enter or Keys.Space || base.IsInputKey(keyData);
    protected override void OnGotFocus(EventArgs e) { Invalidate(); base.OnGotFocus(e); }
    protected override void OnLostFocus(EventArgs e) { Invalidate(); base.OnLostFocus(e); }

    protected override void OnMouseEnter(EventArgs e) { _hover = true; Invalidate(); base.OnMouseEnter(e); }
    protected override void OnMouseLeave(EventArgs e) { _hover = _down = false; Invalidate(); base.OnMouseLeave(e); }
    protected override void OnMouseDown(MouseEventArgs e) { _down = true; Invalidate(); base.OnMouseDown(e); }
    protected override void OnMouseUp(MouseEventArgs e) { _down = false; Invalidate(); base.OnMouseUp(e); }
    protected override void OnEnabledChanged(EventArgs e) { Invalidate(); base.OnEnabledChanged(e); }
    protected override void OnTextChanged(EventArgs e) { Invalidate(); base.OnTextChanged(e); }

    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics;
        Theme.Smooth(g);
        g.Clear(Parent?.BackColor ?? Theme.Bg);
        Color fill, text, border = Color.Empty;
        switch (Kind)
        {
            case Kinds.Primary:
                fill = _hover ? Theme.AccentHover : Theme.Accent;
                text = Theme.AccentText;
                break;
            case Kinds.Segment:
                fill = Selected ? Color.FromArgb(0x2B, 0x40, 0x48) : (_hover ? Theme.Surface2 : Theme.Surface);
                text = Selected ? Theme.Text : Theme.Muted;
                border = Theme.Border;
                break;
            case Kinds.Ghost:
                fill = _hover ? Theme.Surface : Color.Empty;
                text = _hover ? Theme.Text : Theme.Muted;
                break;
            case Kinds.DangerGhost:
                fill = _hover ? Color.FromArgb(0x3A, 0x24, 0x20) : Color.Empty;
                text = _hover ? Theme.Danger : Color.FromArgb(0xB8, 0x80, 0x74);
                break;
            default:
                fill = _hover ? Color.FromArgb(0x2E, 0x3B, 0x33) : Theme.Surface2;
                text = Theme.Text;
                border = Theme.Border;
                break;
        }
        if (_down && fill != Color.Empty)
            fill = ControlPaint.Dark(fill, 0.05f);
        if (!Enabled)
        {
            fill = fill == Color.Empty ? fill : Color.FromArgb(120, fill);
            text = Color.FromArgb(110, text);
        }
        fill = _fill.To(fill, _down ? Anim.PressMs : 0);
        text = _ink.To(text);
        // Aaneengesloten segment: de rechthoek loopt door voorbij de gedeelde rand, zodat daar geen ronde hoek komt.
        float extL = Join is Joins.Middle or Joins.Right ? Radius * 2 : 0;
        float extR = Join is Joins.Middle or Joins.Left ? Radius * 2 : 0;
        var r = new RectangleF(0.5f - extL, 0.5f, Width - 1.5f + extL + extR, Height - 1.5f);
        using var path = Theme.Round(r, Radius);
        if (fill.A > 0)
        {
            using var b = new SolidBrush(fill);
            g.FillPath(b, path);
        }
        if (border != Color.Empty)
        {
            using var pen = new Pen(Enabled ? border : Color.FromArgb(90, border), 1f);
            g.DrawPath(pen, path);
            if (extL > 0)
                g.DrawLine(pen, 0.5f, 0.5f, 0.5f, Height - 1f);
        }
        // Gekozen segment: een streep in gletsjerblauw onderaan, zoals een gemarkeerde route.
        var wide = Kind == Kinds.Segment ? _mark.To(Selected ? 1 : 0) : 0;
        if (wide > 0)
        {
            using var mark = new SolidBrush(Enabled ? Theme.Sheikah : Color.FromArgb(90, Theme.Sheikah));
            g.FillRectangle(mark, Width * 0.5f - Width * 0.18f * wide, Height - 4f, Width * 0.36f * wide, 3f);
        }
        var label = ClientRectangle;
        if (Unfolded is { } open)
        {
            // Tekst en pijltje samen in het midden.
            float k = Height / 34f, a = 4.5f * k, b = _arrow.To(open ? -1 : 1) * 2.3f * k, mid = Height / 2f + 0.5f * k;
            label.Width -= (int)(20 * k);
            var x = (label.Width + TextRenderer.MeasureText(g, Text, Font).Width) / 2f + 7 * k;
            using var chevron = new Pen(text, 1.7f * k) { StartCap = LineCap.Round, EndCap = LineCap.Round, LineJoin = LineJoin.Round };
            g.DrawLines(chevron, new[] { new PointF(x - a, mid - b), new PointF(x, mid + b), new PointF(x + a, mid - b) });
        }
        TextRenderer.DrawText(g, Text, Font, label, text,
            TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.EndEllipsis);
        if (Focused && ShowFocusCues)
        {
            using var focus = new Pen(Theme.Sheikah, 1.5f) { DashStyle = DashStyle.Dot };
            using var ring = Theme.Round(new RectangleF(2.5f, 2.5f, Width - 5.5f, Height - 5.5f), Math.Max(2, Radius - 2));
            g.DrawPath(focus, ring);
        }
    }
}

/// <summary>Champ de saisie sombre a bord arrondi (TextBox sans bord a l'interieur).</summary>
sealed class InputBox : Painted
{
    public readonly TextBox Box = new()
    {
        BorderStyle = BorderStyle.None, BackColor = Theme.Surface2, ForeColor = Theme.Text, Font = Theme.Font(10.5f),
    };

    readonly Tint _edge;

    public InputBox()
    {
        _edge = new(this);
        Controls.Add(Box);
        Box.GotFocus += (_, _) => Invalidate();
        Box.LostFocus += (_, _) => Invalidate();
        Cursor = Cursors.IBeam;
        Click += (_, _) => Box.Focus();
    }

    public override string Text { get => Box.Text; set => Box.Text = value; }
    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    public string Placeholder { get => Box.PlaceholderText; set => Box.PlaceholderText = value; }

    EyeToggle _eye;

    /// <summary>
    /// Geheim veld (wachtwoord, IP-adres): tekens verborgen, met een oogje rechts om ze even te tonen.
    /// </summary>
    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    public bool Secret
    {
        get => _eye != null;
        set
        {
            if (value == (_eye != null))
                return;
            if (value)
            {
                _eye = new EyeToggle { BackColor = Theme.Surface2 };
                _eye.RevealedChanged += (_, _) => Box.UseSystemPasswordChar = !_eye.Revealed;
                Controls.Add(_eye);
            }
            else
            {
                Controls.Remove(_eye);
                _eye.Dispose();
                _eye = null;
            }
            Box.UseSystemPasswordChar = value;
            PerformLayout();
        }
    }

    /// <summary>Het oogje van een geheim veld (null als het veld niet geheim is).</summary>
    public EyeToggle Eye => _eye;

    protected override void OnLayout(LayoutEventArgs e)
    {
        base.OnLayout(e);
        var h = Box.PreferredHeight;
        var eyeW = _eye == null ? 0 : Math.Max(28, Height - 8);
        Box.SetBounds(12, Math.Max(0, (Height - h) / 2), Math.Max(10, Width - 24 - eyeW), h);
        _eye?.SetBounds(Width - eyeW - 6, 4, eyeW, Height - 8);
    }

    protected override void OnEnabledChanged(EventArgs e)
    {
        base.OnEnabledChanged(e);
        Box.ForeColor = Enabled ? Theme.Text : Theme.Muted;
        Invalidate();
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics;
        Theme.Smooth(g);
        g.Clear(Parent?.BackColor ?? Theme.Bg);
        using var path = Theme.Round(new RectangleF(0.5f, 0.5f, Width - 1.5f, Height - 1.5f), 8);
        using var b = new SolidBrush(Theme.Surface2);
        g.FillPath(b, path);
        using var pen = new Pen(_edge.To(Box.Focused ? Theme.Sheikah : Theme.Border), Box.Focused ? 1.6f : 1f);
        g.DrawPath(pen, path);
    }
}

/// <summary>
/// Oogje: tonen of verbergen van iets geheims (IP-adres, wachtwoord). Getoond gaat na 15 s vanzelf weer dicht,
/// zodat het niet per ongeluk open blijft tijdens een stream. Bedienbaar met muis, Enter en spatie.
/// </summary>
sealed class EyeToggle : Painted
{
    bool _revealed, _hover;
    readonly System.Windows.Forms.Timer _close = new() { Interval = 15000 };
    readonly Tint _ink;
    readonly Glide _strike;
    public event EventHandler RevealedChanged;

    public EyeToggle()
    {
        (_ink, _strike) = (new(this), new(this));
        Cursor = Cursors.Hand;
        TabStop = true;
        _close.Tick += (_, _) => Revealed = false;
        Click += (_, _) => Revealed = !Revealed;
        UpdateTip();
    }

    readonly ToolTip _tip = new();

    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    public bool Revealed
    {
        get => _revealed;
        set
        {
            if (_revealed == value)
                return;
            _revealed = value;
            _close.Stop();
            if (value)
                _close.Start();
            UpdateTip();
            Invalidate();
            RevealedChanged?.Invoke(this, EventArgs.Empty);
        }
    }

    void UpdateTip() => _tip.SetToolTip(this, _revealed ? L.T("Verbergen", "Hide") : L.T("Even tonen", "Show for a moment"));

    protected override void OnKeyDown(KeyEventArgs e)
    {
        if (e.KeyCode is Keys.Enter or Keys.Space)
        {
            e.Handled = true;
            Revealed = !Revealed;
        }
        base.OnKeyDown(e);
    }
    protected override bool IsInputKey(Keys keyData) => keyData is Keys.Enter or Keys.Space || base.IsInputKey(keyData);
    protected override void OnMouseEnter(EventArgs e) { _hover = true; Invalidate(); base.OnMouseEnter(e); }
    protected override void OnMouseLeave(EventArgs e) { _hover = false; Invalidate(); base.OnMouseLeave(e); }
    protected override void OnGotFocus(EventArgs e) { Invalidate(); base.OnGotFocus(e); }
    protected override void OnLostFocus(EventArgs e) { Invalidate(); base.OnLostFocus(e); }

    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics;
        Theme.Smooth(g);
        g.Clear(BackColor);
        float k = Theme.Scale(this);
        var color = _ink.To(_revealed ? Theme.Sheikah : (_hover ? Theme.Text : Theme.Muted));
        float cx = Width / 2f, cy = Height / 2f, w = 9 * k, h = 5.5f * k;
        using var pen = new Pen(color, 1.6f * k) { StartCap = LineCap.Round, EndCap = LineCap.Round };
        using (var lid = new GraphicsPath())
        {
            lid.AddBezier(cx - w, cy, cx - w * 0.45f, cy - h * 1.35f, cx + w * 0.45f, cy - h * 1.35f, cx + w, cy);
            lid.AddBezier(cx + w, cy, cx + w * 0.45f, cy + h * 1.35f, cx - w * 0.45f, cy + h * 1.35f, cx - w, cy);
            g.DrawPath(pen, lid);
        }
        using (var iris = new SolidBrush(color))
            g.FillEllipse(iris, cx - 2.6f * k, cy - 2.6f * k, 5.2f * k, 5.2f * k);
        // De streep door het oogje trekt zich in en uit.
        var strike = _strike.To(_revealed ? 0 : 1);
        if (strike > 0)
            g.DrawLine(pen, cx - w * 0.85f, cy + h * 1.2f, cx + w * 0.85f * (2 * strike - 1), cy - h * 1.2f * (2 * strike - 1));
        if (Focused && ShowFocusCues)
        {
            using var focus = new Pen(Theme.Sheikah, 1f) { DashStyle = DashStyle.Dot };
            g.DrawRectangle(focus, 1, 1, Width - 3, Height - 3);
        }
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
        {
            _close.Dispose();
            _tip.Dispose();
        }
        base.Dispose(disposing);
    }
}

/// <summary>Panneau arrondi (carte) ; ses enfants prennent sa couleur de fond.</summary>
sealed class Card : Panel
{
    public Card()
    {
        SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer | ControlStyles.ResizeRedraw, true);
        BackColor = Theme.Surface;
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics;
        Theme.Smooth(g);
        g.Clear(Parent?.BackColor ?? Theme.Bg);
        using var path = Theme.Round(new RectangleF(0.5f, 0.5f, Width - 1.5f, Height - 1.5f), 12);
        using var b = new SolidBrush(Theme.Surface);
        g.FillPath(b, path);
        using var pen = new Pen(Color.FromArgb(0x2A, 0x35, 0x2F));
        g.DrawPath(pen, path);
    }
}

/// <summary>Barre de progression fine.</summary>
sealed class ThinProgress : Painted
{
    int _value;
    float _last;
    readonly Glide _shown, _there;
    public ThinProgress() => (_shown, _there) = (new(this, 200), new(this, 250));
    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    public int Value { get => _value; set { _value = Math.Clamp(value, 0, 100); Invalidate(); } }

    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics;
        Theme.Smooth(g);
        g.Clear(Parent?.BackColor ?? Theme.Bg);
        using (var track = Theme.Round(new RectangleF(0, 0, Width, Height), Height / 2f))
        using (var b = new SolidBrush(Theme.Surface2))
            g.FillPath(b, track);
        // Vooruit loopt hij mee; klaar (terug naar nul), dan verdwijnt hij zacht op de plek waar hij was.
        var there = _there.To(_value > 0 ? 1 : 0);
        var at = _value > 0 ? _last = _shown.To(_value) : _last;
        if (there <= 0)
        {
            _shown.To(0);
            return;
        }
        var w = Math.Max(Height, Width * at / 100f);
        using var fill = Theme.Round(new RectangleF(0, 0, w, Height), Height / 2f);
        using var lg = new LinearGradientBrush(new RectangleF(0, 0, Math.Max(1, w), Height), Color.FromArgb((int)(255 * there), Theme.Sheikah), Color.FromArgb((int)(255 * there), Theme.Accent), LinearGradientMode.Horizontal);
        g.FillPath(lg, fill);
    }
}

/// <summary>Pastille de couleur + texte (etat du mod).</summary>
sealed class StatusLine : Painted
{
    public Color Dot = Theme.Muted;

    readonly Tint _dot;
    readonly Fresh _ink;

    public StatusLine()
    {
        (_dot, _ink) = (new(this, Anim.PageMs), new(this));
        Font = Theme.Font(10.5f, semibold: true);
    }

    protected override void OnTextChanged(EventArgs e) { Invalidate(); base.OnTextChanged(e); }

    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics;
        Theme.Smooth(g);
        g.Clear(Parent?.BackColor ?? Theme.Bg);
        var d = Height * 0.36f;
        var y = (Height - d) / 2;
        var color = _dot.To(Dot);
        using (var glow = new SolidBrush(Color.FromArgb(50, color)))
            g.FillEllipse(glow, 0, y - d * 0.35f, d * 1.7f, d * 1.7f);
        using (var b = new SolidBrush(color))
            g.FillEllipse(b, d * 0.35f, y, d, d);
        var r = new Rectangle((int)(d * 2.4f), 0, Width - (int)(d * 2.4f), Height);
        TextRenderer.DrawText(g, Text, Font, r, _ink.Ink(Text, Theme.Text, Parent?.BackColor ?? Theme.Bg), TextFormatFlags.VerticalCenter | TextFormatFlags.EndEllipsis);
    }
}

/// <summary>
/// Bovenkant van het venster: de achtergrond is het icoon van het spel (uit het .nsp van de speler, vervaagd),
/// met hoogtelijnen erover. Links titel en icoon; rechts de twee spelers als markeringen op een route
/// (gletsjerblauw = jij, kampvuur = de ander), die meeverandert met de gekozen rol.
/// </summary>
sealed class Hero : Painted
{
    public enum RouteMode { Host, Guest, Duo }

    Image _icon;
    Bitmap _blur;
    public string Title = "BOTW Coop";
    public string Subtitle = "";
    public string Badge = "";

    RouteMode _mode;
    string _youName = "", _youNote = "", _otherName = "", _otherNote = "";
    int _others = 1;

    /// <summary>Wie er op de route staan. Jij links (als host blauw, als gast rood), de anderen rechts: een markering per speler, met een naam eronder.</summary>
    public void SetRoute(RouteMode mode, string youName, string youNote, string otherName, string otherNote, int others = 1)
    {
        others = Math.Clamp(others, 1, 3);
        if (_mode == mode && _others == others && _youName == youName && _youNote == youNote && _otherName == otherName && _otherNote == otherNote)
            return;
        (_mode, _youName, _youNote, _otherName, _otherNote, _others) = (mode, youName, youNote, otherName, otherNote, others);
        Invalidate();
    }

    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    public Image Icon
    {
        get => _icon;
        set
        {
            _icon = value;
            _blur?.Dispose();
            _blur = null;
            if (value != null)
            {
                // Goedkope vervaging: verkleinen tot 20 px, bij het tekenen zacht vergroten.
                _blur = new Bitmap(20, 20);
                using var g = Graphics.FromImage(_blur);
                g.InterpolationMode = InterpolationMode.HighQualityBicubic;
                g.DrawImage(value, 0, 0, 20, 20);
            }
            Invalidate();
        }
    }

    float K => Theme.Scale(this);

    /// <summary>Het icoon komt zo: de titel staat dan al op zijn plek.</summary>
    public bool KeepIconPlace;

    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics;
        Theme.Smooth(g);
        var full = new Rectangle(0, 0, Width, Height);
        if (_blur != null)
        {
            var side = Math.Max(Width, Height);
            g.InterpolationMode = InterpolationMode.HighQualityBilinear;
            g.DrawImage(_blur, new Rectangle(-side / 20, (Height - side) / 2 - side / 20, side + side / 10, side + side / 10));
            // Groen-donker eroverheen: de afbeelding blijft herkenbaar, de tekst leesbaar.
            using var shade = new SolidBrush(Color.FromArgb(150, Theme.Bg));
            g.FillRectangle(shade, full);
        }
        else
        {
            using var lg = new LinearGradientBrush(full, Color.FromArgb(0x24, 0x36, 0x2E), Theme.Bg, LinearGradientMode.ForwardDiagonal);
            g.FillRectangle(lg, full);
        }
        DrawContours(g);
        using (var fade = new LinearGradientBrush(new Rectangle(0, Height / 2, Width, Height - Height / 2 + 1),
                   Color.FromArgb(0, Theme.Bg), Theme.Bg, LinearGradientMode.Vertical))
            g.FillRectangle(fade, 0, Height / 2, Width, Height - Height / 2 + 1);

        float k = K;
        float pad = 28 * k;
        float textX = pad;
        if (_icon == null && KeepIconPlace)
            textX += (84 + 20) * k;
        if (_icon != null)
        {
            var size = 84 * k;
            var card = new RectangleF(pad, Height - pad - size - 18 * k, size, size);
            using var clip = Theme.Round(card, 12 * k);
            var state = g.Save();
            g.SetClip(clip);
            g.InterpolationMode = InterpolationMode.HighQualityBicubic;
            g.DrawImage(_icon, card);
            g.Restore(state);
            using var pen = new Pen(Color.FromArgb(60, Theme.Text), 1f);
            g.DrawPath(pen, clip);
            textX = card.Right + 20 * k;
        }

        using var titleFont = Theme.Display(30f);
        using var subFont = Theme.Font(11f);
        using var badgeFont = Theme.Font(8.5f);
        var titleSize = TextRenderer.MeasureText(g, Title, titleFont);
        var subSize = TextRenderer.MeasureText(g, "Ag", subFont);
        var badgeSize = TextRenderer.MeasureText(g, "Ag", badgeFont);
        var bottom = Height - pad - 18 * k;
        var badgeY = bottom - badgeSize.Height;
        var subY = badgeY - 6 * k - subSize.Height;
        var titleY = subY - titleSize.Height + 4 * k;
        TextRenderer.DrawText(g, Title, titleFont, new Point((int)textX - 2, (int)titleY), Theme.Text, TextFormatFlags.NoPadding);
        TextRenderer.DrawText(g, Subtitle, subFont, new Point((int)textX, (int)subY), Color.FromArgb(0xCF, 0xD8, 0xCC), TextFormatFlags.NoPadding);
        if (!string.IsNullOrEmpty(Badge))
            TextRenderer.DrawText(g, Badge, badgeFont, new Point((int)textX, (int)badgeY), Theme.Muted, TextFormatFlags.NoPadding);

        DrawRoute(g);
    }

    /// <summary>Hoogtelijnen (zelf getekend, vast patroon): twee heuvels, dunne lijnen.</summary>
    void DrawContours(Graphics g)
    {
        float k = K;
        using var pen = new Pen(Color.FromArgb(30, Theme.Text), 1f);
        void Hill(float cx, float cy, float r0, float step, int rings, float phase)
        {
            for (int ring = 0; ring < rings; ring++)
            {
                var r = (r0 + ring * step) * k;
                var pts = new PointF[48];
                for (int i = 0; i < pts.Length; i++)
                {
                    var t = i * Math.PI * 2 / pts.Length;
                    var wobble = 1 + 0.13 * Math.Sin(3 * t + phase + ring * 0.35) + 0.06 * Math.Sin(5 * t - phase * 1.7 + ring * 0.2);
                    pts[i] = new PointF(cx + (float)(Math.Cos(t) * r * wobble * 1.35), cy + (float)(Math.Sin(t) * r * wobble * 0.8));
                }
                g.DrawClosedCurve(pen, pts, 0.5f, FillMode.Alternate);
            }
        }
        Hill(Width * 0.80f, Height * 0.42f, 18, 21, 9, 0.6f);
        Hill(Width * 0.44f, Height * 1.05f, 30, 24, 7, 2.1f);
    }

    /// <summary>Jij en de ander als kaartmarkeringen, met een route ertussen en een pijl in de richting van de verbinding.</summary>
    void DrawRoute(Graphics g)
    {
        float k = K;
        // De route boogt omhoog, zodat de namen onder de markeringen vrij blijven.
        var left = new PointF(Width - 250 * k, Height * 0.60f);
        var right = new PointF(Width - 72 * k, Height * 0.50f);
        if (_mode == RouteMode.Duo)
            right = new PointF(left.X + (right.X - left.X) * 0.62f, left.Y);
        // Meer dan een ander: naast elkaar op de plek van de ene; de route loopt tot de voorste.
        var first = right.X - (_others - 1) / 2f * 25 * k;
        var middle = right;
        right.X = first;
        var c1 = new PointF(left.X + (right.X - left.X) * 0.25f, left.Y - 70 * k);
        var c2 = new PointF(left.X + (right.X - left.X) * 0.72f, right.Y - 64 * k);

        using (var halo = new Pen(Color.FromArgb(90, Theme.Bg), 6f * k))
            g.DrawBezier(halo, left, c1, c2, right);
        using (var route = new Pen(Color.FromArgb(225, Theme.Text), 2f * k))
        {
            if (_mode == RouteMode.Duo)
                route.DashStyle = DashStyle.Solid;
            else
                route.DashPattern = new[] { 2.5f, 2.2f };
            g.DrawBezier(route, left, c1, c2, right);
        }

        // Pijl halverwege: wie verbindt met wie (host: de ander komt naar jou; join: jij gaat naar de host).
        if (_mode != RouteMode.Duo)
        {
            float t = 0.5f;
            var p = Bezier(left, c1, c2, right, t);
            var q = Bezier(left, c1, c2, right, t + 0.02f);
            var angle = Math.Atan2(q.Y - p.Y, q.X - p.X);
            if (_mode == RouteMode.Host)
                angle += Math.PI;
            var s = 7f * k;
            var tip = new PointF(p.X + (float)Math.Cos(angle) * s, p.Y + (float)Math.Sin(angle) * s);
            var a = new PointF(p.X + (float)Math.Cos(angle + 2.5) * s, p.Y + (float)Math.Sin(angle + 2.5) * s);
            var b = new PointF(p.X + (float)Math.Cos(angle - 2.5) * s, p.Y + (float)Math.Sin(angle - 2.5) * s);
            using var fill = new SolidBrush(Theme.Text);
            g.FillPolygon(fill, new[] { tip, a, b });
        }

        // Dezelfde kleuren als in het spel. De host is altijd speler 1; wie als enige meedoet is speler 2. Met meer meespelers is je
        // eigen nummer hier nog niet bekend: dan alleen de host in zijn kleur.
        var guest = _mode == RouteMode.Guest;
        DrawMarker(g, left, !guest ? PlayerColors.Of(1) : _others == 1 ? PlayerColors.Of(2) : Theme.Text);
        DrawNames(g, left, _youName, _youNote);
        for (int i = 0; i < _others; i++)
            DrawMarker(g, new PointF(first + i * 25 * k, right.Y), !guest ? PlayerColors.Of(i + 2) : i == 0 ? PlayerColors.Of(1) : Theme.Muted);
        DrawNames(g, middle, _otherName, _otherNote);
    }

    static PointF Bezier(PointF a, PointF b, PointF c, PointF d, float t)
    {
        float u = 1 - t;
        return new PointF(
            u * u * u * a.X + 3 * u * u * t * b.X + 3 * u * t * t * c.X + t * t * t * d.X,
            u * u * u * a.Y + 3 * u * u * t * b.Y + 3 * u * t * t * c.Y + t * t * t * d.Y);
    }

    /// <summary>Kaartmarkering: druppel met de punt op de plek.</summary>
    void DrawMarker(Graphics g, PointF at, Color color)
    {
        float k = K;
        float r = 11 * k;
        var center = new PointF(at.X, at.Y - r * 1.9f);
        using (var pin = new GraphicsPath())
        {
            pin.AddArc(center.X - r, center.Y - r, 2 * r, 2 * r, 150, 240);
            pin.AddLine(center.X + r * (float)Math.Cos(Math.PI / 6), center.Y + r * 0.5f, at.X, at.Y);
            pin.CloseFigure();
            using (var shadow = new SolidBrush(Color.FromArgb(110, 0, 0, 0)))
                g.FillEllipse(shadow, at.X - 6 * k, at.Y - 2 * k, 12 * k, 4 * k);
            using var fill = new SolidBrush(color);
            g.FillPath(fill, pin);
            using var edge = new Pen(Color.FromArgb(160, Theme.Bg), 1.2f * k);
            g.DrawPath(edge, pin);
        }
        using (var dot = new SolidBrush(Theme.Bg))
            g.FillEllipse(dot, center.X - 4 * k, center.Y - 4 * k, 8 * k, 8 * k);
    }

    /// <summary>Naam en een korte regel onder een markering.</summary>
    void DrawNames(Graphics g, PointF at, string name, string note)
    {
        float k = K;
        using var nameFont = Theme.Display(11f);
        using var noteFont = Theme.Font(8.5f);
        var nameSize = TextRenderer.MeasureText(g, name, nameFont);
        var noteSize = TextRenderer.MeasureText(g, note, noteFont);
        var maxW = (int)(150 * k);
        var y = (int)(at.Y + 8 * k);
        TextRenderer.DrawText(g, name, nameFont, new Rectangle((int)at.X - maxW / 2, y, maxW, nameSize.Height), Theme.Text,
            TextFormatFlags.HorizontalCenter | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
        TextRenderer.DrawText(g, note, noteFont, new Rectangle((int)at.X - maxW / 2, y + nameSize.Height, maxW, noteSize.Height),
            Color.FromArgb(0xC2, 0xCC, 0xC0), TextFormatFlags.HorizontalCenter | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
            _blur?.Dispose();
        base.Dispose(disposing);
    }
}

/// <summary>Carrousel de captures : une image, sa legende, des points ; change toutes les 5 s ou au clic.</summary>
sealed class Carousel : Painted
{
    readonly List<(Image Image, string Caption)> _items = new();
    readonly System.Windows.Forms.Timer _timer = new() { Interval = 5000 };
    int _index;
    public string Empty = "";

    public Carousel()
    {
        Cursor = Cursors.Hand;
        _timer.Tick += (_, _) => Next();
        _timer.Start();
        Click += (_, _) => Next();
    }

    public void Add(Image image, string caption)
    {
        _items.Add((image, caption));
        Invalidate();
    }

    void Next()
    {
        if (_items.Count > 1)
        {
            _index = (_index + 1) % _items.Count;
            Invalidate();
        }
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics;
        Theme.Smooth(g);
        g.Clear(Parent?.BackColor ?? Theme.Surface);
        var captionH = 54;
        var area = new RectangleF(0, 0, Width, Height - captionH);
        using var clip = Theme.Round(area, 10);
        if (_items.Count == 0)
        {
            using var b = new SolidBrush(Theme.Surface2);
            g.FillPath(b, clip);
            using var f = Theme.Font(9.5f);
            TextRenderer.DrawText(g, Empty, f, Rectangle.Round(area), Theme.Muted,
                TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.WordBreak);
            return;
        }
        var (img, caption) = _items[_index % _items.Count];
        // Remplissage « couverture » de la zone.
        var scale = Math.Max(area.Width / img.Width, area.Height / img.Height);
        var w = img.Width * scale;
        var h = img.Height * scale;
        var state = g.Save();
        g.SetClip(clip);
        g.DrawImage(img, new RectangleF((area.Width - w) / 2, (area.Height - h) / 2, w, h));
        g.Restore(state);
        using (var pen = new Pen(Color.FromArgb(40, 255, 255, 255)))
            g.DrawPath(pen, clip);

        using var capFont = Theme.Font(10f, semibold: true);
        TextRenderer.DrawText(g, caption, capFont, new Rectangle(2, (int)area.Bottom + 8, Width - 4, 22), Theme.Text,
            TextFormatFlags.EndEllipsis);
        var dot = 7f;
        var gap = 6f;
        var x = 4f;
        for (int i = 0; i < _items.Count; i++)
        {
            using var b = new SolidBrush(i == _index % _items.Count ? Theme.Accent : Theme.Border);
            var dw = i == _index % _items.Count ? dot * 2.4f : dot;
            using var p = Theme.Round(new RectangleF(x, area.Bottom + 36, dw, dot), dot / 2);
            g.FillPath(b, p);
            x += dw + gap;
        }
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
        {
            _timer.Dispose();
            foreach (var (image, _) in _items)
                image.Dispose();
        }
        base.Dispose(disposing);
    }
}

/// <summary>
/// Donkere keuzelijst, helemaal zelf getekend, ook het uitklapmenu (de systeemlijst was licht omrand, smaller dan het
/// veld en zag er anders uit dan de rest). Dicht: zoals InputBox (Surface2, ronde rand, chevron). Open: een eigen
/// paneel in dezelfde stijl, met zweefkleur, vinkje bij de keuze en een dun schuifbalkje bij veel regels.
/// Een element kan een eigen kleur en een scheidingslijn erboven hebben (IColoredItem). Bediening: klik, of met het
/// toetsenbord pijltjes (kiezen), F4 / Alt+pijl / spatie / Enter (openen), Esc (dicht).
/// </summary>
sealed class DarkCombo : Painted
{
    public interface IColoredItem
    {
        Color? Color { get; }
        /// <summary>Dunne lijn boven dit element in de open lijst (bv. boven « Nieuw profiel maken… »).</summary>
        bool SeparatorAbove => false;
    }

    /// <summary>Elementen; leegmaken of verwijderen houdt de keuze kloppend.</summary>
    public sealed class ItemList : System.Collections.ObjectModel.Collection<object>
    {
        readonly DarkCombo _owner;
        internal ItemList(DarkCombo owner) { _owner = owner; }
        protected override void ClearItems() { base.ClearItems(); _owner._selected = -1; _owner.Changed(); }
        protected override void InsertItem(int index, object item)
        {
            base.InsertItem(index, item);
            if (_owner._selected >= index) _owner._selected++;
            _owner.Changed();
        }
        protected override void RemoveItem(int index)
        {
            base.RemoveItem(index);
            if (_owner._selected == index) _owner._selected = -1;
            else if (_owner._selected > index) _owner._selected--;
            _owner.Changed();
        }
        protected override void SetItem(int index, object item) { base.SetItem(index, item); _owner.Changed(); }
    }

    public readonly ItemList Items;
    public event EventHandler SelectedIndexChanged;
    /// <summary>Hoogte van een regel in de open lijst (in pixels, al geschaald).</summary>
    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    public int ItemHeight { get; set; } = 30;
    /// <summary>Minimale breedte van de open lijst; nooit smaller dan het veld.</summary>
    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    public int DropDownWidth { get; set; }
    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    public int MaxDropDownItems { get; set; } = 8;

    int _selected = -1, _updating;
    bool _hover, _renderOpen;
    Popup _popup;
    long _closedAt;
    readonly Tint _fill, _edge, _ink;
    readonly Glide _arrow;

    public DarkCombo()
    {
        (_fill, _edge, _ink, _arrow) = (new(this), new(this), new(this), new(this, Anim.PageMs));
        Items = new ItemList(this);
        SetStyle(ControlStyles.Selectable | ControlStyles.StandardClick, true);
        TabStop = true;
        Font = Theme.Font(10.5f);
        ForeColor = Theme.Text;
        Cursor = Cursors.Hand;
        AccessibleRole = AccessibleRole.ComboBox;
    }

    float K => Theme.Scale(this);

    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    public int SelectedIndex
    {
        get => _selected;
        set
        {
            if (value < -1 || value >= Items.Count)
                throw new ArgumentOutOfRangeException(nameof(value));
            if (value == _selected)
                return;
            _selected = value;
            AccessibleName = SelectedItem?.ToString();
            Invalidate();
            SelectedIndexChanged?.Invoke(this, EventArgs.Empty);
        }
    }

    public object SelectedItem => _selected >= 0 && _selected < Items.Count ? Items[_selected] : null;

    public bool DroppedDown => _popup is { Visible: true };

    public void BeginUpdate() => _updating++;

    public void EndUpdate()
    {
        _updating = Math.Max(0, _updating - 1);
        Changed();
    }

    void Changed()
    {
        if (_updating == 0)
            Invalidate();
    }

    internal static Color ItemColor(object item) => (item as IColoredItem)?.Color ?? Theme.Text;

    // ---- Dicht veld ----

    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics;
        Theme.Smooth(g);
        g.Clear(Parent?.BackColor ?? Theme.Surface);
        float k = K;
        bool open = DroppedDown || _renderOpen;
        using (var path = Theme.Round(new RectangleF(0.5f, 0.5f, Width - 1.5f, Height - 1.5f), 8))
        {
            using (var b = new SolidBrush(_fill.To(_hover && !open ? Color.FromArgb(0x29, 0x35, 0x2E) : Theme.Surface2)))
                g.FillPath(b, path);
            var edge = open || Focused ? Theme.Sheikah : _hover ? Color.FromArgb(0x4A, 0x58, 0x4F) : Theme.Border;
            using var pen = new Pen(_edge.To(edge), open || Focused ? 1.6f : 1f);
            g.DrawPath(pen, path);
        }
        var chevronW = (int)(30 * k);
        var item = SelectedItem;
        if (item != null)
        {
            var r = new Rectangle(12, 0, Width - 12 - chevronW, Height);
            TextRenderer.DrawText(g, item.ToString(), Font, r, Enabled ? ItemColor(item) : Theme.Muted,
                TextFormatFlags.VerticalCenter | TextFormatFlags.Left | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
        }
        // Chevron: omlaag, open omhoog.
        float cx = Width - chevronW / 2f - 2 * k, cy = Height / 2f, a = 4.5f * k, b2 = _arrow.To(open ? -1 : 1) * 2.4f * k;
        using var chevron = new Pen(_ink.To(open ? Theme.Sheikah : Theme.Muted), 1.7f * k) { StartCap = LineCap.Round, EndCap = LineCap.Round, LineJoin = LineJoin.Round };
        g.DrawLines(chevron, new[] { new PointF(cx - a, cy - b2), new PointF(cx, cy + b2), new PointF(cx + a, cy - b2) });
    }

    protected override void OnMouseEnter(EventArgs e) { _hover = true; Invalidate(); base.OnMouseEnter(e); }
    protected override void OnMouseLeave(EventArgs e) { _hover = false; Invalidate(); base.OnMouseLeave(e); }
    protected override void OnGotFocus(EventArgs e) { base.OnGotFocus(e); Invalidate(); }
    protected override void OnLostFocus(EventArgs e) { base.OnLostFocus(e); Invalidate(); }
    protected override void OnEnabledChanged(EventArgs e) { base.OnEnabledChanged(e); Invalidate(); }

    protected override void OnMouseDown(MouseEventArgs e)
    {
        base.OnMouseDown(e);
        if (e.Button != MouseButtons.Left)
            return;
        Focus();
        // Deze klik sloot de lijst net (klik buiten het paneel, op het veld zelf): niet meteen weer openen.
        if (Environment.TickCount64 - _closedAt < 200)
            return;
        if (DroppedDown)
            _popup.Close();
        else
            Open();
    }

    protected override bool IsInputKey(Keys keyData) =>
        (keyData & Keys.KeyCode) is Keys.Up or Keys.Down or Keys.Home or Keys.End or Keys.F4 || base.IsInputKey(keyData);

    protected override void OnKeyDown(KeyEventArgs e)
    {
        base.OnKeyDown(e);
        if (e.KeyCode == Keys.F4 || (e.Alt && e.KeyCode is Keys.Down or Keys.Up) || e.KeyCode == Keys.Space || e.KeyCode == Keys.Enter && !e.Alt)
        {
            Open();
            e.Handled = e.SuppressKeyPress = true;
        }
        else if (Items.Count > 0 && e.KeyCode is Keys.Up or Keys.Down or Keys.Home or Keys.End)
        {
            // Alleen openklappen, niet meteen kiezen: een losse pijltoets mag nooit ongemerkt een ander profiel
            // (en dus andere saves) kiezen. Kiezen gaat met Enter of een klik.
            Open();
            e.Handled = e.SuppressKeyPress = true;
        }
    }

    /// <summary>De lijst openklappen onder het veld (boven als er onder geen plaats is; dat regelt ToolStripDropDown).</summary>
    public void Open()
    {
        if (DroppedDown || Items.Count == 0 || !Enabled)
            return;
        _popup?.Dispose();
        _popup = new Popup(this);
        _popup.Closed += (_, _) =>
        {
            _closedAt = Environment.TickCount64;
            Invalidate();
        };
        _popup.Show(this, new Point(0, Height + (int)(4 * K)));
        Invalidate();
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
            _popup?.Dispose();
        base.Dispose(disposing);
    }

    /// <summary>Test (--render-test): de open lijst als los besturingselement, plus het veld in de open stand.</summary>
    internal Control CreateListForTest(bool open)
    {
        _renderOpen = open;
        Invalidate();
        if (!open)
            return null;
        var list = new DropList(this, null);
        list.Size = list.PreferredListSize();
        return list;
    }

    void Choose(int index)
    {
        _popup?.Close();
        if (index >= 0 && index < Items.Count)
            SelectedIndex = index;
        Focus();
    }

    // ---- Open lijst ----

    /// <summary>Het zwevende paneel (ToolStripDropDown sluit vanzelf bij een klik ernaast of bij Esc).</summary>
    sealed class Popup : ToolStripDropDown
    {
        readonly DropList _list;

        public Popup(DarkCombo owner)
        {
            _list = new DropList(owner, this);
            var host = new ToolStripControlHost(_list) { Margin = Padding.Empty, Padding = Padding.Empty, AutoSize = false };
            Padding = Padding.Empty;
            AutoSize = false;
            BackColor = DropList.Back;
            DropShadowEnabled = true;
            var size = _list.PreferredListSize();
            host.Size = size;
            _list.Size = size;
            Size = size;
            Items.Add(host);
            Closing += (_, e) => { if (!e.Cancel) Anim.Leave(_list); };
            Opened += (_, _) =>
            {
                _list.Focus();
                if (Anim.On)
                    Anim.Appear(this);
            };
        }

        protected override void OnHandleCreated(EventArgs e)
        {
            base.OnHandleCreated(e);
            if (Anim.On)
                Anim.Alpha(Handle, Anim.Faint);
            // Windows 11: kleine ronde hoeken en een randkleur uit het thema (elders genegeerd: dan de eigen rand).
            try
            {
                int round = 3;
                DwmSetWindowAttribute(Handle, 33, ref round, sizeof(int));
                int border = ColorTranslator.ToWin32(Theme.Border);
                DwmSetWindowAttribute(Handle, 34, ref border, sizeof(int));
            }
            catch (Exception)
            {
                // Geen DWM: rechte hoeken.
            }
        }

        protected override bool ProcessDialogKey(Keys keyData) => _list.HandleKey(keyData) || base.ProcessDialogKey(keyData);

        [DllImport("dwmapi.dll")]
        static extern int DwmSetWindowAttribute(IntPtr hwnd, int attr, ref int value, int size);
    }

    sealed class DropList : Painted
    {
        public static readonly Color Back = Color.FromArgb(0x22, 0x2C, 0x27);
        static readonly Color Hot = Color.FromArgb(0x31, 0x3F, 0x37);
        readonly DarkCombo _owner;
        readonly ToolStripDropDown _popup;
        int _hot = -1, _top;
        readonly Glide _spot, _slide;   // het vlak onder de muis en de lijst zelf schuiven mee

        public DropList(DarkCombo owner, ToolStripDropDown popup)
        {
            (_spot, _slide) = (new(this, 90), new(this));
            _owner = owner;
            _popup = popup;
            SetStyle(ControlStyles.Selectable, true);
            Font = owner.Font;
            Cursor = Cursors.Hand;
            _hot = owner._selected;
            EnsureVisible(_hot);
        }

        float K => Theme.Scale(_owner);
        int Pad => (int)Math.Round(5 * K);
        int Count => _owner.Items.Count;
        int Rows => Math.Max(1, Math.Min(Count, _owner.MaxDropDownItems));
        bool Scrolls => Count > Rows;

        public Size PreferredListSize() =>
            new(Math.Max(_owner.Width, _owner.DropDownWidth), Rows * _owner.ItemHeight + 2 * Pad + 2);

        Rectangle RowRect(float index, float top) =>
            new(1 + Pad, 1 + Pad + (int)Math.Round((index - top) * _owner.ItemHeight), Width - 2 - 2 * Pad - (Scrolls ? (int)(8 * K) : 0), _owner.ItemHeight);

        int IndexAt(Point p)
        {
            if (p.Y < 1 + Pad || p.Y >= Height - 1 - Pad)
                return -1;
            int i = _top + (p.Y - 1 - Pad) / _owner.ItemHeight;
            return i >= 0 && i < Count ? i : -1;
        }

        void EnsureVisible(int index)
        {
            if (index < 0)
                return;
            if (index < _top)
                _top = index;
            else if (index >= _top + Rows)
                _top = index - Rows + 1;
            _top = Math.Clamp(_top, 0, Math.Max(0, Count - Rows));
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            Theme.Smooth(g);
            g.Clear(Back);
            float k = K;
            using var check = new Pen(Theme.Sheikah, 1.8f * k) { StartCap = LineCap.Round, EndCap = LineCap.Round, LineJoin = LineJoin.Round };
            using var line = new Pen(Theme.Border, 1f);
            var top = _slide.To(_top);
            if (Scrolls)
                g.SetClip(new Rectangle(1, 1 + Pad, Width - 2, Rows * _owner.ItemHeight));
            if (_hot >= 0)
            {
                var r = RowRect(_spot.To(_hot), top);
                using var path = Theme.Round(new RectangleF(r.X + 0.5f, r.Y + 2.5f * k, r.Width - 1, r.Height - 5 * k), 6 * k);
                using var b = new SolidBrush(Hot);
                g.FillPath(b, path);
            }
            for (int i = (int)top; i < Math.Min(Count, (int)Math.Ceiling(top) + Rows); i++)
            {
                var r = RowRect(i, top);
                var item = _owner.Items[i];
                if ((item as IColoredItem)?.SeparatorAbove == true && i > top)
                    g.DrawLine(line, r.X + 6 * k, r.Y + 0.5f, r.Right - 6 * k, r.Y + 0.5f);
                bool selected = i == _owner._selected;
                if (selected)
                {
                    // Kleine streep links en een vinkje rechts: dit is de huidige keuze.
                    using var bar = new SolidBrush(Theme.Sheikah);
                    using var barPath = Theme.Round(new RectangleF(r.X + 2 * k, r.Y + r.Height * 0.3f, 3 * k, r.Height * 0.4f), 1.5f * k);
                    g.FillPath(bar, barPath);
                    float cx = r.Right - 16 * k, cy = r.Y + r.Height / 2f;
                    g.DrawLines(check, new[] { new PointF(cx - 5 * k, cy), new PointF(cx - 1.5f * k, cy + 3.5f * k), new PointF(cx + 5 * k, cy - 4 * k) });
                }
                var text = new Rectangle(r.X + (int)(12 * k), r.Y, r.Width - (int)(12 * k) - (int)(30 * k), r.Height);
                TextRenderer.DrawText(g, item?.ToString() ?? "", Font, text, ItemColor(item),
                    TextFormatFlags.VerticalCenter | TextFormatFlags.Left | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
            }
            g.ResetClip();
            if (Scrolls)
            {
                // Dun schuifbalkje rechts.
                float trackH = Height - 2 - 2 * Pad, thumbH = Math.Max(16 * k, trackH * Rows / Count);
                float y = 1 + Pad + (trackH - thumbH) * top / Math.Max(1, Count - Rows);
                using var thumb = Theme.Round(new RectangleF(Width - 1 - Pad - 4 * k, y, 4 * k, thumbH), 2 * k);
                using var b = new SolidBrush(Theme.Border);
                g.FillPath(b, thumb);
            }
            // Rand (op Windows 11 tekent DWM hem ook, met ronde hoeken).
            using var edge = new Pen(Theme.Border, 1f);
            g.DrawRectangle(edge, 0, 0, Width - 1, Height - 1);
        }

        protected override void OnMouseMove(MouseEventArgs e)
        {
            base.OnMouseMove(e);
            var i = IndexAt(e.Location);
            if (i >= 0 && i != _hot)
            {
                _hot = i;
                Invalidate();
            }
        }

        protected override void OnMouseClick(MouseEventArgs e)
        {
            base.OnMouseClick(e);
            var i = IndexAt(e.Location);
            if (e.Button == MouseButtons.Left && i >= 0)
                _owner.Choose(i);
        }

        protected override void OnMouseWheel(MouseEventArgs e)
        {
            base.OnMouseWheel(e);
            if (!Scrolls)
                return;
            _top = Math.Clamp(_top - Math.Sign(e.Delta), 0, Count - Rows);
            Invalidate();
        }

        protected override bool IsInputKey(Keys keyData) =>
            (keyData & Keys.KeyCode) is Keys.Up or Keys.Down or Keys.Home or Keys.End or Keys.PageUp or Keys.PageDown or Keys.Enter or Keys.Space or Keys.Escape or Keys.Tab
            || base.IsInputKey(keyData);

        protected override void OnKeyDown(KeyEventArgs e)
        {
            base.OnKeyDown(e);
            if (HandleKey(e.KeyData))
                e.Handled = e.SuppressKeyPress = true;
        }

        /// <summary>Toetsen in de open lijst: pijltjes, Home/End, PgUp/PgDn, Enter/spatie kiezen, Esc/Tab/F4 dicht.</summary>
        public bool HandleKey(Keys keyData)
        {
            var key = keyData & Keys.KeyCode;
            int next = _hot < 0 ? Math.Max(0, _owner._selected) : _hot;
            switch (key)
            {
                case Keys.Up: next = Math.Max(0, next - 1); break;
                case Keys.Down: next = Math.Min(Count - 1, next + 1); break;
                case Keys.Home: next = 0; break;
                case Keys.End: next = Count - 1; break;
                case Keys.PageUp: next = Math.Max(0, next - Rows); break;
                case Keys.PageDown: next = Math.Min(Count - 1, next + Rows); break;
                case Keys.Enter:
                case Keys.Space:
                    _owner.Choose(_hot);
                    return true;
                case Keys.Escape:
                case Keys.Tab:
                case Keys.F4:
                    _popup?.Close();
                    _owner.Focus();
                    return true;
                default:
                    return false;
            }
            _hot = next;
            EnsureVisible(_hot);
            Invalidate();
            return true;
        }
    }
}

/// <summary>Vinkje met tekst. Dat van Windows heeft op donker altijd een gevuld vak, ook als het uit staat.</summary>
sealed class Tick : CheckBox
{
    public Tick()
    {
        SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer, true);
        (AutoSize, Cursor, ForeColor) = (true, Cursors.Hand, Theme.Text);
    }

    int Box => (int)Math.Round(16 * Theme.Scale(this));
    int Gap => (int)Math.Round(7 * Theme.Scale(this));

    public override Size GetPreferredSize(Size proposed)
    {
        var text = TextRenderer.MeasureText(Text, Font);
        return new Size(Box + 2 + Gap + text.Width, Math.Max(text.Height, Box) + 4);
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics;
        g.Clear(BackColor);
        g.SmoothingMode = SmoothingMode.AntiAlias;
        float k = Theme.Scale(this);
        var box = new RectangleF(1, (Height - Box) / 2f, Box, Box);
        using (var shape = Theme.Round(box, 4 * k))
        using (var fill = new SolidBrush(Checked ? Theme.Ok : Theme.Surface2))
        using (var edge = new Pen(Focused && ShowFocusCues ? Theme.Sheikah : Checked ? Theme.Ok : Theme.Muted, 1.4f * k))
        {
            g.FillPath(fill, shape);
            g.DrawPath(edge, shape);
        }
        if (Checked)
        {
            using var pen = new Pen(Theme.Bg, 2f * k) { StartCap = LineCap.Round, EndCap = LineCap.Round, LineJoin = LineJoin.Round };
            g.DrawLines(pen, new[] { new PointF(box.X + box.Width * 0.24f, box.Y + box.Height * 0.52f), new PointF(box.X + box.Width * 0.43f, box.Y + box.Height * 0.71f), new PointF(box.X + box.Width * 0.77f, box.Y + box.Height * 0.31f) });
        }
        TextRenderer.DrawText(g, Text, Font, new Rectangle(Box + 2 + Gap, 0, Width - Box - 2 - Gap, Height), Enabled ? ForeColor : Theme.Muted, TextFormatFlags.VerticalCenter | TextFormatFlags.Left);
    }
}

/// <summary>Groot, duidelijk vinkje als knop: groot vakje met vinkje en tekst met AAN/UIT.</summary>
sealed class BigCheck : CheckBox
{
    bool _hover;
    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    public string Label { get; set; } = "";

    bool _locked;
    /// <summary>Kan hier niet: grijs, doorgestreept en niet aan te klikken. Niet Enabled = false, want dan is er ook geen uitleg bij de muis.</summary>
    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    public bool Locked
    {
        get => _locked;
        set
        {
            _locked = value;
            AutoCheck = TabStop = !value;
            Cursor = value ? Cursors.Default : Cursors.Hand;
            AccessibleDescription = value ? L.T("kan hier niet", "not possible here") : null;
            Invalidate();
        }
    }
    internal void ClickForTest() => OnClick(EventArgs.Empty);

    readonly Tint _fill, _edge, _ink;
    readonly Glide _on;

    public BigCheck()
    {
        (_fill, _edge, _ink, _on) = (new(this), new(this), new(this), new(this));
        SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer
            | ControlStyles.ResizeRedraw | ControlStyles.SupportsTransparentBackColor, true);
        AutoSize = false;
        Cursor = Cursors.Hand;
        Font = Theme.Font(11f, semibold: true);
        CheckedChanged += (_, _) => Invalidate();
    }

    float Scale => Theme.Scale(this);
    static string On => L.T("AAN", "ON");
    static string Off => L.T("UIT", "OFF");
    string Full => $"{Label}:  {(Checked ? On : Off)}";

    public Size Measure()
    {
        // Breed genoeg voor de langste van de twee (AAN/UIT, ON/OFF).
        var longest = On.Length >= Off.Length ? On : Off;
        var t = TextRenderer.MeasureText($"{Label}:  {longest}", Font);
        return new Size((int)(t.Width + 56 * Scale), (int)(36 * Scale));
    }

    protected override void OnMouseEnter(EventArgs e) { _hover = true; Invalidate(); base.OnMouseEnter(e); }
    protected override void OnMouseLeave(EventArgs e) { _hover = false; Invalidate(); base.OnMouseLeave(e); }

    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics;
        g.SmoothingMode = SmoothingMode.AntiAlias;
        g.Clear(Parent?.BackColor ?? Theme.Surface);
        float s = Scale;
        var on = Checked;
        var off = _locked ? Color.FromArgb(0x5C, 0x67, 0x5F) : Theme.Muted;
        var edge = on ? Theme.Ok : (_hover && !_locked ? Theme.Muted : Theme.Border);
        var pill = new RectangleF(0.5f, 0.5f, Width - 1.5f, Height - 1.5f);
        using (var path = Theme.Round(pill, 9 * s))
        using (var fill = new SolidBrush(_fill.To(on ? Color.FromArgb(28, 52, 38) : Theme.Surface2)))
        using (var pen = new Pen(_edge.To(edge), 1.5f * s))
        {
            g.FillPath(fill, path);
            g.DrawPath(pen, path);
        }
        float box = 22 * s, bx = 10 * s, by = (Height - box) / 2f;
        var br = new RectangleF(bx, by, box, box);
        using (var path = Theme.Round(br, 5 * s))
        {
            var full = _on.To(on ? 1 : 0);
            if (full < 1)
            {
                using var pen = new Pen(off, 2f * s);
                g.DrawPath(pen, path);
            }
            if (full > 0)
            {
                using var f = new SolidBrush(Color.FromArgb((int)(255 * full), Theme.Ok));
                g.FillPath(f, path);
                using var tick = new Pen(Color.FromArgb((int)(255 * full), Theme.Bg), 3f * s) { StartCap = LineCap.Round, EndCap = LineCap.Round, LineJoin = LineJoin.Round };
                g.DrawLines(tick, new[]
                {
                    new PointF(bx + 5 * s, by + 11.5f * s),
                    new PointF(bx + 9.5f * s, by + 16 * s),
                    new PointF(bx + 17 * s, by + 6.5f * s),
                });
            }
        }
        var textRect = new Rectangle((int)(bx + box + 10 * s), 0, Width - (int)(bx + box + 10 * s), Height);
        TextRenderer.DrawText(g, _locked ? Label : Full, Font, textRect, _ink.To(on ? Theme.Text : off),
            TextFormatFlags.VerticalCenter | TextFormatFlags.Left | TextFormatFlags.NoPadding);
        if (_locked)
        {
            using var strike = new Pen(off, 1.5f * s);
            var end = textRect.X + TextRenderer.MeasureText(g, Label, Font, Size.Empty, TextFormatFlags.NoPadding).Width;
            g.DrawLine(strike, bx - 1 * s, Height / 2f + s, end + 3 * s, Height / 2f + s);
        }
        if (Focused && ShowFocusCues)
            ControlPaint.DrawFocusRectangle(g, Rectangle.Inflate(textRect, -2, -6));
    }
}
