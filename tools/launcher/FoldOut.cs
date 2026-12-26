using System.ComponentModel;

namespace BotwCoopLauncher;

/// <summary>
/// Uitklapdeel onder een regel van de instellingen: een klik op de knop van die regel schuift de inhoud eronder naar buiten en
/// wat er lager staat schuift mee. Past het niet, dan kan de pagina scrollen (<see cref="ScrollArea"/>).
/// Gebruik: eerst de regel met de knop op de pagina zetten, dan new FoldOut(page, knop, inhoud, S). De inhoud bepaalt zelf zijn
/// hoogte; verandert die, dan schuift het deel mee. Toetsen: Enter of spatie op de knop, Tab erin, Esc klapt weer in.
/// </summary>
sealed class FoldOut : Panel
{
    public const int DurationMs = 180;

    readonly Panel _page;
    FlatButton _button;
    readonly List<(FlatButton Button, string Closed)> _buttons = [];
    readonly Control _content, _under;
    readonly Func<int, int> S;
    Anim.Move _move;
    int _from, _to;
    ScrollArea _area;

    /// <summary>Uitgeklapt, of bezig met uitklappen.</summary>
    public bool Open { get; private set; }

    /// <summary>Net voor het uitklappen: de inhoud kan zich bijwerken.</summary>
    public event Action Opening;
    /// <summary>Net voor het inklappen.</summary>
    public event Action Closing;
    /// <summary>Helemaal dicht.</summary>
    public event Action Closed;

    /// <param name="under">Waar het onder uitklapt, als dat niet de knop zelf is (die staat dan in een vak op de pagina).</param>
    public FoldOut(Panel page, FlatButton button, Control content, Func<int, int> scale, Control under = null)
    {
        _under = under ?? button;
        (_page, _button, _content, S) = (page, button, content, scale);
        BackColor = page.BackColor;
        Visible = false;
        TabStop = false;
        // Direct na de knop met Tab, ook als er later nog regels onder komen.
        TabIndex = button.TabIndex;
        SetBounds(S(14), _under.Bottom + S(under == null ? 10 : 8), _under.Right - S(14), 0);
        content.SetBounds(0, 0, Width, content.Height);
        Controls.Add(content);
        page.Controls.Add(this);
        content.SizeChanged += (_, _) => { if (Open && !_fitting && _to != _content.Height) MoveTo(_content.Height, Animated); };
        Also(button);
        ShowState();
    }

    /// <summary>De knop waar het deel nu bij hoort.</summary>
    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    public FlatButton Button => _button;
    /// <summary>Het deel staat open en hoort nu bij een andere knop: tijd voor andere inhoud.</summary>
    public event Action Switched;

    /// <summary>Nog een knop voor hetzelfde deel. Staat het open bij de ene en klik je op de andere, dan wisselt alleen de inhoud.</summary>
    public void Also(FlatButton button)
    {
        _buttons.Add((button, button.Text));
        // De knop is even uit (installeren, starten): dan de inhoud ook.
        button.EnabledChanged += (_, _) => _content.Enabled = _button.Enabled;
        button.Click += (_, _) =>
        {
            if (Open && button != _button)
                Use(button);
            else
            {
                _button = button;
                Toggle();
            }
        };
    }

    /// <summary>Het deel hoort voortaan bij deze knop.</summary>
    public void Use(FlatButton button)
    {
        if (button == _button)
            return;
        _button = button;
        ShowState();
        if (Open)
            Switched?.Invoke();
    }

    bool _fitting;

    /// <summary>De breedte van de pagina is veranderd; wat eronder staat schuift mee als de inhoud hoger of lager wordt.</summary>
    public void Fit(int width)
    {
        _move?.Stop();
        _fitting = true;
        Width = width;
        _content.Width = width;
        MoveTo(Open ? _content.Height : 0, false);
        _fitting = false;
    }

    public void Set(bool open, bool animate)
    {
        if (open == Open)
            return;
        if (!open && ContainsFocus)
            _button.Focus();
        Open = open;
        if (!open)
            Closing?.Invoke();
        if (open)
        {
            _area ??= ScrollArea.Wrap(_page, S(60), S);
            Opening?.Invoke();
            Visible = true;
        }
        ShowState();
        MoveTo(open ? _content.Height : 0, animate);
    }

    /// <summary>Open wordt dicht en andersom, zoals een klik op de knop.</summary>
    public void Toggle() => Set(!Open, Animated);

    void ShowState()
    {
        foreach (var (button, closed) in _buttons)
        {
            var open = Open && button == _button;
            button.Unfolded = open;
            button.Text = open ? L.T("Inklappen", "Collapse") : closed;
            button.AccessibleDescription = open ? L.T("uitgeklapt", "expanded") : L.T("ingeklapt", "collapsed");
            button.Invalidate();
        }
    }

    void MoveTo(int height, bool animate)
    {
        (_from, _to) = (Height, height);
        _move?.Stop();
        if (animate)
            _move = Anim.Run(this, DurationMs, Frame);
        else
            Frame(1);
    }

    /// <summary>De stand op een moment van de beweging (0 = begin, 1 = klaar): snel weg, zacht tot stilstand.</summary>
    internal void Frame(double at)
    {
        at = Math.Clamp(at, 0, 1);
        if (at >= 1)
            _move?.Stop();
        var height = _from + (int)Math.Round((_to - _from) * Anim.Ease(at));
        var delta = height - Height;
        if (delta != 0)
        {
            var below = Parent.Controls.Cast<Control>().Where(c => c != this && c.Top >= Top).ToList();
            Parent.SuspendLayout();
            foreach (var c in below)
                c.Top += delta;
            Height = height;
            Parent.ResumeLayout(false);
        }
        if (at >= 1 && !Open && Visible)
        {
            Visible = false;
            Closed?.Invoke();
        }
        _area?.Fit();
        if (Open && delta > 0 && !_fitting)
            _area?.Bring((_button.Parent == Parent ? _button.Top : _button.Parent.Top + _button.Top) - S(_under == _button ? 12 : 8), Bottom);   // zoveel mogelijk in beeld, de knop blijft zichtbaar
        if (_move is { Running: true })
            _area?.Update();
    }

    /// <summary>Esc klapt in en zet je terug op de knop.</summary>
    protected override bool ProcessDialogKey(Keys keyData)
    {
        if (keyData != Keys.Escape || !Open)
            return base.ProcessDialogKey(keyData);
        _button.Focus();
        Set(false, Animated);
        return true;
    }

    /// <summary>Alleen bewegen als het te zien is en Windows-animaties aan staan (Instellingen, Toegankelijkheid).</summary>
    bool Animated => _button.Visible && _button.IsHandleCreated && Anim.On;

    protected override void Dispose(bool disposing)
    {
        if (disposing)
            _move?.Stop();
        base.Dispose(disposing);
    }
}

/// <summary>
/// Een deel van een pagina dat kan scrollen, met een dunne balk in de kleuren van de launcher (de gewone balk is licht en breed).
/// Muiswiel, slepen aan de balk, en met Tab komt het gekozen veld vanzelf in beeld. Past alles, dan is er geen balk.
/// </summary>
sealed class ScrollArea : Panel
{
    readonly Panel _inside;
    readonly Bar _bar;
    readonly Func<int, int> S;
    int _offset, _goal;
    Anim.Move _move;

    ScrollArea(Panel page, int top, Func<int, int> scale)
    {
        S = scale;
        BackColor = page.BackColor;
        TabStop = false;
        SetBounds(0, top, page.Width, page.Height - top);
        _inside = new Panel { BackColor = page.BackColor, TabStop = false };
        _inside.SetBounds(0, 0, Width - S(15), Height);
        _bar = new Bar(this) { BackColor = page.BackColor, Visible = false };
        _bar.SetBounds(Width - S(15), S(2), S(10), Height - S(4));
        Controls.Add(_bar);
        Controls.Add(_inside);
    }

    /// <summary>De pagina is groter of kleiner geworden, of heeft een andere schaal. De inhoud zelf zet de pagina goed.</summary>
    public void Fit(Rectangle bounds)
    {
        _move?.Stop();
        Bounds = bounds;
        _inside.Width = Width - S(15);
        _bar.SetBounds(Width - S(15), S(2), S(10), Height - S(4));
        Fit();
    }

    /// <summary>Wat erin scrolt.</summary>
    internal Panel Inside => _inside;

    /// <summary>Alles op deze pagina vanaf top laten scrollen (de titel blijft staan). Een pagina krijgt er hoogstens een.</summary>
    public static ScrollArea Wrap(Panel page, int top, Func<int, int> scale)
    {
        if (page.Controls.OfType<ScrollArea>().FirstOrDefault() is { } there)
            return there;
        var area = new ScrollArea(page, top, scale);
        var move = page.Controls.Cast<Control>().Where(c => c.Top >= top).ToArray();
        var focused = move.FirstOrDefault(c => c.Focused);
        page.SuspendLayout();
        page.Controls.Add(area);
        foreach (var c in move)
        {
            var index = c.TabIndex;
            c.Top -= top;
            area._inside.Controls.Add(c);
            c.TabIndex = index;
        }
        area.Follow(area._inside);
        page.ResumeLayout(false);
        area.Fit();
        focused?.Focus();   // verhuizen haalt de toetsen van de knop af waar je net op drukte
        return area;
    }

    /// <summary>Waar in de inhoud de bovenkant van het beeld staat.</summary>
    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    public int Offset
    {
        get => _offset;
        set
        {
            _move?.Stop();
            Put(value);
        }
    }

    int Within(int value) => Math.Clamp(value, 0, Math.Max(0, _inside.Height - Height));

    void Put(int value)
    {
        _offset = Within(value);
        _inside.Top = -_offset;
        _bar.Invalidate();
    }

    /// <summary>Er zacht heen schuiven. Nog een tik aan het wiel telt gewoon door vanaf waar hij naartoe ging.</summary>
    internal void SlideTo(int value)
    {
        _move?.Stop();
        _goal = Within(value);
        if (!Anim.On || !Visible || !IsHandleCreated)
        {
            Put(_goal);
            return;
        }
        int from = _offset;
        _move = Anim.Run(this, Anim.PageMs, at => Put(from + (int)Math.Round((_goal - from) * Anim.Ease(at))));
    }

    public int ContentHeight => _inside.Height;
    public bool Scrolls => _inside.Height > Height;

    /// <summary>Na een verandering van de inhoud: hoogte en balk bijwerken.</summary>
    public void Fit()
    {
        var bottom = 0;
        foreach (Control c in _inside.Controls)
            bottom = Math.Max(bottom, c.Bottom);
        _inside.Height = bottom <= Height ? Height : bottom + S(8);
        _bar.Visible = Scrolls;
        Put(_offset);
    }

    /// <summary>Dit stuk van de inhoud in beeld brengen; past het niet, dan telt de bovenkant.</summary>
    public void Bring(int top, int bottom)
    {
        if (bottom > _offset + Height)
            Offset = Math.Min(bottom - Height, top);
        else if (top < _offset)
            Offset = top;
    }

    /// <summary>Krijgt dit de toetsen, dan komt het in beeld. Ook voor wat er later op de pagina bij komt.</summary>
    public void Follow(Control c)
    {
        c.GotFocus += (_, _) => See(c);
        foreach (Control child in c.Controls)
            Follow(child);
    }

    /// <summary>Zacht schuiven tot dit onderdeel in beeld is.</summary>
    public void See(Control c)
    {
        if (!Scrolls || !IsHandleCreated)
            return;
        var top = _inside.PointToClient(c.PointToScreen(Point.Empty)).Y;
        if (top < _offset || top + c.Height > _offset + Height)
            SlideTo(top < _offset ? top - S(24) : Math.Min(top + c.Height + S(24) - Height, top - S(24)));
    }

    protected override void OnMouseWheel(MouseEventArgs e)
    {
        if (!Scrolls)
        {
            base.OnMouseWheel(e);
            return;
        }
        SlideTo((_move is { Running: true } ? _goal : _offset) - e.Delta * S(66) / 120);
        if (e is HandledMouseEventArgs handled)
            handled.Handled = true;
    }

    sealed class Bar : Painted
    {
        readonly ScrollArea _area;
        bool _hover;
        int _grab = -1;
        readonly Tint _fill;
        readonly Glide _wide;

        public Bar(ScrollArea area)
        {
            (_area, _fill, _wide) = (area, new(this), new(this));
            SetStyle(ControlStyles.Selectable, false);
            TabStop = false;
            AccessibleRole = AccessibleRole.ScrollBar;
        }

        RectangleF Thumb()
        {
            var h = Math.Max(_area.S(28), Height * (float)_area.Height / _area._inside.Height);
            var range = Math.Max(1, _area._inside.Height - _area.Height);
            return new RectangleF(0, (Height - h) * _area._offset / range, Width, h);
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            Theme.Smooth(g);
            g.Clear(BackColor);
            var t = Thumb();
            var active = _hover || _grab >= 0;
            float w = _wide.To(_area.S(active ? 7 : 5));
            using var path = Theme.Round(new RectangleF((Width - w) / 2, t.Y, w, t.Height - 1), w / 2);
            using var fill = new SolidBrush(_fill.To(active ? Theme.Muted : Color.FromArgb(0x4A, 0x58, 0x4F)));
            g.FillPath(fill, path);
        }

        protected override void OnMouseEnter(EventArgs e) { _hover = true; Invalidate(); base.OnMouseEnter(e); }
        protected override void OnMouseLeave(EventArgs e) { _hover = false; Invalidate(); base.OnMouseLeave(e); }
        protected override void OnMouseUp(MouseEventArgs e) { _grab = -1; Invalidate(); base.OnMouseUp(e); }

        protected override void OnMouseDown(MouseEventArgs e)
        {
            base.OnMouseDown(e);
            if (e.Button != MouseButtons.Left)
                return;
            var t = Thumb();
            _grab = t.Contains(1, e.Y) ? e.Y - (int)t.Y : (int)t.Height / 2;
            Drag(e.Y);
        }

        protected override void OnMouseMove(MouseEventArgs e)
        {
            base.OnMouseMove(e);
            if (_grab >= 0)
                Drag(e.Y);
        }

        void Drag(int y) => _area.Offset = (int)((y - _grab) * (float)(_area._inside.Height - _area.Height) / Math.Max(1f, Height - Thumb().Height));
    }
}
