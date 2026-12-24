using System.ComponentModel;
using System.Drawing.Drawing2D;
using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>
/// Venster « Indeling aanpassen »: links en rechts de knoppen van de Switch met wat je er nu voor indrukt, in het midden de
/// controller. Klik een knop aan en druk op je controller of toetsenbord. Elke wijziging wordt meteen bewaard.
/// </summary>
sealed class ButtonsWindow : Form, IMessageFilter
{
    const int W = 984, Side = 296, RowH = 30, Gap = 4, Top0 = 104;
    static readonly string[] s_left = ["ZL", "L", "Minus", "LeftStick", "LeftUp", "LeftDown", "LeftLeft", "LeftRight", "LeftClick", "Up", "Down", "Left", "Right"];
    static readonly string[] s_right = ["ZR", "R", "Plus", "A", "B", "X", "Y", "RightStick", "RightUp", "RightDown", "RightLeft", "RightRight", "RightClick"];

    readonly ControlsModel _model;
    readonly ControlsPanel _parent;
    readonly Func<int, int> S;
    readonly PadPicture _picture;
    readonly List<Row> _rows = new();
    readonly Label _hint;
    readonly FlatButton _clear, _cancel, _undoButton, _original;
    readonly DeadZoneBar _leftZone, _rightZone;
    readonly BigCheck _rumble;
    readonly Stack<JsonObject> _undo = new();
    readonly System.Windows.Forms.Timer _limit = new() { Interval = 10000 };
    readonly HashSet<string> _keysDown = new();
    readonly bool _physical;
    readonly PadDevice _device;
    JsonObject _entry;
    PadState _state;
    RyujinxInput.Slot _waiting;
    bool _loading;

    public ButtonsWindow(ControlsModel model, ControlsPanel parent, Func<int, int> scale)
    {
        (_model, _parent, S) = (model, parent, scale);
        _physical = model.PhysicalKeys;
        _entry = model.Now()?.Entry ?? new JsonObject();
        var id = RyujinxInput.IdOf(_entry);
        _device = parent.Devices?.FirstOrDefault(d => d.Id == id) ?? RyujinxInput.DeviceOf(_entry) ?? PadDevice.Keyboard;
        Text = L.T("Indeling aanpassen", "Change layout");
        FormBorderStyle = FormBorderStyle.FixedDialog;
        StartPosition = FormStartPosition.CenterParent;
        (MinimizeBox, MaximizeBox, ShowInTaskbar, KeyPreview) = (false, false, false, true);
        (BackColor, ForeColor, Font) = (Theme.Bg, Theme.Text, Theme.Font(10f));
        ControlsUi.Dress(this);

        ControlsUi.Text(this, _device.Title, Theme.Display(18f), Theme.Text, new Rectangle(S(24), S(20), S(W - 48), S(36))).AutoEllipsis = true;
        ControlsUi.Text(this, _device.IsKeyboard
                ? L.T("Links staat de knop van de Switch, rechts jouw toets. Klik er een aan en druk dan op de toets die je wilt.", "On the left is the Switch button, on the right your key. Click one, then press the key you want.")
                : L.T("Links staat de knop van de Switch, rechts jouw knop. Klik er een aan en druk dan op de knop die je wilt.", "On the left is the Switch button, on the right your button. Click one, then press the button you want."),
            Theme.Font(10f), Theme.Muted, new Rectangle(S(24), S(60), S(W - 48), S(24)));

        var slots = RyujinxInput.SlotsOf(_entry);
        int bottom = 0;
        foreach (var (keys, x) in new[] { (s_left, 24), (s_right, W - 24 - Side) })
        {
            int y = Top0;
            foreach (var slot in keys.Select(key => slots.FirstOrDefault(s => s.Key == key)).Where(s => s != null))
            {
                var row = new Row(slot) { Bounds = new Rectangle(S(x), S(y), S(Side), S(RowH)), TabIndex = _rows.Count };
                row.Click += (_, _) => Wait(slot);
                row.MouseEnter += (_, _) => ShowOnPicture();
                row.MouseLeave += (_, _) => ShowOnPicture();
                row.GotFocus += (_, _) => ShowOnPicture();
                _rows.Add(row);
                Controls.Add(row);
                y += RowH + Gap;
            }
            bottom = Math.Max(bottom, y);
        }

        const int mid = 24 + Side + 12, midW = W - 2 * mid;
        _picture = new PadPicture { Bounds = new Rectangle(S(mid), S(Top0), S(midW), S(222)) };
        Controls.Add(_picture);
        _hint = ControlsUi.Text(this, "", Theme.Font(10.5f, semibold: true), Theme.Text, new Rectangle(S(mid), S(Top0 + 226), S(midW), S(42)));
        _hint.TextAlign = ContentAlignment.MiddleCenter;
        _clear = ControlsUi.Button(this, L.T("Leeg laten", "Leave empty"), FlatButton.Kinds.Secondary, new Rectangle(S(mid + 24), S(Top0 + 272), S(midW / 2 - 30), S(32)), () => Set(RyujinxInput.Unbound));
        _cancel = ControlsUi.Button(this, L.T("Toch niet", "Never mind"), FlatButton.Kinds.Secondary, new Rectangle(S(mid + midW / 2 + 6), S(Top0 + 272), S(midW / 2 - 30), S(32)), () => Stop(""));

        int row2 = bottom + 12;
        if (!_device.IsKeyboard)
        {
            _leftZone = new DeadZoneBar(L.T("Dode zone linker stick", "Left stick dead zone")) { Bounds = new Rectangle(S(24), S(row2), S(Side), S(44)) };
            _rightZone = new DeadZoneBar(L.T("Dode zone rechter stick", "Right stick dead zone")) { Bounds = new Rectangle(S(W - 24 - Side), S(row2), S(Side), S(44)) };
            _leftZone.Chosen += v => Change(e => RyujinxInput.SetDeadZone(e, true, v));
            _rightZone.Chosen += v => Change(e => RyujinxInput.SetDeadZone(e, false, v));
            _rumble = new BigCheck { Label = L.T("Trillen", "Rumble") };
            _rumble.Size = _rumble.Measure();
            _rumble.Location = new Point(S(W / 2) - _rumble.Width / 2, S(row2 + 4));
            _rumble.CheckedChanged += (_, _) =>
            {
                if (!_loading)
                    Change(e => RyujinxInput.SetRumble(e, _rumble.Checked));
            };
            Controls.AddRange([_leftZone, _rightZone, _rumble]);
            ControlsUi.Text(this, L.T("Loopt Link vanzelf of draait de camera vanzelf? Maak de dode zone van die stick groter.", "Does Link walk or the camera turn by itself? Make the dead zone of that stick bigger."),
                Theme.Font(9f), Theme.Muted, new Rectangle(S(24), S(row2 + 50), S(W - 48), S(20)));
            row2 += 50 + 20;
        }
        row2 += 14;
        int bx = 24;
        FlatButton Bottom(string text, int width, Action click)
        {
            var button = ControlsUi.Button(this, text, FlatButton.Kinds.Secondary, new Rectangle(S(bx), S(row2), S(width), S(42)), click);
            bx += width + 12;
            return button;
        }
        Bottom(L.T("Standaard knoppen", "Default buttons"), 190, () => Replace(RyujinxInput.Default(_device, RyujinxInput.Sdl3(_model.Exe))));
        _undoButton = Bottom(L.T("Ongedaan maken", "Undo"), 170, Undo);
        _original = Bottom(L.T("Zoals in Ryujinx ingesteld", "As set up in Ryujinx"), 230, () => Replace(new ControlsMemory().FromRyujinx(_device.Id)));
        ControlsUi.Button(this, L.T("Klaar", "Done"), FlatButton.Kinds.Primary, new Rectangle(S(W - 24 - 160), S(row2), S(160), S(42)), Close);
        ClientSize = new Size(S(W), S(row2 + 42 + 22));

        _limit.Tick += (_, _) => Stop(_device.IsKeyboard ? L.T("Geen toets gezien. Klik de knop nog eens aan.", "No key seen. Click the button again.")
            : L.T("Geen knop gevoeld. Klik nog eens en druk stevig.", "No button felt. Click again and press firmly."));
        _parent.Pressed += OnPressed;
        _parent.DevicesChanged += Connection;
        Application.AddMessageFilter(this);
        Reload();
        Stop("");
        Connection();
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
        {
            Application.RemoveMessageFilter(this);
            _parent.Pressed -= OnPressed;
            _parent.DevicesChanged -= Connection;
            _limit.Dispose();
        }
        base.Dispose(disposing);
    }

    bool Connected => _device.IsKeyboard || _parent.Devices?.Any(d => d.Id == _device.Id) == true;

    void Connection()
    {
        if (!Connected)
            Stop(L.T("Sluit deze controller aan om knoppen te kiezen.", "Connect this controller to choose buttons."), Theme.Warn);
        else if (_waiting == null)
            Stop("");
    }

    // ---- een knop kiezen ----

    internal void Wait(RyujinxInput.Slot slot)
    {
        if (!Connected)
        {
            Connection();
            return;
        }
        _waiting = slot;
        _limit.Stop();
        _limit.Start();
        _hint.ForeColor = Theme.Accent;
        _hint.Text = slot.Field == "joystick" ? L.T($"Duw de stick opzij die je als {Lower(slot)} wilt", $"Push the stick you want as {Lower(slot)}")
            : _device.IsKeyboard ? L.T($"Druk op de toets voor: {slot.Label}", $"Press the key for: {slot.Label}") : L.T($"Druk op de knop voor: {slot.Label}", $"Press the button for: {slot.Label}");
        (_clear.Visible, _cancel.Visible) = (true, true);
        foreach (var row in _rows)
            row.Waiting = row.Slot == slot;
        ShowOnPicture();
    }

    static string Lower(RyujinxInput.Slot slot) => slot.Label.ToLowerInvariant();

    void Stop(string text, Color? color = null)
    {
        _waiting = null;
        _limit.Stop();
        (_hint.Text, _hint.ForeColor) = (text, color ?? Theme.Text);
        (_clear.Visible, _cancel.Visible) = (false, false);
        foreach (var row in _rows)
            row.Waiting = false;
        ShowOnPicture();
    }

    void Set(string value)
    {
        if (_waiting is not { } slot)
            return;
        RyujinxInput.Slot swapped = null;
        var same = RyujinxInput.Get(_entry, slot) == value;
        if (!same && !Change(e => swapped = RyujinxInput.Assign(e, slot, value)))
        {
            Stop("");
            return;
        }
        var name = ControlNames.Of(_device.Kind, value, _physical);
        Stop(value == RyujinxInput.Unbound ? L.T($"{slot.Label} doet nu niets meer.", $"{slot.Label} now does nothing.")
            : swapped != null ? L.T($"{slot.Label} is nu {name}. Geruild met {swapped.Label}.", $"{slot.Label} is now {name}. Swapped with {swapped.Label}.")
            : L.T($"{slot.Label} is nu {name}.", $"{slot.Label} is now {name}."), value == RyujinxInput.Unbound ? Theme.Warn : Theme.Ok);
    }

    internal void OnPressed(PadState state)
    {
        if (state.Id != _device.Id)
            return;
        var before = _state?.Down ?? [];
        _state = state;
        if (_waiting is { } slot)
        {
            var stick = slot.Field == "joystick";
            var pressed = state.Down.Except(before).FirstOrDefault(x => (x is "JoyLeft" or "JoyRight") == stick);
            if (pressed != null)
                Set(stick ? pressed[3..] : pressed);
        }
        ShowDown();
    }

    /// <summary>Toetsen: ook de pijltjes, Tab en Enter, die anders door het venster zelf gebruikt worden.</summary>
    public bool PreFilterMessage(ref Message m)
    {
        const int WM_KEYDOWN = 0x100, WM_KEYUP = 0x101, WM_SYSKEYDOWN = 0x104, WM_SYSKEYUP = 0x105;
        if (m.Msg is not (WM_KEYDOWN or WM_KEYUP or WM_SYSKEYDOWN or WM_SYSKEYUP) || ActiveForm != this)
            return false;
        var name = ControlNames.FromMessage((int)m.WParam, (long)m.LParam, _physical);
        var down = m.Msg is WM_KEYDOWN or WM_SYSKEYDOWN;
        if (_waiting != null && down)
        {
            if (((long)m.LParam & 1L << 30) != 0)
                return true;   // al ingedrukt van voor de klik
            if ((int)m.WParam == (int)Keys.Escape)
                Stop("");
            else if (_device.IsKeyboard && name != null)
                Set(name);
            else if (_device.IsKeyboard)
                _hint.Text = L.T("Die toets kent Ryujinx niet. Neem een andere.", "Ryujinx does not know that key. Take another one.");
            return true;
        }
        if (_device.IsKeyboard && name != null && (down ? _keysDown.Add(name) : _keysDown.Remove(name)))
            ShowDown();
        return false;
    }

    protected override void OnDeactivate(EventArgs e)
    {
        base.OnDeactivate(e);
        _keysDown.Clear();
        ShowDown();
    }

    // ---- bewaren ----

    bool Change(Action<JsonObject> edit)
    {
        var next = (JsonObject)_entry.DeepClone();
        edit(next);
        return Write(next, true);
    }

    bool Write(JsonObject next, bool canUndo)
    {
        try { _model.Apply(next, true); }
        catch (Exception e) when (ControlsModel.Expected(e))
        {
            MessageBox.Show(this, e.Message, Text, MessageBoxButtons.OK, MessageBoxIcon.Warning);
            Reload();
            return false;
        }
        if (canUndo)
            _undo.Push(_entry);
        _entry = next;
        Reload();
        return true;
    }

    void Replace(JsonObject layout)
    {
        // Hier gaat het om de knoppen; bewegen kies je op de pagina Besturing.
        if (layout != null && _entry["motion"] is JsonObject motion)
            layout["motion"] = motion.DeepClone();
        if (layout != null && Write(layout, true))
            Stop(_model.Waiting ? L.T("Onthouden tot Ryujinx dicht is.", "Remembered until Ryujinx is closed.") : L.T("Teruggezet.", "Restored."), Theme.Ok);
    }

    void Undo()
    {
        if (_undo.TryPeek(out var before) && Write(before, false))
        {
            _undo.Pop();
            Reload();
            Stop(L.T("Ongedaan gemaakt.", "Undone."), Theme.Ok);
        }
    }

    void Reload()
    {
        _loading = true;
        foreach (var row in _rows)
        {
            var value = RyujinxInput.Get(_entry, row.Slot);
            row.Value = ControlNames.Of(_device.Kind, value, _physical);
            row.Empty = value == RyujinxInput.Unbound;
        }
        if (_leftZone != null)
        {
            (_leftZone.Value, _rightZone.Value) = RyujinxInput.DeadZone(_entry);
            _rumble.Checked = RyujinxInput.Rumble(_entry);
        }
        _undoButton.Enabled = _undo.Count > 0;
        _original.Visible = new ControlsMemory().FromRyujinx(_device.Id) is { } original && !RyujinxInput.SameLayout(original, _entry);
        _loading = false;
    }

    // ---- laten zien wat er gebeurt ----

    void ShowOnPicture()
    {
        if (_picture == null)
            return;
        // Alleen de knop die je kiest of aanwijst. Niet die met de focus: dat is bij het openen de eerste, en dan lijkt ZL ingedrukt.
        _picture.Hot = (_waiting ?? _rows.FirstOrDefault(r => r.Hovered)?.Slot)?.Key;
        _picture.Chosen = _waiting != null;
        _picture.Invalidate();
    }

    void ShowDown()
    {
        var down = _device.IsKeyboard ? _keysDown : _state?.Down.Select(x => x is "JoyLeft" or "JoyRight" ? x[3..] : x) ?? [];
        // Een stick en een pijltje heten in Ryujinx allebei « Left »: uit elkaar houden met de soort knop.
        var sticks = _state?.Down.Where(x => x is "JoyLeft" or "JoyRight").Select(x => x[3..]).ToHashSet() ?? [];
        var buttons = down.Where(x => _device.IsKeyboard || !sticks.Contains(x)).ToHashSet();
        foreach (var row in _rows)
        {
            var value = RyujinxInput.Get(_entry, row.Slot);
            row.Down = value != RyujinxInput.Unbound && (row.Slot.Field == "joystick" ? sticks : buttons).Contains(value);
        }
        _picture.Down = _rows.Where(r => r.Down).Select(r => r.Slot.Key).ToHashSet();
        if (_state != null)
        {
            // De tekening toont de Switch: welke stick van de controller daar bij hoort staat in de knoppen.
            (float, float) Stick(string key) => RyujinxInput.Get(_entry, RyujinxInput.PadSlots.First(s => s.Key == key)) switch
            {
                "Left" => (_state.LeftX, _state.LeftY), "Right" => (_state.RightX, _state.RightY), _ => (0, 0),
            };
            (_picture.LeftStick, _picture.RightStick) = (Stick("LeftStick"), Stick("RightStick"));
            if (_leftZone != null)
            {
                _leftZone.Live = MathF.Min(1, MathF.Sqrt(_picture.LeftStick.X * _picture.LeftStick.X + _picture.LeftStick.Y * _picture.LeftStick.Y));
                _rightZone.Live = MathF.Min(1, MathF.Sqrt(_picture.RightStick.X * _picture.RightStick.X + _picture.RightStick.Y * _picture.RightStick.Y));
            }
        }
        _picture.Invalidate();
    }

    /// <summary>Een knop van de Switch met wat je ervoor indrukt.</summary>
    sealed class Row : Painted
    {
        public readonly RyujinxInput.Slot Slot;
        string _value = "";
        bool _empty, _waiting, _down;
        public bool Hovered { get; private set; }

        [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
        public string Value { get => _value; set { _value = value; AccessibleName = $"{Slot.Label}: {value}"; Invalidate(); } }
        [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
        public bool Empty { get => _empty; set { _empty = value; Invalidate(); } }
        [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
        public bool Waiting { get => _waiting; set { if (_waiting != value) { _waiting = value; Invalidate(); } } }
        [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
        public bool Down { get => _down; set { if (_down != value) { _down = value; Invalidate(); } } }

        public Row(RyujinxInput.Slot slot)
        {
            Slot = slot;
            SetStyle(ControlStyles.Selectable, true);
            TabStop = true;
            Cursor = Cursors.Hand;
            AccessibleRole = AccessibleRole.PushButton;
        }

        protected override void OnMouseEnter(EventArgs e) { Hovered = true; Invalidate(); base.OnMouseEnter(e); }
        protected override void OnMouseLeave(EventArgs e) { Hovered = false; Invalidate(); base.OnMouseLeave(e); }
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

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            float k = Height / (float)RowH;
            Theme.Smooth(g);
            g.Clear(Parent?.BackColor ?? Theme.Bg);
            using (var path = Theme.Round(new RectangleF(0.5f, 0.5f, Width - 1.5f, Height - 1.5f), 7 * k))
            {
                using var b = new SolidBrush(_down ? Color.FromArgb(0x2B, 0x40, 0x48) : Hovered || _waiting ? Theme.Surface2 : Theme.Surface);
                using var pen = new Pen(_waiting ? Theme.Accent : _down || Focused && ShowFocusCues ? Theme.Sheikah : Theme.Border, _waiting || _down ? 1.8f * k : 1f);
                g.FillPath(b, path);
                g.DrawPath(pen, path);
            }
            using var name = Theme.Font(9.5f);
            using var mine = Theme.Font(9.5f, semibold: true);
            const TextFormatFlags flags = TextFormatFlags.VerticalCenter | TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix | TextFormatFlags.EndEllipsis;
            int pad = (int)(12 * k), split = Width / 2;
            TextRenderer.DrawText(g, Slot.Label, name, new Rectangle(pad, 0, split - pad, Height), Theme.Muted, flags);
            TextRenderer.DrawText(g, _waiting ? L.T("Druk nu…", "Press now…") : _value, mine, new Rectangle(split, 0, Width - split - pad, Height),
                _waiting ? Theme.Accent : _empty ? Theme.Warn : _down ? Theme.Sheikah : Theme.Text, flags | TextFormatFlags.Right);
        }
    }

    /// <summary>De controller uit <see cref="ControlsGuide"/> (dezelfde maten) met alle knoppen: oranje = gekozen, blauw = ingedrukt, bruin = aangewezen.</summary>
    sealed class PadPicture : Painted
    {
        static readonly Color Key = Color.FromArgb(0x33, 0x44, 0x3B), Cap = Color.FromArgb(0x3E, 0x52, 0x48), Well = Color.FromArgb(0x14, 0x1C, 0x18),
            Edge = Color.FromArgb(0x4D, 0x63, 0x58), Soft = Color.FromArgb(0xB3, 0xC0, 0xB5), Ink = Color.FromArgb(0x1B, 0x14, 0x09), Pointed = Color.FromArgb(0x7A, 0x5C, 0x38);
        [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)] public string Hot { get; set; }
        /// <summary>Hot wordt gekozen (vol oranje); anders wordt hij alleen aangewezen, en mag hij niet op een ingedrukte knop lijken.</summary>
        [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)] public bool Chosen { get; set; }
        [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)] public HashSet<string> Down { get; set; } = [];
        [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)] public (float X, float Y) LeftStick { get; set; }
        [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)] public (float X, float Y) RightStick { get; set; }

        public PadPicture()
        {
            AccessibleRole = AccessibleRole.Graphic;
            AccessibleName = L.T("Tekening van de controller", "Drawing of the controller");
        }

        Color Fill(string key, Color normal) => Hot == key && Chosen ? Theme.Accent : Down.Contains(key) ? Theme.Sheikah : Hot == key ? Pointed : normal;

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            Theme.Smooth(g);
            g.Clear(Parent?.BackColor ?? Theme.Bg);
            // De tekening loopt van 322 tot 878 en van 62 tot 478 in het grote plaatje.
            var k = Math.Min(Width / 556f, Height / 416f);
            g.TranslateTransform((Width - 556 * k) / 2 - 322 * k, (Height - 416 * k) / 2 - 62 * k);
            g.ScaleTransform(k, k);

            using var edge = new Pen(Edge, 2);
            foreach (var (key, x) in new[] { ("ZL", 420f), ("ZR", 684f) })
            {
                using var trigger = Theme.Round(new RectangleF(x, 66, 96, 44), 16);
                using var b = new SolidBrush(Fill(key, Key));
                g.FillPath(b, trigger);
                g.DrawPath(edge, trigger);
            }
            ControlsGuide.Picture.Body(g);
            foreach (var (key, x) in new[] { ("L", 432f), ("R", 680f) })
            {
                if (Hot != key && !Down.Contains(key))
                    continue;
                using var shoulder = Theme.Round(new RectangleF(x, 104, 88, 13), 6);
                using var b = new SolidBrush(Fill(key, Key));
                g.FillPath(b, shoulder);
            }
            Stick(g, 448, 206, "Left", LeftStick);
            Stick(g, 662, 296, "Right", RightStick);
            using (var cross = new GraphicsPath { FillMode = FillMode.Winding })
            {
                cross.AddRectangle(new RectangleF(526, 262, 24, 68));
                cross.AddRectangle(new RectangleF(504, 284, 68, 24));
                using var b = new SolidBrush(Key);
                g.FillPath(b, cross);
            }
            foreach (var (key, x, y) in new[] { ("Up", 526f, 262f), ("Down", 526f, 306f), ("Left", 504f, 284f), ("Right", 548f, 284f) })
                if (Hot == key || Down.Contains(key))
                    using (var b = new SolidBrush(Fill(key, Key)))
                        g.FillRectangle(b, x, y, 24, 24);
            Button(g, "X", 752, 170, 18);
            Button(g, "Y", 715, 206, 18);
            Button(g, "B", 752, 242, 18);
            Button(g, "A", 789, 206, 18);
            Button(g, "Minus", 562, 166, 14);
            Button(g, "Plus", 638, 166, 14);
        }

        bool Lit(string key) => Hot == key || Down.Contains(key);

        void Button(Graphics g, string key, float x, float y, float r)
        {
            using (var b = new SolidBrush(Fill(key, Key)))
                g.FillEllipse(b, x - r, y - r, 2 * r, 2 * r);
            var ink = Hot == key && Chosen || Down.Contains(key) ? Ink : Soft;
            if (key is "Minus" or "Plus")
            {
                using var pen = new Pen(ink, 3.5f);
                g.DrawLine(pen, x - 7, y, x + 7, y);
                if (key == "Plus")
                    g.DrawLine(pen, x, y - 7, x, y + 7);
                return;
            }
            using var font = new Font("Segoe UI Semibold", 20, GraphicsUnit.Pixel);
            using var brush = new SolidBrush(ink);
            using var format = new StringFormat { Alignment = StringAlignment.Center, LineAlignment = StringAlignment.Center };
            g.DrawString(key, font, brush, x + 0.5f, y + 1, format);
        }

        /// <summary>De hele stick licht op bij « Linker stick » en de vier kanten, alleen de dop bij indrukken.</summary>
        void Stick(Graphics g, float x, float y, string side, (float X, float Y) at)
        {
            using (var well = new SolidBrush(Well))
                g.FillEllipse(well, x - 45, y - 45, 90, 90);
            var ring = Lit(side + "Stick") ? Fill(side + "Stick", Edge) : Edge;
            using (var pen = new Pen(ring, ring == Edge ? 2 : 6))
                g.DrawEllipse(pen, x - 41, y - 41, 82, 82);
            foreach (var (key, dx, dy) in new[] { ("Up", 0, -1), ("Down", 0, 1), ("Left", -1, 0), ("Right", 1, 0) })
                if (Lit(side + key))
                {
                    using var b = new SolidBrush(Fill(side + key, Key));
                    float cx = x + dx * 37, cy = y + dy * 37;
                    g.FillPolygon(b, new[] { new PointF(cx + dx * 9, cy + dy * 9), new PointF(cx + dy * 9 - dx * 5, cy + dx * 9 - dy * 5), new PointF(cx - dy * 9 - dx * 5, cy - dx * 9 - dy * 5) });
                }
            float px = x + at.X * 14, py = y + at.Y * 14;
            using (var b = new SolidBrush(Fill(side + "Click", Key)))
                g.FillEllipse(b, px - 28, py - 28, 56, 56);
            using (var b = new SolidBrush(Lit(side + "Click") ? ControlPaint.Light(Fill(side + "Click", Cap), 0.3f) : Cap))
                g.FillEllipse(b, px - 19, py - 19, 38, 38);
        }
    }

    /// <summary>Schuif van 0 tot 50 %, met de uitslag van de stick erachter. Muis of pijltjes links en rechts.</summary>
    sealed class DeadZoneBar : Painted
    {
        const int Max = 50;
        readonly string _label;
        int _value;
        float _live;
        bool _drag;
        public event Action<int> Chosen;

        public DeadZoneBar(string label)
        {
            _label = label;
            SetStyle(ControlStyles.Selectable, true);
            TabStop = true;
            Cursor = Cursors.Hand;
            AccessibleRole = AccessibleRole.Slider;
        }

        [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
        public int Value { get => _value; set { _value = value; AccessibleName = $"{_label}: {value} %"; Invalidate(); } }
        [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
        public float Live { get => _live; set { if (_live != value) { _live = value; Invalidate(); } } }

        float K => Height / 44f;
        RectangleF Track => new(9 * K, 29 * K, Width - 18 * K, 6 * K);

        int At(int x) => (int)Math.Round(Math.Clamp((x - Track.X) / Track.Width, 0, 1) * Max);

        protected override void OnMouseDown(MouseEventArgs e) { base.OnMouseDown(e); Focus(); _drag = true; Value = At(e.X); }
        protected override void OnMouseMove(MouseEventArgs e) { base.OnMouseMove(e); if (_drag) Value = At(e.X); }
        protected override void OnMouseUp(MouseEventArgs e)
        {
            base.OnMouseUp(e);
            if (_drag)
                Chosen?.Invoke(_value);
            _drag = false;
        }
        protected override void OnGotFocus(EventArgs e) { Invalidate(); base.OnGotFocus(e); }
        protected override void OnLostFocus(EventArgs e) { Invalidate(); base.OnLostFocus(e); }
        protected override bool IsInputKey(Keys keyData) => keyData is Keys.Left or Keys.Right || base.IsInputKey(keyData);
        protected override void OnKeyDown(KeyEventArgs e)
        {
            base.OnKeyDown(e);
            if (e.KeyCode is not (Keys.Left or Keys.Right))
                return;
            Value = Math.Clamp(_value + (e.KeyCode == Keys.Left ? -1 : 1), 0, Max);
            Chosen?.Invoke(_value);
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            Theme.Smooth(g);
            g.Clear(Parent?.BackColor ?? Theme.Bg);
            using var font = Theme.Font(9.5f);
            var line = new Rectangle((int)(2 * K), 0, Width - (int)(4 * K), (int)(20 * K));
            TextRenderer.DrawText(g, _label, font, line, Theme.Text, TextFormatFlags.NoPadding | TextFormatFlags.VerticalCenter);
            TextRenderer.DrawText(g, $"{_value} %", font, line, Theme.Muted, TextFormatFlags.NoPadding | TextFormatFlags.VerticalCenter | TextFormatFlags.Right);
            var t = Track;
            void Bar(float part, Color color)
            {
                if (part <= 0)
                    return;
                using var path = Theme.Round(new RectangleF(t.X, t.Y, Math.Max(t.Height, t.Width * Math.Min(1, part)), t.Height), t.Height / 2);
                using var b = new SolidBrush(color);
                g.FillPath(b, path);
            }
            Bar(1, Theme.Surface2);
            var part = Math.Min(1f, _value / (float)Max);
            Bar(part, Color.FromArgb(0x5A, 0x6B, 0x60));
            // Blijft het blauw binnen de grijze balk als je de stick loslaat, dan staat hij goed.
            using (var b = new SolidBrush(Theme.Sheikah))
                if (_live > 0.01f)
                    g.FillRectangle(b, t.X, t.Y + t.Height + 2 * K, t.Width * Math.Min(1, _live * 100 / Max), 2 * K);
            float x = t.X + t.Width * part, y = t.Y + t.Height / 2, r = 8 * K;
            using (var knob = new SolidBrush(Focused ? Theme.Sheikah : Theme.Text))
                g.FillEllipse(knob, x - r, y - r, 2 * r, 2 * r);
        }
    }
}
