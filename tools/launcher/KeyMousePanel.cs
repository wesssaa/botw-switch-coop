using System.ComponentModel;
using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>De uitgeklapte indeling van het gekozen apparaat op de pagina Besturing.</summary>
abstract class LayoutPanel : Panel
{
    /// <summary>Voor dit apparaat (id van Ryujinx, of <see cref="KeyMouse.Id"/>).</summary>
    public abstract string DeviceId { get; }
    /// <summary>« Klaar » is aangeklikt.</summary>
    public event Action Done;
    /// <summary>Dit onderdeel moet nu te zien zijn: er staat een vraag in.</summary>
    public event Action<Control> Look;
    protected void Finish() => Done?.Invoke();
    protected void Reveal(Control c) => Look?.Invoke(c);
    /// <summary>De pagina veranderde iets anders aan hetzelfde apparaat: daarop verder gaan.</summary>
    public abstract void Sync(JsonObject entry);
    /// <summary>Inklappen: niet meer op een knop wachten.</summary>
    public abstract void Rest();
    /// <summary>Alles op zijn plek voor deze breedte (in maten van 100 %); de hoogte volgt vanzelf.</summary>
    public abstract void Place(int width);
    /// <summary>Vanaf deze breedte staat alles naast elkaar en is het in een keer te zien.</summary>
    public const int WideFrom = 1200;

    /// <summary>
    /// Iets kleiner dan de rest van de launcher (1 = even groot). In een groot venster is alles groter; dan passen toetsen, muis en
    /// controller zo toch naast elkaar, en nog steeds minstens ongeveer zo groot als in een gewoon venster.
    /// </summary>
    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    public float Squeeze { get; init; } = 1;

    public static float SqueezeFor(int wide)
    {
        if (wide >= WideFrom)
            return 1;
        var fits = MathF.Floor(wide * 50f / (WideFrom + 4)) / 50;
        return fits >= 0.78f && fits * Theme.Zoom >= 0.95f ? fits : 1;
    }

    public static float SqueezeOf(Control c)
    {
        for (; c != null; c = c.Parent)
            if (c is LayoutPanel panel)
                return panel.Squeeze;
        return 1;
    }
}

/// <summary>Wat de knoppen in het spel doen, in vier groepen. Het kruis: links schilden of pijlen, rechts wapens of bogen, omhoog runes.</summary>
static class GameActions
{
    public enum Groups { Walk, Fight, Choose, Menu }

    /// <param name="ShortNl">Op een getekende toets: hooguit acht letters.</param>
    public sealed record GameAction(string Slot, Groups Group, string Nl, string En, string ShortNl, string ShortEn)
    {
        public string Label => L.T(Nl, En);
        public string Short => L.T(ShortNl, ShortEn);
    }

    public static readonly GameAction[] All =
    [
        new("LeftUp", Groups.Walk, "Vooruit", "Forward", "Vooruit", "Ahead"), new("LeftDown", Groups.Walk, "Achteruit", "Backward", "Terug", "Back"),
        new("LeftLeft", Groups.Walk, "Naar links", "Left", "Links", "Left"), new("LeftRight", Groups.Walk, "Naar rechts", "Right", "Rechts", "Right"),
        new("X", Groups.Walk, "Springen", "Jump", "Springen", "Jump"), new("B", Groups.Walk, "Rennen, terug", "Run, go back", "Rennen", "Run"),
        new("LeftClick", Groups.Walk, "Bukken", "Crouch", "Bukken", "Crouch"),
        new("Y", Groups.Fight, "Slaan", "Attack", "Slaan", "Attack"), new("ZR", Groups.Fight, "Boog: richten, loslaten", "Bow: aim, let go", "Boog", "Bow"),
        new("ZL", Groups.Fight, "Schild, op vijand richten", "Shield, target enemy", "Schild", "Shield"), new("R", Groups.Fight, "Wapen gooien", "Throw weapon", "Gooien", "Throw"),
        new("L", Groups.Fight, "Rune gebruiken", "Use rune", "Rune", "Rune"),
        new("Left", Groups.Choose, "Schilden (met boog: pijlen)", "Shields (with bow: arrows)", "Schilden", "Shields"),
        new("Up", Groups.Choose, "Runes", "Runes", "Runes", "Runes"),
        new("Right", Groups.Choose, "Wapens (met boog: bogen)", "Weapons (with bow: bows)", "Wapens", "Weapons"),
        new("A", Groups.Menu, "Doen, praten, kiezen", "Use, talk, select", "Doen", "Use"), new("Plus", Groups.Menu, "Spullen", "Inventory", "Spullen", "Items"),
        new("Minus", Groups.Menu, "Kaart", "Map", "Kaart", "Map"), new("Down", Groups.Menu, "Fluiten", "Whistle", "Fluiten", "Whistle"),
        new("RightClick", Groups.Menu, "Verrekijker", "Scope", "Kijker", "Scope"),
    ];

    /// <summary>De sticks zelf. Apart van <see cref="All"/>: met toetsenbord en muis kies je daar geen toets voor.</summary>
    static readonly GameAction[] s_sticks =
    [
        new("LeftStick", Groups.Walk, "Lopen", "Walk", "Lopen", "Walk"), new("RightStick", Groups.Walk, "Rondkijken", "Look around", "Rondkijken", "Look"),
        new("RightUp", Groups.Walk, "Omhoog kijken", "Look up", "Kijk op", "Look up"), new("RightDown", Groups.Walk, "Omlaag kijken", "Look down", "Kijk neer", "Look dn"),
        new("RightLeft", Groups.Walk, "Naar links kijken", "Look left", "Kijk li", "Look left"), new("RightRight", Groups.Walk, "Naar rechts kijken", "Look right", "Kijk re", "Look right"),
    ];

    public static GameAction Of(string slot) => All.FirstOrDefault(a => a.Slot == slot);
    /// <summary>Wat deze knop doet, ook voor de sticks zelf.</summary>
    public static GameAction Any(string slot) => Of(slot) ?? s_sticks.FirstOrDefault(a => a.Slot == slot);

    /// <summary>Wat deze knop doet terwijl je met de boog richt, of null als dat niets anders is dan anders.</summary>
    public static string Bow(string slot) => slot switch
    {
        "ZR" => L.T("loslaten is schieten", "let go to shoot"), "B" => L.T("schot afbreken", "cancel the shot"),
        "Left" => L.T("pijlen kiezen", "choose arrows"), "Right" => L.T("bogen kiezen", "choose bows"),
        "RightStick" or "RightUp" or "RightDown" or "RightLeft" or "RightRight" => L.T("mikken", "aim"), _ => null,
    };

    /// <summary>De naam zonder wat er met de boog gebeurt: dat staat op de knoppenlijst op een eigen regel.</summary>
    public static string Plain(string slot) => slot switch
    {
        "Left" => L.T("Schilden", "Shields"), "Right" => L.T("Wapens", "Weapons"), "ZR" => L.T("Boog richten", "Aim bow"), _ => Any(slot)?.Label,
    };

    public static string Title(Groups group) => group switch
    {
        Groups.Walk => L.T("Lopen", "Moving"), Groups.Fight => L.T("Vechten", "Fighting"), Groups.Choose => L.T("Kiezen", "Choosing"), _ => L.T("Menu's en doen", "Menus and actions"),
    };

    public static Color Tone(Groups group) => group switch
    {
        Groups.Walk => Theme.Sheikah, Groups.Fight => Color.FromArgb(0xF0, 0x8E, 0x80), Groups.Choose => Theme.Warn, _ => Theme.Ok,
    };

    public static Color Mix(Color back, Color color, float part) => Color.FromArgb(
        (int)(back.R + (color.R - back.R) * part), (int)(back.G + (color.G - back.G) * part), (int)(back.B + (color.B - back.B) * part));

    /// <summary>De naam van een toets of muisknop.</summary>
    public static string NameOf(string input, bool physical) => input switch
    {
        KeyMouse.LeftButton => L.T("Muis links", "Left mouse"), KeyMouse.RightButton => L.T("Muis rechts", "Right mouse"),
        KeyMouse.MiddleButton => L.T("Wiel indrukken", "Press wheel"), KeyMouse.BackButton => L.T("Zijknop achter", "Side button back"),
        KeyMouse.ForwardButton => L.T("Zijknop voor", "Side button front"), _ => ControlNames.Of(PadKind.Keyboard, input, physical),
    };
}

/// <summary>
/// « Toetsenbord en muis » op de pagina Besturing: een getekend toetsenbord, een muis en een controller die elkaar aanwijzen, met
/// eronder alle acties. Klik op een toets of een actie, druk de nieuwe toets, klaar. Alles wordt meteen bewaard.
/// De tekeningen staan in KeyMouseArt.cs.
/// </summary>
sealed partial class KeyMousePanel : LayoutPanel, IMessageFilter
{
    const int RowH = 28, Gap = 3;

    readonly ControlsModel _model;
    readonly Func<int, int> S;
    readonly bool _physical;
    readonly Keyboard _board;
    readonly Mouse _mousePicture;
    readonly PadPicture _pad;
    readonly BarBox _bars;
    readonly List<Row> _rows = [];
    readonly Label _hint, _intro, _tilt, _speedText, _aimText;
    readonly Legend _legend;
    readonly Panel _strip;
    readonly List<(GameActions.Groups Group, Label Head, List<Row> Rows)> _groups = [];
    readonly FlatButton _yes, _no, _undoButton, _plain, _side, _default, _done;
    readonly Slider _speed, _aim;
    readonly Panel _tuning;
    readonly BigCheck _invert;
    readonly Stack<(JsonObject Entry, KeyMouse Mouse)> _undo = new();
    readonly System.Windows.Forms.Timer _limit = new() { Interval = 10000 }, _save = new() { Interval = 400 };
    readonly HashSet<string> _down = [];
    static bool? s_side;
    JsonObject _entry;
    KeyMouse _mouse;
    bool _loading;
    string _waiting, _replace;                 // knop van de Switch waar een nieuwe toets voor komt, en welke toets hij vervangt
    (string Slot, string Input, string Replace)? _asked;
    string _hot, _said;

    public override string DeviceId => KeyMouse.Id;

    public KeyMousePanel(ControlsModel model, Func<int, int> scale, Color back)
    {
        (_model, S, BackColor) = (model, scale, back);
        _physical = model.PhysicalKeys;
        _entry = (JsonObject)model.LayoutOf(PadDevice.KeyboardMouse).DeepClone();
        _mouse = new ControlsMemory().Mouse;

        _intro = ControlsUi.Text(this, L.T("Wijs iets aan en je ziet wat erbij hoort. Klik op een toets of een actie en druk dan de nieuwe toets.", "Point at something to see what belongs to it. Click a key or an action, then press the new key."),
            Theme.Font(9.5f), Theme.Muted, Rectangle.Empty);
        _legend = new Legend(S);
        _board = new Keyboard(this);
        _strip = new Panel { BackColor = Theme.Surface2 };
        Controls.AddRange([_legend, _board, _strip]);
        _hint = ControlsUi.Text(_strip, "", Theme.Font(10f, semibold: true), Theme.Text, Rectangle.Empty);
        _hint.TextAlign = ContentAlignment.MiddleLeft;
        _yes = ControlsUi.Button(_strip, L.T("Wisselen", "Swap"), FlatButton.Kinds.Primary, Rectangle.Empty, Swap);
        _no = ControlsUi.Button(_strip, L.T("Annuleren", "Cancel"), FlatButton.Kinds.Secondary, Rectangle.Empty, () => Stop());

        _mousePicture = new Mouse(this);
        Controls.Add(_mousePicture);
        FlatButton Segment(string text, bool side, FlatButton.Joins join)
        {
            var button = ControlsUi.Button(this, text, FlatButton.Kinds.Segment, Rectangle.Empty, () =>
            {
                _mouse.Side = side;
                SaveMouse();
                Reload();
            });
            button.Font = Theme.Display(9.5f);
            button.Join = join;
            return button;
        }
        _plain = Segment(L.T("Gewone muis", "Plain mouse"), false, FlatButton.Joins.Left);
        _side = Segment(L.T("Met zijknoppen", "Side buttons"), true, FlatButton.Joins.Right);
        _pad = new PadPicture
        {
            Colors = GameActions.All.ToDictionary(a => a.Slot, a => GameActions.Tone(a.Group)),
            Labels = PadPicture.Spots.ToDictionary(x => x, x => (GameActions.Any(x).Short, GameActions.Tone(GameActions.Any(x).Group))),
        };
        _pad.MouseMove += (_, e) => Point(ButtonAt(e.Location));
        _pad.MouseLeave += (_, _) => Point(null);
        _pad.MouseClick += (_, e) =>
        {
            if (ButtonAt(e.Location) is { } slot && GameActions.Of(slot) != null)
            {
                Wait(slot);
                Reveal(_strip);
            }
        };
        Controls.Add(_pad);
        _tilt = ControlsUi.Text(this, L.T("Kantelpuzzel: pak het bord vast en beweeg de muis. Het wiel draait het blad rond.", "Tilt puzzle: hold the control panel and move the mouse. The wheel turns the board."),
            Theme.Font(9.5f), Theme.Muted, Rectangle.Empty);
        _bars = new BarBox(this);
        Controls.Add(_bars);

        foreach (var group in Enum.GetValues<GameActions.Groups>())
        {
            var head = ControlsUi.Text(this, GameActions.Title(group), Theme.Display(11f), GameActions.Tone(group), Rectangle.Empty);
            head.TextAlign = ContentAlignment.MiddleLeft;
            var rows = GameActions.All.Where(a => a.Group == group).Select(a => new Row(a, a.Slot, group)).ToList();
            if (group == GameActions.Groups.Walk)
                rows.Add(new Row(null, "RightStick", group) { Name2 = L.T("Rondkijken", "Look around"), Value = L.T("Muis bewegen", "Move the mouse") });
            if (group == GameActions.Groups.Choose)
                rows.Add(new Row(null, "Right", group) { Name2 = L.T("Volgend wapen (met boog: pijl)", "Next weapon (with bow: arrow)"), Value = L.T("Scrollen", "Scroll") });
            foreach (var row in rows)
            {
                row.TabIndex = 10 + _rows.Count;
                row.MouseEnter += (_, _) => Point(row.Slot);
                row.MouseLeave += (_, _) => Point(null);
                if (row.Action != null)
                    row.Click += (_, _) => { Wait(row.Slot); Reveal(_strip); };
                _rows.Add(row);
                Controls.Add(row);
            }
            _groups.Add((group, head, rows));
        }

        // Bovenaan, meteen in beeld: hoe snel de camera met de muis meedraait.
        _tuning = new Panel { BackColor = Theme.Surface2, TabIndex = 5 };
        Controls.Add(_tuning);
        (Label, Slider) Bar(string text, int min, int max)
        {
            var label = ControlsUi.Text(_tuning, text, Theme.Font(10f, semibold: true), Theme.Text, Rectangle.Empty);
            label.TextAlign = ContentAlignment.MiddleLeft;
            var slider = new Slider(S, min, max) { AccessibleName = text, TabIndex = 40 };
            slider.ValueChanged += Tuned;
            _tuning.Controls.Add(slider);
            return (label, slider);
        }
        (_speedText, _speed) = Bar(L.T("Gevoeligheid muis", "Mouse sensitivity"), KeyMouse.MinSpeed, KeyMouse.MaxSpeed);
        (_aimText, _aim) = Bar(L.T("Met de boog", "With the bow"), KeyMouse.MinAim, KeyMouse.MaxAim);
        _invert = new BigCheck { Label = L.T("Op en neer omkeren", "Invert up and down"), BackColor = back, TabIndex = 41 };
        _invert.CheckedChanged += (_, _) => Tuned();
        Controls.Add(_invert);
        _default = ControlsUi.Button(this, L.T("Standaard terugzetten", "Restore default"), FlatButton.Kinds.Secondary, Rectangle.Empty, Restore);
        _undoButton = ControlsUi.Button(this, L.T("Ongedaan maken", "Undo"), FlatButton.Kinds.Secondary, Rectangle.Empty, Undo);
        _done = ControlsUi.Button(this, L.T("Klaar", "Done"), FlatButton.Kinds.Primary, Rectangle.Empty, Finish);
        (_default.TabIndex, _undoButton.TabIndex, _done.TabIndex) = (50, 51, 52);

        _limit.Tick += (_, _) => Stop(L.T("Geen toets gezien. Klik de actie nog eens aan.", "No key seen. Click the action again."));
        _save.Tick += (_, _) => FlushTuning();
        Application.AddMessageFilter(this);
        Reload();
        Stop();
    }

    /// <summary>De linker stick heeft hier vier toetsen: zijn bordje hoort bij vooruit.</summary>
    string ButtonAt(Point p) => _pad.HitTest(p) is { } slot ? slot == "LeftStick" ? "LeftUp" : slot : null;

    /// <summary>Tot en met de tekeningen, in een breed venster.</summary>
    public const int DrawingsH = 48 + 28 + 220 + 44;

    public override void Place(int w)
    {
        SuspendLayout();
        void At(Control c, int x, int y, int width, int height) => c.SetBounds(S(x), S(y), S(x + width) - S(x), S(height));
        int lists;
        const int top0 = 48;
        At(_tuning, 0, 0, w, 40);
        const int firstText = 150, secondText = 110;
        int bar = (w - 14 - firstText - secondText - 24 - 10) / 2;
        At(_speedText, 14, 5, firstText, 30);
        At(_speed, 14 + firstText, 5, bar, 30);
        At(_aimText, 14 + firstText + bar + 24, 5, secondText, 30);
        At(_aim, 14 + firstText + bar + 24 + secondText, 5, bar, 30);
        if (w >= WideFrom)
        {
            // Breed: toetsenbord, muis en controller naast elkaar, zodat je alles in een keer ziet.
            const int mouse = 226, high = 220;
            int board = Math.Clamp(w * 51 / 100, 620, 900), mouseX = board + 12, padX = mouseX + mouse + 12;
            At(_intro, 0, top0 + 2, w - 480, 22);
            At(_legend, w - 470, top0, 470, 22);
            At(_board, 0, top0 + 28, board, high);
            At(_mousePicture, mouseX, top0 + 28, mouse, high - 30);
            At(_plain, mouseX, top0 + 28 + high - 26, mouse / 2, 26);
            At(_side, mouseX + mouse / 2, top0 + 28 + high - 26, mouse - mouse / 2, 26);
            At(_pad, padX, top0 + 28, w - padX, high + 44);
            At(_strip, 0, top0 + 28 + high + 6, padX - 12, 38);
            lists = top0 + 28 + high + 6 + 38 + 14;
        }
        else
        {
            const int mouse = 250;
            var board = w * 250 / 768;
            At(_intro, 0, top0 + 4, w, 22);
            At(_legend, 0, top0 + 30, w, 22);
            At(_board, 0, top0 + 60, w, board);
            At(_strip, 0, top0 + 60 + board + 8, w, 44);
            var y = top0 + 60 + board + 64;
            At(_plain, 0, y, mouse / 2, 32);
            At(_side, mouse / 2, y, mouse / 2, 32);
            At(_mousePicture, 0, y + 38, mouse, 210);
            At(_pad, mouse + 12, y, w - mouse - 12, 250);
            lists = y + 264;
        }
        int strip = _strip.Width, button = S(118), high2 = S(30), top = (_strip.Height - high2) / 2;
        _hint.SetBounds(S(14), 0, strip - S(14) - 2 * button - S(16), _strip.Height);
        _yes.SetBounds(strip - 2 * button - S(10), top, button, high2);
        _no.SetBounds(strip - button - S(6), top, button, high2);

        // De groepen in kolommen, met de keuzebalk en de snelheid eronder in de laatste.
        var columns = w >= WideFrom ? 3 : 2;
        int column = (w - 20 * (columns - 1)) / columns;
        var ends = Enumerable.Repeat(lists, columns).ToArray();
        foreach (var (group, head, rows) in _groups)
        {
            var at = columns == 2 ? (int)group / 2 : group switch { GameActions.Groups.Walk => 0, GameActions.Groups.Choose => 2, _ => 1 };
            int x = at * (column + 20);
            At(head, x, ends[at], column, 24);
            ends[at] += 26;
            foreach (var row in rows)
            {
                At(row, x, ends[at], column, RowH);
                ends[at] += RowH + Gap;
            }
            ends[at] += 6;
        }
        var last = columns - 1;
        int lx = last * (column + 20);
        _invert.Size = _invert.Measure();
        _invert.Location = new Point(S(lx), S(ends[last] + 2));
        ends[last] += 44;
        int bottom;
        if (columns == 3)
        {
            // Onder de eerste kolom is nog plek naast de lange tweede.
            At(_bars, 0, ends[0] + 4, column, 138);
            ends[0] += 146;
            bottom = ends.Max() + 6;
        }
        else
        {
            bottom = ends.Max() + 4;
            At(_bars, 0, bottom, w, 138);
            bottom += 150;
        }
        At(_tilt, 0, bottom, w, 22);
        bottom += 30;
        At(_default, 0, bottom, 210, 38);
        At(_undoButton, 218, bottom, 165, 38);
        At(_done, w - 120, bottom, 120, 38);
        Size = new Size(S(w), S(bottom + 38 + 14));
        ResumeLayout(false);
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
        {
            Application.RemoveMessageFilter(this);
            FlushTuning();
            _limit.Dispose();
            _save.Dispose();
        }
        base.Dispose(disposing);
    }

    // ---- aanwijzen ----

    bool SideShown => _mouse.Side ?? (s_side ??= MouseFeed.SideButtons() ?? false);

    void Point(string slot)
    {
        if (_hot == slot)
            return;
        _hot = slot;
        ShowHot();
    }

    string Hot => _asked?.Slot ?? _waiting ?? _hot;

    void ShowHot()
    {
        (_pad.Hot, _pad.Chosen) = (Hot, true);
        foreach (var row in _rows)
            row.Set(row.Slot == Hot, row.Action != null && row.Slot == (_waiting ?? _asked?.Slot));
        _pad.Invalidate();
        _board.Invalidate();
        _mousePicture.Invalidate();
        if (_waiting != null || _asked != null || _said != null && _hot == null)
            return;
        if (_hot != null)
            (_said, _hint.ForeColor) = (null, Theme.Text);
        _hint.Text = _hot == null ? L.T("Alt of Esc maakt de muis los, een klik in het spel pakt hem weer.", "Alt or Esc frees the mouse, a click in the game grabs it again.")
            : Describe(_hot);
    }

    string Describe(string slot)
    {
        if (slot == "RightStick")
            return L.T("Muis bewegen: rondkijken, en mikken met de boog (rechter stick)", "Move the mouse: look around, and aim with the bow (right stick)");
        if (GameActions.Of(slot) is not { } action)
            return KeyMouse.SlotOf(slot).Label;
        var inputs = Inputs(slot);
        return $"{(inputs.Count == 0 ? L.T("(niets)", "(nothing)") : string.Join(", ", inputs.Select(Name)))}: {action.Label} ({KeyMouse.SlotOf(slot).Label})";
    }

    new string Name(string input) => GameActions.NameOf(input, _physical);
    List<string> Inputs(string slot) => _mouse.InputsOf(_entry, slot).Where(x => SideShown || !KeyMouse.IsSide(x)).ToList();
    static string LabelOf(string slot) => GameActions.Of(slot)?.Label ?? KeyMouse.SlotOf(slot).Label;

    // ---- kiezen ----

    internal void Wait(string slot, string replace = null)
    {
        (_waiting, _replace, _asked, _said) = (slot, replace, null, null);
        _limit.Stop();
        _limit.Start();
        _hint.ForeColor = Theme.Accent;
        _hint.Text = (KeyMouse.CanExtra(slot) ? L.T("Druk nu de toets of muisknop voor: ", "Now press the key or mouse button for: ") : L.T("Druk nu de toets voor: ", "Now press the key for: ")) + LabelOf(slot)
            + (replace == null ? "" : L.T($" (in plaats van {Name(replace)})", $" (instead of {Name(replace)})"));
        (_yes.Visible, _no.Visible) = (false, true);
        ShowHot();
    }

    void Stop(string text = null, Color? color = null)
    {
        (_waiting, _replace, _asked, _said) = (null, null, null, text);
        _limit.Stop();
        (_yes.Visible, _no.Visible) = (false, false);
        if (text != null)
            _hot = null;   // eerst lezen wat er gebeurde; bij de volgende beweging weer wat je aanwijst
        _hint.ForeColor = color ?? (text == null ? Theme.Muted : Theme.Text);
        if (text != null)
            _hint.Text = text;
        ShowHot();
    }

    /// <summary>Er is een toets of muisknop gedrukt terwijl we op een nieuwe wachten.</summary>
    internal void Take(string input)
    {
        if (_waiting is not { } slot)
            return;
        var name = Name(input);
        if (KeyMouse.IsMouse(input) ? !KeyMouse.CanExtra(slot) : KeyMouse.Refused(input) != null)
        {
            // Blijven wachten: een andere toets kan nog.
            _hint.Text = KeyMouse.IsMouse(input) ? L.T("Lopen kan alleen met een toets. Druk een toets.", "Walking only works with a key. Press a key.")
                : KeyMouse.Refused(input) + L.T(" Neem een andere.", " Take another one.");
            Reveal(_strip);
            return;
        }
        var from = _mouse.SlotAt(_entry, input);
        if (from == slot)
        {
            Stop(L.T($"{name} doet dit al.", $"{name} already does this."));
            return;
        }
        if (from == null)
        {
            Assign(slot, input, _replace);
            return;
        }
        var replace = _replace;
        Stop();
        _asked = (slot, input, replace);
        _hint.ForeColor = Theme.Accent;
        _hint.Text = L.T($"{name} doet nu al: {LabelOf(from)}. Wisselen?", $"{name} already does: {LabelOf(from)}. Swap them?");
        (_yes.Visible, _no.Visible) = (true, true);
        ShowHot();
        Reveal(_strip);
    }

    void Swap()
    {
        if (_asked is { } a)
            Assign(a.Slot, a.Input, a.Replace);
    }

    void Assign(string slot, string input, string replace)
    {
        var from = _mouse.SlotAt(_entry, input);
        var (entry, mouse) = ((JsonObject)_entry.DeepClone(), _mouse.Clone());
        if (!mouse.Assign(entry, slot, input, replace) || !Write(entry, mouse, true))
        {
            Stop();
            return;
        }
        var text = L.T($"{Name(input)} is nu: {LabelOf(slot)}.", $"{Name(input)} is now: {LabelOf(slot)}.");
        var lost = from != null && Inputs(from).Count == 0;
        if (lost)
            text += L.T($" {LabelOf(from)} heeft nu geen toets.", $" {LabelOf(from)} now has no key.");
        else if (from != null)
            text += $" {LabelOf(from)}: {string.Join(", ", Inputs(from).Select(Name))}.";
        Stop(text, lost ? Theme.Warn : Theme.Ok);
    }

    public override void Rest() => Stop();

    public override void Sync(JsonObject entry)
    {
        if (entry == null || JsonNode.DeepEquals(entry, _entry))
            return;
        _entry = (JsonObject)entry.DeepClone();
        Reload();
    }

    // ---- bewaren ----

    bool Write(JsonObject entry, KeyMouse mouse, bool canUndo)
    {
        FlushTuning();
        try
        {
            if (!JsonNode.DeepEquals(entry, _entry))
                _model.SaveLayout(PadDevice.KeyboardMouse, entry);
            _model.SaveMouse(mouse);
        }
        catch (Exception e) when (ControlsModel.Expected(e))
        {
            MessageBox.Show(FindForm(), e.Message, L.T("Indeling aanpassen", "Change layout"), MessageBoxButtons.OK, MessageBoxIcon.Warning);
            Reload();
            return false;
        }
        if (canUndo)
            _undo.Push((_entry, _mouse));
        (_entry, _mouse) = (entry, mouse);
        Reload();
        return true;
    }

    internal void Restore()
    {
        var entry = KeyMouse.Layout();
        foreach (var key in new[] { "player_index", "controller_type", "enable_dynamic_gamepad_swap" })
            if (_entry.TryGetPropertyValue(key, out var value))
                entry[key] = value?.DeepClone();
        if (Write(entry, KeyMouse.Default(), true))
            Stop(L.T("Alles staat weer op de standaard.", "Everything is back to the default."), Theme.Ok);
    }

    internal void Undo()
    {
        if (!_undo.TryPeek(out var before) || !Write(before.Entry, before.Mouse, false))
            return;
        _undo.Pop();
        Reload();
        Stop(L.T("Ongedaan gemaakt.", "Undone."), Theme.Ok);
    }

    void SaveMouse()
    {
        try { _model.SaveMouse(_mouse); }
        catch (Exception e) when (ControlsModel.Expected(e)) { Stop(e.Message, Theme.Warn); }
    }

    /// <summary>Slepen geeft veel standen achter elkaar: pas bewaren als het even stil is.</summary>
    void Tuned()
    {
        if (_loading)
            return;
        (_mouse.Speed, _mouse.Aim, _mouse.Invert) = (_speed.Value, _aim.Value, _invert.Checked);
        _save.Stop();
        _save.Start();
    }

    void FlushTuning()
    {
        if (!_save.Enabled)
            return;
        _save.Stop();
        SaveMouse();
    }

    void Reload()
    {
        _loading = true;
        (_speed.Value, _aim.Value, _invert.Checked) = (_mouse.Speed, _mouse.Aim, _mouse.Invert);
        _loading = false;
        (_plain.Selected, _side.Selected) = (!SideShown, SideShown);
        _plain.Invalidate();
        _side.Invalidate();
        foreach (var row in _rows.Where(r => r.Action != null))
        {
            var inputs = Inputs(row.Slot);
            (row.Value, row.Empty) = (inputs.Count == 0 ? L.T("(niets)", "(nothing)") : string.Join(", ", inputs.Select(Name)), inputs.Count == 0);
        }
        _undoButton.Enabled = _undo.Count > 0;
        _bars.Invalidate();
        ShowHot();
    }

    // ---- toetsen en muisknoppen ----

    public bool PreFilterMessage(ref Message m)
    {
        const int WM_KEYDOWN = 0x100, WM_KEYUP = 0x101, WM_SYSKEYDOWN = 0x104, WM_SYSKEYUP = 0x105;
        if (!Visible || Form.ActiveForm is not { } active || active != FindForm())
            return false;
        var button = m.Msg switch
        {
            0x201 => KeyMouse.LeftButton, 0x204 => KeyMouse.RightButton, 0x207 => KeyMouse.MiddleButton,
            0x20B => ((long)m.WParam >> 16 & 3) == 1 ? KeyMouse.BackButton : KeyMouse.ForwardButton, _ => null,
        };
        if (button != null && _waiting != null)
        {
            if (FromHandle(m.HWnd) is FlatButton)
                return false;   // Annuleren en de andere knoppen blijven gewoon knoppen
            Take(button);
            return true;
        }
        if (m.Msg is not (WM_KEYDOWN or WM_KEYUP or WM_SYSKEYDOWN or WM_SYSKEYUP))
            return false;
        var name = ControlNames.FromMessage((int)m.WParam, (long)m.LParam, _physical);
        var down = m.Msg is WM_KEYDOWN or WM_SYSKEYDOWN;
        if (_waiting != null && down)
        {
            if (((long)m.LParam & 1L << 30) != 0)
                return true;   // al ingedrukt van voor de klik
            if (name == "Escape")
                Stop();
            else if (name != null)
                Take(name);
            else
                _hint.Text = L.T("Die toets kent Ryujinx niet. Neem een andere.", "Ryujinx does not know that key. Take another one.");
            return true;
        }
        if (name != null && (down ? _down.Add(name) : _down.Remove(name)))
        {
            _pad.Down = _down.Select(k => _mouse.SlotAt(_entry, k)).OfType<string>().ToHashSet();
            _pad.Invalidate();
            _board.Invalidate();
        }
        return false;
    }

    // Voor de tests en de beelden.
    internal string HintForTest => _hint.Text;
    internal Control[] DrawingsForTest => [_tuning, _board, _mousePicture, _pad];
    internal bool AskingForTest => _asked != null;
    internal bool WaitingForTest => _waiting != null;
    internal void SwapForTest() => Swap();
    internal void PointForTest(string slot) => Point(slot);
    internal IReadOnlyDictionary<string, string> KeysForTest => _board.ShownForTest;
    internal IReadOnlyDictionary<string, string> MouseForTest => _mousePicture.ShownForTest;
    internal IReadOnlyDictionary<string, string> PadForTest => _pad.Labels.ToDictionary(x => x.Key, x => x.Value.Text);
    internal string PadHitForTest(string slot)
    {
        for (int y = 0; y < _pad.Height; y += 2)
            for (int x = 0; x < _pad.Width; x += 2)
                if (_pad.HitTest(new Point(x, y)) == slot)
                    return slot;
        return null;
    }
    /// <summary>Teksten die niet helemaal passen, ook niet in het kleinste lettertype.</summary>
    internal string TiltForTest => _tilt.Text;
    internal List<string> ClippedForTest() => [.. new[] { _tilt, _intro, _speedText, _aimText }.Where(l => TextRenderer.MeasureText(l.Text, l.Font).Width > l.Width).Select(l => l.Text), .. _rows.SelectMany(r => r.Clipped()), .. _board.Clipped(), .. _mousePicture.Clipped(), .. _bars.Clipped(), .. _pad.Clipped(),
        .. GameActions.All.Select(a => Describe(a.Slot)).Where(t => TextRenderer.MeasureText(t, _hint.Font, new Size(_hint.Width, 0), TextFormatFlags.WordBreak).Height > _hint.Height)];
}
