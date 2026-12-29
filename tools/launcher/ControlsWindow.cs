using System.ComponentModel;
using System.Drawing.Drawing2D;
using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>Gedeeld uiterlijk van de vensters over de besturing.</summary>
static class ControlsUi
{
    public static Form Dialog(string title, Func<int, int> S, int width, int height)
    {
        var form = new Form
        {
            Text = title, FormBorderStyle = FormBorderStyle.FixedDialog, StartPosition = FormStartPosition.CenterParent, MinimizeBox = false, MaximizeBox = false,
            ShowInTaskbar = false, BackColor = Theme.Bg, ForeColor = Theme.Text, Font = Theme.Font(10f), KeyPreview = true, ClientSize = new Size(S(width), S(height)),
        };
        Dress(form);
        return form;
    }

    public static void Dress(Form form)
    {
        _ = Reveal.Attach(form);   // donkere titelbalk, en in een keer in beeld
        form.KeyDown += (_, e) =>
        {
            if (e.KeyCode == Keys.Escape && !e.Handled)
                form.Close();
        };
    }

    public static Label Text(Control parent, string text, Font font, Color color, Rectangle where)
    {
        var label = new Label { Text = text, Font = font, ForeColor = color, BackColor = parent.BackColor, AutoSize = false, Bounds = where, UseMnemonic = false };
        parent.Controls.Add(label);
        return label;
    }

    public static FlatButton Button(Control parent, string text, FlatButton.Kinds kind, Rectangle where, Action click)
    {
        var button = new FlatButton { Text = text, Kind = kind, Bounds = where, AccessibleName = text };
        button.Click += (_, _) => click();
        parent.Controls.Add(button);
        return button;
    }

    /// <summary>Plaatje van een controller of toetsenbord, 34 x 24 logisch.</summary>
    public static void Icon(Graphics g, RectangleF r, bool keyboard, Color color)
    {
        float k = r.Width / 34;
        using var pen = new Pen(color, 1.8f * k) { LineJoin = LineJoin.Round, StartCap = LineCap.Round, EndCap = LineCap.Round };
        using var fill = new SolidBrush(color);
        PointF P(float x, float y) => new(r.X + x * k, r.Y + y * k);
        if (keyboard)
        {
            using var box = Theme.Round(new RectangleF(r.X + k, r.Y + 3 * k, 32 * k, 18 * k), 3 * k);
            g.DrawPath(pen, box);
            for (int row = 0; row < 2; row++)
                for (int i = 0; i < 6; i++)
                    g.FillRectangle(fill, r.X + (5 + i * 4.4f) * k, r.Y + (7 + row * 4) * k, 2.2f * k, 2.2f * k);
            g.DrawLine(pen, P(11, 17), P(23, 17));
            return;
        }
        // Dezelfde vorm als de grote tekening (ControlsGuide), zonder merk: met sticks, kruis en vier knoppen.
        const float x0 = 332, y0 = 100, wide = 536, high = 378;
        var s = Math.Min(r.Width / wide, r.Height / high);
        var before = g.Save();
        g.TranslateTransform(r.X + (r.Width - wide * s) / 2 - x0 * s, r.Y + (r.Height - high * s) / 2 - y0 * s);
        g.ScaleTransform(s, s);
        using (var line = new Pen(color, Math.Max(14, 1.5f / s)) { LineJoin = LineJoin.Round })
        using (var body = ControlsGuide.Picture.BodyPath())
        using (var shell = new SolidBrush(Color.FromArgb(46, color)))
        {
            g.FillPath(shell, body);
            g.DrawPath(line, body);
            void Dot(float x, float y, float size) => g.FillEllipse(fill, x - size, y - size, 2 * size, 2 * size);
            Dot(456, 208, 34);
            Dot(660, 292, 34);
            foreach (var (x, y) in new[] { (750f, 168f), (711f, 207f), (750f, 246f), (789f, 207f) })
                Dot(x, y, 17);
            g.FillRectangle(fill, 527, 254, 26, 78);
            g.FillRectangle(fill, 501, 280, 78, 26);
        }
        g.Restore(before);
    }
}

/// <summary>Vraag in de stijl van de launcher met een knop per antwoord onder elkaar. De eerste is de voor de hand liggende.</summary>
static class ControlsQuestion
{
    /// <summary>Het nummer van het antwoord; -1 = gesloten zonder te kiezen.</summary>
    public static int Show(IWin32Window owner, Func<int, int> S, string title, string text, IReadOnlyList<string> answers)
    {
        var chosen = -1;
        using var form = Build(S, title, text, answers, i => chosen = i);
        form.ShowDialog(owner);
        return chosen;
    }

    internal static Form Build(Func<int, int> S, string title, string text, IReadOnlyList<string> answers, Action<int> choose)
    {
        const int width = 460, pad = 24;
        var form = ControlsUi.Dialog("BOTW Coop", S, width, 100);
        using var measure = Theme.Font(10.5f);
        var room = TextRenderer.MeasureText(text, measure, new Size(S(width - 2 * pad), int.MaxValue), TextFormatFlags.WordBreak).Height;
        ControlsUi.Text(form, title, Theme.Display(15f), Theme.Text, new Rectangle(S(pad), S(20), S(width - 2 * pad), S(30)));
        ControlsUi.Text(form, text, Theme.Font(10.5f), Theme.Muted, new Rectangle(S(pad), S(58), S(width - 2 * pad), room + S(4)));
        int y = S(58) + room + S(22);
        for (int i = 0; i < answers.Count; i++)
        {
            var number = i;
            ControlsUi.Button(form, answers[i], i == 0 ? FlatButton.Kinds.Primary : i == answers.Count - 1 ? FlatButton.Kinds.Ghost : FlatButton.Kinds.Secondary,
                new Rectangle(S(pad), y, S(width - 2 * pad), S(40)), () =>
                {
                    choose(number);
                    form.Close();
                });
            y += S(48);
        }
        form.ClientSize = new Size(S(width), y + S(10));
        return form;
    }
}

/// <summary>
/// Melding onderin het hoofdvenster na een wissel vanzelf, met de weg terug. Komt zacht omhoog, neemt de focus niet over en gaat na
/// 30 s zacht weg.
/// </summary>
sealed class ControlsNotice : Form
{
    readonly Form _main;
    readonly Func<int, int> S;
    readonly System.Windows.Forms.Timer _gone = new() { Interval = 30000 };

    double _up = 1;   // 0 = nog lager, 1 = op zijn plek
    bool _leaving;

    protected override bool ShowWithoutActivation => true;

    public ControlsNotice(Form main, Func<int, int> scale, ControlsModel model, PadDevice device, bool saved, Action<string> log) : this(main, scale, device.IsKeyboard,
        saved ? L.T($"Je speelt nu met: {device.Title}", $"You now play with: {device.Title}") : L.T($"Straks speel je met: {device.Title}", $"Next time you play with: {device.Title}"),
        saved ? L.T("Hij staat in je lijst en is aangesloten: vanzelf gekozen.", "It is in your list and connected: chosen automatically.")
            : L.T("Ryujinx is nog open. Het gebeurt zodra je hem sluit.", "Ryujinx is still open. It happens once you close it."),
        model.Previous is { } back ? L.T($"Terug naar {back.Title}", $"Back to {back.Title}") : null, () =>
        {
            try { model.Back(); }
            catch (Exception e) when (ControlsModel.Expected(e)) { log(L.T("Besturing niet aangepast: ", "Controls not changed: ") + e.Message); }
        }, L.T("Goed", "OK")) { }

    /// <summary>Een controller die nog niet in de lijst staat. Er is nog niets veranderd.</summary>
    public static ControlsNotice New(Form main, Func<int, int> scale, PadDevice device, Action add) => new(main, scale, false,
        L.T($"Nieuwe controller gevonden: {device.Title}", $"New controller found: {device.Title}"),
        L.T("Hij doet nog niet mee. Wil je hem in je lijst zetten?", "It is not used yet. Do you want to put it in your list?"),
        L.T("Toevoegen", "Add"), add, L.T("Niet nu", "Not now"), actionFirst: true);

    ControlsNotice(Form main, Func<int, int> scale, bool keyboard, string title, string text, string action, Action click, string close, bool actionFirst = false)
    {
        (_main, S) = (main, scale);
        const int width = 520, height = 116;
        FormBorderStyle = FormBorderStyle.None;
        ShowInTaskbar = false;
        StartPosition = FormStartPosition.Manual;
        BackColor = Theme.Surface;
        ClientSize = new Size(S(width), S(height));
        ControlsUi.Text(this, title, Theme.Display(12.5f), Theme.Text, new Rectangle(S(68), S(14), S(width - 84), S(24))).AutoEllipsis = true;
        ControlsUi.Text(this, text, Theme.Font(9.5f), Theme.Muted, new Rectangle(S(68), S(40), S(width - 84), S(20)));
        if (action != null)
            ControlsUi.Button(this, action, actionFirst ? FlatButton.Kinds.Primary : FlatButton.Kinds.Secondary, new Rectangle(S(68), S(70), S(300), S(32)), () =>
            {
                click();
                Leave();
            });
        ControlsUi.Button(this, close, actionFirst ? FlatButton.Kinds.Secondary : FlatButton.Kinds.Primary, new Rectangle(S(width - 16 - 110), S(70), S(110), S(32)), Leave);
        Paint += (_, e) =>
        {
            Theme.Smooth(e.Graphics);
            using var pen = new Pen(Theme.Sheikah, 1.5f);
            e.Graphics.DrawRectangle(pen, 0.75f, 0.75f, Width - 1.5f, Height - 1.5f);
            ControlsUi.Icon(e.Graphics, new RectangleF(S(18), S(18), S(36), S(26)), keyboard, Theme.Sheikah);
        };
        _gone.Tick += (_, _) => Leave();
        main.Move += Place;
        main.Resize += Place;
        Place(null, null);
    }

    protected override void OnShown(EventArgs e)
    {
        base.OnShown(e);
        Place(null, null);
        _gone.Start();
        if (!Anim.On)
            return;
        Anim.Appear(this);
        Anim.Run(this, Anim.AppearMs, at => { _up = Anim.Ease(at); Place(null, null); });
    }

    protected override void OnHandleCreated(EventArgs e)
    {
        base.OnHandleCreated(e);
        if (!Anim.On)
            return;
        Anim.Alpha(Handle, Anim.Faint);
        _up = 0;
        Place(null, null);
    }

    /// <summary>Zacht weg. Wat de knop doet is dan al gebeurd.</summary>
    void Leave()
    {
        if (_leaving)
            return;
        _leaving = true;
        if (!Anim.On || !IsHandleCreated)
        {
            Close();
            return;
        }
        Anim.Run(this, Anim.HoverMs, at =>
        {
            if (at < 1)
                Anim.Alpha(Handle, 1 - at);
            else
                Close();
        });
    }

    void Place(object sender, EventArgs e)
    {
        var area = _main.RectangleToScreen(_main.ClientRectangle);
        Location = new Point(area.X + (area.Width - Width) / 2, area.Bottom - Height - S(16) + (int)Math.Round(S(14) * (1 - _up)));
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
        {
            _main.Move -= Place;
            _main.Resize -= Place;
            _gone.Dispose();
        }
        base.Dispose(disposing);
    }
}

/// <summary>
/// Het onderdeel « Besturing » van de instellingen: toetsenbord of controller, de eigen controllers in volgorde van voorkeur, en in
/// allebei de vakken de knop naar « Indeling aanpassen »: ook de indeling van waar je nu niet mee speelt is te bekijken en te
/// veranderen. Alles klapt op de pagina zelf uit, ook de co-op-knoppen en « Controller toevoegen ». Zoekt naar controllers zolang het in beeld is en Ryujinx dicht is. Past het
/// niet, dan kan de pagina scrollen.
/// </summary>
sealed class ControlsPanel : Panel
{
    public const int W = 782, H = 328;
    const int Left0 = 14, CardTop = 74, CardH = 110, RowH = 44;
    int _w = W;             // breedte van de inhoud, in maten van 100 %
    int Wide => _w - Left0;
    readonly Func<ControlsModel> _find;
    readonly Func<int, int> S;
    readonly Action<string> _log;
    readonly bool _live;
    readonly Label _note, _question;
    readonly ChoiceCard _keyboard, _pad;
    readonly Panel _list;
    readonly Label _listTitle;
    readonly FlatButton _add, _refresh, _help;
    readonly ScrollArea _area;
    readonly FlatButton _editKeys, _editPad, _use;
    readonly Panel _layoutHost, _useBar, _addHost;
    readonly Label _useText;
    readonly FoldOut _fold, _helpFold, _addFold;
    readonly ControlsGuide.Picture _guide;
    AddController _adding;
    string _lastCurrent;    // waarmee je speelde bij de vorige Reload
    LayoutPanel _layout;
    readonly BigCheck _auto, _motion, _mouse;
    readonly Label _motionNote, _mouseNote, _tilt;
    readonly ToolTip _tip = new();
    readonly FlatButton _back;
    readonly System.Windows.Forms.Timer _timer = new() { Interval = 2000 };
    ControlsModel _model;
    ControllerScan _scan;
    string _scanExe;
    PadDevice _shown;       // de controller in het vak rechts, null = geen
    bool _failed, _open, _loading;

    /// <summary>« Controller toevoegen » staat open.</summary>
    public bool Adding => _addFold?.Open == true;

    /// <summary>De controllers van nu, zonder toetsenbord; null zolang dat niet bekend is.</summary>
    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    public List<PadDevice> Devices { get; private set; }
    public event Action<PadState> Pressed;
    public event Action DevicesChanged;
    /// <summary>De speler heeft hier zelf gekozen.</summary>
    public event Action Chosen;

    /// <param name="find">De besturing van nu; null = hier valt niets te regelen (geen Ryujinx gekozen, of Eden).</param>
    public ControlsPanel(Func<ControlsModel> find, Func<int, int> scale, Color back, Action<string> log, bool live)
    {
        (_find, S, _log, _live, BackColor) = (find, scale, log, live, back);
        Size = new Size(S(W + 15), S(H));
        _question = ControlsUi.Text(this, L.T("Waarmee speel je Zelda?", "What do you play Zelda with?"), Theme.Display(15f), Theme.Text, new Rectangle(S(12), S(4), S(500), S(28)));
        _note = ControlsUi.Text(this, "", Theme.Font(9.5f), Theme.Muted, Rectangle.Empty);
        _keyboard = new ChoiceCard { TabIndex = 0 };
        _pad = new ChoiceCard { TabIndex = 1 };
        _keyboard.Click += (_, _) => Choose(_model?.KeyboardDevice);
        _pad.Click += (_, _) => Choose(_shown);
        _listTitle = ControlsUi.Text(this, "", Theme.Font(10.5f, semibold: true), Theme.Text, Rectangle.Empty);
        _listTitle.TextAlign = ContentAlignment.MiddleLeft;
        _refresh = ControlsUi.Button(this, L.T("Vernieuwen", "Refresh"), FlatButton.Kinds.Secondary, Rectangle.Empty, Refresh);
        _add = ControlsUi.Button(this, L.T("Controller toevoegen", "Add controller"), FlatButton.Kinds.Secondary, Rectangle.Empty, () => { });
        _list = new Panel { BackColor = back };
        (_list.TabIndex, _add.TabIndex, _refresh.TabIndex) = (3, 4, 4);
        _auto = new BigCheck { Label = L.T("Vanzelf wisselen als ik een van mijn controllers aansluit", "Switch automatically when I connect one of my controllers"), TabIndex = 6, BackColor = back };
        _auto.CheckedChanged += (_, _) =>
        {
            if (_loading || _model == null)
                return;
            _model.Settings.AutoController = _auto.Checked;
            _model.Settings.Save();
        };
        _motion = new BigCheck { Label = L.T("Bewegingsbesturing", "Motion controls"), TabIndex = 5, BackColor = back };
        _motion.CheckedChanged += (_, _) =>
        {
            if (!_loading && _model != null)
                Do(() => _model.SetMotion(_motion.Checked));
        };
        _motionNote = ControlsUi.Text(this, L.T("Mik door te bewegen. Sommige heiligdommen hebben het nodig.", "Aim your bow by moving the controller. Some shrines need it."),
            Theme.Font(9.5f), Theme.Muted, Rectangle.Empty);
        _motionNote.TextAlign = ContentAlignment.MiddleLeft;
        // Kantelen zonder sensor doet de mod, met wat er toch al is ingesteld: hier staat alleen waarmee.
        _tilt = ControlsUi.Text(this, "", Theme.Font(9.5f), Theme.Text, Rectangle.Empty);
        _tilt.TextAlign = ContentAlignment.MiddleLeft;
        // Op dezelfde regel als bewegen: dat kan een toetsenbord toch niet.
        _mouse = new BigCheck { Label = L.T("Muis voor de camera", "Mouse for the camera"), TabIndex = 5, BackColor = back, Visible = false };
        _mouse.CheckedChanged += (_, _) =>
        {
            if (!_loading)
                Choose(_mouse.Checked ? PadDevice.KeyboardMouse : PadDevice.Keyboard);
        };
        _mouseNote = ControlsUi.Text(this, L.T("Rondkijken, slaan en mikken met de muis. Uit: alleen toetsen.", "Look around, attack and aim with the mouse. Off: keys only."),
            Theme.Font(9.5f), Theme.Muted, Rectangle.Empty);
        _mouseNote.TextAlign = ContentAlignment.MiddleLeft;
        Controls.AddRange([_keyboard, _pad, _list, _motion, _mouse, _auto]);
        _help = ControlsUi.Button(this, L.T("Co-op-knoppen", "Co-op buttons"), FlatButton.Kinds.Secondary, Rectangle.Empty, () => { });
        _help.TabIndex = 8;
        _back = ControlsUi.Button(this, "", FlatButton.Kinds.Secondary, Rectangle.Empty, () => Do(() => _model.Back()));
        _back.TabIndex = 7;
        _timer.Tick += (_, _) => Look();
        // In elk vak een knop, met de indeling eronder uitgeklapt.
        FlatButton Edit(ChoiceCard card, string what)
        {
            var edit = L.T("Indeling aanpassen", "Change layout");
            var button = new FlatButton { Text = edit, AccessibleName = $"{edit}: {what}", Kind = FlatButton.Kinds.Secondary, Bounds = new Rectangle(S(120), S(64), S(210), S(36)) };
            card.Controls.Add(button);
            return button;
        }
        _editKeys = Edit(_keyboard, L.T("toetsenbord en muis", "keyboard and mouse"));
        _editPad = Edit(_pad, "controller");
        PlaceTop();
        _layoutHost = new Panel { BackColor = back, Height = 0 };
        _useBar = new Panel { BackColor = Theme.Surface2, Visible = false };
        _useText = ControlsUi.Text(_useBar, "", Theme.Font(10f, semibold: true), Theme.Text, Rectangle.Empty);
        _useText.TextAlign = ContentAlignment.MiddleLeft;
        _use = ControlsUi.Button(_useBar, L.T("Hiermee spelen", "Play with this"), FlatButton.Kinds.Primary, Rectangle.Empty, () => Choose(EditDevice));
        _layoutHost.Controls.Add(_useBar);
        _fold = new FoldOut(this, _editKeys, _layoutHost, S, under: _pad) { TabIndex = 2 };
        _fold.Also(_editPad);
        _fold.Opening += ShowLayout;
        _fold.Opening += () => _opened = true;   // zelf al eens open gehad: dan niet meer vanzelf
        _fold.Switched += () => Anim.Over(this, ShowLayout);
        _fold.Closing += () => _layout?.Rest();
        _fold.Closed += () =>
        {
            _layout?.Dispose();
            _layout = null;
        };
        // Wat de co-op-mod toevoegt, tussen de vraag en de vakken.
        _guide = new ControlsGuide.Picture(S) { BackColor = back };
        _helpFold = new FoldOut(this, _help, _guide, S, under: _note) { TabIndex = 0, Top = S(CardTop) };
        _helpFold.Opening += () => { _guide.Use(KeyNames()); _guide.Fit(S(Wide)); };
        _helpFold.Fit(S(Wide));   // de regel erboven is smaller
        _addHost = new Panel { BackColor = back, Height = 0 };
        _addFold = new FoldOut(this, _add, _addHost, S, under: _refresh) { TabIndex = 4 };
        _addFold.Opening += () => ShowAdding(new BluetoothScan(start: _live));
        _addFold.Closed += () =>
        {
            _adding?.Dispose();
            _adding = null;
            Reload();
            Chosen?.Invoke();
        };
        _area = ScrollArea.Wrap(this, 0, S);
        Reload();
    }

    // ---- maat ----

    float K => S(1000) / 1000f;

    /// <summary>De pagina heeft een nieuwe maat (in pixels) of een andere schaal gekregen.</summary>
    /// <param name="scaled">De schaal is anders: dan ook wat in de lijst en het uitgeklapte deel staat opnieuw maken.</param>
    public void Place(Size size, bool scaled)
    {
        Size = size;
        _w = Math.Max(W, (int)(size.Width / K + 0.02f) - 21);
        _area.Fit(new Rectangle(Point.Empty, size));
        PlaceTop();
        foreach (var row in scaled ? [] : _list.Controls.OfType<PadRow>().ToList())   // anders komen ze zo opnieuw
            row.Widen(S(Wide));
        _guide.Fit(S(Wide));
        _adding?.Place(Wide);
        if (_layout != null)
        {
            if (_layout.Squeeze != LayoutPanel.SqueezeFor(Wide))
                ShowLayout();
            else
            {
                _layout.Place((int)(Wide / _layout.Squeeze));
                PlaceLayout();
            }
        }
        foreach (var fold in new[] { _helpFold, _fold, _addFold })
        {
            fold.Left = S(Left0);
            fold.Fit(S(Wide));
        }
        if (scaled)
            Reload();
        else
        {
            OpenWhenRoomy();
            Arrange();
        }
    }

    bool _opened;

    /// <summary>
    /// In een groot venster is er plek genoeg: dan staan de toetsen, de muis en de controller er meteen naast elkaar, waar je ook mee
    /// speelt. Een keer per venster, en alleen als je nog niets zelf had uitgeklapt: klap je het in, dan blijft het dicht.
    /// </summary>
    void OpenWhenRoomy(bool test = false)
    {
        var squeeze = LayoutPanel.SqueezeFor(Wide);
        if (_opened || !(Visible || test) || Wide / squeeze < LayoutPanel.WideFrom || Height < S((int)(192 + squeeze * KeyMousePanel.DrawingsH)) || _fold.Open || _helpFold.Open || Adding || _model?.Now() == null)
            return;
        _fold.Use(_editKeys);
        _fold.Set(true, animate: false);
        Arrange();
        // Speel je met de controller, dan staat er een regel boven: iets naar beneden, zodat de tekeningen er toch helemaal op staan.
        _area.Offset = Math.Clamp(_fold.Top + _layout.Top + S((int)(squeeze * KeyMousePanel.DrawingsH)) - Height, 0, S(70));
    }
    internal void RoomyForTest(bool again = false) { _opened &= !again; OpenWhenRoomy(test: true); }

    /// <summary>Alles wat niet afhangt van wat er uitgeklapt is of in de lijst staat.</summary>
    void PlaceTop()
    {
        _question.SetBounds(S(12), S(4), S(_w - 180), S(28));
        _note.SetBounds(S(Left0), S(32), S(Wide - 150), S(42));
        _help.SetBounds(S(_w - 140), S(4), S(140), S(36));
        int card = (Wide - 14) / 2;
        _keyboard.SetBounds(S(Left0), _keyboard.Top, S(card), S(CardH));
        _pad.SetBounds(S(_w - card), _pad.Top, S(card), S(CardH));
        _editKeys?.SetBounds(S(120), S(64), S(210), S(36));
        _editPad?.SetBounds(S(120), S(64), S(210), S(36));
        _listTitle.SetBounds(S(Left0), _listTitle.Top, S(_w - 140 - 10 - 210 - Left0 - 10), S(36));
        _refresh.SetBounds(S(_w - 140), _refresh.Top, S(140), S(36));
        _add.SetBounds(S(_w - 140 - 10 - 210), _add.Top, S(210), S(36));
        _list.SetBounds(S(Left0), _list.Top, S(Wide), _list.Height);
        foreach (var box in new[] { _auto, _motion, _mouse })
        {
            box.Size = box.Measure();
            box.Left = S(Left0);
        }
        foreach (var (note, box) in new[] { (_motionNote, _motion), (_mouseNote, _mouse) })
            note.SetBounds(box.Right + S(12), note.Top, S(_w) - box.Right - S(12), S(36));
        _tilt.SetBounds(S(Left0), _tilt.Top, S(Wide), S(24));
        var back = Math.Min(S(_w) - _auto.Right - S(10), S(360));
        _back.SetBounds(S(_w) - back, _back.Top, back, S(36));
    }

    protected override void OnVisibleChanged(EventArgs e)
    {
        base.OnVisibleChanged(e);
        if (!Visible && Adding)
            _addFold.Set(false, animate: false);   // van de pagina af: niet blijven zoeken
        if (_live && IsHandleCreated)
            Look();
    }

    /// <summary>In beeld komen, weggaan, en Ryujinx die open- of dichtgaat: zoeken aan of uit.</summary>
    void Look()
    {
        if (!_live || Disposing || IsDisposed)
            return;
        var open = Visible;
        if (open && !_open)
        {
            _timer.Start();
            Reload();
        }
        else if (!open)
            _timer.Stop();
        _open = open;
        var search = open && _model != null && !ControlsModel.Running(_model.Exe) && !(LookOnly.On && RyujinxProfiles.AnyRunning());
        if (search && _scan != null && _scanExe != _model.Exe)
            StopScan();
        if (search == (_scan != null) || search && _failed && _scanExe == _model.Exe)
            return;
        if (!search)
        {
            StopScan();
            Reload();
            return;
        }
        _scanExe = _model.Exe;
        try
        {
            if (!ControllerScan.Possible(_model.Exe))
            {
                Found(null);
                return;
            }
            _scan = new ControllerScan(_model.Exe, _model.DataDir);
            _scan.Devices += Found;
            _scan.Pressed += OnPressed;
            Reload();
        }
        catch (Exception x) when (x is Win32Exception or InvalidOperationException)
        {
            Found(null);
        }
    }

    void StopScan()
    {
        _scan?.Dispose();
        _scan = null;
        _failed = false;
        _pad.Lit = false;
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
        {
            _timer.Dispose();
            _tip.Dispose();
            _layout?.Dispose();
            _adding?.Dispose();
            _scan?.Dispose();
        }
        base.Dispose(disposing);
    }

    /// <summary>De nieuwe lijst; null = zoeken lukt niet.</summary>
    internal void Found(List<PadDevice> devices)
    {
        _failed = devices == null;
        if (_failed)
        {
            _scan?.Dispose();
            _scan = null;
        }
        try { devices = _find()?.Join(devices) ?? devices; }
        catch (Exception e) when (ControlsModel.Expected(e)) { }
        var same = Devices != null && devices != null && Devices.Select(d => d.Id).SequenceEqual(devices.Select(d => d.Id));
        Devices = devices ?? Devices;
        if (devices != null && _find() is { } model)
            try { model.SeeSensors(devices); }
            catch (Exception e) when (ControlsModel.Expected(e)) { }   // alleen de standaardstand: volgende keer weer
        _pad.Lit = false;
        if (same || Adding)   // tijdens toevoegen verandert het deel zelf al zacht
            Reload();
        else
            Anim.Over(this, Reload);   // er kwam of ging een controller
        DevicesChanged?.Invoke();
    }

    internal void OnPressed(PadState state)
    {
        if (_shown?.Id == state.Id)
            _pad.Lit = state.Down.Count > 0;
        foreach (var row in _list.Controls.OfType<PadRow>())
            if (row.Device.Id == state.Id)
            {
                row.Lit = state.Down.Count > 0;
                row.ShowFill();
            }
        Pressed?.Invoke(state);
    }

    // ---- toevoegen en vernieuwen ----

    /// <summary>De lijst opnieuw lezen: de controllers helemaal opnieuw zoeken.</summary>
    public new void Refresh()
    {
        if (_live)
        {
            StopScan();
            Devices = null;
            Look();
        }
        Reload();
    }

    /// <summary>Er is iets aangesloten of losgehaald. Zoeken gaat vanzelf; alleen als dat eerder niet lukte opnieuw beginnen.</summary>
    public void Plugged()
    {
        if (_open && _failed)
            Refresh();
    }

    /// <summary>Kiezen uit wat er al is aangesloten en wat er in de buurt is.</summary>
    void ShowAdding(BluetoothScan bluetooth)
    {
        _adding?.Dispose();
        _adding = AddWindow(_bluetoothForTest ?? bluetooth);
        _bluetoothForTest = null;
        _adding.Finished += () => _addFold.Toggle();
        _adding.Window.SizeChanged += (_, _) => _addHost.Height = _adding.Window.Height + S(12);
        _adding.Place(Wide);
        _addHost.Controls.Add(_adding.Window);
        _addHost.Height = _adding.Window.Height + S(12);
        _area.Follow(_adding.Window);
    }

    BluetoothScan _bluetoothForTest;
    internal AddController AddingForTest(BluetoothScan bluetooth)
    {
        _addFold.Set(false, animate: false);
        _bluetoothForTest = bluetooth;
        _addFold.Set(true, animate: false);
        return _adding;
    }

    internal AddController AddWindow(BluetoothScan bluetooth) => new(this, () => _model, bluetooth, S, _log);

    /// <summary>Na de klik: de regel waar je op klikte kan erbij verdwijnen.</summary>
    void Later(Action what)
    {
        if (IsHandleCreated)
            BeginInvoke(what);
        else
            what();
    }

    void Choose(PadDevice device)
    {
        if (device == null || _model?.Now() is not { } now || now.Id == device.Id)
            return;
        var pads = Devices ?? [];
        Later(() => Do(() => _model.Choose(device, pads)));
    }

    void Do(Action what)
    {
        try
        {
            what();
            Chosen?.Invoke();
        }
        catch (Exception e) when (ControlsModel.Expected(e))
        {
            _log(L.T("Besturing niet aangepast: ", "Controls not changed: ") + e.Message);
            MessageBox.Show(FindForm(), e.Message, L.T("Besturing", "Controls"), MessageBoxButtons.OK, MessageBoxIcon.Warning);
        }
        Anim.Over(this, Reload);
    }

    /// <summary>Alles opnieuw invullen. Ook van buiten, als de launcher zelf een controller heeft gekozen.</summary>
    public void Reload()
    {
        _model = _find();
        var now = _model?.Now();
        var current = RyujinxInput.DeviceOf(now?.Entry);
        var pads = Devices ?? [];
        // Eerst de lijst van de speler (de gekozen controller staat daar altijd in), dan wat er verder is aangesloten.
        var order = _model?.Order() ?? [];
        var matched = ControlsModel.Match(order, pads);
        var all = order.Select((d, i) => matched[i] ?? d).Concat(pads.Where(d => !matched.Contains(d))).ToList();
        var titles = PadDevice.Titles(all);
        bool Here(PadDevice d) => pads.Any(p => p.Id == d.Id);
        var last = _shown;
        var at = ControlsModel.CurrentAt(order, current);
        _shown = at >= 0 ? all[at]
            : all.FirstOrDefault(d => d.Id == last?.Id) ?? all.FirstOrDefault(d => d.Usable) ?? all.FirstOrDefault();

        _keyboard.Set(true, (_model?.KeyboardDevice ?? PadDevice.Keyboard).Title, _model?.KeyboardDevice.HasMouse == false ? L.T("De muis staat uit", "The mouse is off") : L.T("Is er altijd", "Always there"), current is { IsKeyboard: true }, true, now != null);
        var here = _shown != null && Here(_shown);
        // Weten we nog niet wat er is (net open, of Ryujinx loopt), dan ook niet zeggen dat hij weg is.
        var known = Devices != null && _scan != null || !_live;
        _pad.Set(false, _shown == null ? "Controller" : titles[all.IndexOf(_shown)],
            here ? State(_shown) : _failed ? L.T("Zoeken lukt niet", "Searching does not work") : _scan != null && Devices == null ? L.T("Zoeken…", "Searching…")
                : !known ? "" : _shown == null ? L.T("Geen gevonden", "None found") : L.T("Niet aangesloten", "Not connected"),
            current is { IsKeyboard: false }, here || !known && _shown != null, now != null);
        List(all, order.Count, titles, now, at, Here, known);
        _pad.Cursor = _shown == null ? Cursors.Default : Cursors.Hand;   // niets om te kiezen, wel een indeling om te bekijken
        if (now == null)
        {
            _fold.Set(false, animate: false);
            _addFold.Set(false, animate: false);
        }
        // Je speelt met iets anders dan net: het uitgeklapte deel gaat daar naartoe.
        else if (current != null && current.Id != _lastCurrent)
            _fold.Use(current.IsKeyboard ? _editKeys : _editPad);
        _lastCurrent = current?.Id;
        if (_fold.Open)
        {
            if (_layout?.DeviceId != EditDevice.Id)
                ShowLayout();
            else
            {
                _layout.Sync(_model.LayoutOf(EditDevice));
                PlaceLayout();
            }
        }

        _loading = true;
        _auto.Checked = _model?.Settings.AutoController ?? true;
        // Drie standen: zeker een sensor (aan, tenzij de speler het uitzette), niet zeker (mag aan) en zeker niet (doorgestreept).
        var none = _model?.Sensor(current is { IsKeyboard: false } ? _shown : current) == false;
        _motion.Checked = !none && RyujinxInput.Motion(now?.Entry);
        _motion.Locked = none || now?.Entry == null;
        var keys = _model != null && current is { IsKeyboard: true };
        _mouse.Checked = current is { HasMouse: true };
        _guide.Use(KeyNames());
        _mouse.Visible = _mouseNote.Visible = keys;
        _motion.Visible = _motionNote.Visible = _model != null && !keys;
        _motionNote.Text = none ? L.T("Deze controller heeft geen bewegingssensor.", "This controller has no motion sensor.")
            : L.T("Mik door te bewegen. Sommige heiligdommen hebben het nodig.", "Aim your bow by moving the controller. Some shrines need it.");
        _tilt.Text = none && now?.Entry != null ? TiltText(now.Entry, _model.PhysicalKeys) : "";
        _tilt.Visible = _tilt.Text.Length > 0;
        _tip.SetToolTip(_motion, !_motion.Locked ? "" : current is { IsKeyboard: false } ? L.T("Deze controller heeft geen bewegingssensor.", "This controller has no motion sensor.")
            : L.T("Alleen met een controller.", "Only with a controller."));
        _loading = false;
        _auto.Visible = _model != null;
        var previous = now == null ? null : _model.Previous;
        if (previous is { IsKeyboard: true } && current is { IsKeyboard: true })
            previous = null;   // de muis aan of uit: daar is het vinkje voor
        _back.Visible = previous != null;
        if (previous != null)
            _back.Text = L.T($"Terug naar {previous.Title}", $"Back to {previous.Title}");
        (_note.Text, _note.ForeColor) = Note(now, current, pads, known, at >= 0 && here);
        _add.Visible = _refresh.Visible = _listTitle.Visible = _model != null;
        _add.Enabled = now != null;
        var searching = _live && _scan != null && Devices == null;
        _refresh.Text = searching ? L.T("Zoeken…", "Searching…") : L.T("Vernieuwen", "Refresh");
        _refresh.Enabled = !searching;
        OpenWhenRoomy();
        _listTitle.Text = _list.Controls.Count > 0 ? L.T("De bovenste die aan staat doet mee", "The top one that is on is used") : L.T("Jouw controllers", "Your controllers");
        Arrange();
    }

    /// <summary>Waarmee je kantelt in een heiligdom dat om bewegen vraagt: de linkerstick van het spel, met de toetsen zoals ze nu staan.</summary>
    internal static string TiltText(System.Text.Json.Nodes.JsonObject entry, bool physical)
    {
        string At(string slot) => RyujinxInput.Get(entry, RyujinxInput.SlotsOf(entry).First(s => s.Key == slot));
        if (!RyujinxInput.IsKeyboard(entry))
        {
            var right = At("LeftStick") == "Right";
            return L.T($"Bewegingsheiligdommen: kantelen gaat met de {(right ? "rechterstick" : "linkerstick")}.", $"Motion shrines: tilt with the {(right ? "right stick" : "left stick")}.");
        }
        var keys = new[] { "LeftUp", "LeftLeft", "LeftDown", "LeftRight" }.Select(At).ToList();
        if (keys.Contains(RyujinxInput.Unbound))
            return L.T("Bewegingsheiligdommen: kantelen gaat met de looptoetsen.", "Motion shrines: tilt with the walking keys.");
        var names = string.Join(" ", keys.Select(k => ControlNames.Of(PadKind.Keyboard, k, physical)));
        return L.T($"Bewegingsheiligdommen: kantelen gaat met {names}.", $"Motion shrines: tilt with {names}.");
    }

    /// <summary>Alles onder de vakken op zijn plek: de lijst is niet altijd even lang.</summary>
    void Arrange()
    {
        var parent = _keyboard.Parent;
        parent.SuspendLayout();
        _helpFold.Top = S(CardTop);
        int y = S(CardTop) + _helpFold.Height;
        (_keyboard.Top, _pad.Top) = (y, y);
        _fold.Top = _keyboard.Bottom + S(8);
        y = _fold.Top + _fold.Height;
        (_listTitle.Top, _add.Top, _refresh.Top) = (y, y, y);
        y += S(36 + 8);
        _addFold.Top = y;
        y += _addFold.Height;
        _list.SetBounds(_list.Left, y, _list.Width, _list.Controls.Count * S(RowH + 6));
        y += _list.Height + S(_list.Height > 0 ? 2 : 0);
        (_motion.Top, _motionNote.Top, _mouse.Top, _mouseNote.Top) = (y, y, y, y);
        y += S(36);
        _tilt.Top = y;
        y += _tilt.Text.Length > 0 ? S(24 + 8) : S(8);
        (_auto.Top, _back.Top) = (y, y);
        parent.ResumeLayout(false);
        _area?.Fit();
    }

    static string State(PadDevice d) => !d.Usable ? L.T("Sluit ook de andere Joy-Con aan", "Connect the other Joy-Con too")
        : d.Connection switch
        {
            "USB" => L.T("Aangesloten met kabel", "Connected by cable"),
            "Bluetooth" => L.T("Aangesloten via Bluetooth", "Connected by Bluetooth"),
            _ => L.T("Aangesloten", "Connected"),
        };

    /// <summary>Bij meer dan een controller: allemaal onder elkaar. De eerste <paramref name="own"/> staan in de lijst van de speler.</summary>
    void List(List<PadDevice> all, int own, List<string> titles, RyujinxInput.Current now, int current, Func<PadDevice, bool> here, bool known)
    {
        var focused = _list.Controls.OfType<PadRow>().FirstOrDefault(c => c.ContainsFocus)?.Device.Id;
        _list.SuspendLayout();
        foreach (var old in _list.Controls.Cast<Control>().ToList())
            old.Dispose();
        for (int i = 0; all.Count > 1 && i < all.Count; i++)
        {
            int at = i;
            var device = all[i];
            var mine = i < own;
            var chosen = i == current;
            var row = new PadRow(device, mine ? i + 1 : 0, titles[i], here(device) ? State(device) : known ? L.T("Niet aangesloten", "Not connected") : "", chosen, here(device) || !known)
            {
                Bounds = new Rectangle(0, i * S(RowH + 6), S(Wide), S(RowH)), Enabled = now != null, TabIndex = i, BackColor = BackColor,
            };
            row.Click += (_, _) => Choose(device);
            int x = S(Wide) - S(8);
            void Small(string text, string name, int width, bool show, Action click, FlatButton.Kinds kind = FlatButton.Kinds.Ghost)
            {
                x -= S(width);
                var button = ControlsUi.Button(row, text, kind, new Rectangle(x, S(6), S(width), S(RowH - 12)), () => Later(() => Do(click)));
                (button.AccessibleName, button.Visible) = ($"{name}: {titles[at]}", show);
                _tip.SetToolTip(button, name);
                x -= S(2);
            }
            if (!mine)
                Small(L.T("Toevoegen", "Add"), L.T("Aan de lijst toevoegen", "Add to the list"), 110, device.Usable, () => _model.Add(device, Devices ?? []), FlatButton.Kinds.Secondary);
            else
            {
                Small("✕", L.T("Uit de lijst halen", "Remove from the list"), 36, !chosen, () => _model.Remove(at));
                Small("▼", L.T("Lager", "Lower"), 36, i < own - 1, () => _model.Move(at, 1, Devices ?? []));
                Small("▲", L.T("Hoger", "Higher"), 36, i > 0, () => _model.Move(at, -1, Devices ?? []));
            }
            row.TextRight = x;
            row.ShowFill();
            _list.Controls.Add(row);
            _area?.Follow(row);
            if (device.Id == focused)
                row.Focus();
        }
        _list.ResumeLayout();
    }

    (string, Color) Note(RyujinxInput.Current now, PadDevice current, List<PadDevice> pads, bool known, bool here)
    {
        if (_model == null)
            return (L.T("Kies eerst een Ryujinx bij Bestanden. Bij Eden kies je je controller in Eden zelf.",
                "Choose a Ryujinx under Files first. With Eden, you choose your controller in Eden itself."), Theme.Muted);
        if (now == null)
            return (ControlsModel.Unreadable, Theme.Warn);
        if (_model.Waiting)
            return (L.T("Onthouden. Ryujinx staat nog open: je keuze gaat in zodra je Ryujinx sluit.", "Remembered. Ryujinx is still open: your choice takes effect once you close Ryujinx."), Theme.Warn);
        if (_failed)
            return (L.T("Zoeken naar controllers lukt niet met deze Ryujinx. Kies je controller dan in Ryujinx zelf: Options > Settings > Input.",
                "Searching for controllers does not work with this Ryujinx. Choose your controller in Ryujinx itself: Options > Settings > Input."), Theme.Warn);
        if (now.Entry == null)
            return (L.T("Er is nog niets gekozen. Klik op toetsenbord en muis of op je controller.", "Nothing chosen yet. Click keyboard and mouse, or your controller."), Theme.Warn);
        if (_live && _scan == null && ControlsModel.Running(_model.Exe))
            return (L.T("Ryujinx staat open. Zoeken naar controllers gaat verder zodra je hem sluit.", "Ryujinx is open. Searching for controllers continues once you close it."), Theme.Muted);
        if (!known)
            return ("", Theme.Muted);
        if (current is { Usable: false })
            return (L.T("Een losse Joy-Con heeft te weinig knoppen voor Zelda. Sluit ook de andere aan.", "A single Joy-Con has too few buttons for Zelda. Connect the other one too."), Theme.Warn);
        if (!here && !now.Works(pads))
            return (L.T("Je controller is nu niet aangesloten. Zet hem gerust later aan: hij doet dan vanzelf mee, ook als Zelda al loopt.",
                "Your controller is not connected now. Feel free to turn it on later: it then joins in by itself, even if Zelda is already running."), Theme.Warn);
        var text = pads.Count == 0
            ? L.T("Controller aansluiten? Doe het met een kabel, of met « Controller toevoegen » voor Bluetooth.", "Connecting a controller? Use a cable, or « Add controller » for Bluetooth.")
            : L.T("Klik op wat je gebruikt. Druk je op een knop, dan licht die controller op.", "Click what you use. When you press a button, that controller lights up.");
        text += now.ZeldaOnly ? L.T(" Dit geldt alleen voor Zelda.", " This is only for Zelda.")
            : L.T(" Je keuze geldt voor al je Ryujinx-spellen.", " Your choice is for all your Ryujinx games.");
        if (now.Others.Count > 1)
            text += L.T(" Wisselen tijdens het spelen staat in Ryujinx aan.", " Switching while playing is on in Ryujinx.");
        return (text, Theme.Muted);
    }

    /// <summary>Het apparaat waarvan de indeling is uitgeklapt. Zonder controller: een gewone, dan kun je alvast kijken.</summary>
    PadDevice EditDevice => _fold.Button == _editKeys ? _model?.KeyboardDevice ?? PadDevice.KeyboardMouse : _shown ?? PadDevice.Plain;

    /// <summary>De indeling van dat apparaat in het uitgeklapte deel zetten.</summary>
    void ShowLayout()
    {
        _layout?.Dispose();
        var device = EditDevice;
        var squeeze = LayoutPanel.SqueezeFor(Wide);
        int Small(int v) => (int)Math.Round(v * squeeze * K);
        using (Theme.In(squeeze))
            _layout = device.HasMouse ? new KeyMousePanel(_model, Small, BackColor) { Squeeze = squeeze } : new ButtonsPanel(_model, this, device, Small) { Squeeze = squeeze };
        _layout.Done += () => _fold.Toggle();
        _layout.Look += c => _area.See(c);
        _layout.Place((int)(Wide / squeeze));
        _layoutHost.Controls.Add(_layout);
        PlaceLayout();
        _area.Follow(_layout);
    }

    /// <summary>Boven de indeling staat waar je nu mee speelt, als dat iets anders is.</summary>
    void PlaceLayout()
    {
        var device = EditDevice;
        var current = RyujinxInput.DeviceOf(_model?.Now()?.Entry);
        var other = _model != null && !_model.IsCurrent(device);
        if (other)
        {
            _useText.Text = device.IsPlain ? L.T("Er is nog geen controller. Wat je hier kiest geldt straks voor de eerste die je aansluit.", "There is no controller yet. What you choose here is for the first one you connect.")
                : current == null ? L.T("Je speelt hier nog niet mee.", "You are not playing with this yet.")
                : L.T($"Je speelt nu met: {current.Title}. Wat je hier aanpast verandert dat niet.", $"You now play with: {current.Title}. Changing things here does not change that.");
            _use.Visible = !device.IsPlain && device.Usable;
            _useBar.SetBounds(0, S(2), S(Wide), S(40));
            _useText.SetBounds(S(14), 0, S(Wide - 14 - (device.IsPlain ? 14 : 170)), S(40));
            _use.SetBounds(S(Wide - 156), S(5), S(150), S(30));
        }
        _useBar.Visible = other;
        _layout.Top = other ? S(48) : 0;
        _layoutHost.Height = _layout.Bottom;
    }

    // Voor de tests: wat er staat.
    internal bool MotionLockedForTest => _motion.Locked;
    internal string TiltForTest => _tilt.Text;
    internal bool MotionForTest => _motion.Checked;
    internal void ToggleMotionForTest() => _motion.ClickForTest();
    internal string PadTitleForTest => _pad.Title;
    internal bool PadChosenForTest => _pad.Chosen;
    internal bool KeyboardChosenForTest => _keyboard.Chosen;
    internal FoldOut FoldForTest => _fold;
    internal ButtonsPanel LayoutForTest => _layout as ButtonsPanel;
    internal KeyMousePanel MouseLayoutForTest => _layout as KeyMousePanel;
    /// <summary>Speel je met toetsenbord en muis, dan noemt de uitleg over de co-op-knoppen jouw eigen toetsen.</summary>
    ControlsGuide.Picture.KeyNames KeyNames()
    {
        if (_model?.Now()?.Entry is not { } entry || !RyujinxInput.HasMouse(entry))
            return null;
        var mouse = new ControlsMemory().Mouse;
        string Name(string slot) => GameActions.Both(mouse, entry, slot, SideButtons.Shown(mouse), _model.PhysicalKeys);
        return new(Name("LeftClick"), Name("RightClick"), Name("Minus"), Name("A"));
    }

    internal ControlsGuide.Picture GuideForTest => _guide;
    internal bool MouseCheckedForTest => _mouse.Checked;
    internal string KeyboardTitleForTest => _keyboard.Title;
    internal void ToggleMouseForTest() => _mouse.ClickForTest();
    internal int RowsForTest => _list.Controls.Count;
    internal string RowForTest(int i) => ((PadRow)_list.Controls[i]).Device.Id;
    internal void RowButtonForTest(int i, string text) => ((FlatButton)_list.Controls[i].Controls.Cast<Control>().First(c => c.Text == text)).ClickForTest();
    internal bool ScrollsForTest => _area.Scrolls;
    internal void ScrollForTest(int offset) => _area.Offset = offset;
    internal bool EditForTest(bool keyboard) => (keyboard ? _keyboard : _pad).Enabled && (keyboard ? _editKeys : _editPad).Text.Length > 0;
    internal void ClickEditForTest(bool keyboard) => (keyboard ? _editKeys : _editPad).ClickForTest();
    internal string EditingForTest => _layout?.DeviceId;
    /// <summary>De regel « Je speelt nu met … »; null als je met dit apparaat speelt.</summary>
    internal string UseForTest => _useBar.Height > 0 && _layout?.Top > 0 ? _useText.Text : null;
    internal void ClickUseForTest() => _use.ClickForTest();
    internal Panel LayoutHostForTest => _layoutHost;
    internal int CardTopForTest => (int)(_keyboard.Top / K);
    internal FoldOut HelpFoldForTest => _helpFold;
    internal FoldOut AddFoldForTest => _addFold;
    internal void ClickForTest(bool keyboard) => Choose(keyboard ? _model?.KeyboardDevice : _shown);

    /// <summary>Iets om te kiezen: klik, Enter of spatie.</summary>
    internal abstract class Choice : Painted
    {
        protected bool _hover;
        bool _lit;
        readonly Tint _fill, _edge;
        readonly Glide _line;

        [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
        public bool Lit { get => _lit; set { if (_lit != value) { _lit = value; Invalidate(); } } }

        protected Choice()
        {
            (_fill, _edge, _line) = (new(this), new(this), new(this));
            SetStyle(ControlStyles.Selectable, true);
            TabStop = true;
            Cursor = Cursors.Hand;
            AccessibleRole = AccessibleRole.RadioButton;
        }

        protected override void OnMouseEnter(EventArgs e) { _hover = true; Invalidate(); base.OnMouseEnter(e); }
        protected override void OnMouseLeave(EventArgs e) { _hover = false; Invalidate(); base.OnMouseLeave(e); }
        protected override void OnGotFocus(EventArgs e) { Invalidate(); base.OnGotFocus(e); }
        protected override void OnLostFocus(EventArgs e) { Invalidate(); base.OnLostFocus(e); }
        protected override bool IsInputKey(Keys keyData) => keyData is Keys.Enter or Keys.Space || base.IsInputKey(keyData);
        protected override void OnKeyDown(KeyEventArgs e)
        {
            if (e.KeyCode is Keys.Enter or Keys.Space)
            {
                e.Handled = true;
                OnClick(EventArgs.Empty);
            }
            base.OnKeyDown(e);
        }

        protected Color Fill(bool chosen) => _fill.To(Lit ? Color.FromArgb(0x2B, 0x40, 0x48) : chosen ? Color.FromArgb(28, 52, 38) : _hover && Enabled ? Color.FromArgb(0x2B, 0x38, 0x31) : Theme.Surface2,
            Lit ? Anim.PressMs : 0);

        protected void Box(Graphics g, float k, float radius, bool chosen, bool here)
        {
            Theme.Smooth(g);
            g.Clear(Parent?.BackColor ?? Theme.Surface);
            using var path = Theme.Round(new RectangleF(k, k, Width - 2 * k - 0.5f, Height - 2 * k - 0.5f), radius * k);
            using var b = new SolidBrush(Fill(chosen));
            using var pen = new Pen(_edge.To(Lit ? Theme.Sheikah : chosen ? here ? Theme.Ok : Theme.Warn : Theme.Border, Lit ? Anim.PressMs : 0), _line.To(Lit || chosen ? 2 : 1) * k);
            g.FillPath(b, path);
            g.DrawPath(pen, path);
            if (!Focused || !ShowFocusCues)
                return;
            using var focus = new Pen(Theme.Sheikah, 1.5f) { DashStyle = DashStyle.Dot };
            using var ring = Theme.Round(new RectangleF(4 * k, 4 * k, Width - 8 * k - 1, Height - 8 * k - 1), (radius - 2) * k);
            g.DrawPath(focus, ring);
        }

        /// <summary>Te lang: de naam inkorten, maar niet het nummer erachter. Dat is bij twee gelijke controllers het enige verschil.</summary>
        protected static string Fit(Graphics g, string title, Font font, int room)
        {
            var number = System.Text.RegularExpressions.Regex.Match(title, @" \(\d+\)$").Value;
            var name = title[..^number.Length];
            var text = title;
            while (name.Length > 1 && TextRenderer.MeasureText(g, text, font, Size.Empty, TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix).Width > room)
            {
                name = name[..^1];
                text = name.TrimEnd() + "…" + number;
            }
            return text;
        }

        protected static void Tick(Graphics g, float x, float y, float k, Color color)
        {
            using var tick = new Pen(color, 2.4f * k) { StartCap = LineCap.Round, EndCap = LineCap.Round, LineJoin = LineJoin.Round };
            g.DrawLines(tick, new[] { new PointF(x, y), new PointF(x + 4 * k, y + 4 * k), new PointF(x + 12 * k, y - 5 * k) });
        }
    }

    /// <summary>Een van de twee grote vakken.</summary>
    sealed class ChoiceCard : Choice
    {
        string _sub = "";
        bool _isKeyboard, _here;
        public string Title { get; private set; } = "";
        public bool Chosen { get; private set; }

        public void Set(bool keyboard, string title, string sub, bool chosen, bool here, bool enabled)
        {
            (_isKeyboard, Title, _sub, Chosen, _here, Enabled) = (keyboard, title, sub, chosen, here, enabled);
            BackColor = Fill(chosen);   // de hoekjes van de knop
            AccessibleName = $"{title}, {sub}" + (chosen ? L.T(", gekozen", ", chosen") : "");
            Invalidate();
        }

        protected override void OnInvalidated(InvalidateEventArgs e)
        {
            base.OnInvalidated(e);
            if (BackColor != Fill(Chosen))
                BackColor = Fill(Chosen);
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            float k = Height / (float)CardH;
            Box(g, k, 12, Chosen, _here);
            var faint = !Enabled || !_here;
            ControlsUi.Icon(g, new RectangleF(20 * k, 25 * k, 84 * k, 60 * k), _isKeyboard, Lit ? Theme.Sheikah : faint ? Theme.Muted : Theme.Text);
            using var title = Theme.Font(13f, semibold: true);
            using var sub = Theme.Font(9.5f);
            const TextFormatFlags flags = TextFormatFlags.NoPadding | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix | TextFormatFlags.VerticalCenter;
            var room = Width - (int)((120 + (Chosen ? 40 : 14)) * k);
            var hasSub = _sub.Length > 0;
            TextRenderer.DrawText(g, Fit(g, Title, title, room), title, new Rectangle((int)(120 * k), (int)((hasSub ? 10 : 22) * k), room, (int)(28 * k)), faint ? Theme.Muted : Theme.Text, flags);
            if (hasSub)
                TextRenderer.DrawText(g, _sub, sub, new Rectangle((int)(120 * k), (int)(37 * k), room, (int)(20 * k)), Chosen && !_here ? Theme.Warn : Theme.Muted, flags);
            if (Chosen)
                Tick(g, Width - 32 * k, 22 * k, k, _here ? Theme.Ok : Theme.Warn);
        }
    }

    /// <summary>Een regel in de lijst met controllers. Klik erop om ermee te spelen; rechts de knopjes voor de volgorde.</summary>
    sealed class PadRow : Choice
    {
        public readonly PadDevice Device;
        readonly string _title, _state;
        readonly bool _chosen, _here;
        readonly int _number;

        /// <summary>Tot hier mag de tekst komen; daarna de knopjes.</summary>
        [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
        public int TextRight { get; set; }

        /// <param name="number">Plek in de lijst, 0 = staat er nog niet in.</param>
        public PadRow(PadDevice device, int number, string title, string state, bool chosen, bool here)
        {
            (Device, _number, _title, _state, _chosen, _here) = (device, number, title, state, chosen, here);
            AccessibleName = (number > 0 ? $"{number}. " : "") + $"{title}, {state}" + (chosen ? L.T(", gekozen", ", chosen") : "");
        }

        /// <summary>De regel wordt breder of smaller; de knopjes blijven rechts.</summary>
        public void Widen(int width)
        {
            var more = width - Width;
            Width = width;
            TextRight += more;
            foreach (Control button in Controls)
                button.Left += more;
        }

        /// <summary>De knopjes nemen de kleur van de regel over.</summary>
        public void ShowFill()
        {
            if (BackColor != Fill(_chosen))
                BackColor = Fill(_chosen);
        }

        protected override void OnInvalidated(InvalidateEventArgs e)
        {
            base.OnInvalidated(e);
            ShowFill();
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            float k = Height / (float)RowH;
            Box(g, k, 9, _chosen, _here);
            var color = !Enabled || !_here ? Theme.Muted : Theme.Text;
            const TextFormatFlags flags = TextFormatFlags.NoPadding | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix | TextFormatFlags.VerticalCenter;
            using var bold = Theme.Font(10.5f, semibold: true);
            using var small = Theme.Font(9.5f);
            if (_number > 0)
                TextRenderer.DrawText(g, _number.ToString(), bold, new Rectangle((int)(14 * k), 0, (int)(18 * k), Height), Theme.Muted, flags);
            ControlsUi.Icon(g, new RectangleF(38 * k, 10 * k, 34 * k, 24 * k), false, Lit ? Theme.Sheikah : color);
            int left = (int)(84 * k), split = left + (TextRight - left) * 58 / 100;
            TextRenderer.DrawText(g, Fit(g, _title, bold, split - left - (int)(10 * k)), bold, new Rectangle(left, 0, split - left - (int)(10 * k), Height), color, flags);
            TextRenderer.DrawText(g, _state, small, new Rectangle(split, 0, TextRight - split - (int)((_chosen ? 30 : 6) * k), Height), _chosen && !_here ? Theme.Warn : Theme.Muted, flags);
            if (_chosen)
                Tick(g, TextRight - 22 * k, Height / 2f, k, _here ? Theme.Ok : Theme.Warn);
        }
    }
}
