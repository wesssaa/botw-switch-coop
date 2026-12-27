using System.ComponentModel;
using System.Drawing.Drawing2D;

namespace BotwCoopLauncher;

/// <summary>Een toetsenbord van 15 toetsen breed en vijf rijen hoog, in maten van een toets.</summary>
static class KeyPlan
{
    public static readonly List<(string Name, RectangleF Where)> All = Make();

    static List<(string, RectangleF)> Make()
    {
        var keys = new List<(string, RectangleF)>();
        void Line(int y, params (string Name, float Width)[] row)
        {
            float x = 0;
            foreach (var (name, width) in row)
            {
                keys.Add((name, new RectangleF(x, y, width, 1)));
                x += width;
            }
        }
        static (string, float)[] One(params string[] names) => names.Select(n => (n, 1f)).ToArray();
        Line(0, [.. One("Tilde", "Number1", "Number2", "Number3", "Number4", "Number5", "Number6", "Number7", "Number8", "Number9", "Number0", "Minus", "Plus"), ("BackSpace", 2)]);
        Line(1, [("Tab", 1.5f), .. One("Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "BracketLeft", "BracketRight"), ("BackSlash", 1.5f)]);
        Line(2, [("CapsLock", 1.75f), .. One("A", "S", "D", "F", "G", "H", "J", "K", "L", "Semicolon", "Quote"), ("Enter", 2.25f)]);
        Line(3, [("ShiftLeft", 2.25f), .. One("Z", "X", "C", "V", "B", "N", "M", "Comma", "Period", "Slash"), ("ShiftRight", 2.75f)]);
        Line(4, [("ControlLeft", 1.25f), ("WinLeft", 1.25f), ("AltLeft", 1.25f), ("Space", 5.25f), ("AltRight", 1.5f), ("ControlRight", 1.5f)]);
        keys.Add(("Left", new RectangleF(12, 4, 1, 1)));
        keys.Add(("Up", new RectangleF(13, 4, 1, 0.5f)));
        keys.Add(("Down", new RectangleF(13, 4.5f, 1, 0.5f)));
        keys.Add(("Right", new RectangleF(14, 4, 1, 1)));
        return keys;
    }

    /// <summary>Wat er op de toets staat; <paramref name="name"/> is de volle naam.</summary>
    public static string Cap(string key, string name) => key switch
    {
        "Left" => "◄", "Right" => "►", "Up" => "▲", "Down" => "▼", "ShiftLeft" or "ShiftRight" => "Shift", "ControlLeft" or "ControlRight" => "Ctrl",
        "AltLeft" or "AltRight" => "Alt", "WinLeft" => "Win", "CapsLock" => "Caps", _ => name,
    };
}

/// <summary>De tekeningen van « Toetsenbord en muis »: alles met eigen vormen, zonder plaatjes van anderen.</summary>
/// <summary>
/// De vorm van de getekende muis, voor de pagina en voor het overzicht in het spel. Altijd de verhouding van een echte muis (ongeveer 63 bij 105 mm);
/// wie hem tekent kiest alleen hoe hoog. Wiel, knoppen en zijknoppen zitten waar ze in Basic Controls ook zitten (key_board.hpp).
/// </summary>
static class MouseShape
{
    public const float Ratio = 0.6f;
    const float Split = 0.43f;

    public static RectangleF Box(float middle, float top, float height) => new(middle - height * Ratio / 2, top, height * Ratio, height);

    /// <summary>Rond van boven en van onder, met zijkanten die bijna recht lopen.</summary>
    public static GraphicsPath Body(RectangleF r)
    {
        PointF At(float x, float y) => new(r.X + r.Width * x, r.Y + r.Height * y);
        var path = new GraphicsPath();
        path.AddBezier(At(0.5f, 0), At(0.80f, 0), At(0.965f, 0.12f), At(0.985f, 0.34f));
        path.AddBezier(At(0.985f, 0.34f), At(1.005f, 0.50f), At(1.005f, 0.60f), At(0.995f, 0.68f));
        path.AddBezier(At(0.995f, 0.68f), At(0.97f, 0.89f), At(0.79f, 1), At(0.5f, 1));
        path.AddBezier(At(0.5f, 1), At(0.21f, 1), At(0.03f, 0.89f), At(0.005f, 0.68f));
        path.AddBezier(At(0.005f, 0.68f), At(-0.005f, 0.60f), At(-0.005f, 0.50f), At(0.015f, 0.34f));
        path.AddBezier(At(0.015f, 0.34f), At(0.035f, 0.12f), At(0.20f, 0), At(0.5f, 0));
        path.CloseFigure();
        return path;
    }

    /// <summary>Een knop. De linker en de rechter lopen tot de rand van de muis: teken ze binnen <see cref="Body"/>. De zijknoppen steken links iets uit.</summary>
    public static RectangleF Part(RectangleF r, string input) => input switch
    {
        KeyMouse.LeftButton => new(r.X, r.Y, r.Width / 2, r.Height * Split), KeyMouse.RightButton => new(r.X + r.Width / 2, r.Y, r.Width / 2, r.Height * Split),
        KeyMouse.MiddleButton => new(r.X + r.Width * 0.42f, r.Y + r.Height * 0.115f, r.Width * 0.16f, r.Height * 0.25f),
        KeyMouse.ForwardButton => new(r.X - r.Width * 0.07f, r.Y + r.Height * 0.425f, r.Width * 0.16f, r.Height * 0.13f),
        KeyMouse.BackButton => new(r.X - r.Width * 0.07f, r.Y + r.Height * 0.585f, r.Width * 0.16f, r.Height * 0.13f),
        _ => default,
    };
}

sealed partial class KeyMousePanel
{
    const TextFormatFlags Flags = TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix;

    /// <summary>Het grootste lettertype waarmee de tekst op een regel past.</summary>
    internal static Font Fitting(string text, int room, float size, float smallest, bool bold = false)
    {
        for (; ; size -= 0.5f)
        {
            var font = Theme.Font(size, semibold: bold);
            if (size <= smallest || TextRenderer.MeasureText(text, font, Size.Empty, Flags).Width <= room)
                return font;
            font.Dispose();
        }
    }

    internal static bool TooWide(string text, int room, float smallest, bool bold = false)
    {
        using var font = Theme.Font(smallest, semibold: bold);
        return TextRenderer.MeasureText(text, font, Size.Empty, Flags).Width > room;
    }

    static bool TooHigh(int room, float size)
    {
        using var font = Theme.Font(size, semibold: true);
        return TextRenderer.MeasureText("Wg", font, Size.Empty, Flags).Height > room;
    }

    /// <summary>De vier groepen met hun kleur en naam.</summary>
    sealed class Legend(Func<int, int> S) : Painted
    {
        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            Theme.Smooth(g);
            g.Clear(Parent?.BackColor ?? Theme.Bg);
            using var font = Theme.Font(9.5f, semibold: true);
            int x = 0;
            foreach (var group in Enum.GetValues<GameActions.Groups>())
            {
                using (var b = new SolidBrush(GameActions.Tone(group)))
                using (var chip = Theme.Round(new RectangleF(x, (Height - S(12)) / 2f, S(12), S(12)), S(3)))
                    g.FillPath(b, chip);
                var text = GameActions.Title(group);
                var width = TextRenderer.MeasureText(g, text, font, Size.Empty, Flags).Width;
                TextRenderer.DrawText(g, text, font, new Rectangle(x + S(18), 0, width + S(4), Height), Theme.Text, Flags | TextFormatFlags.VerticalCenter);
                x += S(18) + width + S(24);
            }
        }
    }

    /// <summary>Een getekend toetsenbord: 15 toetsen breed, vijf rijen. Elke gebruikte toets heeft de kleur van zijn groep en zegt wat hij doet.</summary>
    sealed class Keyboard : Painted
    {
        const float Units = 15, Smallest = 7f;
        readonly KeyMousePanel _panel;
        static readonly List<(string Name, RectangleF Where)> _keys = KeyPlan.All;

        public Keyboard(KeyMousePanel panel)
        {
            _panel = panel;
            AccessibleRole = AccessibleRole.Graphic;
            AccessibleName = L.T("Tekening van het toetsenbord; alle acties staan ook in de lijst eronder", "Drawing of the keyboard; all actions are also in the list below");
        }

        RectangleF Spot(RectangleF key)
        {
            float u = Width / Units, gap = u * 0.06f;
            var rows = Rows5;
            return new RectangleF(key.X * u + gap / 2, rows.Y(key.Y) + gap / 2, key.Width * u - gap - 0.5f, key.Height * rows.Row - gap - 0.5f);
        }

        float TopH => _panel.S(_panel.TopRow);

        /// <summary>De sneltoets van het overzicht, boven de rijen, met ernaast wat hij doet.</summary>
        void Hotkey(Graphics g)
        {
            if (_panel._hudKey is not { } key)
                return;
            var S = _panel.S;
            var u = Width / Units;
            // F7 zit op een gewoon toetsenbord boven de 7 en de 8; F6 en F3 evenredig.
            var r = new RectangleF((key switch { "F3" => 3, "F6" => 6.5f, _ => 7.5f }) * u + u * 0.03f, 1, u * 0.94f, TopH - S(4));
            using (var path = Theme.Round(r, S(5)))
            using (var b = new SolidBrush(GameActions.Mix(Theme.Surface2, Theme.Text, 0.12f)))
            using (var pen = new Pen(Theme.Text, S(1) * 1.2f))
            {
                g.FillPath(b, path);
                g.DrawPath(pen, path);
            }
            using var cap = Theme.Font(9f, semibold: true);
            using var text = Theme.Font(9f);
            TextRenderer.DrawText(g, key, cap, Rectangle.Round(r), Theme.Text, Flags | TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter);
            TextRenderer.DrawText(g, HotkeyText, text, new Rectangle((int)r.Right + S(6), 0, Width - (int)r.Right - S(6), (int)TopH - S(3)), Theme.Text, Flags | TextFormatFlags.VerticalCenter);
        }
        internal static string HotkeyText => L.T("Overzicht in beeld: aan of uit", "Overview on screen: on or off");
        internal string HotkeyForTest => _panel._hudKey is { } key ? $"{key} {HotkeyText}" : null;

        /// <summary>Vijf rijen, met ruimte waar een pijl naar een zijknop langs loopt.</summary>
        LaneMap Rows5
        {
            get
            {
                float lane = _panel.S(9);
                int[] used = [.. _panel._links.Select(l => l.Lane)];
                return new LaneMap(used, (Height - TopH - lane * used.Length) / 5f, lane, 0, TopH);
            }
        }
        internal RectangleF SpotOf(RectangleF key) => Spot(key);
        internal float LaneAt(int lane) => Rows5.Middle(lane);
        /// <summary>Over welke andere toetsen deze lijn loopt.</summary>
        internal IEnumerable<string> HitForTest(PointF[] path, string own) => _keys.Where(k => k.Name != own && SideLink.Touches(path, Spot(k.Where))).Select(k => k.Name);

        string At(Point p) => _keys.FirstOrDefault(k => Spot(k.Where).Contains(p)).Name;
        string SlotAt(string key) => _panel._there.Mouse.SlotAt(_panel._there.Entry, key);

        protected override void OnMouseMove(MouseEventArgs e)
        {
            base.OnMouseMove(e);
            var slot = At(e.Location) is { } key ? SlotAt(key) : null;
            Cursor = slot == null ? Cursors.Default : Cursors.Hand;
            _panel.Point(slot);
        }

        protected override void OnMouseLeave(EventArgs e) { base.OnMouseLeave(e); _panel.Point(null); }

        protected override void OnMouseClick(MouseEventArgs e)
        {
            base.OnMouseClick(e);
            if (At(e.Location) is not { } key || e.Button != MouseButtons.Left)
                return;
            if (SlotAt(key) is { } slot && _panel.Act(slot) != null)
            {
                _panel.Wait(slot, key);
                _panel.Reveal(_panel._strip);
            }
            else
                _panel.Stop(KeyMouse.Refused(key) ?? L.T($"{_panel.Name(key)} doet nog niets. Klik een actie aan en druk dan deze toets.", $"{_panel.Name(key)} does nothing yet. Click an action, then press this key."));
        }

        static bool Arrow(string key) => key is "Left" or "Right" or "Up" or "Down";

        /// <summary>Wat elke toets doet die iets doet.</summary>
        internal IReadOnlyDictionary<string, string> ShownForTest => _keys.Select(k => (k.Name, Text: Does(k.Name, SlotAt(k.Name)))).Where(x => x.Text != null).ToDictionary(x => x.Name, x => x.Text);

        string Does(string key, string slot) => slot != null ? GameActions.Any(slot, _panel._situation)?.Short
            : key is "AltLeft" or "AltRight" ? L.T("Muis los", "Free mouse") : null;

        /// <summary>Het lettertype voor de actie op een toets: gewoon, en op een smalle toets de smalle letter in plaats van een heel kleine.</summary>
        internal static Font Fit(string text, int room, float size)
        {
            if (!TooWide(text, room, 8f))
                return Fitting(text, room, size, 8f);
            for (float s = size; ; s -= 0.5f)
            {
                var font = Theme.Display(s, condensed: true);
                if (s <= Smallest || TextRenderer.MeasureText(text, font, Size.Empty, Flags).Width <= room)
                    return font;
                font.Dispose();
            }
        }

        static bool TooWideFor(string text, int room)
        {
            using var font = Fit(text, room, 8.5f);
            return TextRenderer.MeasureText(text, font, Size.Empty, Flags).Width > room;
        }

        /// <summary>Past het niet op een regel, dan twee woorden onder elkaar.</summary>
        static string[] Rows(string text, int room) => text.Contains(' ') && TooWide(text, room, 8f) ? text.Split(' ', 2) : [text];

        internal IEnumerable<string> Clipped() => from k in _keys
            let text = Does(k.Name, SlotAt(k.Name))
            let room = (int)Spot(k.Where).Width - _panel.S(3)
            where text != null && (k.Where.Height < 1 ? [text] : Rows(text, room)).Any(t => TooWideFor(t, room))
            select $"{k.Name}: {text}";

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            Theme.Smooth(g);
            g.Clear(Parent?.BackColor ?? Theme.Bg);
            var S = _panel.S;
            const TextFormatFlags middle = Flags | TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter;
            Hotkey(g);
            foreach (var (key, where) in _keys)
            {
                var r = Spot(where);
                var slot = SlotAt(key);
                var action = _panel.Act(slot);
                var grey = action != null && SideLink.Also(_panel._there.Mouse, _panel._there.Entry, _panel.SideShown, key);
                var color = action == null ? Theme.Border : grey ? SideLink.Grey : GameActions.Tone(action.Group);
                var asked = _panel._asked?.Input == key;
                var lit = asked || slot != null && slot == _panel.Hot;
                using (var path = Theme.Round(r, S(6)))
                using (var b = new SolidBrush(lit ? asked ? Theme.Accent : color : action == null ? Theme.Surface2 : GameActions.Mix(Theme.Surface2, color, _panel._down.Contains(key) ? 0.6f : 0.22f)))
                using (var pen = new Pen(asked ? Theme.Accent : color, action == null ? 1 : S(1) * 1.4f))
                {
                    g.FillPath(b, path);
                    g.DrawPath(pen, path);
                }
                var ink = lit ? Theme.Bg : action == null ? Theme.Muted : Theme.Text;
                var text = Does(key, slot);
                var low = where.Height < 1;
                var cap = KeyPlan.Cap(key, _panel.Name(key));
                var room = Rectangle.Round(r);
                using var top = Fitting(cap, room.Width - S(4), low ? 7f : 10f, 6.5f, bold: true);
                if (text == null)
                {
                    TextRenderer.DrawText(g, cap, top, room, ink, middle);
                    continue;
                }
                using var small = Fit(text, room.Width - S(3), 8.5f);
                if (low)
                {
                    // Een half hoge pijltoets: pijltje en actie op een regel, en als dat niet past alleen de actie.
                    var both = $"{cap} {text}";
                    var line = TooWide(both, room.Width - S(3), 8f) ? text : both;
                    using var one = Fit(line, room.Width - S(3), 8f);
                    TextRenderer.DrawText(g, line, one, room, ink, middle);
                    continue;
                }
                if (Rows(text, room.Width - S(3)) is { Length: 2 } rows)
                {
                    var third = (room.Height - S(4)) / 3;
                    // Lage rijen (breed venster met pijlen): iets kleiner, en nooit een stukje van een letter eraf.
                    var small3 = Math.Clamp(third / (float)S(14), 0.78f, 1);
                    using var cap3 = Fitting(cap, room.Width - S(4), 9f * small3, 6.5f, bold: true);
                    TextRenderer.DrawText(g, cap, cap3, new Rectangle(room.X, room.Y + S(1), room.Width, third), ink, middle | TextFormatFlags.NoClipping);
                    using var row = Fit(rows.MaxBy(t => t.Length), room.Width - S(3), Math.Max(Smallest, 8f * small3));
                    for (int i = 0; i < 2; i++)
                        TextRenderer.DrawText(g, rows[i], row, new Rectangle(room.X, room.Y + S(1) + third * (i + 1), room.Width, third), lit ? Theme.Bg : GameActions.Mix(color, Theme.Text, 0.35f), middle | TextFormatFlags.NoClipping);
                    continue;
                }
                TextRenderer.DrawText(g, cap, top, new Rectangle(room.X, room.Y + S(3), room.Width, room.Height / 2 - S(2)), ink, middle);
                TextRenderer.DrawText(g, text, small, new Rectangle(room.X, room.Y + room.Height / 2, room.Width, room.Height / 2 - S(2)),
                    lit ? Theme.Bg : action == null ? Theme.Muted : GameActions.Mix(color, Theme.Text, 0.35f), middle);
            }
            _panel.DrawArrows(g, this);
        }
    }

    /// <summary>Een getekende muis met bij elke knop wat hij doet.</summary>
    sealed class Mouse : Painted
    {
        // De muis staat in het midden, in maten van 250 x 210. Links de linkerknop en de zijknoppen, rechts de rest.
        // Met pijlen naar de zijknoppen komt er links een goot bij.
        const float Middle = 125, Smallest = 7.5f, SmallHead = 7f, GutterW = 22;
        readonly KeyMousePanel _panel;

        public Mouse(KeyMousePanel panel)
        {
            _panel = panel;
            AccessibleRole = AccessibleRole.Graphic;
            AccessibleName = L.T("Tekening van de muis", "Drawing of the mouse");
        }

        bool Arrows => _panel._links.Count > 0;
        float Gutter => Arrows ? GutterW : 0;
        /// <summary>Met pijlen iets kleiner en lager: dan zitten de zijknoppen precies tussen hun teksten.</summary>
        RectangleF Body => Arrows ? MouseShape.Box(Middle + Gutter, 64.5f, 107) : MouseShape.Box(Middle, 40, 127);
        float Y => Body.Y;
        internal float RatioForTest => Body.Width / Body.Height;
        float K => Width / (250f + Gutter);
        bool Linked(string input) => _panel._links.Exists(l => l.Button == input);

        /// <summary>De linkerkant van een zijknop: daar eindigt de pijl.</summary>
        internal PointF Tip(string input) => Part(input) is var r ? new((r.X - 1) * K, (r.Y + r.Height / 2) * K) : default;
        internal (float, float) Gutters => (Left + 6 * K, Left + 15 * K);
        internal IEnumerable<string> HitForTest(PointF[] path) => Shown.Append("Scroll").Append("").Where(x => SideLink.Touches(path, Scaled(Label(x)))).Select(x => "tekst " + x);
        RectangleF Scaled(RectangleF r) => new(r.X * K, r.Y * K, r.Width * K, r.Height * K);

        RectangleF Part(string input) => MouseShape.Part(Body, input);

        /// <summary>Met pijlen staat de voorste zijknop boven zijn pijl en de achterste eronder, met een derde regel: beschikbaar.</summary>
        RectangleF Label(string input) => At0(input) is var r && Arrows ? r with { X = r.X + GutterW } : r;
        int LinesOf(string input) => Linked(input) ? 3 : 2;
        RectangleF At0(string input) => input switch
        {
            KeyMouse.LeftButton when Arrows => new(0, 24, 76, 36), KeyMouse.ForwardButton when Arrows => new(0, 61, 76, 18 * LinesOf(input)), KeyMouse.BackButton when Arrows => new(0, 144, 76, 18 * LinesOf(input)),
            KeyMouse.LeftButton => new(0, 38, 78, 38), KeyMouse.RightButton => new(172, 38, 78, 38), KeyMouse.MiddleButton => new(172, 82, 78, 38),
            KeyMouse.ForwardButton => new(0, 82, 76, 38), KeyMouse.BackButton => new(0, 124, 76, 38), "Scroll" => new(65, 0, 120, 38), _ => new(65, Arrows ? 172 : 171, 120, 38),
        };

        IEnumerable<string> Shown => KeyMouse.MouseInputs.Where(x => _panel.SideShown || !KeyMouse.IsSide(x));

        string At(Point p)
        {
            var at = new PointF(p.X / K, p.Y / K);
            // Het wiel en de zijknoppen liggen over de grote knoppen heen.
            return Shown.OrderBy(x => x is KeyMouse.LeftButton or KeyMouse.RightButton).FirstOrDefault(x => Part(x).Contains(at) || Label(x).Contains(at))
                ?? (Body.Contains(at) || Label("").Contains(at) ? "" : Label("Scroll").Contains(at) ? "Scroll" : null);
        }

        string SlotAt(string input) => input switch { null => null, "" => "RightStick", "Scroll" => "Right", _ => _panel._there.Mouse.SlotAt(_panel._there.Entry, input) };

        protected override void OnMouseMove(MouseEventArgs e)
        {
            base.OnMouseMove(e);
            var input = At(e.Location);
            Cursor = KeyMouse.IsMouse(input) ? Cursors.Hand : Cursors.Default;
            _panel.Point(SlotAt(input));
        }

        protected override void OnMouseLeave(EventArgs e) { base.OnMouseLeave(e); _panel.Point(null); }

        protected override void OnMouseClick(MouseEventArgs e)
        {
            base.OnMouseClick(e);
            if (e.Button != MouseButtons.Left || At(e.Location) is not { } input || !KeyMouse.IsMouse(input))
                return;
            if (SlotAt(input) is { } slot)
            {
                _panel.Wait(slot, input);
                _panel.Reveal(_panel._strip);
            }
            else
                _panel.Stop(L.T($"{_panel.Name(input)} doet nog niets. Klik een actie aan en druk dan deze knop.", $"{_panel.Name(input)} does nothing yet. Click an action, then press this button."));
        }

        internal IReadOnlyDictionary<string, string> ShownForTest => KeyMouse.MouseInputs.Append("Scroll").Append("").ToDictionary(x => x, x => Words(x).Text);

        (string Head, string Text) Words(string input) => input switch
        {
            KeyMouse.LeftButton => (L.T("Links", "Left"), Does(input)), KeyMouse.RightButton => (L.T("Rechts", "Right"), Does(input)), KeyMouse.MiddleButton => (L.T("Wiel indrukken", "Press wheel"), Does(input)),
            KeyMouse.ForwardButton => (L.T("Zijknop voor", "Side, front"), Does(input)), KeyMouse.BackButton => (L.T("Zijknop achter", "Side, back"), Does(input)),
            "Scroll" => (L.T("Scrollen", "Scroll"), L.T("Volgend wapen", "Next weapon")), _ => (L.T("Bewegen", "Move"), L.T("Rondkijken", "Look around")),
        };

        string Does(string input) => _panel.Act(SlotAt(input))?.Short ?? L.T("(niets)", "(nothing)");

        static bool TooWideFor(string text, int room)
        {
            if (!TooWide(text, room, Smallest, true))
                return false;
            using var font = Keyboard.Fit(text, room, 9f);
            return TextRenderer.MeasureText(text, font, Size.Empty, Flags).Width > room;
        }

        internal IEnumerable<string> Clipped() => KeyMouse.MouseInputs.Append("Scroll").Append("")
            .SelectMany(x => new (string Head, float Least, bool Bold)[] { (Words(x).Head, SmallHead, false), (Words(x).Text, Smallest, true) }
                .Where(t => (t.Bold ? TooWideFor(t.Head, (int)(Label(x).Width * K)) : TooWide(t.Head, (int)(Label(x).Width * K), t.Least, t.Bold)) || TooHigh((int)(Label(x).Height * K) / LinesOf(x), Size0(x))).Select(t => t.Head))
            .Concat(_panel._links.Count > 0 && TooWide(SideLink.Available, (int)(76 * K), SmallHead) ? [SideLink.Available] : []);

        float Size0(string input) => Arrows && input is KeyMouse.LeftButton or KeyMouse.ForwardButton or KeyMouse.BackButton ? 8.5f : 9.5f;

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            Theme.Smooth(g);
            g.Clear(Parent?.BackColor ?? Theme.Bg);
            var before = g.Save();
            g.ScaleTransform(K, K);
            using (var body = MouseShape.Body(Body))
            {
                using var shell = new SolidBrush(_panel.Hot == "RightStick" ? Theme.Sheikah : GameActions.Mix(Theme.Surface2, Theme.Sheikah, 0.12f));
                using var edge = new Pen(GameActions.Mix(Theme.Border, Theme.Sheikah, 0.5f), 1.6f);
                g.FillPath(shell, body);
                var inside = g.Save();
                g.SetClip(body, CombineMode.Intersect);
                foreach (var button in new[] { KeyMouse.LeftButton, KeyMouse.RightButton })
                {
                    var half = new GraphicsPath();
                    half.AddRectangle(Part(button));
                    Key(g, button, half);
                }
                g.Restore(inside);
                g.DrawPath(edge, body);
                foreach (var side in Shown.Where(KeyMouse.IsSide))
                    Key(g, side, Theme.Round(Part(side), 3.5f));
            }
            Key(g, KeyMouse.MiddleButton, Theme.Round(Part(KeyMouse.MiddleButton), 5.5f));
            g.Restore(before);

            foreach (var input in Shown.Append("Scroll").Append(""))
            {
                var at = Label(input);
                var r = Rectangle.Round(new RectangleF(at.X * K, at.Y * K, at.Width * K, at.Height * K));
                var (head, text) = Words(input);
                var slot = SlotAt(input);
                var color = slot == "RightStick" ? Theme.Sheikah : _panel.Act(slot) is { } action ? GameActions.Tone(action.Group) : Theme.Muted;
                var align = Flags | TextFormatFlags.VerticalCenter | (at.X == Gutter ? TextFormatFlags.Right : at.X > 120 ? TextFormatFlags.Left : TextFormatFlags.HorizontalCenter);
                using var small = Fitting(head, r.Width, 8.5f, SmallHead);
                using var big = TooWide(text, r.Width, Smallest, true) ? Keyboard.Fit(text, r.Width, 9f) : Fitting(text, r.Width, Size0(input), Smallest, bold: true);
                TextRenderer.DrawText(g, head, small, new Rectangle(r.X, r.Y, r.Width, r.Height / LinesOf(input)), Theme.Muted, align);
                var row = r.Height / LinesOf(input);
                TextRenderer.DrawText(g, text, big, new Rectangle(r.X, r.Y + row, r.Width, Linked(input) ? row : r.Height - row), color, align);
                if (!Linked(input))
                    continue;
                using var also = Fitting(SideLink.Available, r.Width, 8.5f, SmallHead);
                TextRenderer.DrawText(g, SideLink.Available, also, new Rectangle(r.X, r.Y + 2 * row, r.Width, row), Theme.Text, align);
            }
            _panel.DrawArrows(g, this);
        }

        /// <summary>Een knop van de muis; het pad ruimt hij zelf op.</summary>
        void Key(Graphics g, string input, GraphicsPath path)
        {
            using (path)
            {
                var slot = SlotAt(input);
                var asked = _panel._asked?.Input == input;
                var color = asked ? Theme.Accent : _panel.Act(slot) is { } action ? GameActions.Tone(action.Group) : Theme.Border;
                using var b = new SolidBrush(asked || slot != null && slot == _panel.Hot ? color : GameActions.Mix(Theme.Surface2, color, slot == null ? 0 : 0.3f));
                using var pen = new Pen(color, 1.4f);
                g.FillPath(b, path);
                g.DrawPath(pen, path);
            }
        }
    }

    /// <summary>De keuzebalk van het spel in twee situaties: gewoon, en met de boog gericht.</summary>
    sealed class BarBox : Painted
    {
        const float Smallest = 7.5f;
        readonly KeyMousePanel _panel;

        public BarBox(KeyMousePanel panel)
        {
            _panel = panel;
            AccessibleRole = AccessibleRole.StaticText;
        }

        string First(string slot) => _panel.Inputs(slot) is { Count: > 0 } inputs ? _panel.Name(inputs[0]) : "?";

        /// <summary>Links gewoon, rechts met de boog gericht: een kop, toetsen met wat ze kiezen, en een regel uitleg.</summary>
        (string Head, (string Key, string Text)[] Keys, string Note)[] Halves() =>
        [
            (L.T("Kiezen: gewoon", "Choosing: normal"), [(First("Left"), L.T("schilden", "shields")), .. GameActions.Idle("Up", _panel._situation) ? [] : new[] { (First("Up"), L.T("runes", "runes")) }, (First(KeyMouse.Bows), L.T("bogen", "bows")), (First("Right"), L.T("wapens", "weapons"))],
                L.T("Alleen scrollen: volgend wapen", "Just scroll: next weapon")),
            (L.T("Met de boog gericht", "While aiming the bow"), [(First("Left"), L.T("pijlen", "arrows")), (First(KeyMouse.Bows), L.T("bogen", "bows")), (First("B"), L.T("schot afbreken", "cancel the shot"))],
                L.T("Alleen scrollen: volgende pijl", "Just scroll: next arrow")),
        ];

        static string Rule => L.T("Houd de toets vast, scroll naar wat je wilt en laat los.", "Hold the key, scroll to what you want and let go.");

        int Half => Width / 2 - _panel.S(16);

        internal IEnumerable<string> Clipped()
        {
            foreach (var (head, keys, note) in Halves())
                foreach (var text in new[] { head, note })
                    if (TooWide(text, Half, Smallest, true))
                        yield return text;
            if (TooWide(Rule, Width - _panel.S(24), Smallest, true))
                yield return Rule;
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            var S = _panel.S;
            Theme.Smooth(g);
            g.Clear(Parent?.BackColor ?? Theme.Bg);
            var color = GameActions.Tone(GameActions.Groups.Choose);
            using (var path = Theme.Round(new RectangleF(1, 1, Width - 3, Height - 3), S(10)))
            using (var b = new SolidBrush(GameActions.Mix(Theme.Surface, Theme.Surface2, 0.7f)))
            using (var pen = new Pen(GameActions.Mix(Theme.Border, color, 0.45f), S(1) * 1.2f))
            {
                g.FillPath(b, path);
                g.DrawPath(pen, path);
            }
            var halves = Halves();
            AccessibleName = string.Join(". ", halves.Select(h => $"{h.Head}: {string.Join(", ", h.Keys.Select(x => $"{x.Key} {x.Text}"))}. {h.Note}")) + ". " + Rule;
            void Say(string text, float size, bool head, Rectangle where, Color ink)
            {
                using var font = Fitting(text, where.Width, size, Smallest, bold: head);
                TextRenderer.DrawText(g, text, font, where, ink, Flags | TextFormatFlags.VerticalCenter | TextFormatFlags.EndEllipsis);
            }
            for (int i = 0; i < halves.Length; i++)
            {
                var (head, keys, note) = halves[i];
                int x = S(12) + i * (Width / 2 - S(4)), y = S(6);
                Say(head, 10.5f, true, new Rectangle(x, y, Half, S(20)), color);
                y += S(21);
                foreach (var (key, text) in keys)
                {
                    using var bold = Theme.Font(9f, semibold: true);
                    var w = Math.Min(Half / 2, Math.Max(S(20), TextRenderer.MeasureText(g, key, bold, Size.Empty, Flags).Width + S(10)));
                    using (var chip = Theme.Round(new RectangleF(x, y + S(1), w, S(17)), S(4)))
                    using (var b = new SolidBrush(GameActions.Mix(Theme.Surface2, color, 0.25f)))
                    using (var pen = new Pen(color, 1))
                    {
                        g.FillPath(b, chip);
                        g.DrawPath(pen, chip);
                    }
                    TextRenderer.DrawText(g, key, bold, new Rectangle(x, y + S(1), w, S(17)), Theme.Text, Flags | TextFormatFlags.VerticalCenter | TextFormatFlags.HorizontalCenter | TextFormatFlags.EndEllipsis);
                    Say(text, 9.5f, false, new Rectangle(x + w + S(8), y, Half - w - S(8), S(19)), Theme.Text);
                    y += S(19);
                }
                Say(note, 9f, false, new Rectangle(x, y, Half, S(18)), Theme.Muted);
            }
            Say(Rule, 9f, true, new Rectangle(S(12), S(131), Width - S(24), S(20)), Theme.Text);
        }
    }

    /// <summary>Een actie met zijn toetsen. Zonder actie: alleen uitleg over de muis zelf, niet aan te klikken.</summary>
    sealed class Row : Painted
    {
        const float Smallest = 8f;
        public readonly GameActions.GameAction Action;
        public readonly string Slot;
        readonly GameActions.Groups _group;
        string _value = "";
        bool _empty, _hot, _waiting;
        [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)] public string Name2 { get; set; }
        [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)] public string Value { get => _value; set { _value = value; AccessibleName = $"{Label}: {value}"; Invalidate(); } }
        [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)] public bool Empty { get => _empty; set { _empty = value; Invalidate(); } }
        /// <summary>Hoe de actie in deze situatie heet.</summary>
        [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)] public GameActions.GameAction Shown { get; set; }
        /// <summary>Doet in deze situatie niets: grijs.</summary>
        [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)] public bool Idle { get; set; }
        string Label => (Shown ?? Action)?.Label ?? Name2;

        public Row(GameActions.GameAction action, string slot, GameActions.Groups group)
        {
            (Action, Slot, _group) = (action, slot, group);
            var click = action != null;
            SetStyle(ControlStyles.Selectable, click);
            TabStop = click;
            Cursor = click ? Cursors.Hand : Cursors.Default;
            AccessibleRole = click ? AccessibleRole.PushButton : AccessibleRole.StaticText;
        }

        public void Set(bool hot, bool waiting)
        {
            if ((hot, waiting) == (_hot, _waiting))
                return;
            (_hot, _waiting) = (hot, waiting);
            Invalidate();
        }

        protected override void OnGotFocus(EventArgs e) { Invalidate(); base.OnGotFocus(e); }
        protected override void OnLostFocus(EventArgs e) { Invalidate(); base.OnLostFocus(e); }
        protected override bool IsInputKey(Keys keyData) => keyData is Keys.Enter or Keys.Space || base.IsInputKey(keyData);
        protected override void OnKeyDown(KeyEventArgs e)
        {
            if (Action != null && e.KeyCode is Keys.Enter or Keys.Space)
            {
                e.Handled = true;
                OnClick(EventArgs.Empty);
            }
            base.OnKeyDown(e);
        }

        float K => Height / (float)RowH;
        int Left0 => (int)(14 * K);
        int Room => Width - Left0 - (int)(10 * K);

        static bool Fits(string label, string value, float size, int room, float k)
        {
            using var font = Theme.Font(size);
            using var mine = Theme.Font(size, semibold: true);
            return TextRenderer.MeasureText(label, font, Size.Empty, Flags).Width + TextRenderer.MeasureText(value, mine, Size.Empty, Flags).Width + (int)(8 * k) <= room;
        }

        internal IEnumerable<string> Clipped() => Fits(Label, _value, Smallest, Room, K) ? [] : [$"{Label}: {_value}"];

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            var back = Parent?.BackColor ?? Theme.Bg;
            Theme.Smooth(g);
            g.Clear(back);
            var color = Idle ? Theme.Muted : GameActions.Tone(_group);
            using (var path = Theme.Round(new RectangleF(0.5f, 0.5f, Width - 1.5f, Height - 1.5f), 7 * K))
            using (var b = new SolidBrush(_hot ? GameActions.Mix(Theme.Surface2, color, 0.25f) : Action == null ? back : Theme.Surface2))
            using (var pen = new Pen(_waiting ? Theme.Accent : _hot || Focused && ShowFocusCues ? color : Theme.Border, _waiting ? 1.8f * K : 1))
            {
                g.FillPath(b, path);
                g.DrawPath(pen, path);
            }
            using (var bar = new SolidBrush(color))
                g.FillRectangle(bar, 5 * K, 7 * K, 3 * K, Height - 14 * K);
            var text = _waiting ? L.T("Druk nu…", "Press now…") : _value;
            // Past het samen niet, dan de naam en de toetsen een maatje kleiner.
            var size = 9.5f;
            while (size > Smallest && !Fits(Label, text, size, Room, K))
                size -= 0.5f;
            using var font = Theme.Font(size);
            using var mine = Theme.Font(size, semibold: true);
            var w = TextRenderer.MeasureText(g, text, mine, Size.Empty, Flags).Width;
            TextRenderer.DrawText(g, Label, font, new Rectangle(Left0, 0, Room - w - (int)(4 * K), Height), Idle ? Theme.Muted : Theme.Text, Flags | TextFormatFlags.VerticalCenter | TextFormatFlags.EndEllipsis);
            TextRenderer.DrawText(g, text, mine, new Rectangle(Left0 + Room - w, 0, w + 2, Height), _waiting ? Theme.Accent : _empty ? Theme.Warn : Idle ? Theme.Muted : GameActions.Mix(color, Theme.Text, 0.35f),
                Flags | TextFormatFlags.VerticalCenter);
        }
    }
}
