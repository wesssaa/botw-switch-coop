using System.ComponentModel;

namespace BotwCoopLauncher;

/// <summary>
/// Instellingen, Samen spelen, « Je vriend in beeld »: klapt uit onder zijn regel (FoldOut) in plaats van een los venster.
/// Elke wijziging geldt en wordt bewaard zodra je hem maakt; er is geen knop Opslaan.
/// </summary>
sealed class PartnerHudPanel : Panel
{
    sealed class Line
    {
        public string Title, What;
        public Control Field;           // null: een kopje
        public Action Read;             // van de instellingen naar het veld
        public Func<bool> Shown;
        public Rectangle Area, TitleArea, WhatArea;
    }

    readonly Settings _s;
    readonly InputBox _mainNickname;
    readonly Func<int, int> S;
    readonly Action<string> _log;
    readonly List<Line> _lines = new();
    Font _head = Theme.Display(11.5f), _title = Theme.Font(10f, semibold: true), _what = Theme.Font(9f);
    // Slepen en typen: niet bij elke stap het bestand opnieuw schrijven.
    readonly System.Windows.Forms.Timer _later = new() { Interval = 300 };
    bool _reading;

    /// <summary>Maakt het deel onder de regel met deze knop.</summary>
    /// <param name="nickname">Het veld « Jouw naam » van het beginscherm: dezelfde instelling, dus die loopt gelijk.</param>
    public static FoldOut Attach(Panel page, FlatButton button, Settings settings, InputBox nickname, Func<int, int> scale, Action<string> log)
    {
        var panel = new PartnerHudPanel(settings, nickname, scale, log);
        var fold = new FoldOut(page, button, panel, scale);
        fold.Opening += panel.ReadSettings;
        // Na het starten van het spel kan er iets veranderd zijn (het startpakket geldt een keer).
        panel.EnabledChanged += (_, _) => { if (panel.Enabled && fold.Open) panel.ReadSettings(); };
        return fold;
    }

    PartnerHudPanel(Settings settings, InputBox nickname, Func<int, int> scale, Action<string> log)
    {
        (_s, _mainNickname, S, _log) = (settings, nickname, scale, log);
        SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer | ControlStyles.ResizeRedraw, true);
        BackColor = Theme.Bg;
        TabStop = false;
        _later.Tick += (_, _) => Save();

        Head(L.T("In het spel", "In the game"));
        Field(L.T("Jouw naam", "Your name"),
            L.T("Deze naam ziet je vriend. Dezelfde als op het beginscherm.", "Your friend sees this name. The same one as on the main screen."), 24,
            () => _mainNickname.Text, v => { _s.PlayerNickname = v.Trim(); if (_mainNickname.Text != v) _mainNickname.Text = v; });
        var ownName = _lines[^1];
        _mainNickname.Box.TextChanged += (_, _) => ownName.Read();
        Switch(L.T("Je vriend tonen in het spel", "Show your friend in the game"),
            L.T("Harten boven het hoofd en de naam in het pauzemenu.", "Hearts above the head and the name in the pause menu."),
            () => _s.PartnerHudInGame, v => _s.PartnerHudInGame = v);
        Switch(L.T("Je vriend op de kaart", "Your friend on the map"),
            L.T("Een pijl op de kaart en de minimap, of een bolletje aan de rand. Geldt alleen voor jou.", "An arrow on the map and minimap, or a dot at the edge. Only for you."),
            () => _s.PartnerIcon, v => _s.PartnerIcon = v);
        Switch(L.T("Teleporteren alleen met toestemming", "Teleport only with permission"),
            L.T("Je vriend moet eerst ja zeggen. Uit: je teleporteert meteen.", "Your friend must say yes first. Off: you teleport straight away."),
            () => _s.TpConsent, v => _s.TpConsent = v);
        var talk = new DarkCombo { ItemHeight = S(26) };
        talk.Items.Add(L.T("Ieder apart", "Each on their own"));
        talk.Items.Add(L.T("Uitnodiging om mee te luisteren", "Invitation to listen in"));
        talk.Items.Add(L.T("Automatisch gedeeld", "Shared automatically"));
        talk.SelectedIndexChanged += (_, _) => Change(() => _s.DialogueMode = talk.SelectedIndex);
        Add(L.T("Gesprekken met personages", "Conversations with characters"),
            L.T("Wat er gebeurt als een van jullie met iemand praat.", "What happens when one of you talks to someone."),
            talk, () => talk.SelectedIndex = Math.Clamp(_s.DialogueMode, 0, 2));

        Head(L.T("Los venstertje over het spel", "Separate window over the game"));
        Switch(L.T("Tonen tijdens het spel", "Show while playing"),
            L.T("Afstand, richting en harten van je vriend. Zet dit aan om de naam, grootte en plek te kiezen.", "Your friend's distance, direction and hearts. Turn this on to choose its name, size and place."),
            () => _s.EdenPartnerHud, v => { _s.EdenPartnerHud = v; Anim.Over(this, Arrange); });
        bool Window() => _s.EdenPartnerHud;
        Field(L.T("Naam van je vriend", "Your friend's name"),
            L.T("Leeg: de naam die je vriend zelf koos.", "Empty: the name your friend chose."), 32,
            () => _s.PartnerHudName ?? "", v => _s.PartnerHudName = v.Trim(), Window);
        Slide(L.T("Grootte", "Size"), L.T("100% is gewoon.", "100% is normal."), 70, 150, () => _s.PartnerHudScale, v => _s.PartnerHudScale = v, Window);
        Slide(L.T("Van links naar rechts", "From left to right"), L.T("0% is links, 100% is rechts.", "0% is left, 100% is right."), 0, 100, () => _s.PartnerHudX, v => _s.PartnerHudX = v, Window);
        Slide(L.T("Van boven naar onder", "From top to bottom"), L.T("0% is boven, 100% is onder.", "0% is the top, 100% is the bottom."), 0, 100, () => _s.PartnerHudY, v => _s.PartnerHudY = v, Window);
        Slide(L.T("Dekking", "Opacity"), L.T("Lager is meer doorzichtig.", "Lower is more see-through."), 40, 100, () => _s.PartnerHudOpacity, v => _s.PartnerHudOpacity = v, Window);

        Head(L.T("Ontwikkelaar", "Developer"), () => _s.DeveloperMode);
        Switch(L.T("Startpakket, één keer", "Starter kit, once"),
            L.T("De volgende keer Spelen krijg je bij het laden alle spullen, runen, 30 harten en 3 staminawielen. Dat verandert de save die je laadt voorgoed, ook een nieuw spel. Daarna gaat dit vanzelf uit.",
                "The next time you play you get all items, runes, 30 hearts and 3 stamina wheels when loading. This changes the save you load for good, also a new game. Afterwards it turns itself off."),
            () => _s.StarterKit, v => _s.StarterKit = v, () => _s.DeveloperMode);
        ReadSettings();
    }

    // ---- De regels ----

    void Head(string title, Func<bool> shown = null) => _lines.Add(new Line { Title = title, Shown = shown });

    void Add(string title, string what, Control field, Action read, Func<bool> shown = null)
    {
        var keys = field is InputBox input ? input.Box : field;
        keys.AccessibleName = title;
        keys.AccessibleDescription = what;
        keys.Leave += (_, _) => Flush();
        _lines.Add(new Line { Title = title, What = what, Field = field, Read = read, Shown = shown });
        Controls.Add(field);
    }

    void Switch(string title, string what, Func<bool> get, Action<bool> set, Func<bool> shown = null)
    {
        var box = new Toggle(S);
        box.CheckedChanged += (_, _) => Change(() => set(box.Checked));
        Add(title, what, box, () => box.Checked = get(), shown);
    }

    void Slide(string title, string what, int min, int max, Func<int> get, Action<int> set, Func<bool> shown)
    {
        var slider = new Slider(S, min, max);
        slider.ValueChanged += () => Change(() => set(slider.Value), later: true);
        Add(title, what, slider, () => slider.Value = get(), shown);
    }

    void Field(string title, string what, int max, Func<string> get, Action<string> set, Func<bool> shown = null)
    {
        var box = new InputBox { TabStop = false };   // het vakje erin krijgt de toetsen
        box.Box.MaxLength = max;
        box.Box.TextChanged += (_, _) => Change(() => set(box.Text), later: true);
        Add(title, what, box, () => { if (box.Text != get()) box.Text = get(); }, shown);
    }

    /// <summary>Alle velden zetten zoals de instellingen nu zijn.</summary>
    void ReadSettings()
    {
        _reading = true;
        try
        {
            foreach (var line in _lines)
                line.Read?.Invoke();
        }
        finally
        {
            _reading = false;
        }
        Arrange();
    }

    void Change(Action set, bool later = false)
    {
        if (_reading)
            return;
        set();
        if (!later)
            Save();
        else if (!_later.Enabled)
            _later.Start();
    }

    void Flush()
    {
        if (_later.Enabled)
            Save();
    }

    void Save()
    {
        _later.Stop();
        try
        {
            _s.Save();
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            _log(L.T("Instelling niet bewaard: ", "Setting not saved: ") + e.Message);
        }
    }

    // ---- Plaatsen en tekenen ----

    protected override void OnSizeChanged(EventArgs e)
    {
        base.OnSizeChanged(e);
        if (Width != _width)
            Arrange();
    }

    int _width;

    /// <summary>Alles is groter of kleiner geworden (Theme.Zoom).</summary>
    public void Rescale()
    {
        foreach (var old in new[] { _head, _title, _what })
            old.Dispose();
        (_head, _title, _what) = (Theme.Display(11.5f), Theme.Font(10f, semibold: true), Theme.Font(9f));
        foreach (var combo in Controls.OfType<DarkCombo>())
            combo.ItemHeight = S(26);
        Arrange();
    }

    void Arrange()
    {
        if (_lines.Count == 0 || Width < S(300))
            return;
        _width = Width;
        SuspendLayout();
        int pad = S(18), fieldW = S(270), y = S(14);
        var textW = Width - 2 * pad - fieldW - S(24);
        foreach (var line in _lines)
        {
            var shown = line.Shown?.Invoke() ?? true;
            if (line.Field != null)
                line.Field.Visible = shown;
            line.Area = Rectangle.Empty;
            if (!shown)
                continue;
            if (line.Field == null)
            {
                if (y > S(14))
                    y += S(14);
                line.Area = line.TitleArea = new Rectangle(pad, y, Width - 2 * pad, S(24));
                y += S(28);
                continue;
            }
            var whatH = TextRenderer.MeasureText(line.What, _what, new Size(textW, 0), TextFormatFlags.WordBreak | TextFormatFlags.NoPrefix | TextFormatFlags.NoPadding).Height;
            var h = S(30) + whatH + S(10);
            line.Area = new Rectangle(pad, y, Width - 2 * pad, h);
            line.TitleArea = new Rectangle(pad, y + S(8), textW, S(21));
            line.WhatArea = new Rectangle(pad, y + S(30), textW, whatH);
            var w = line.Field is Toggle ? S(100) : fieldW;
            line.Field.SetBounds(Width - pad - w, y + (h - S(34)) / 2, w, S(34));
            y += h;
        }
        ResumeLayout(false);
        // Slotregel, en onder het vlak de ruimte tot de volgende regel van de pagina.
        _noteTop = y + S(10);
        Height = _noteTop + S(20) + S(12) + S(14);
        Invalidate();
    }

    int _noteTop;

    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics;
        Theme.Smooth(g);
        g.Clear(Parent?.BackColor ?? Theme.Surface);
        using (var path = Theme.Round(new RectangleF(0.5f, 0.5f, Width - 1.5f, Height - S(14) - 1.5f), S(10)))
        using (var fill = new SolidBrush(BackColor))
        using (var edge = new Pen(Theme.Border))
        {
            g.FillPath(fill, path);
            g.DrawPath(edge, path);
        }
        using var rule = new Pen(Color.FromArgb(0x26, 0x31, 0x2B));
        const TextFormatFlags flags = TextFormatFlags.NoPrefix | TextFormatFlags.NoPadding;
        Line above = null;
        foreach (var line in _lines.Where(l => l.Area.Height > 0))
        {
            if (line.Field == null)
                TextRenderer.DrawText(g, line.Title, _head, line.TitleArea, Theme.Sheikah, flags | TextFormatFlags.VerticalCenter);
            else
            {
                if (above?.Field != null)
                    g.DrawLine(rule, line.Area.Left, line.Area.Top, line.Area.Right, line.Area.Top);
                TextRenderer.DrawText(g, line.Title, _title, line.TitleArea, Enabled ? Theme.Text : Theme.Muted, flags | TextFormatFlags.EndEllipsis);
                TextRenderer.DrawText(g, line.What, _what, line.WhatArea, Theme.Muted, flags | TextFormatFlags.WordBreak);
            }
            above = line;
        }
        TextRenderer.DrawText(g, L.T("Alles wordt meteen bewaard en telt vanaf de volgende keer Spelen.", "Everything is saved right away and counts from the next time you play."),
            _what, new Rectangle(S(18), _noteTop, Width - S(36), S(20)), Theme.Muted, flags | TextFormatFlags.VerticalCenter);
    }

    protected override void OnEnabledChanged(EventArgs e) { base.OnEnabledChanged(e); Invalidate(); }

    /// <summary>Klikken op de tekst telt ook voor de schakelaar ernaast.</summary>
    protected override void OnMouseClick(MouseEventArgs e)
    {
        base.OnMouseClick(e);
        if (e.Button != MouseButtons.Left || _lines.FirstOrDefault(l => l.Area.Contains(e.Location))?.Field is not Toggle toggle)
            return;
        toggle.Focus();
        toggle.Checked = !toggle.Checked;
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
        {
            Flush();   // venster dicht: wat je net koos nog bewaren
            _later.Dispose();
            _head.Dispose();
            _title.Dispose();
            _what.Dispose();
        }
        base.Dispose(disposing);
    }
}

/// <summary>Schuifschakelaar met Aan of Uit ernaast; spatie of Enter zet hem om.</summary>
sealed class Toggle : CheckBox
{
    readonly Func<int, int> S;
    bool _hover;
    readonly Tint _fill, _edge, _knob, _ink;
    readonly Glide _at;

    public Toggle(Func<int, int> scale)
    {
        (_fill, _edge, _knob, _ink, _at) = (new(this), new(this), new(this), new(this), new(this, Anim.PageMs));
        S = scale;
        SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer | ControlStyles.ResizeRedraw, true);
        AutoSize = false;
        Cursor = Cursors.Hand;
        Font = Theme.Font(9.5f, semibold: true);
    }

    protected override bool IsInputKey(Keys keyData) => keyData == Keys.Enter || base.IsInputKey(keyData);

    protected override void OnKeyDown(KeyEventArgs e)
    {
        base.OnKeyDown(e);
        if (e.KeyCode != Keys.Enter)
            return;
        Checked = !Checked;
        e.Handled = e.SuppressKeyPress = true;
    }

    protected override void OnCheckedChanged(EventArgs e) { base.OnCheckedChanged(e); Invalidate(); }
    protected override void OnMouseEnter(EventArgs e) { _hover = true; Invalidate(); base.OnMouseEnter(e); }
    protected override void OnMouseLeave(EventArgs e) { _hover = false; Invalidate(); base.OnMouseLeave(e); }

    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics;
        Theme.Smooth(g);
        g.Clear(Parent?.BackColor ?? Theme.Surface);
        float w = S(46), h = S(24), x = Width - w - S(4), y = (Height - h) / 2f;
        var alpha = Enabled ? 255 : 110;
        var grey = _hover ? Theme.Muted : Color.FromArgb(0x4A, 0x58, 0x4F);
        using (var path = Theme.Round(new RectangleF(x, y, w, h), h / 2))
        using (var fill = new SolidBrush(_fill.To(Color.FromArgb(alpha, Checked ? Theme.Sheikah : Theme.Surface2))))
        using (var edge = new Pen(_edge.To(Color.FromArgb(alpha, Checked ? Theme.Sheikah : grey))))
        {
            g.FillPath(fill, path);
            g.DrawPath(edge, path);
        }
        float d = h - S(8);
        using (var knob = new SolidBrush(_knob.To(Color.FromArgb(alpha, Checked ? Theme.Bg : Theme.Muted))))
            g.FillEllipse(knob, x + S(4) + (w - d - S(8)) * _at.To(Checked ? 1 : 0), y + S(4), d, d);
        TextRenderer.DrawText(g, Checked ? L.T("Aan", "On") : L.T("Uit", "Off"), Font, new Rectangle(0, 0, (int)x - S(9), Height),
            _ink.To(Checked && Enabled ? Theme.Text : Theme.Muted), TextFormatFlags.Right | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPadding);
        if (!Focused || !ShowFocusCues)
            return;
        using var focus = new Pen(Theme.Text, S(2) * 0.75f);
        using var ring = Theme.Round(new RectangleF(x - S(3), y - S(3), w + S(6), h + S(6)), h / 2 + S(3));
        g.DrawPath(focus, ring);
    }
}

/// <summary>Schuifregelaar in procenten: slepen of klikken, pijltjes 1, PgUp en PgDn 10, Home en End de uitersten.</summary>
sealed class Slider : Painted
{
    readonly Func<int, int> S;
    readonly int _min, _max;
    int _value;
    bool _hover, _drag;
    readonly Glide _size;

    public event Action ValueChanged;

    public Slider(Func<int, int> scale, int min, int max)
    {
        (S, _min, _max, _value, _size) = (scale, min, max, min, new(this));
        SetStyle(ControlStyles.Selectable, true);
        TabStop = true;
        Cursor = Cursors.Hand;
        Font = Theme.Font(9.5f, semibold: true);
        AccessibleRole = AccessibleRole.Slider;
    }

    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    public int Value
    {
        get => _value;
        set
        {
            value = Math.Clamp(value, _min, _max);
            if (value == _value)
                return;
            _value = value;
            Invalidate();
            if (IsHandleCreated)
                AccessibilityNotifyClients(AccessibleEvents.ValueChange, -1);
            ValueChanged?.Invoke();
        }
    }

    protected override AccessibleObject CreateAccessibilityInstance() => new Spoken(this);

    /// <summary>Een schermlezer noemt ook het getal.</summary>
    sealed class Spoken(Slider owner) : ControlAccessibleObject(owner)
    {
        public override string Value { get => owner.Value + "%"; set { } }
    }

    // Rechts is ruimte voor het getal.
    float TrackLeft => S(10);
    float TrackRight => Width - S(58);

    protected override bool IsInputKey(Keys keyData) =>
        keyData is Keys.Left or Keys.Right or Keys.Up or Keys.Down or Keys.Home or Keys.End or Keys.PageUp or Keys.PageDown || base.IsInputKey(keyData);

    protected override void OnKeyDown(KeyEventArgs e)
    {
        base.OnKeyDown(e);
        int? to = e.KeyData switch
        {
            Keys.Left or Keys.Down => _value - 1,
            Keys.Right or Keys.Up => _value + 1,
            Keys.PageDown => _value - 10,
            Keys.PageUp => _value + 10,
            Keys.Home => _min,
            Keys.End => _max,
            _ => null,
        };
        if (to is not { } value)
            return;
        Value = value;
        e.Handled = e.SuppressKeyPress = true;
    }

    protected override void OnMouseDown(MouseEventArgs e)
    {
        base.OnMouseDown(e);
        if (e.Button != MouseButtons.Left)
            return;
        Focus();
        _drag = true;
        To(e.X);
    }

    void To(int x) => Value = _min + (int)Math.Round((x - TrackLeft) * (_max - _min) / Math.Max(1f, TrackRight - TrackLeft));

    protected override void OnMouseMove(MouseEventArgs e) { base.OnMouseMove(e); if (_drag) To(e.X); }
    protected override void OnMouseUp(MouseEventArgs e) { base.OnMouseUp(e); _drag = false; Invalidate(); }
    protected override void OnMouseEnter(EventArgs e) { _hover = true; Invalidate(); base.OnMouseEnter(e); }
    protected override void OnMouseLeave(EventArgs e) { _hover = false; Invalidate(); base.OnMouseLeave(e); }
    protected override void OnGotFocus(EventArgs e) { base.OnGotFocus(e); Invalidate(); }
    protected override void OnLostFocus(EventArgs e) { base.OnLostFocus(e); _drag = false; Invalidate(); }
    protected override void OnEnabledChanged(EventArgs e) { base.OnEnabledChanged(e); Invalidate(); }

    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics;
        Theme.Smooth(g);
        var back = Parent?.BackColor ?? Theme.Surface;
        g.Clear(back);
        float mid = Height / 2f, thick = S(4), at = TrackLeft + (TrackRight - TrackLeft) * (_value - _min) / Math.Max(1, _max - _min);
        var color = Enabled ? Theme.Sheikah : Theme.Muted;
        using (var path = Theme.Round(new RectangleF(TrackLeft, mid - thick / 2, TrackRight - TrackLeft, thick), thick / 2))
        using (var fill = new SolidBrush(Theme.Border))
            g.FillPath(fill, path);
        using var brush = new SolidBrush(color);
        if (at - TrackLeft > thick)
        {
            using var path = Theme.Round(new RectangleF(TrackLeft, mid - thick / 2, at - TrackLeft, thick), thick / 2);
            g.FillPath(brush, path);
        }
        float r = _size.To(S(_hover || _drag ? 9 : 8));
        g.FillEllipse(brush, at - r, mid - r, 2 * r, 2 * r);
        if (Focused)
        {
            using var ring = new Pen(Theme.Text, S(2) * 0.75f);
            g.DrawEllipse(ring, at - r, mid - r, 2 * r, 2 * r);
        }
        TextRenderer.DrawText(g, _value + "%", Font, new Rectangle((int)TrackRight, 0, Width - (int)TrackRight - S(4), Height),
            Enabled ? Theme.Text : Theme.Muted, TextFormatFlags.Right | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPadding);
    }
}
