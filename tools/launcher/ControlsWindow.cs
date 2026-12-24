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

/// <summary>Melding onderin het hoofdvenster na een wissel vanzelf, met de weg terug. Neemt de focus niet over en gaat na 30 s weg.</summary>
sealed class ControlsNotice : Form
{
    readonly Form _main;
    readonly Func<int, int> S;
    readonly System.Windows.Forms.Timer _gone = new() { Interval = 30000 };

    protected override bool ShowWithoutActivation => true;

    public ControlsNotice(Form main, Func<int, int> scale, ControlsModel model, PadDevice device, bool saved, Action<string> log)
    {
        (_main, S) = (main, scale);
        const int width = 520, height = 116;
        FormBorderStyle = FormBorderStyle.None;
        ShowInTaskbar = false;
        StartPosition = FormStartPosition.Manual;
        BackColor = Theme.Surface;
        ClientSize = new Size(S(width), S(height));
        var title = saved ? L.T($"Je speelt nu met: {device.Title}", $"You now play with: {device.Title}")
            : L.T($"Straks speel je met: {device.Title}", $"Next time you play with: {device.Title}");
        ControlsUi.Text(this, title, Theme.Display(12.5f), Theme.Text, new Rectangle(S(68), S(14), S(width - 84), S(24))).AutoEllipsis = true;
        ControlsUi.Text(this, saved ? L.T("Deze controller is er, dus vanzelf gekozen voor Zelda.", "This controller is connected, so chosen for Zelda automatically.")
            : L.T("Ryujinx is nog open. Het gebeurt zodra je hem sluit.", "Ryujinx is still open. It happens once you close it."),
            Theme.Font(9.5f), Theme.Muted, new Rectangle(S(68), S(40), S(width - 84), S(20)));
        var back = model.Previous;
        if (back != null)
            ControlsUi.Button(this, L.T($"Terug naar {back.Title}", $"Back to {back.Title}"), FlatButton.Kinds.Secondary, new Rectangle(S(68), S(70), S(300), S(32)), () =>
            {
                try { model.Back(); }
                catch (Exception e) when (ControlsModel.Expected(e)) { log(L.T("Besturing niet aangepast: ", "Controls not changed: ") + e.Message); }
                Close();
            });
        ControlsUi.Button(this, L.T("Goed", "OK"), FlatButton.Kinds.Primary, new Rectangle(S(width - 16 - 110), S(70), S(110), S(32)), Close);
        Paint += (_, e) =>
        {
            Theme.Smooth(e.Graphics);
            using var pen = new Pen(Theme.Sheikah, 1.5f);
            e.Graphics.DrawRectangle(pen, 0.75f, 0.75f, Width - 1.5f, Height - 1.5f);
            ControlsUi.Icon(e.Graphics, new RectangleF(S(18), S(18), S(36), S(26)), device.IsKeyboard, Theme.Sheikah);
        };
        _gone.Tick += (_, _) => Close();
        main.Move += Place;
        main.Resize += Place;
        Place(null, null);
    }

    protected override void OnShown(EventArgs e)
    {
        base.OnShown(e);
        Place(null, null);
        _gone.Start();
    }

    void Place(object sender, EventArgs e)
    {
        var area = _main.RectangleToScreen(_main.ClientRectangle);
        Location = new Point(area.X + (area.Width - Width) / 2, area.Bottom - Height - S(16));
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
/// Het onderdeel « Besturing » van de instellingen, altijd uitgeklapt: toetsenbord of controller, bij meer controllers welke, en in
/// het gekozen vak de knop naar « Indeling aanpassen ». Zoekt naar controllers zolang het in beeld is en Ryujinx dicht is.
/// </summary>
sealed class ControlsPanel : Panel
{
    public const int W = 782, H = 328;
    const int Left0 = 14, Wide = W - Left0, CardW = (Wide - 14) / 2, CardTop = 74, CardH = 118, ChipTop = CardTop + CardH + 7, ChipH = 42, MotionTop = 248, Bottom0 = H - 38;
    readonly Func<ControlsModel> _find;
    readonly Func<int, int> S;
    readonly Action<string> _log;
    readonly bool _live;
    readonly Label _note;
    readonly ChoiceCard _keyboard, _pad;
    readonly Panel _chips;
    readonly BigCheck _auto, _motion;
    readonly Label _motionNote;
    readonly FlatButton _back;
    readonly System.Windows.Forms.Timer _timer = new() { Interval = 2000 };
    ControlsModel _model;
    ControllerScan _scan;
    string _scanExe;
    PadDevice _shown;       // de controller in het vak rechts, null = geen
    bool _failed, _open, _loading;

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
        Size = new Size(S(W), S(H));
        ControlsUi.Text(this, L.T("Waarmee speel je Zelda?", "What do you play Zelda with?"), Theme.Display(15f), Theme.Text, new Rectangle(S(12), S(4), S(Wide), S(28)));
        _note = ControlsUi.Text(this, "", Theme.Font(9.5f), Theme.Muted, new Rectangle(S(Left0), S(34), S(Wide), S(40)));
        _keyboard = new ChoiceCard(S) { Bounds = new Rectangle(S(Left0), S(CardTop), S(CardW), S(CardH)), TabIndex = 0 };
        _pad = new ChoiceCard(S) { Bounds = new Rectangle(S(W - CardW), S(CardTop), S(CardW), S(CardH)), TabIndex = 1 };
        _keyboard.Click += (_, _) => Choose(PadDevice.Keyboard);
        _pad.Click += (_, _) => Choose(_shown);
        _keyboard.Edit.Click += (_, _) => EditButtons();
        _pad.Edit.Click += (_, _) => EditButtons();
        _chips = new Panel { Bounds = new Rectangle(S(Left0), S(ChipTop), S(Wide), S(ChipH)), BackColor = back, TabIndex = 2 };
        _auto = new BigCheck { Label = L.T("Nieuwe controller vanzelf gebruiken", "Use a new controller automatically"), TabIndex = 3, BackColor = back };
        _auto.Size = _auto.Measure();
        _auto.Location = new Point(S(Left0), S(Bottom0));
        _auto.CheckedChanged += (_, _) =>
        {
            if (_loading || _model == null)
                return;
            _model.Settings.AutoController = _auto.Checked;
            _model.Settings.Save();
        };
        _motion = new BigCheck { Label = L.T("Bewegingsbesturing", "Motion controls"), TabIndex = 3, BackColor = back };
        _motion.Size = _motion.Measure();
        _motion.Location = new Point(S(Left0), S(MotionTop));
        _motion.CheckedChanged += (_, _) =>
        {
            if (!_loading && _model != null)
                Do(() => _model.SetMotion(_motion.Checked));
        };
        _motionNote = ControlsUi.Text(this, "", Theme.Font(10.5f), Theme.Text, new Rectangle(S(Left0), S(MotionTop), S(Wide), S(36)));
        _motionNote.TextAlign = ContentAlignment.MiddleLeft;
        Controls.AddRange([_keyboard, _pad, _chips, _motion, _auto]);
        var help = ControlsUi.Button(this, L.T("Co-op-knoppen", "Co-op buttons"), FlatButton.Kinds.Secondary, new Rectangle(S(W - 140), S(Bottom0), S(140), S(36)), () => ControlsGuide.Show(FindForm(), S));
        help.TabIndex = 5;
        var backX = _auto.Right + S(10);
        _back = ControlsUi.Button(this, "", FlatButton.Kinds.Secondary, new Rectangle(backX, S(Bottom0), help.Left - S(10) - backX, S(36)), () => Do(() => _model.Back()));
        _back.TabIndex = 4;
        _timer.Tick += (_, _) => Look();
        Reload();
    }

    protected override void OnVisibleChanged(EventArgs e)
    {
        base.OnVisibleChanged(e);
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
        var search = open && _model != null && !ControlsModel.Running(_model.Exe);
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
        Devices = devices ?? Devices;
        _pad.Lit = false;
        Reload();
        DevicesChanged?.Invoke();
    }

    internal void OnPressed(PadState state)
    {
        if (_shown?.Id == state.Id)
            _pad.Lit = state.Down.Count > 0;
        foreach (var chip in _chips.Controls.OfType<PadChip>())
            if (chip.Device.Id == state.Id)
                chip.Lit = state.Down.Count > 0;
        Pressed?.Invoke(state);
    }

    void Choose(PadDevice device)
    {
        if (device == null || _model?.Now() is not { } now || now.Id == device.Id)
            return;
        var pads = Devices ?? [];
        if (!IsHandleCreated)
            Do(() => _model.Choose(device, pads));
        else
            BeginInvoke(() => Do(() => _model.Choose(device, pads)));   // na de klik: het vakje zelf kan erbij verdwijnen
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
        Reload();
    }

    /// <summary>Alles opnieuw invullen. Ook van buiten, als de launcher zelf een controller heeft gekozen.</summary>
    public void Reload()
    {
        _model = _find();
        var now = _model?.Now();
        var current = RyujinxInput.DeviceOf(now?.Entry);
        var pads = Devices ?? [];
        // De gekozen controller staat er altijd bij, ook als hij niet is aangesloten.
        var all = new List<PadDevice>(pads);
        if (current is { IsKeyboard: false } && all.All(d => d.Id != current.Id))
            all.Insert(0, current);
        var titles = PadDevice.Titles(all);
        bool Here(PadDevice d) => pads.Any(p => p.Id == d.Id);
        var last = _shown;
        _shown = current is { IsKeyboard: false } ? all.First(d => d.Id == current.Id)
            : all.FirstOrDefault(d => d.Id == last?.Id) ?? all.FirstOrDefault(d => d.Usable) ?? all.FirstOrDefault();

        _keyboard.Set(true, PadDevice.Keyboard.Title, L.T("Is er altijd", "Always there"), current is { IsKeyboard: true }, true, now != null);
        var here = _shown != null && Here(_shown);
        // Weten we nog niet wat er is (net open, of Ryujinx loopt), dan ook niet zeggen dat hij weg is.
        var known = Devices != null && _scan != null || !_live;
        _pad.Set(false, _shown == null ? "Controller" : titles[all.IndexOf(_shown)],
            here ? State(_shown) : _failed ? L.T("Zoeken lukt niet", "Searching does not work") : _scan != null && Devices == null ? L.T("Zoeken…", "Searching…")
                : !known ? "" : _shown == null ? L.T("Geen gevonden", "None found") : L.T("Niet aangesloten", "Not connected"),
            current is { IsKeyboard: false }, here || !known && _shown != null, now != null && _shown != null);
        Chips(all, titles, now, Here, known);

        _loading = true;
        _auto.Checked = _model?.Settings.AutoController ?? true;
        _motion.Checked = RyujinxInput.Motion(now?.Entry);
        _loading = false;
        ShowMotion(now?.Entry, current is { IsKeyboard: false } ? _shown : current);
        _auto.Visible = _model != null;
        var previous = now == null ? null : _model.Previous;
        _back.Visible = previous != null;
        if (previous != null)
            _back.Text = L.T($"Terug naar {previous.Title}", $"Back to {previous.Title}");
        (_note.Text, _note.ForeColor) = Note(now, current, pads, known);
    }

    /// <summary>De knop alleen als hij iets doet; anders rustig zeggen waarom niet.</summary>
    void ShowMotion(JsonObject entry, PadDevice device)
    {
        _motion.Visible = HasMotion = device is { IsKeyboard: false } && (device.Motion == true || RyujinxInput.MotionFromElsewhere(entry));
        var x = HasMotion ? _motion.Right + S(12) : S(Left0);
        _motionNote.SetBounds(x, S(MotionTop), S(W) - x, S(36));
        _motionNote.Text = device == null ? ""
            : HasMotion ? L.T("Mik door te bewegen. Sommige heiligdommen hebben het nodig.",
                "Aim your bow by moving the controller. Some shrines need it.")
            : device.IsKeyboard ? L.T("Bewegingsbesturing kan alleen met een controller die een bewegingssensor heeft.", "Motion controls only work with a controller that has a motion sensor.")
            : device.Motion == null ? L.T("Is je controller aangesloten en Zelda dicht? Dan zie je hier of hij een bewegingssensor heeft.", "Once your controller is connected and Zelda is closed, you see here if it has a motion sensor.")
            : L.T("Bewegingsbesturing: kan niet, deze controller heeft geen bewegingssensor.", "Motion controls: not possible, this controller has no motion sensor.");
    }

    static string State(PadDevice d) => !d.Usable ? L.T("Sluit ook de andere Joy-Con aan", "Connect the other Joy-Con too")
        : d.Connection.Length > 0 ? L.T($"Aangesloten via {d.Connection}", $"Connected by {d.Connection}") : L.T("Aangesloten", "Connected");

    /// <summary>Bij meer dan een controller: welke.</summary>
    void Chips(List<PadDevice> all, List<string> titles, RyujinxInput.Current now, Func<PadDevice, bool> here, bool known)
    {
        var focused = _chips.Controls.OfType<PadChip>().FirstOrDefault(c => c.Focused)?.Device.Id;
        _chips.SuspendLayout();
        foreach (var old in _chips.Controls.Cast<Control>().ToList())
            old.Dispose();
        _chips.Visible = all.Count > 1;
        for (int i = 0; all.Count > 1 && i < all.Count; i++)
        {
            var device = all[i];
            int gap = S(8), width = (_chips.Width - gap * (all.Count - 1)) / all.Count;
            var chip = new PadChip(device, titles[i], device.Id == now?.Id, here(device) || !known)
            {
                Bounds = new Rectangle(i * (width + gap), 0, width, S(ChipH)), Enabled = now != null, TabIndex = i, BackColor = BackColor,
            };
            chip.Click += (_, _) => Choose(device);
            _chips.Controls.Add(chip);
            if (device.Id == focused)
                chip.Focus();
        }
        _chips.ResumeLayout();
    }

    (string, Color) Note(RyujinxInput.Current now, PadDevice current, List<PadDevice> pads, bool known)
    {
        if (_model == null)
            return (L.T("Dit werkt als bij Bestanden een Ryujinx is gekozen. Speel je met Eden, kies je controller dan in Eden zelf.",
                "This works once a Ryujinx is chosen under Files. If you play with Eden, choose your controller in Eden itself."), Theme.Muted);
        if (now == null)
            return (ControlsModel.Unreadable, Theme.Warn);
        if (_model.Waiting)
            return (L.T("Onthouden. Ryujinx staat nog open: je keuze gaat in zodra je Ryujinx sluit.", "Remembered. Ryujinx is still open: your choice takes effect once you close Ryujinx."), Theme.Warn);
        if (_failed)
            return (L.T("Zoeken naar controllers lukt niet met deze Ryujinx. Kies je controller dan in Ryujinx zelf: Options > Settings > Input.",
                "Searching for controllers does not work with this Ryujinx. Choose your controller in Ryujinx itself: Options > Settings > Input."), Theme.Warn);
        if (now.Entry == null)
            return (L.T("Er is nog niets gekozen. Klik op het toetsenbord of op je controller.", "Nothing chosen yet. Click the keyboard or your controller."), Theme.Warn);
        if (_live && _scan == null && ControlsModel.Running(_model.Exe))
            return (L.T("Ryujinx staat open. Zoeken naar controllers gaat verder zodra je hem sluit.", "Ryujinx is open. Searching for controllers continues once you close it."), Theme.Muted);
        if (!known)
            return ("", Theme.Muted);
        if (current is { Usable: false })
            return (L.T("Een losse Joy-Con heeft te weinig knoppen voor Zelda. Sluit ook de andere aan.", "A single Joy-Con has too few buttons for Zelda. Connect the other one too."), Theme.Warn);
        if (!now.Works(pads))
            return (L.T("Je controller is nu niet aangesloten. Zet hem gerust later aan: hij doet dan vanzelf mee, ook als Zelda al loopt.",
                "Your controller is not connected now. Feel free to turn it on later: it then joins in by itself, even if Zelda is already running."), Theme.Warn);
        var text = pads.Count == 0
            ? L.T("Controller aansluiten? Doe het met een kabel of Bluetooth, dan verschijnt hij hier vanzelf.", "Connecting a controller? Use a cable or Bluetooth and it appears here by itself.")
            : L.T("Klik op wat je gebruikt. Druk je op een knop, dan licht die controller op.", "Click what you use. When you press a button, that controller lights up.");
        text += now.ZeldaOnly ? L.T(" Je keuze geldt alleen voor Zelda.", " Your choice is only for Zelda.")
            : L.T(" Je keuze geldt voor al je Ryujinx-spellen.", " Your choice is for all your Ryujinx games.");
        if (now.Others.Count > 1)
            text += L.T(" Wisselen tijdens het spelen staat in Ryujinx aan.", " Switching while playing is on in Ryujinx.");
        return (text, Theme.Muted);
    }

    void EditButtons()
    {
        if (_model?.Now()?.Entry == null)
            return;
        using var window = new ButtonsWindow(_model, this, S);
        window.ShowDialog(FindForm());
        Reload();
    }

    // Voor de tests: wat er staat.
    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    internal bool HasMotion { get; private set; }
    internal bool MotionForTest => _motion.Checked;
    internal string MotionNoteForTest => _motionNote.Text;
    internal void ToggleMotionForTest() => _motion.Checked = !_motion.Checked;
    internal string PadTitleForTest => _pad.Title;
    internal bool PadChosenForTest => _pad.Chosen;
    internal bool KeyboardChosenForTest => _keyboard.Chosen;
    internal int ChipsForTest => _chips.Controls.Count;
    internal bool EditForTest(bool keyboard) => (keyboard ? _keyboard : _pad).HasEdit;
    internal void ClickForTest(bool keyboard) => Choose(keyboard ? PadDevice.Keyboard : _shown);

    /// <summary>Iets om te kiezen: klik, Enter of spatie.</summary>
    abstract class Choice : Painted
    {
        protected bool _hover;
        bool _lit;

        [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
        public bool Lit { get => _lit; set { if (_lit != value) { _lit = value; Invalidate(); } } }

        protected Choice()
        {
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

        protected Color Fill(bool chosen) => Lit ? Color.FromArgb(0x2B, 0x40, 0x48) : chosen ? Color.FromArgb(28, 52, 38) : _hover && Enabled ? Color.FromArgb(0x2B, 0x38, 0x31) : Theme.Surface2;

        protected void Box(Graphics g, float k, float radius, bool chosen, bool here)
        {
            Theme.Smooth(g);
            g.Clear(Parent?.BackColor ?? Theme.Surface);
            using var path = Theme.Round(new RectangleF(k, k, Width - 2 * k - 0.5f, Height - 2 * k - 0.5f), radius * k);
            using var b = new SolidBrush(Fill(chosen));
            using var pen = new Pen(Lit ? Theme.Sheikah : chosen ? here ? Theme.Ok : Theme.Warn : Theme.Border, (Lit || chosen ? 2f : 1f) * k);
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
        public readonly FlatButton Edit;
        string _sub = "";
        bool _isKeyboard, _here;
        public string Title { get; private set; } = "";
        public bool Chosen { get; private set; }
        public bool HasEdit { get; private set; }

        public ChoiceCard(Func<int, int> S)
        {
            var text = L.T("Indeling aanpassen", "Change layout");
            Edit = new FlatButton { Text = text, AccessibleName = text, Kind = FlatButton.Kinds.Secondary, Visible = false };
            Edit.SetBounds(S(120), S(68), S(190), S(36));
            Controls.Add(Edit);
        }

        public void Set(bool keyboard, string title, string sub, bool chosen, bool here, bool enabled)
        {
            (_isKeyboard, Title, _sub, Chosen, _here, Enabled) = (keyboard, title, sub, chosen, here, enabled);
            Edit.Visible = HasEdit = chosen && enabled;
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
            // Zonder knop staat de tekst in het midden van het vak.
            float top = HasEdit ? 0 : 20;
            ControlsUi.Icon(g, new RectangleF(20 * k, 29 * k, 84 * k, 60 * k), _isKeyboard, Lit ? Theme.Sheikah : faint ? Theme.Muted : Theme.Text);
            using var title = Theme.Font(13f, semibold: true);
            using var sub = Theme.Font(9.5f);
            const TextFormatFlags flags = TextFormatFlags.NoPadding | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix | TextFormatFlags.VerticalCenter;
            var room = Width - (int)((120 + (Chosen ? 40 : 14)) * k);
            var hasSub = _sub.Length > 0;
            TextRenderer.DrawText(g, Fit(g, Title, title, room), title, new Rectangle((int)(120 * k), (int)(((hasSub ? 12 : 24) + top) * k), room, (int)(28 * k)), faint ? Theme.Muted : Theme.Text, flags);
            if (hasSub)
                TextRenderer.DrawText(g, _sub, sub, new Rectangle((int)(120 * k), (int)((40 + top) * k), room, (int)(20 * k)), Chosen && !_here ? Theme.Warn : Theme.Muted, flags);
            if (Chosen)
                Tick(g, Width - 32 * k, 22 * k, k, _here ? Theme.Ok : Theme.Warn);
        }
    }

    /// <summary>Een van meer controllers.</summary>
    sealed class PadChip : Choice
    {
        public readonly PadDevice Device;
        readonly string _title;
        readonly bool _chosen, _here;

        public PadChip(PadDevice device, string title, bool chosen, bool here)
        {
            (Device, _title, _chosen, _here) = (device, title, chosen, here);
            AccessibleName = title + (here ? "" : L.T(", niet aangesloten", ", not connected")) + (chosen ? L.T(", gekozen", ", chosen") : "");
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            float k = Height / (float)ChipH;
            Box(g, k, 9, _chosen, _here);
            var color = !Enabled || !_here ? Theme.Muted : Theme.Text;
            ControlsUi.Icon(g, new RectangleF(12 * k, 9 * k, 34 * k, 24 * k), false, Lit ? Theme.Sheikah : color);
            using var font = Theme.Font(9.5f, semibold: _chosen);
            var room = Width - (int)((54 + (_chosen ? 32 : 8)) * k);
            TextRenderer.DrawText(g, Fit(g, _title, font, room), font, new Rectangle((int)(54 * k), 0, room, Height), color,
                TextFormatFlags.NoPadding | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix | TextFormatFlags.VerticalCenter);
            if (_chosen)
                Tick(g, Width - 26 * k, Height / 2f, k, _here ? Theme.Ok : Theme.Warn);
        }
    }
}
