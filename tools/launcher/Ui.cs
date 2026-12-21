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

    public static Font Font(float size, FontStyle style = FontStyle.Regular, bool semibold = false) =>
        new(semibold ? "Segoe UI Semibold" : "Segoe UI", size, style, GraphicsUnit.Point);

    static readonly HashSet<string> Installed = new(
        new System.Drawing.Text.InstalledFontCollection().Families.Select(f => f.Name), StringComparer.OrdinalIgnoreCase);

    /// <summary>
    /// Wegwijzerletter voor titel en knoppen: Bahnschrift (standaard in Windows 10/11), anders Segoe UI.
    /// </summary>
    public static Font Display(float size, bool bold = true, bool condensed = false)
    {
        var name = "Bahnschrift" + (bold ? " SemiBold" : "") + (condensed ? " Condensed" : "");
        if (Installed.Contains(name))
            return new Font(name, size, FontStyle.Regular, GraphicsUnit.Point);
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
    bool _hover, _down;

    public FlatButton()
    {
        Cursor = Cursors.Hand;
        Font = Theme.Display(10.5f);
        TabStop = true;
    }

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
        // Aaneengesloten segment: de rechthoek loopt door voorbij de gedeelde rand, zodat daar geen ronde hoek komt.
        float extL = Join is Joins.Middle or Joins.Right ? Radius * 2 : 0;
        float extR = Join is Joins.Middle or Joins.Left ? Radius * 2 : 0;
        var r = new RectangleF(0.5f - extL, 0.5f, Width - 1.5f + extL + extR, Height - 1.5f);
        using var path = Theme.Round(r, Radius);
        if (fill != Color.Empty)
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
        if (Kind == Kinds.Segment && Selected)
        {
            using var mark = new SolidBrush(Enabled ? Theme.Sheikah : Color.FromArgb(90, Theme.Sheikah));
            g.FillRectangle(mark, Width * 0.5f - Width * 0.18f, Height - 4f, Width * 0.36f, 3f);
        }
        TextRenderer.DrawText(g, Text, Font, ClientRectangle, text,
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

    public InputBox()
    {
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

    bool _canReveal = true;

    /// <summary>Onwaar: geheim veld zonder oogje, de inhoud is nooit te zien (adres van de host).</summary>
    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    public bool CanReveal
    {
        get => _canReveal;
        set
        {
            _canReveal = value;
            if (_eye != null)
            {
                _eye.Revealed = false;
                _eye.Visible = value;
            }
            PerformLayout();
        }
    }

    protected override void OnLayout(LayoutEventArgs e)
    {
        base.OnLayout(e);
        var h = Box.PreferredHeight;
        var eyeW = _eye == null || !_canReveal ? 0 : Math.Max(28, Height - 8);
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
        using var pen = new Pen(Box.Focused ? Theme.Sheikah : Theme.Border, Box.Focused ? 1.6f : 1f);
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
    public event EventHandler RevealedChanged;

    public EyeToggle()
    {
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
        float k = DeviceDpi / 96f;
        var color = _revealed ? Theme.Sheikah : (_hover ? Theme.Text : Theme.Muted);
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
        if (!_revealed)
            g.DrawLine(pen, cx - w * 0.85f, cy + h * 1.2f, cx + w * 0.85f, cy - h * 1.2f);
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
        if (_value <= 0)
            return;
        var w = Math.Max(Height, Width * _value / 100f);
        using var fill = Theme.Round(new RectangleF(0, 0, w, Height), Height / 2f);
        using var lg = new LinearGradientBrush(new RectangleF(0, 0, Math.Max(1, w), Height), Theme.Sheikah, Theme.Accent, LinearGradientMode.Horizontal);
        g.FillPath(lg, fill);
    }
}

/// <summary>Pastille de couleur + texte (etat du mod).</summary>
sealed class StatusLine : Painted
{
    public Color Dot = Theme.Muted;

    public StatusLine() => Font = Theme.Font(10.5f, semibold: true);

    protected override void OnTextChanged(EventArgs e) { Invalidate(); base.OnTextChanged(e); }

    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics;
        Theme.Smooth(g);
        g.Clear(Parent?.BackColor ?? Theme.Bg);
        var d = Height * 0.36f;
        var y = (Height - d) / 2;
        using (var glow = new SolidBrush(Color.FromArgb(50, Dot)))
            g.FillEllipse(glow, 0, y - d * 0.35f, d * 1.7f, d * 1.7f);
        using (var b = new SolidBrush(Dot))
            g.FillEllipse(b, d * 0.35f, y, d, d);
        var r = new Rectangle((int)(d * 2.4f), 0, Width - (int)(d * 2.4f), Height);
        TextRenderer.DrawText(g, Text, Font, r, Theme.Text, TextFormatFlags.VerticalCenter | TextFormatFlags.EndEllipsis);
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

    /// <summary>Wie er op de route staan. Jij links (blauw), de ander rechts (oranje).</summary>
    public void SetRoute(RouteMode mode, string youName, string youNote, string otherName, string otherNote)
    {
        if (_mode == mode && _youName == youName && _youNote == youNote && _otherName == otherName && _otherNote == otherNote)
            return;
        (_mode, _youName, _youNote, _otherName, _otherNote) = (mode, youName, youNote, otherName, otherNote);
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

    float K => DeviceDpi / 96f;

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

        DrawPin(g, left, Theme.Sheikah, _youName, _youNote);
        DrawPin(g, right, Theme.Accent, _otherName, _otherNote);
    }

    static PointF Bezier(PointF a, PointF b, PointF c, PointF d, float t)
    {
        float u = 1 - t;
        return new PointF(
            u * u * u * a.X + 3 * u * u * t * b.X + 3 * u * t * t * c.X + t * t * t * d.X,
            u * u * u * a.Y + 3 * u * u * t * b.Y + 3 * u * t * t * c.Y + t * t * t * d.Y);
    }

    /// <summary>Kaartmarkering (druppel met punt op de plek), naam en een korte regel eronder.</summary>
    void DrawPin(Graphics g, PointF at, Color color, string name, string note)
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
/// Liste deroulante sombre (DropDownList dessinee par nos soins) : fond Surface2, bord arrondi comme
/// InputBox, chevron ; un element peut avoir sa propre couleur (IColoredItem).
/// </summary>
sealed class DarkCombo : ComboBox
{
    public interface IColoredItem
    {
        Color? Color { get; }
    }

    public DarkCombo()
    {
        DropDownStyle = ComboBoxStyle.DropDownList;
        DrawMode = DrawMode.OwnerDrawFixed;
        FlatStyle = FlatStyle.Flat;
        BackColor = Theme.Surface2;
        ForeColor = Theme.Text;
        Font = Theme.Font(10.5f);
        Cursor = Cursors.Hand;
    }

    protected override void OnDrawItem(DrawItemEventArgs e)
    {
        if (e.Index < 0)
            return;
        var g = e.Graphics;
        bool edit = (e.State & DrawItemState.ComboBoxEdit) != 0;
        bool hot = !edit && (e.State & DrawItemState.Selected) != 0;
        using (var bg = new SolidBrush(hot ? Color.FromArgb(0x2E, 0x3B, 0x33) : Theme.Surface2))
            g.FillRectangle(bg, e.Bounds);
        var item = Items[e.Index];
        var color = (item as IColoredItem)?.Color ?? Theme.Text;
        var r = new Rectangle(e.Bounds.X + (edit ? 8 : 10), e.Bounds.Y, e.Bounds.Width - (edit ? 8 : 10), e.Bounds.Height);
        TextRenderer.DrawText(g, item?.ToString() ?? "", Font, r, color,
            TextFormatFlags.VerticalCenter | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
    }

    protected override void OnSelectedIndexChanged(EventArgs e)
    {
        base.OnSelectedIndexChanged(e);
        Invalidate();
    }

    const int WM_PAINT = 0x0F, WM_PRINT = 0x317;

    protected override void WndProc(ref Message m)
    {
        base.WndProc(ref m);
        if (m.Msg == WM_PAINT)
        {
            using var g = Graphics.FromHwnd(Handle);
            PaintChrome(g);
        }
        else if (m.Msg == WM_PRINT && m.WParam != IntPtr.Zero)
        {
            using var g = Graphics.FromHdc(m.WParam);
            PaintChrome(g);
        }
    }

    /// <summary>Repeint le cadre et le bouton systeme : bord arrondi et chevron dans le theme.</summary>
    void PaintChrome(Graphics g)
    {
        Theme.Smooth(g);
        var w = Width;
        var h = Height;
        var arrowW = SystemInformation.VerticalScrollBarWidth + 4;
        // Cadre systeme et bouton : recouverts par le fond, coins hors de l'arrondi a la couleur du parent.
        using (var frame = new Pen(Theme.Surface2, 3))
            g.DrawRectangle(frame, 1, 1, w - 3, h - 3);
        using (var bg = new SolidBrush(Theme.Surface2))
            g.FillRectangle(bg, w - arrowW - 2, 2, arrowW, h - 4);
        using (var path = Theme.Round(new RectangleF(0.5f, 0.5f, w - 1.5f, h - 1.5f), 8))
        {
            using (var outside = new Region(new Rectangle(0, 0, w, h)))
            using (var parentBg = new SolidBrush(Parent?.BackColor ?? Theme.Surface))
            {
                outside.Exclude(path);
                g.FillRegion(parentBg, outside);
            }
            using var pen = new Pen(Focused || DroppedDown ? Theme.Sheikah : Theme.Border, Focused ? 1.6f : 1f);
            g.DrawPath(pen, path);
        }
        var cx = w - arrowW / 2f - 4;
        var cy = h / 2f;
        using var chevron = new Pen(Theme.Muted, 1.6f);
        g.DrawLines(chevron, new[] { new PointF(cx - 4, cy - 2), new PointF(cx, cy + 2), new PointF(cx + 4, cy - 2) });
    }

    protected override void OnGotFocus(EventArgs e) { base.OnGotFocus(e); Invalidate(); }
    protected override void OnLostFocus(EventArgs e) { base.OnLostFocus(e); Invalidate(); }
}

/// <summary>Groot, duidelijk vinkje als knop: groot vakje met vinkje en tekst met AAN/UIT.</summary>
sealed class BigCheck : CheckBox
{
    bool _hover;
    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    public string Label { get; set; } = "";

    public BigCheck()
    {
        SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer
            | ControlStyles.ResizeRedraw | ControlStyles.SupportsTransparentBackColor, true);
        AutoSize = false;
        Cursor = Cursors.Hand;
        Font = Theme.Font(11f, semibold: true);
        CheckedChanged += (_, _) => Invalidate();
    }

    float Scale => DeviceDpi / 96f;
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
        var edge = on ? Theme.Ok : (_hover ? Theme.Muted : Theme.Border);
        var pill = new RectangleF(0.5f, 0.5f, Width - 1.5f, Height - 1.5f);
        using (var path = Theme.Round(pill, 9 * s))
        using (var fill = new SolidBrush(on ? Color.FromArgb(28, 52, 38) : Theme.Surface2))
        using (var pen = new Pen(edge, 1.5f * s))
        {
            g.FillPath(fill, path);
            g.DrawPath(pen, path);
        }
        float box = 22 * s, bx = 10 * s, by = (Height - box) / 2f;
        var br = new RectangleF(bx, by, box, box);
        using (var path = Theme.Round(br, 5 * s))
        {
            if (on)
            {
                using var f = new SolidBrush(Theme.Ok);
                g.FillPath(f, path);
                using var tick = new Pen(Theme.Bg, 3f * s) { StartCap = LineCap.Round, EndCap = LineCap.Round, LineJoin = LineJoin.Round };
                g.DrawLines(tick, new[]
                {
                    new PointF(bx + 5 * s, by + 11.5f * s),
                    new PointF(bx + 9.5f * s, by + 16 * s),
                    new PointF(bx + 17 * s, by + 6.5f * s),
                });
            }
            else
            {
                using var pen = new Pen(Theme.Muted, 2f * s);
                g.DrawPath(pen, path);
            }
        }
        var textRect = new Rectangle((int)(bx + box + 10 * s), 0, Width - (int)(bx + box + 10 * s), Height);
        TextRenderer.DrawText(g, Full, Font, textRect, on ? Theme.Text : Theme.Muted,
            TextFormatFlags.VerticalCenter | TextFormatFlags.Left | TextFormatFlags.NoPadding);
        if (Focused && ShowFocusCues)
            ControlPaint.DrawFocusRectangle(g, Rectangle.Inflate(textRect, -2, -6));
    }
}
