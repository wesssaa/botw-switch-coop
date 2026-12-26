using System.ComponentModel;
using System.Diagnostics;

namespace BotwCoopLauncher;

/// <summary>
/// « Controller toevoegen »: bovenaan wat er al aan de pc zit maar nog niet in de lijst staat, daaronder controllers in de buurt die in
/// de koppelstand staan. Klapt uit onder zijn knop op de pagina Besturing. Een klik voegt toe of koppelt. Wat er intussen bij komt (kabel, of gekoppeld in Windows) wordt vanzelf
/// toegevoegd, want daarvoor staat dit deel open.
/// </summary>
sealed class AddController : IDisposable
{
    const int Pad = 18, RowH = 44;

    /// <summary>De inhoud van het uitgeklapte deel; de hoogte volgt wat erin staat.</summary>
    public readonly Panel Window;
    /// <summary>« Klaar » is aangeklikt.</summary>
    public event Action Finished;
    int _wide = 560;
    readonly ControlsPanel _panel;
    readonly Func<ControlsModel> _model;
    readonly BluetoothScan _bluetooth;
    readonly Func<int, int> S;
    readonly Action<string> _log;
    readonly Label _title, _message, _here, _hereNote, _near, _nearNote, _how;
    readonly FlatButton _windows, _done;
    readonly List<Item> _rows = [];
    readonly System.Windows.Forms.Timer _late = new() { Interval = 20000 };
    List<PadDevice> _before;      // wat er al was toen dit deel openging
    NearbyDevice _pairing;
    string _shown;

    /// <param name="bluetooth">Wordt hier opgeruimd.</param>
    public AddController(ControlsPanel panel, Func<ControlsModel> model, BluetoothScan bluetooth, Func<int, int> scale, Action<string> log)
    {
        (_panel, _model, _bluetooth, S, _log) = (panel, model, bluetooth, scale, log);
        Window = new Panel { BackColor = Theme.Bg };
        Window.Paint += (_, e) =>
        {
            using var edge = new Pen(Theme.Border);
            e.Graphics.DrawRectangle(edge, 0, 0, Window.Width - 1, Window.Height - 1);
        };
        Window.Resize += (_, _) => Window.Invalidate();
        Label Text(Font font, Color color) => ControlsUi.Text(Window, "", font, color, Rectangle.Empty);
        _title = Text(Theme.Display(13f), Theme.Text);
        _title.Text = L.T("Controller toevoegen", "Add controller");
        _message = Text(Theme.Font(10.5f, semibold: true), Theme.Muted);
        _here = Text(Theme.Font(10.5f, semibold: true), Theme.Text);
        _hereNote = Text(Theme.Font(9.5f), Theme.Muted);
        _near = Text(Theme.Font(10.5f, semibold: true), Theme.Text);
        _nearNote = Text(Theme.Font(9.5f), Theme.Muted);
        _how = Text(Theme.Font(9.5f), Theme.Muted);
        _here.Text = L.T("Al aangesloten", "Already connected");
        _near.Text = L.T("Bluetooth in de buurt", "Bluetooth nearby");
        _how.Text = PairingHelp;
        _windows = ControlsUi.Button(Window, L.T("Bluetooth van Windows openen", "Open Windows Bluetooth"), FlatButton.Kinds.Secondary, Rectangle.Empty, OpenWindows);
        _done = ControlsUi.Button(Window, L.T("Klaar", "Done"), FlatButton.Kinds.Primary, Rectangle.Empty, () => Finished?.Invoke());
        (_windows.TabIndex, _done.TabIndex) = (100, 101);
        _panel.DevicesChanged += Devices;
        _bluetooth.Changed += Fill;
        _bluetooth.Paired += OnPaired;
        _late.Tick += (_, _) =>
        {
            _late.Stop();
            Say(L.T("Gekoppeld, maar de controller meldt zich nog niet. Druk op een knop, of zet hem uit en weer aan.",
                "Paired, but the controller has not shown up yet. Press a button, or turn it off and on again."), Theme.Warn);
        };
        Say(L.T("Sluit hem aan met een kabel, of kies hem hieronder.", "Connect it with a cable, or choose it below."), Theme.Muted);
        Devices();
    }

    /// <summary>Zo breed (in maten van 100 %).</summary>
    public void Place(int wide)
    {
        _wide = wide;
        _shown = null;
        Fill();
    }

    internal static string PairingHelp => L.T(
        "Al eens gekoppeld met deze pc? Zet hem dan gewoon aan.\nNieuw? Zet hem in de koppelstand tot het lampje knippert:\n•  Stadia: Y en de Stadia-knop 2 tellen vasthouden\n•  Xbox: het koppelknopje bovenop 3 tellen vasthouden\n•  PlayStation: Create (PS4: Share) en de PS-knop vasthouden\n•  Switch Pro: het koppelknopje naast de USB-poort vasthouden",
        "Paired with this PC before? Then just turn it on.\nNew? Put it in pairing mode until the light flashes:\n•  Stadia: hold Y and the Stadia button for 2 seconds\n•  Xbox: hold the pair button on top for 3 seconds\n•  PlayStation: hold Create (PS4: Share) and the PS button\n•  Switch Pro: hold the sync button next to the USB port");

    public void Dispose()
    {
        _panel.DevicesChanged -= Devices;
        _bluetooth.Dispose();
        _late.Dispose();
        Window.Dispose();
    }

    void Say(string text, Color color) => (_message.Text, _message.ForeColor, _message.AccessibleName) = (text, color, text);

    // ---- aangesloten ----

    /// <summary>De lijst met aangesloten controllers is er of is veranderd.</summary>
    void Devices()
    {
        if (_panel.Devices is { } now && _model() is { } model)
        {
            _before ??= now;
            foreach (var d in now.Where(d => d.Usable && _before.All(b => b.Id != d.Id && !d.OtherConnection(b.Id))).ToList())
                Add(model, d);
            _before = _before.Concat(now.Where(d => _before.All(b => b.Id != d.Id))).ToList();
        }
        Fill();
    }

    void Add(ControlsModel model, PadDevice device)
    {
        try
        {
            var added = model.Add(device, _panel.Devices);
            _late.Stop();
            Say(added ? L.T($"{device.Title} is toegevoegd aan je lijst.", $"{device.Title} has been added to your list.")
                : L.T($"{device.Title} is verbonden en stond al in je lijst.", $"{device.Title} is connected and was already in your list."), Theme.Ok);
            _panel.Reload();
        }
        catch (Exception e) when (ControlsModel.Expected(e))
        {
            _log(L.T("Besturing niet aangepast: ", "Controls not changed: ") + e.Message);
            Say(e.Message, Theme.Warn);
        }
    }

    // ---- koppelen ----

    void Pair(NearbyDevice device)
    {
        if (_pairing != null)
            return;
        _pairing = device;
        _late.Stop();
        Say(L.T($"Koppelen met {device.Name}…", $"Pairing with {device.Name}…"), Theme.Text);
        Fill();
        _bluetooth.Pair(device);
    }

    void OnPaired(bool worked)
    {
        if (_pairing == null)
            return;
        _pairing = null;
        if (worked)
        {
            Say(L.T("Gekoppeld. Nog even wachten op de controller…", "Paired. Waiting for the controller…"), Theme.Ok);
            _late.Start();
        }
        else
            Say(L.T("Koppelen lukte niet. Zet hem opnieuw in de koppelstand en probeer het nog eens, of gebruik Bluetooth van Windows.",
                "Pairing did not work. Put it in pairing mode again and retry, or use Windows Bluetooth."), Theme.Warn);
        _log(worked ? L.T("Besturing: controller gekoppeld via Bluetooth.", "Controls: controller paired by Bluetooth.") : L.T("Besturing: koppelen via Bluetooth lukte niet.", "Controls: pairing by Bluetooth did not work."));
        Fill();
    }

    void OpenWindows()
    {
        try
        {
            Process.Start(new ProcessStartInfo("ms-settings:bluetooth") { UseShellExecute = true })?.Dispose();
            Say(L.T("Kies in Windows « Apparaat toevoegen ». Zodra je controller verbonden is, komt hij hier vanzelf in je lijst.",
                "In Windows, choose « Add device ». Once your controller is connected it is added to your list here."), Theme.Text);
        }
        catch (Exception e) when (e is Win32Exception or InvalidOperationException)
        {
            Say(L.T("Open zelf Instellingen > Bluetooth en apparaten in Windows.", "Open Settings > Bluetooth & devices in Windows yourself."), Theme.Warn);
        }
    }

    // ---- tonen ----

    (string Text, bool Rows) Near()
    {
        if (_bluetooth.State == BluetoothScan.Radio.On && _bluetooth.Nearby.Count > 0)
            return ("", true);
        return (_bluetooth.State switch
        {
            BluetoothScan.Radio.Off => L.T("Bluetooth staat uit. Zet het aan in Windows, dan zoekt de launcher verder.", "Bluetooth is off. Turn it on in Windows and the launcher keeps searching."),
            BluetoothScan.Radio.None => L.T("Deze pc heeft geen Bluetooth. Gebruik een kabel.", "This PC has no Bluetooth. Use a cable."),
            BluetoothScan.Radio.Failed => L.T("Zoeken lukt hier niet. Koppel hem met de knop hieronder in Windows; daarna komt hij vanzelf in je lijst.",
                "Searching does not work here. Pair it in Windows with the button below; it is then added to your list."),
            _ => L.T("Zoeken…", "Searching…"),
        }, false);
    }

    void Fill()
    {
        if (Window.IsDisposed)
            return;
        var model = _model();
        var found = _panel.Devices ?? [];
        var listed = model == null ? [] : ControlsModel.Match(model.Order(), found);
        var loose = found.Where(d => d.Usable && !listed.Contains(d)).ToList();
        var titles = PadDevice.Titles(loose);
        var note = model != null && ControlsModel.Running(model.Exe) ? L.T("Ryujinx staat open. Sluit hem eerst, dan zoekt de launcher verder.", "Ryujinx is open. Close it first, then the launcher keeps searching.")
            : _panel.Devices == null ? L.T("Zoeken…", "Searching…")
            : found.Count == 0 ? L.T("Er is nu geen controller aangesloten.", "No controller is connected now.")
            : L.T("Wat nu is aangesloten staat al in je lijst.", "What is connected now is already in your list.");
        var (nearText, nearRows) = Near();
        List<(string Key, string Title, string Action, bool Enabled, Action Click)> rows =
        [
            .. loose.Select((d, i) => ("h" + d.Id, titles[i], L.T("Toevoegen", "Add"), true, (Action)(() => { Add(model, d); Fill(); }))),
            .. (nearRows ? _bluetooth.Nearby.Take(5) : []).Select(d => ("b" + d.Number, d.Name, d == _pairing ? L.T("Koppelen…", "Pairing…") : L.T("Koppelen", "Pair"), _pairing == null, (Action)(() => Pair(d)))),
        ];
        var shown = string.Join("\n", rows.Select(r => $"{r.Key}|{r.Title}|{r.Action}")) + "\n" + note + "\n" + nearText;
        if (shown == _shown)
            return;
        var first = _shown == null;
        _shown = shown;
        void Build()
        {
            var focused = _rows.FirstOrDefault(r => r.Focused)?.Key;
            Window.SuspendLayout();
            int room = S(_wide - 2 * Pad);
            foreach (var (label, height) in new[] { (_title, 28), (_message, 44), (_here, 24), (_hereNote, 22), (_near, 24), (_nearNote, 40), (_how, 132) })
                label.SetBounds(S(Pad), 0, room, S(height));
            _title.Top = S(12);
            _message.Top = S(42);
            _windows.SetBounds(S(Pad), 0, S(280), S(38));
            _done.SetBounds(S(_wide - Pad - 140), 0, S(140), S(38));
            foreach (var old in _rows)
                old.Dispose();
            _rows.Clear();
            int y = S(92);
            void Put(Control c, bool show, int gap = 0)
            {
                (c.Top, c.Visible) = (y, show);
                if (show)
                    y += c.Height + S(gap);
            }
            void Rows(IEnumerable<(string Key, string Title, string Action, bool Enabled, Action Click)> some)
            {
                foreach (var (key, title, action, enabled, click) in some)
                {
                    var row = new Item(key, title, action) { Bounds = new Rectangle(S(Pad), y, room, S(RowH)), Enabled = enabled, TabIndex = _rows.Count, BackColor = Theme.Bg };
                    row.Click += (_, _) => { if (Window.IsHandleCreated) Window.BeginInvoke(click); else click(); };
                    _rows.Add(row);
                    Window.Controls.Add(row);
                    y += S(RowH + 6);
                }
            }
            Put(_here, true, 2);
            _hereNote.Text = note;
            Put(_hereNote, loose.Count == 0);
            Rows(rows.Take(loose.Count));
            y += S(12);
            Put(_near, true, 2);
            _nearNote.Text = nearText;
            Put(_nearNote, !nearRows);
            Rows(rows.Skip(loose.Count));
            y += S(8);
            Put(_how, true, 10);
            (_windows.Top, _done.Top) = (y, y);
            Window.Size = new Size(S(_wide), y + S(38 + 18));
            Window.ResumeLayout();
            if (focused != null)
                ((Control)_rows.FirstOrDefault(r => r.Key == focused && r.Enabled) ?? _done).Focus();
        }
        if (first)
            Build();
        else
            Anim.Over(Window, Build);
    }

    // Voor de tests.
    internal string MessageForTest => _message.Text;
    internal string NearForTest => _nearNote.Text;
    internal IReadOnlyList<string> RowsForTest => _rows.Select(r => $"{r.Title}: {r.Action}").ToList();
    internal void ClickForTest(int row) => _rows[row].ClickForTest(Window);

    /// <summary>Een controller die je kunt toevoegen of koppelen.</summary>
    sealed class Item : ControlsPanel.Choice
    {
        public readonly string Key, Title, Action;

        public Item(string key, string title, string action)
        {
            (Key, Title, Action) = (key, title, action);
            AccessibleRole = AccessibleRole.PushButton;
            AccessibleName = $"{title}: {action}";
        }

        internal void ClickForTest(Control window)
        {
            OnClick(EventArgs.Empty);
            if (window.IsHandleCreated)
                Application.DoEvents();   // de klik zelf komt een tel later (BeginInvoke)
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            float k = Height / (float)RowH;
            Box(g, k, 9, false, true);
            const TextFormatFlags flags = TextFormatFlags.NoPadding | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix | TextFormatFlags.VerticalCenter;
            using var bold = Theme.Font(10.5f, semibold: true);
            ControlsUi.Icon(g, new RectangleF(16 * k, 10 * k, 34 * k, 24 * k), false, Enabled ? Theme.Text : Theme.Muted);
            int left = (int)(62 * k), right = Width - (int)(130 * k);
            TextRenderer.DrawText(g, Fit(g, Title, bold, right - left), bold, new Rectangle(left, 0, right - left, Height), Enabled ? Theme.Text : Theme.Muted, flags);
            TextRenderer.DrawText(g, Action, bold, new Rectangle(right, 0, (int)(114 * k), Height), Enabled ? Theme.Sheikah : Theme.Muted, flags | TextFormatFlags.Right);
        }
    }
}
