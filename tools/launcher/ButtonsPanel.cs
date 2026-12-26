using System.ComponentModel;
using System.Drawing.Drawing2D;
using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>
/// « Indeling aanpassen », uitgeklapt op de pagina Besturing: de controller met bij elke knop wat hij doet, en in lijsten de knoppen van
/// de Switch met hun actie en wat je er nu voor indrukt. Klik een knop aan en druk op je controller of toetsenbord, of klik op de
/// tekening. Elke wijziging wordt meteen bewaard. Ook voor een apparaat waar je nu niet mee speelt.
/// </summary>
sealed class ButtonsPanel : LayoutPanel, IMessageFilter
{
    const int RowH = 32, Gap = 3, Top0 = 28, PictureH = 240;
    static readonly string[] s_left = ["ZL", "L", "Minus", "LeftStick", "LeftUp", "LeftDown", "LeftLeft", "LeftRight", "LeftClick", "Up", "Down", "Left", "Right"];
    static readonly string[] s_right = ["ZR", "R", "Plus", "A", "B", "X", "Y", "RightStick", "RightUp", "RightDown", "RightLeft", "RightRight", "RightClick"];

    readonly ControlsModel _model;
    readonly ControlsPanel _parent;
    readonly Func<int, int> S;
    readonly PadPicture _picture;
    readonly List<Row> _rows = new();
    readonly Label _hint, _intro, _zoneNote;
    readonly FlatButton _clear, _cancel, _undoButton, _original, _default, _done;
    readonly DeadZoneBar _leftZone, _rightZone;
    readonly BigCheck _rumble;
    readonly Stack<JsonObject> _undo = new();
    readonly System.Windows.Forms.Timer _limit = new() { Interval = 10000 };
    readonly HashSet<string> _keysDown = new();
    readonly bool _physical;
    readonly PadDevice _device;
    readonly Dictionary<string, string> _spots;   // plek op de tekening: wat Ryujinx daar voelt; null = de tekening is de Switch zelf
    JsonObject _entry;
    string _pointed;   // plek op de tekening onder de muis
    PadState _state;
    RyujinxInput.Slot _waiting;
    bool _loading;
    Form _form;

    /// <summary>Voor dit apparaat (id van Ryujinx).</summary>
    public override string DeviceId => _device.Id;

    public ButtonsPanel(ControlsModel model, ControlsPanel parent, PadDevice device, Func<int, int> scale)
    {
        (_model, _parent, S) = (model, parent, scale);
        _physical = model.PhysicalKeys;
        _device = device;
        _entry = (JsonObject)model.LayoutOf(device).DeepClone();
        BackColor = parent.BackColor;
        _intro = ControlsUi.Text(this, _device.IsKeyboard
                ? L.T("Bij elke knop van de Switch staat wat hij doet en welke toets jij indrukt. Klik er een aan en druk dan de toets die je wilt.", "Each Switch button shows what it does and which key you press. Click one, then press the key you want.")
                : L.T("De tekening is jouw controller. Klik een knop aan, op de tekening of in de lijst, en druk dan op de knop die je wilt.", "The drawing is your controller. Click a button, on the drawing or in the list, then press the button you want."),
            Theme.Font(9.5f), Theme.Muted, Rectangle.Empty);

        var slots = RyujinxInput.SlotsOf(_entry);
        foreach (var slot in s_left.Concat(s_right).Select(key => slots.FirstOrDefault(s => s.Key == key)).Where(s => s != null))
        {
            var row = new Row(slot) { TabIndex = _rows.Count };
            row.Click += (_, _) => Wait(slot);
            row.MouseEnter += (_, _) => ShowOnPicture();
            row.MouseLeave += (_, _) => ShowOnPicture();
            row.GotFocus += (_, _) => ShowOnPicture();
            _rows.Add(row);
            Controls.Add(row);
        }

        _picture = new PadPicture();
        if (!_device.IsKeyboard)
        {
            // De tekening is de controller zelf: na ruilen staat de actie bij de knop die je er dan echt voor indrukt.
            var plain = RyujinxInput.Default(_device, true);
            _spots = PadPicture.Spots.ToDictionary(key => key, key => RyujinxInput.Get(plain, RyujinxInput.PadSlots.First(s => s.Key == key)));
            _picture.Names = _spots.ToDictionary(x => x.Key, x => PadPicture.NameOf(_device.Kind, x.Value));
        }
        _picture.MouseMove += (_, e) => PointAt(_picture.HitTest(e.Location));
        _picture.MouseLeave += (_, _) => PointAt(null);
        _picture.MouseClick += (_, e) => Clicked(_picture.HitTest(e.Location));
        Controls.Add(_picture);
        _hint = ControlsUi.Text(this, "", Theme.Font(10.5f, semibold: true), Theme.Text, Rectangle.Empty);
        _clear = ControlsUi.Button(this, L.T("Leeg laten", "Leave empty"), FlatButton.Kinds.Secondary, Rectangle.Empty, () => Set(RyujinxInput.Unbound));
        _cancel = ControlsUi.Button(this, L.T("Toch niet", "Never mind"), FlatButton.Kinds.Secondary, Rectangle.Empty, () => Stop(""));
        if (!_device.IsKeyboard)
        {
            _leftZone = new DeadZoneBar(L.T("Dode zone linker stick", "Left stick dead zone"));
            _rightZone = new DeadZoneBar(L.T("Dode zone rechter stick", "Right stick dead zone"));
            _leftZone.Chosen += v => Change(e => RyujinxInput.SetDeadZone(e, true, v));
            _rightZone.Chosen += v => Change(e => RyujinxInput.SetDeadZone(e, false, v));
            _rumble = new BigCheck { Label = L.T("Trillen", "Rumble") };
            _rumble.CheckedChanged += (_, _) =>
            {
                if (!_loading)
                    Change(e => RyujinxInput.SetRumble(e, _rumble.Checked));
            };
            Controls.AddRange([_leftZone, _rightZone, _rumble]);
            _zoneNote = ControlsUi.Text(this, L.T("Loopt Link vanzelf of draait de camera vanzelf? Maak de dode zone van die stick groter.", "Does Link walk or the camera turn by itself? Make the dead zone of that stick bigger."),
                Theme.Font(9f), Theme.Muted, Rectangle.Empty);
        }
        FlatButton Bottom(string text, Action click) => ControlsUi.Button(this, text, FlatButton.Kinds.Secondary, Rectangle.Empty, click);
        _default = Bottom(L.T("Standaard knoppen", "Default buttons"), () => Replace(RyujinxInput.Default(_device, RyujinxInput.Sdl3(_model.Exe))));
        _undoButton = Bottom(L.T("Ongedaan maken", "Undo"), Undo);
        _original = Bottom(L.T("Zoals in Ryujinx ingesteld", "As set up in Ryujinx"), () => Replace(new ControlsMemory().FromRyujinx(_device.Id)));
        _done = ControlsUi.Button(this, L.T("Klaar", "Done"), FlatButton.Kinds.Primary, Rectangle.Empty, Finish);

        _limit.Tick += (_, _) => Stop(_device.IsKeyboard ? L.T("Geen toets gezien. Klik de knop nog eens aan.", "No key seen. Click the button again.")
            : L.T("Geen knop gevoeld. Klik nog eens en druk stevig.", "No button felt. Click again and press firmly."));
        _parent.Pressed += OnPressed;
        _parent.DevicesChanged += Connection;
        Application.AddMessageFilter(this);
        Reload();
        Stop("");
    }

    public override void Place(int w)
    {
        SuspendLayout();
        void At(Control c, int x, int y, int width, int height) => c.SetBounds(S(x), S(y), S(x + width) - S(x), S(height));
        // Breed: de lijsten links en rechts van de tekening. Smal: de tekening boven, de lijsten eronder.
        var wide = w >= WideFrom;
        int side = wide ? Math.Clamp((w - 490) / 2, 355, 440) : (w - 14) / 2, lists = wide ? Top0 : Top0 + PictureH + 44, bottom = 0;
        At(_intro, 0, 2, w, 22);
        foreach (var (keys, x) in new[] { (s_left, 0), (s_right, w - side) })
        {
            int y = lists;
            foreach (var row in _rows.Where(r => keys.Contains(r.Slot.Key)))
            {
                At(row, x, y, side, RowH);
                y += RowH + Gap;
            }
            bottom = Math.Max(bottom, y);
        }
        int mid = wide ? side + 12 : 0, midW = w - 2 * mid, hintY = Top0 + PictureH + 4;
        At(_picture, mid, Top0, midW, PictureH);
        if (wide)
        {
            At(_hint, mid, hintY, midW, 38);
            At(_clear, mid + midW / 2 - 164, hintY + 40, 160, 30);
            At(_cancel, mid + midW / 2 + 4, hintY + 40, 160, 30);
            bottom = Math.Max(bottom, hintY + 74);
        }
        else
        {
            At(_hint, 0, hintY, w - 250, 34);
            At(_clear, w - 244, hintY + 1, 120, 32);
            At(_cancel, w - 120, hintY + 1, 120, 32);
        }
        _hint.TextAlign = wide ? ContentAlignment.MiddleCenter : ContentAlignment.MiddleLeft;

        int row2 = bottom + 4;
        if (_leftZone != null)
        {
            var zone = Math.Min(side, 300);
            At(_leftZone, 0, row2, zone, 44);
            At(_rightZone, w - zone, row2, zone, 44);
            _rumble.Size = _rumble.Measure();
            _rumble.Location = new Point((S(w) - _rumble.Width) / 2, S(row2 + 4));
            row2 += 50;
            At(_zoneNote, 0, row2, w, 20);
            row2 += 24;
        }
        row2 += 4;
        int bx = 0;
        foreach (var (button, width) in new[] { (_default, 180), (_undoButton, 165), (_original, 225) })
        {
            At(button, bx, row2, width, 38);
            bx += width + 8;
        }
        At(_done, w - 120, row2, 120, 38);
        Size = new Size(S(w), S(row2 + 38 + 14));
        ResumeLayout(false);
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
        {
            Application.RemoveMessageFilter(this);
            Watch(null);
            _parent.Pressed -= OnPressed;
            _parent.DevicesChanged -= Connection;
            _limit.Dispose();
        }
        base.Dispose(disposing);
    }

    bool Connected => _device.IsKeyboard || (_parent.Devices ?? []).Any(d => d.Id == _device.Id);

    void Connection()
    {
        if (_waiting == null)
            Stop("");
    }

    // ---- een knop kiezen ----

    /// <summary>Alles wat deze plek van de tekening doet. Sticks en knoppen heten in Ryujinx soms hetzelfde: uit elkaar houden.</summary>
    List<string> ActionsAt(string spot)
    {
        if (_spots == null)
            return [spot];
        if (!_spots.TryGetValue(spot, out var felt))
            return [];
        var stick = spot is "LeftStick" or "RightStick";
        return RyujinxInput.PadSlots.Where(s => (s.Field == "joystick") == stick && RyujinxInput.Get(_entry, s) == felt).Select(s => s.Key).ToList();
    }

    /// <summary>De plek op de tekening waar deze knop van de Switch nu zit, of null (leeg, of een extra knop die niet getekend is).</summary>
    string SpotOf(string slot) => slot == null || _spots == null ? slot : _spots.Keys.FirstOrDefault(spot => ActionsAt(spot).Contains(slot));

    void PointAt(string spot)
    {
        if (_pointed == spot)
            return;
        _pointed = spot;
        _picture.Cursor = spot == null ? Cursors.Default : Cursors.Hand;
        ShowOnPicture();
    }

    /// <summary>Een klik op de tekening: kiest een knop, of is het antwoord als we op een knop wachten. Zo kan het ook als hij niet is aangesloten.</summary>
    internal void Clicked(string spot)
    {
        if (spot == null)
            return;
        if (_waiting is { } slot && _spots != null)
        {
            var stick = spot is "LeftStick" or "RightStick";
            if (stick == (slot.Field == "joystick"))
                Set(_spots[spot]);
            else
                _hint.Text = stick ? L.T("Dat is een stick. Klik een knop.", "That is a stick. Click a button.") : L.T("Dat is een knop. Klik een van de twee sticks.", "That is a button. Click one of the two sticks.");
            return;
        }
        // Een toetsenbord heeft per kant van de stick een eigen toets: begin bij vooruit.
        var key = _spots == null && spot is "LeftStick" or "RightStick" && _device.IsKeyboard ? spot.Replace("Stick", "Up") : ActionsAt(spot).FirstOrDefault();
        if (_rows.FirstOrDefault(r => r.Slot.Key == key) is { } row)
            Wait(row.Slot);
        else
            Stop(L.T("Deze knop doet nog niets. Klik een actie in de lijst aan en kies dan deze knop.", "This button does nothing yet. Click an action in the list, then choose this button."));
    }

    internal void Wait(RyujinxInput.Slot slot)
    {
        _waiting = slot;
        _limit.Stop();
        if (Connected)
            _limit.Start();
        _hint.ForeColor = Theme.Accent;
        var what = GameActions.Plain(slot.Key);
        _hint.Text = !Connected ? (slot.Field == "joystick" ? L.T($"Klik op de tekening de stick voor: {what}", $"On the drawing, click the stick for: {what}") : L.T($"Klik op de tekening de knop voor: {what}", $"On the drawing, click the button for: {what}"))
            : slot.Field == "joystick" ? L.T($"Duw de stick opzij die je wilt voor: {what}", $"Push the stick you want for: {what}")
            : _device.IsKeyboard ? L.T($"Druk op de toets voor: {what}", $"Press the key for: {what}") : L.T($"Druk op de knop voor: {what}", $"Press the button for: {what}");
        (_clear.Visible, _cancel.Visible) = (true, true);
        foreach (var row in _rows)
            row.Waiting = row.Slot == slot;
        ShowOnPicture();
        Reveal(_hint);
    }

    void Stop(string text, Color? color = null)
    {
        _waiting = null;
        _limit.Stop();
        // Niets te melden: dan wat je hier kunt doen als de controller er nu niet is.
        if (text == "" && !Connected)
            (text, color) = (L.T("Niet aangesloten. Klik een knop aan en klik dan op de tekening.", "Not connected. Click a button, then click the drawing."), Theme.Muted);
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
        if (m.Msg is not (WM_KEYDOWN or WM_KEYUP or WM_SYSKEYDOWN or WM_SYSKEYUP) || !Visible || Form.ActiveForm is not { } active || active != FindForm())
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

    protected override void OnHandleCreated(EventArgs e)
    {
        base.OnHandleCreated(e);
        Watch(FindForm());
    }

    void Watch(Form form)
    {
        if (_form != null)
            _form.Deactivate -= Released;
        _form = form;
        if (_form != null)
            _form.Deactivate += Released;
    }

    /// <summary>Een ander venster: loslaten zien we dan niet meer.</summary>
    void Released(object sender, EventArgs e)
    {
        _keysDown.Clear();
        ShowDown();
    }

    /// <summary>De pagina veranderde iets anders aan dezelfde controller (bewegen): daarop verder gaan, niet op de stand van bij het openen.</summary>
    public override void Sync(JsonObject entry)
    {
        if (entry == null || JsonNode.DeepEquals(entry, _entry))
            return;
        _entry = (JsonObject)entry.DeepClone();
        Reload();
    }

    /// <summary>Inklappen: niet meer op een knop wachten.</summary>
    public override void Rest() => Stop("");

    // ---- bewaren ----

    bool Change(Action<JsonObject> edit)
    {
        var next = (JsonObject)_entry.DeepClone();
        edit(next);
        return Write(next, true);
    }

    bool Write(JsonObject next, bool canUndo)
    {
        try { _model.SaveLayout(_device, next); }
        catch (Exception e) when (ControlsModel.Expected(e))
        {
            MessageBox.Show(FindForm(), e.Message, L.T("Indeling aanpassen", "Change layout"), MessageBoxButtons.OK, MessageBoxIcon.Warning);
            Reload();
            return false;
        }
        if (canUndo)
            _undo.Push(_entry);
        Anim.Over(this, () => { _entry = next; Reload(); });
        return true;
    }

    /// <summary>Hier gaat het om de knoppen; bewegen kies je op de pagina zelf.</summary>
    JsonObject KeepMotion(JsonObject layout)
    {
        layout = (JsonObject)layout.DeepClone();
        if (_entry["motion"] is JsonObject motion)
            layout["motion"] = motion.DeepClone();
        return layout;
    }

    void Replace(JsonObject layout)
    {
        if (layout != null && Write(KeepMotion(layout), true))
            Stop(_model.Waiting ? L.T("Onthouden tot Ryujinx dicht is.", "Remembered until Ryujinx is closed.") : L.T("Teruggezet.", "Restored."), Theme.Ok);
    }

    void Undo()
    {
        if (_undo.TryPeek(out var before) && Write(KeepMotion(before), false))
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
        _picture.Labels = [];
        _picture.Colors = [];
        foreach (var spot in PadPicture.Spots)
        {
            var actions = ActionsAt(spot);
            _picture.Labels[spot] = actions.Count == 0 ? (L.T("(niets)", "(nothing)"), Theme.Muted)
                : (string.Join(" + ", actions.Select(a => GameActions.Any(a).Short)), GameActions.Tone(GameActions.Any(actions[0]).Group));
            if (actions.Count > 0)
                _picture.Colors[spot] = _picture.Labels[spot].Tone;
        }
        _picture.Invalidate();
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
        _picture.Hot = _waiting != null ? SpotOf(_waiting.Key) : _pointed ?? SpotOf(_rows.FirstOrDefault(r => r.Hovered)?.Slot.Key);
        foreach (var row in _rows)
            row.Pointed = _pointed != null && _waiting == null && SpotOf(row.Slot.Key) == _pointed;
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
        _picture.Down = _spots == null ? _rows.Where(r => r.Down).Select(r => r.Slot.Key).ToHashSet()
            : _spots.Where(x => (x.Key is "LeftStick" or "RightStick" ? sticks : buttons).Contains(x.Value)).Select(x => x.Key).ToHashSet();
        if (_state != null)
        {
            // De tekening is de controller zelf; de dode zone hoort bij de stick van de Switch.
            (float X, float Y) Stick(string key) => RyujinxInput.Get(_entry, RyujinxInput.PadSlots.First(s => s.Key == key)) switch
            {
                "Left" => (_state.LeftX, _state.LeftY), "Right" => (_state.RightX, _state.RightY), _ => (0, 0),
            };
            (_picture.LeftStick, _picture.RightStick) = ((_state.LeftX, _state.LeftY), (_state.RightX, _state.RightY));
            if (_leftZone != null)
            {
                static float Far((float X, float Y) at) => MathF.Min(1, MathF.Sqrt(at.X * at.X + at.Y * at.Y));
                (_leftZone.Live, _rightZone.Live) = (Far(Stick("LeftStick")), Far(Stick("RightStick")));
            }
        }
        _picture.Invalidate();
    }

    // Voor de tests.
    /// <summary>Teksten die niet helemaal passen, ook niet in het kleinste lettertype, en bordjes of lijntjes die elkaar raken.</summary>
    internal List<string> ClippedForTest() => [.. _rows.SelectMany(r => r.Clipped()), .. _picture.Clipped()];
    internal PadPicture PictureForTest => _picture;
    internal string HintForTest => _hint.Text;
    internal IReadOnlyList<string> RowsForTest => _rows.Select(r => r.AccessibleName).ToList();

    /// <summary>Een knop van de Switch: hoe hij heet, wat hij doet (en met de boog gericht), en wat je ervoor indrukt.</summary>
    sealed class Row : Painted
    {
        public readonly RyujinxInput.Slot Slot;
        string _value = "";
        bool _empty, _waiting, _down, _pointed;
        readonly string _action, _bow;
        public bool Hovered { get; private set; }
        readonly Tint _fill, _edge;

        [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
        public string Value { get => _value; set { _value = value; AccessibleName = $"{Slot.Label}, {_action}{(_bow == null ? "" : ", " + _bow)}: {value}"; Invalidate(); } }
        [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
        public bool Empty { get => _empty; set { _empty = value; Invalidate(); } }
        [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
        public bool Waiting { get => _waiting; set { if (_waiting != value) { _waiting = value; Invalidate(); } } }
        [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
        public bool Down { get => _down; set { if (_down != value) { _down = value; Invalidate(); } } }

        /// <summary>De muis wijst deze knop aan op de tekening.</summary>
        [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
        public bool Pointed { get => _pointed; set { if (_pointed != value) { _pointed = value; Invalidate(); } } }

        public Row(RyujinxInput.Slot slot)
        {
            _action = GameActions.Plain(slot.Key);
            _bow = GameActions.Bow(slot.Key) is { } bow ? L.T("met boog: ", "with bow: ") + bow : null;
            (Slot, _fill, _edge) = (slot, new(this), new(this));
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
                using var b = new SolidBrush(_fill.To(_down ? Color.FromArgb(0x2B, 0x40, 0x48) : Hovered || _pointed || _waiting ? Theme.Surface2 : Theme.Surface, _down ? Anim.PressMs : 0));
                using var pen = new Pen(_edge.To(_waiting ? Theme.Accent : _down || Focused && ShowFocusCues ? Theme.Sheikah : Theme.Border, _down ? Anim.PressMs : 0), _waiting || _down ? 1.8f * k : 1f);
                g.FillPath(b, path);
                g.DrawPath(pen, path);
            }
            var color = GameActions.Tone(GameActions.Any(Slot.Key).Group);
            using (var bar = new SolidBrush(color))
                g.FillRectangle(bar, 5 * k, 7 * k, 3 * k, Height - 14 * k);
            var text = _waiting ? L.T("Druk nu…", "Press now…") : _value;
            var (left, act, value, end) = Columns(k, text);
            void Say(string words, float size, float smallest, bool bold, Rectangle room, Color ink, TextFormatFlags side = TextFormatFlags.Left)
            {
                using var font = KeyMousePanel.Fitting(words, room.Width, size, smallest, bold);
                TextRenderer.DrawText(g, words, font, room, ink, Flags | side | TextFormatFlags.NoClipping);
            }
            Say(Slot.Label, 9.5f, Smallest, false, new Rectangle(left, 0, act - left - (int)(8 * k), Height), Theme.Muted);
            var mid = value - act - (int)(6 * k);
            Say(_action, 9.5f, Smallest, true, new Rectangle(act, 0, mid, _bow == null ? Height : (int)(18 * k)), GameActions.Mix(color, Theme.Text, 0.35f));
            if (_bow != null)
                Say(_bow, 8f, 7f, false, new Rectangle(act, (int)(15 * k), mid, (int)(16 * k)), Theme.Muted);
            Say(text, 9.5f, Smallest, true, new Rectangle(value, 0, end - value, Height), _waiting ? Theme.Accent : _empty ? Theme.Warn : _down ? Theme.Sheikah : Theme.Text, TextFormatFlags.Right);
        }

        const float Smallest = 7.5f;
        const TextFormatFlags Flags = TextFormatFlags.VerticalCenter | TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix | TextFormatFlags.EndEllipsis;

        /// <summary>Naam, actie en eigen knop. De eigen knop krijgt wat hij nodig heeft, tot een grens; de rest is voor de naam en de actie.</summary>
        (int Left, int Act, int Value, int End) Columns(float k, string text)
        {
            int left = (int)(14 * k), end = Width - (int)(10 * k), room = end - left;
            using var mine = Theme.Font(9.5f, semibold: true);
            var act = left + room * 36 / 100;
            var value = end - Math.Min(room * 28 / 100, TextRenderer.MeasureText(text, mine, Size.Empty, TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix).Width + (int)(4 * k));
            return (left, act, value, end);
        }

        internal IEnumerable<string> Clipped()
        {
            var k = Height / (float)RowH;
            var (left, act, value, end) = Columns(k, _value);
            foreach (var (words, room, smallest, bold) in new[] { (Slot.Label, act - left - (int)(8 * k), Smallest, false), (_action, value - act - (int)(6 * k), Smallest, true),
                (_bow ?? "", value - act - (int)(6 * k), 7f, false), (_value, end - value, Smallest, true) })
                if (KeyMousePanel.TooWide(words, room, smallest, bold))
                    yield return $"{Slot.Label}: {words}";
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
