using System.Drawing.Drawing2D;
using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>
/// Waar het overzicht van toetsenbord en muis in het spel staat. X en Y: 0 = links of boven, 1000 = rechts of onder, dus een hoek blijft
/// een hoek bij elke maat van het venster. Standaard rechtsboven, een stukje naar beneden: links staan de harten en runes, rechtsonder de
/// kaart, linksonder de namen, en in het menu blijven de tabbladen en de roepies vrij.
/// </summary>
/// <param name="Free">Naast het spel of op een ander scherm: de plek op het bureaublad. X en Y zijn dan de laatste plek in het spel, voor als
/// dat scherm er niet meer is. Null = in het spel.</param>
/// <param name="Percent">Hoe groot, 100 = zoals altijd.</param>
sealed record KeyMouseHudPlace(bool On = true, int X = 1000, int Y = 95, Point? Free = null, int Percent = 100)
{
    public const int Least = 60, Most = 300;


    public static KeyMouseHudPlace From(JsonObject json)
    {
        static int Number(JsonNode node, int otherwise) => node is JsonValue v && v.TryGetValue(out int n) ? Math.Clamp(n, 0, 1000) : otherwise;
        var usual = new KeyMouseHudPlace();
        return json == null ? usual : new(json["aan"] is JsonValue v && v.TryGetValue(out bool on) ? on : usual.On, Number(json["x"], usual.X), Number(json["y"], usual.Y),
            json["los-x"] is JsonValue a && a.TryGetValue(out int x) && json["los-y"] is JsonValue b && b.TryGetValue(out int y) && Math.Abs((long)x) < 100_000 && Math.Abs((long)y) < 100_000 ? new Point(x, y) : null,
            json["grootte"] is JsonValue c && c.TryGetValue(out int percent) ? Math.Clamp(percent, Least, Most) : usual.Percent);
    }

    public JsonObject ToJson()
    {
        var json = new JsonObject { ["aan"] = On, ["x"] = X, ["y"] = Y };
        if (Free is { } p)
            (json["los-x"], json["los-y"]) = (p.X, p.Y);
        if (Percent != 100)
            json["grootte"] = Percent;
        return json;
    }

    /// <summary>Helemaal op het scherm waar hij het meest op staat. Null = op geen enkel scherm.</summary>
    static Rectangle? Fit(Rectangle r, IEnumerable<Rectangle> screens)
    {
        static long Area(Rectangle a) => (long)a.Width * a.Height;
        var on = screens.Select(s => (Screen: s, Part: Area(Rectangle.Intersect(s, r)))).Where(s => s.Part > 0).OrderByDescending(s => s.Part).Select(s => s.Screen).FirstOrDefault();
        return on.IsEmpty ? null : r with { X = Math.Max(on.X, Math.Min(r.X, on.Right - r.Width)), Y = Math.Max(on.Y, Math.Min(r.Y, on.Bottom - r.Height)) };
    }

    static int EdgeOf(Rectangle picture) => Math.Max(6, picture.Width / 100);

    /// <summary>Hoeveel groter het hier nog kan (1 = precies zo groot): in het spel past het binnen het beeld, ernaast op het scherm waar het staat.</summary>
    public double Fits(Rectangle picture, Size size, IReadOnlyCollection<Rectangle> screens = null)
    {
        var (wide, high) = (picture.Width - 2 * EdgeOf(picture), picture.Height - 2 * EdgeOf(picture));
        if (Free is { } free && screens?.FirstOrDefault(s => s.Contains(free)) is { IsEmpty: false } on)
            (wide, high) = (on.Width, on.Height);
        return Math.Min(wide / (double)size.Width, high / (double)size.Height);
    }

    static Rectangle Room(Rectangle picture, Size size)
    {
        var edge = EdgeOf(picture);
        return new Rectangle(picture.X + edge, picture.Y + edge, Math.Max(0, picture.Width - 2 * edge - size.Width), Math.Max(0, picture.Height - 2 * edge - size.Height));
    }

    /// <summary>De plek op het bureaublad.</summary>
    /// <param name="screens">De schermen; null = alleen in het spel.</param>
    public Point At(Rectangle picture, Size size, IReadOnlyCollection<Rectangle> screens = null)
    {
        if (Free is { } free && screens != null && Fit(new Rectangle(free, size), screens) is { } seen)
            return seen.Location;
        var room = Room(picture, size);
        return new Point(room.X + room.Width * X / 1000, room.Y + room.Height * Y / 1000);
    }

    /// <summary>Waar het tijdens het slepen staat: op het punt precies, met dezelfde grenzen als <see cref="To"/>.</summary>
    public Point Near(Point at, Rectangle picture, Size size, IReadOnlyCollection<Rectangle> screens = null)
    {
        var to = To(at, picture, size, screens);
        if (ReferenceEquals(to, this))
            return At(picture, size, screens);
        if (to.Free is { } free)
            return free;
        var room = Room(picture, size);
        return new Point(Math.Clamp(at.X, room.X, room.Right), Math.Clamp(at.Y, room.Y, room.Bottom));
    }

    /// <summary>Hierheen verplaatst. Past het in het spelbeeld, dan hoort het daarbij; anders ernaast of op een ander scherm, nooit buiten alle schermen.</summary>
    public KeyMouseHudPlace To(Point at, Rectangle picture, Size size, IReadOnlyCollection<Rectangle> screens = null)
    {
        if (screens != null && !picture.Contains(new Rectangle(at, size)))
        {
            if (Fit(new Rectangle(at, size), screens) is not { } seen)
                return this;
            if (!picture.Contains(seen))
                return this with { Free = seen.Location };
            at = seen.Location;
        }
        var room = Room(picture, size);
        static int Part(int value, int from, int length) => length <= 0 ? 0 : (int)Math.Round(Math.Clamp(value - from, 0, length) * 1000.0 / length);
        return this with { X = Part(at.X, room.X, room.Width), Y = Part(at.Y, room.Y, room.Height), Free = null };
    }
}

/// <summary>
/// De sneltoets van het overzicht. Kort drukken is aan of uit. Vasthouden en de muis bewegen verplaatst het: zo is er nooit een klik
/// voor nodig en krijgt het venster nooit de muis. Zonder Windows erbij, zodat de test alles kan nalopen.
/// </summary>
sealed class KeyMouseHudKey
{
    /// <summary>F-toetsen kunnen nooit een knop in het spel zijn (KeyMouse.Refused). Nooit F9 of F11: die zijn vast van Ryujinx (KeyMouse.RyujinxKeys).</summary>
    internal static readonly (string Name, int Key)[] Free = [("F7", 0x76), ("F6", 0x75), ("F3", 0x72)];

    /// <summary>De eerste die de speler in Ryujinx niet gebruikt; alles bezet, dan geen: (null, 0).</summary>
    public static (string Name, int Key) Pick(JsonObject config)
    {
        var used = (config?["hotkeys"] as JsonObject ?? []).Select(x => x.Value is JsonValue v && v.TryGetValue(out string s) ? s : null).ToHashSet();
        return Free.FirstOrDefault(k => !used.Contains(k.Name));
    }

    const int Least = 8, ShortMs = 500;
    long _since;
    int _x, _y;
    bool _down, _moving;

    /// <summary>De muis verplaatst nu het overzicht en draait de camera niet.</summary>
    public bool Holds { get; private set; }
    public enum Did { Nothing, Toggle, Placed }

    public Did Step(bool playing, bool down, bool shown, long now)
    {
        var did = Did.Nothing;
        if (!playing)
            down = false;
        if (down && !_down)
            (_since, _x, _y, _moving) = (now, 0, 0, false);
        else if (!down && _down)
            did = _moving ? Did.Placed : playing && now - _since < ShortMs ? Did.Toggle : Did.Nothing;
        _down = down;
        Holds = down && shown;
        return did;
    }

    /// <summary>De stap voor het overzicht; de eerste paar punten tellen niet, een trilling is geen slepen.</summary>
    public Size Move(int dx, int dy)
    {
        if (!Holds)
            return Size.Empty;
        (_x, _y) = (_x + dx, _y + dy);
        if (!_moving && Math.Abs(_x) + Math.Abs(_y) < Least)
            return Size.Empty;
        var step = _moving ? new Size(dx, dy) : new Size(_x, _y);
        _moving = true;
        return step;
    }
}

/// <summary>
/// De tekening: het deel van het toetsenbord dat iets doet, met de muis ernaast, volgens de eigen indeling. Een knop die op de muis zit
/// staat alleen daar, en van twee toetsen voor hetzelfde alleen de eerste: zo blijft het klein.
/// </summary>
sealed class KeyMouseHudArt
{
    const TextFormatFlags Flags = TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix | TextFormatFlags.SingleLine, Middle = Flags | TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter;
    const float Pad = 0.2f, MouseHigh = 2.5f, MouseTop = 0.95f, MousePart = MouseHigh * MouseShape.Ratio, Line = 0.5f, LaneH = 0.2f;
    /// <summary>Met de standaardtoetsen 30 % van het beeld breed, ook met de pijlen naar de zijknoppen erbij.</summary>
    const float Share = 0.3f / 14.45f, ShareSide = 0.3f / 15f;
    static readonly Color Back = Color.FromArgb(0x12, 0x1A, 0x17), Plain = Color.FromArgb(0x1D, 0x27, 0x23), Edge = Color.FromArgb(0x33, 0x42, 0x3B);

    readonly KeyMouse _mouse;
    readonly JsonObject _entry;
    readonly bool _physical;
    readonly List<(string Name, RectangleF Where, GameActions.GameAction Action)> _keys = [];
    readonly List<string> _lines = [];
    readonly string[] _buttons;
    readonly bool _side;
    readonly List<SideLink> _links;   // toetsen die ook op een zijknop zitten
    readonly LaneMap _rows = new([], 1, LaneH);
    readonly float _gutter;           // tussen toetsen en muis: daar gaan de pijlen op en neer
    readonly RectangleF _part;
    /// <summary>Hoe breed de muis met zijn tekst is, in toetsen: breder als er iets langs op staat.</summary>
    readonly float _mouseW = 4.3f;
    readonly string _yes, _no;   // de toets of muisknop om ingedrukt te houden
    readonly string _hotline;
    readonly Situation _situation;
    readonly float _tight = 1;   // koos de speler zelf voor klein, dan mogen de letters iets kleiner dan anders; koos hij groot, dan zijn de kleinste ook groter
    readonly bool _joined;   // de sneltoets past nog achter de regel over ingedrukt houden
    public Size Size { get; }
    readonly float _u;
    /// <summary>Hoe groot hij echt is en wat het kleinste is, in procenten: onder een leesbare toets gaat hij niet verder.</summary>
    public double Real { get; }
    public double Least { get; }

    /// <param name="width">Hoe breed het spelbeeld is.</param>
    /// <param name="situation">Waarvoor deze indeling is: de naam komt erbij en de acties heten zoals ze daar zijn.</param>
    /// <param name="percent">De maat die de speler koos; 100 = zoals altijd. Alles wordt op die maat getekend, dus het blijft scherp.</param>
    public KeyMouseHudArt(KeyMouse mouse, JsonObject entry, bool physical, bool side, string hotkey, int width, Situation situation = Situation.Normal, int percent = 100)
    {
        (_situation, _tight) = (situation, percent < 100 ? 0.85f : percent / 100f);
        _links = SideLink.Find(mouse, entry, side, key => Shows(mouse, entry, key));
        (_mouse, _entry, _physical, _side, _u) = (mouse, entry, physical, side, Unit(width * (_links.Count > 0 ? ShareSide : Share), percent));
        var whole = Unit(width * (_links.Count > 0 ? ShareSide : Share), 100);
        (Real, Least) = (_u * 100 / whole, Math.Max(KeyMouseHudPlace.Least, SmallestKey * 100 / whole));
        _buttons = KeyMouse.MouseInputs.Where(b => side || !KeyMouse.IsSide(b)).ToArray();
        (_yes, _no) = (mouse.HoldInput(entry, true), mouse.HoldInput(entry, false));
        var does = new Dictionary<string, GameActions.GameAction>();
        var other = new List<string>();
        foreach (var usual in GameActions.Keys)
        {
            var inputs = mouse.InputsOf(entry, usual.Slot);
            if (inputs.Find(x => !KeyMouse.IsMouse(x)) is not { } key || Answer(key) == null && (inputs.Contains(KeyMouse.LeftButton) || inputs.Contains(KeyMouse.RightButton)))
                continue;
            // Doet hij hier niets, dan staat hij er alleen nog als je hem ingedrukt houdt voor ja of nee.
            if ((GameActions.Of(usual.Slot, situation) ?? (Answer(key) != null ? new(usual.Slot, GameActions.Groups.Menu, "-", "-", "-", "-") : null)) is not { } action)
                continue;
            var plan = KeyPlan.All.Find(k => k.Name == key);
            if (plan.Name != null)
                does[key] = action;
            // Niet op het getekende deel, of een half hoge pijltoets waar het niet op past.
            if (plan.Name == null || plan.Where.Height < 1 && (Answer(key) != null || TooLong(plan.Where, action)))
                other.Add($"{Name(key)} = {action.Short}{(plan.Name == null && Answer(key) is { } a ? $" ({a})" : "")}");
        }
        _links.RemoveAll(l => !does.ContainsKey(l.Key));
        var used = KeyPlan.All.Where(k => does.ContainsKey(k.Name)).Select(k => k.Where).ToList();
        _part = used.Count == 0 ? RectangleF.Empty : RectangleF.FromLTRB(used.Min(r => r.X), used.Min(r => r.Y), used.Max(r => r.Right), used.Max(r => r.Bottom));
        _rows = new LaneMap([.. _links.Select(l => l.Lane)], 1, LaneH, _part.Y);
        _gutter = _links.Count > 0 ? 0.5f : 0.15f;
        _keys.AddRange(KeyPlan.All.Where(k => k.Where.X >= _part.X - 0.01f && k.Where.Right <= _part.Right + 0.01f && k.Where.Y >= _part.Y - 0.01f && k.Where.Bottom <= _part.Bottom + 0.01f)
            .Select(k => (k.Name, k.Where, does.GetValueOrDefault(k.Name))));
        for (int i = 0; i < other.Count; i += 4)
            _lines.Add(string.Join("   ", other.Skip(i).Take(4)));
        if (situation == Situation.Normal)
            _lines.Add(GameActions.InMenu(mouse, entry, physical, side));
        else   // in het menu gelden de gewone toetsen
            _lines.Insert(0, _title = Title(situation));
        _lines.Add(L.T($"Ingedrukt houden: ja = {Hold(true)}, nee = {Hold(false)}", $"Hold: yes = {Hold(true)}, no = {Hold(false)}"));
        _lines.Add(_hotline = (hotkey == null ? "" : L.T($"{hotkey}: aan of uit. ", $"{hotkey}: on or off. ")) + L.T("Verplaatsen: Alt, dan slepen", "Move: Alt, then drag"));
        while (_mouseW < 8 && MouseClipped().Any())
            _mouseW += 0.3f;
        var width_ = P(2 * Pad + _part.Width + _gutter + _mouseW);
        using (var font = LineFont("", 1000))
            _joined = HoldRow(null, font, Point.Empty, 0) + _u * 0.4f + TextRenderer.MeasureText(_hotline, font, Size.Empty, Flags).Width <= width_ - P(2 * Pad);
        Size = new Size(width_, P(2 * Pad + BodyH + 0.1f + Line * (_lines.Count - (_joined ? 1 : 0))));
    }

    /// <summary>De naam van de situatie, boven de andere regels; null = de gewone toetsen.</summary>
    readonly string _title;
    static string Title(Situation s) => s == Situation.Magnesis ? L.T("Magnesis: scrollen is verder weg of dichterbij", "Magnesis: scroll for farther or closer")
        : L.T($"{Situations.Name(s)}: deze toetsen gelden zolang je rijdt", $"{Situations.Name(s)}: these keys count while you ride");

    const float SmallestKey = 30;

    /// <summary>Hoe breed een toets is. Op 100 % precies als altijd. Kleiner gaat tot het niet meer te lezen is.</summary>
    static float Unit(float usual, int percent)
    {
        usual = Math.Clamp(usual, 32, 80);
        return percent == 100 ? usual : Math.Max(SmallestKey, usual * percent / 100f);
    }

    /// <summary>« ja » of « nee » als je deze toets of muisknop daarvoor ingedrukt houdt, anders null.</summary>
    string Answer(string input) => input == null ? null : input == _yes ? L.T("ja", "yes") : input == _no ? L.T("nee", "no")
        : KeyMouse.IsSide(input) ? _mouse.SlotAt(_entry, input) switch { "LeftClick" => L.T("ja", "yes"), "RightClick" => L.T("nee", "no"), _ => null } : null;
    static readonly Color s_yes = Color.FromArgb(0x6F, 0xD0, 0x7A), s_no = Color.FromArgb(0xF0, 0x7A, 0x6C);

    /// <summary>Een half hoge toets heeft maar een regel; wat daar niet op past staat onder de tekening.</summary>
    bool TooLong(RectangleF where, GameActions.GameAction action) => where.Height < 1 && Wide(action.Short, (int)Spot(where).Width - 2, DoesFont);

    /// <summary>Een gekleurd vlakje met « ja » of « nee ». Zonder g alleen meten. Geeft de breedte.</summary>
    int Badge(Graphics g, string text, int x, int y, int high)
    {
        using var font = Fit(text, 1000, Math.Max(_u * 0.34f, 11), 9, true);
        var wide = TextRenderer.MeasureText(text, font, Size.Empty, Flags).Width + Math.Max(4, (int)(_u * 0.12f));
        if (g == null)
            return wide;
        var r = new Rectangle(x, y, wide, high);
        using (var path = Theme.Round(r, 3))
        using (var fill = new SolidBrush(text == L.T("ja", "yes") ? s_yes : s_no))
            g.FillPath(fill, path);
        // Donkere letters op een licht vlakje lopen met ClearType dicht; gewoon gladgemaakt blijven ze leesbaar.
        var hint = g.TextRenderingHint;
        g.TextRenderingHint = System.Drawing.Text.TextRenderingHint.AntiAliasGridFit;
        using (var ink = new SolidBrush(Back))
        using (var format = new StringFormat(StringFormat.GenericTypographic) { Alignment = StringAlignment.Center, LineAlignment = StringAlignment.Center, FormatFlags = StringFormatFlags.NoWrap | StringFormatFlags.NoClip })
            g.DrawString(text, font, ink, new RectangleF(r.X, r.Y - 0.5f, r.Width, r.Height), format);
        g.TextRenderingHint = hint;
        return wide;
    }

    /// <summary>« Ingedrukt houden: [ja] C  [nee] V ». Zonder g alleen meten. Geeft de breedte.</summary>
    int HoldRow(Graphics g, Font font, Point at, int high)
    {
        int x = at.X, gap = (int)(_u * 0.12f), badge = (int)(high * 0.9f);
        void Text(string text)
        {
            var wide = TextRenderer.MeasureText(text, font, Size.Empty, Flags).Width;
            if (g != null)
                TextRenderer.DrawText(g, text, font, new Rectangle(x, at.Y, wide + 2, high), Theme.Text, Flags | TextFormatFlags.VerticalCenter);
            x += wide + gap;
        }
        Text(L.T("Ingedrukt houden:", "Hold:"));
        foreach (var yes in new[] { true, false })
        {
            x += Badge(g, yes ? L.T("ja", "yes") : L.T("nee", "no"), x, at.Y + (high - badge) / 2, badge) + gap;
            Text(Hold(yes));
            x += gap;
        }
        return x - 2 * gap - at.X;
    }

    /// <summary>Staat deze toets op de tekening? Wat op de linker- of rechterknop van de muis zit staat alleen daar.</summary>
    static bool Shows(KeyMouse mouse, JsonObject entry, string key) => mouse.SlotAt(entry, key) is { } slot && mouse.InputsOf(entry, slot) is var all && all.Find(x => !KeyMouse.IsMouse(x)) == key
        && (slot is "LeftClick" or "RightClick" || !all.Contains(KeyMouse.LeftButton) && !all.Contains(KeyMouse.RightButton));

    float BodyH => Math.Max(_part.Height + LaneH * _rows.Used.Length, 4.4f);
    int P(float units) => (int)Math.Round(units * _u);
    string Name(string input) => GameActions.NameOf(input, _physical);
    string Hold(bool yes) => GameActions.Both(_mouse, _entry, yes ? "LeftClick" : "RightClick", _side, _physical);

    Font Fit(string text, int room, float size, float least, bool condensed)
    {
        least *= _tight;
        for (; ; size -= 0.5f)
        {
            using var family = Theme.Display(10, condensed: condensed);
            var font = new Font(family.FontFamily, size, family.Style, GraphicsUnit.Pixel);
            if (size <= least || TextRenderer.MeasureText(text, font, Size.Empty, Flags).Width <= room)
                return font;
            font.Dispose();
        }
    }

    // De letters: de toets zelf, wat hij doet (smal), en de regels eronder.
    Font CapFont(string text, int room) => Fit(text, room, _u * 0.34f, 8, false);
    Font DoesFont(string text, int room) => Fit(text, room, Math.Max(_u * 0.32f, 12), 9, true);
    Font HoldFont(int room)
    {
        for (var size = Math.Max(_u * 0.33f, 12); ; size -= 0.5f)
        {
            var font = Fit("", room, size, 1, true);
            if (size <= 10 * _tight || HoldRow(null, font, Point.Empty, 0) <= room)
                return font;
            font.Dispose();
        }
    }
    Font LineFont(string text, int room) => Fit(text, room, Math.Max(_u * 0.33f, 12), 10, true);

    RectangleF Spot(RectangleF k) => new((Pad + k.X - _part.X) * _u + 1, (Pad + _rows.Y(k.Y)) * _u + 1, k.Width * _u - 2.5f, k.Height * _u - 2.5f);
    Rectangle MouseBox => new(P(Pad + _part.Width + _gutter), P(Pad), P(_mouseW), P(BodyH));

    /// <summary>De knoppen van de muis met hun tekst: links de linkerkant, rechts de rest. y in toetsen vanaf boven.</summary>
    IEnumerable<(string Input, string Head, string Text, Color Color, bool Left, float Y)> MouseWords()
    {
        (string, Color) Does(string input) => GameActions.Of(_mouse.SlotAt(_entry, input), _situation) is { } a ? (a.Short, GameActions.Tone(a.Group)) : ("-", Theme.Muted);
        foreach (var (input, head, left, y) in new[]
        {
            (KeyMouse.LeftButton, L.T("Links", "Left"), true, 0.1f), (KeyMouse.RightButton, L.T("Rechts", "Right"), false, 0.1f), (KeyMouse.MiddleButton, L.T("Wiel in", "Wheel in"), false, 2.1f),
            // Met pijlen: de voorste boven zijn pijl, de achterste onder de zijne.
            (KeyMouse.ForwardButton, L.T("Zij voor", "Side front"), true, _links.Count > 0 ? 0.92f : 1.35f), (KeyMouse.BackButton, L.T("Zij achter", "Side back"), true, _links.Count > 0 ? 2.92f : 2.6f),
        })
            if (_buttons.Contains(input))
            {
                var (text, color) = Does(input);
                yield return (input, head, text, color, left, y);
            }
        yield return ("Scroll", L.T("Scrollen", "Scroll"), _situation == Situation.Magnesis ? L.T("Afstand", "Distance") : L.T("Wapen", "Weapon"), GameActions.Tone(_situation == Situation.Magnesis ? GameActions.Groups.Fight : GameActions.Groups.Choose), false, 1.1f);
        yield return ("Move", L.T("Bewegen", "Move"), L.T("Kijken", "Look"), GameActions.Tone(GameActions.Groups.Walk), false, 3.1f);
    }

    /// <summary>Teksten die ook in de kleinste letter niet passen (test).</summary>
    public IEnumerable<string> Clipped()
    {
        foreach (var (name, where, action) in _keys.Where(k => k.Action != null))
        {
            var room = (int)Spot(where).Width - 2;
            foreach (var text in where.Height < 1 ? [] : Rows(action.Short, room))
                if (Wide(text, room, DoesFont))
                    yield return $"{name}: {text}";
            if (Answer(name) is { } answer)
            {
                var cap = KeyPlan.Cap(name, Name(name));
                if (where.Height < 1 ? Badge(null, answer, 0, 0, 0) > room : Wide(cap, room - Badge(null, answer, 0, 0, 0) - 3, CapFont))
                    yield return $"{name}: {answer}";
            }
        }
        foreach (var text in MouseClipped())
            yield return text;
        foreach (var line in _lines)
            if (Wide(line, Size.Width - P(2 * Pad), LineFont))
                yield return line;
        using var least = LineFont(new string('W', 500), 1);
        if (HoldRow(null, least, Point.Empty, 0) > Size.Width - P(2 * Pad))
            yield return _lines[^1];
    }

    static bool Wide(string text, int room, Func<string, int, Font> font) { using var f = font(text, room); return TextRenderer.MeasureText(text, f, Size.Empty, Flags).Width > room; }

    IEnumerable<string> MouseClipped()
    {
        foreach (var w in MouseWords())
        {
            if (Wide(w.Head, SideW - (Answer(w.Input) is { } answer ? Badge(null, answer, 0, 0, 0) + 3 : 0), DoesFont))
                yield return w.Head;
            if (Wide(w.Text, SideW, DoesFont))
                yield return w.Text;
            if (Linked(w.Input) && Wide(SideLink.Available, SideW, DoesFont))
                yield return SideLink.Available;
        }
    }

    /// <summary>Past het niet op een regel, dan twee woorden onder elkaar.</summary>
    string[] Rows(string text, int room) => text.Contains(' ') && Wide(text, room, DoesFont) ? text.Split(' ', 2) : [text];

    /// <summary>Alles wat er te lezen is (test).</summary>
    internal IEnumerable<string> TextsForTest => [.. _lines, .. _keys.SelectMany(k => new[] { KeyPlan.Cap(k.Name, Name(k.Name)), k.Action?.Short }).OfType<string>(), .. MouseWords().SelectMany(w => new[] { w.Head, w.Text, Linked(w.Input) ? SideLink.Available : null }).OfType<string>(), Answer(_yes), Answer(_no)];
    /// <summary>Welke toets met een pijl naar welke zijknop wijst, en welke toetsen grijs zijn (test).</summary>
    internal IReadOnlyDictionary<string, string> LinksForTest => _links.ToDictionary(l => l.Button, l => l.Key);
    internal IEnumerable<string> GreyForTest => _keys.Where(k => k.Action != null && Also(k.Name)).Select(k => k.Name);
    /// <summary>Bij welke getekende toets of muisknop « ja » of « nee » staat (test).</summary>
    internal IReadOnlyDictionary<string, string> AnswersForTest => _keys.Where(k => k.Action != null).Select(k => k.Name).Concat(_buttons).Where(x => Answer(x) != null).ToDictionary(x => x, Answer);
    internal string[] RowsForTest(string key) => _keys.Find(k => k.Name == key) is { Action: { } action } k ? Rows(action.Short, (int)Spot(k.Where).Width - 2) : [];

    public IReadOnlyDictionary<string, string> KeysForTest => _keys.Where(k => k.Action != null).ToDictionary(k => k.Name, k => k.Action.Slot);
    public IReadOnlyList<string> LinesForTest => _lines;

    bool Linked(string input) => _links.Exists(l => l.Button == input);
    bool Also(string key) => SideLink.Also(_mouse, _entry, _side, key);

    int SideW => (int)((_mouseW - MousePart - 0.1f) / 2 * _u) - 4;

    /// <param name="loose">De muis is los: met een handvat, want nu kun je het overzicht slepen.</param>
    public Bitmap Draw(bool loose = false)
    {
        var picture = new Bitmap(Size.Width, Size.Height, System.Drawing.Imaging.PixelFormat.Format32bppPArgb);
        using var g = Graphics.FromImage(picture);
        Theme.Smooth(g);
        g.Clear(Back);
        foreach (var (name, where, action) in _keys)
        {
            var r = Spot(where);
            var grey = action != null && Also(name);
            var color = action == null ? Edge : grey ? SideLink.Grey : GameActions.Tone(action.Group);
            using (var path = Theme.Round(r, _u * 0.13f))
            using (var fill = new SolidBrush(action == null ? Plain : GameActions.Mix(Plain, color, 0.3f)))
            using (var pen = new Pen(color, action == null ? 1 : 1.4f))
            {
                g.FillPath(fill, path);
                g.DrawPath(pen, path);
            }
            var room = Rectangle.Round(r);
            var cap = KeyPlan.Cap(name, Name(name));
            using var top = CapFont(cap, room.Width - 4);
            if (action == null)
            {
                TextRenderer.DrawText(g, cap, top, room, Color.FromArgb(0x5E, 0x6E, 0x66), Middle);
                continue;
            }
            using var small = DoesFont(action.Short, room.Width - 2);
            var answer = Answer(name);
            if (where.Height < 1)
            {
                if (answer != null)
                    Badge(g, answer, room.X + (room.Width - Badge(null, answer, 0, 0, 0)) / 2, room.Y + 1, room.Height - 2);
                else if (!TooLong(where, action))
                    TextRenderer.DrawText(g, action.Short, small, room, Theme.Text, Middle);
                continue;
            }
            var ink = grey ? SideLink.GreyInk : GameActions.Mix(color, Theme.Text, 0.45f);
            var rows = Rows(action.Short, room.Width - 2);
            var topH = rows.Length > 1 ? room.Height * 36 / 100 : room.Height / 2;
            if (answer != null)
            {
                // De toets en het antwoord naast elkaar, samen in het midden.
                var badge = Badge(null, answer, 0, 0, 0);
                using var beside = CapFont(cap, room.Width - 2 - badge - 3);
                var capW = TextRenderer.MeasureText(cap, beside, Size.Empty, Flags).Width;
                var x = room.X + (room.Width - capW - 3 - badge) / 2;
                TextRenderer.DrawText(g, cap, beside, new Rectangle(x, room.Y + 1, capW + 1, topH), Theme.Text, Flags | TextFormatFlags.VerticalCenter);
                Badge(g, answer, x + capW + 3, room.Y + 2, topH - 2);
            }
            else
                TextRenderer.DrawText(g, cap, top, new Rectangle(room.X, room.Y + 1, room.Width, topH), Theme.Text, Middle);
            if (rows.Length == 1)
            {
                TextRenderer.DrawText(g, action.Short, small, new Rectangle(room.X, room.Y + topH, room.Width, room.Height - topH), ink, Middle);
                continue;
            }
            var rowH = (room.Height - topH) / 2;
            using var both = Fit(rows.MaxBy(t => t.Length), room.Width - 2, Math.Max(_u * 0.3f, 10), 9, true);
            for (int i = 0; i < 2; i++)
                TextRenderer.DrawText(g, rows[i], both, new Rectangle(room.X, room.Y + topH + i * rowH, room.Width, rowH), ink, Middle);
        }
        DrawMouse(g);
        var y = P(Pad + BodyH + 0.1f);
        foreach (var line in _lines)
        {
            var last = line == _hotline;
            void Hotline(Font font, Rectangle where)
            {
                if (loose)
                    Handle(g, where);
                else
                    TextRenderer.DrawText(g, _hotline, font, where, Theme.Muted, Flags | TextFormatFlags.VerticalCenter);
            }
            if (line == _lines[^2])
            {
                using var hold = HoldFont(Size.Width - P(2 * Pad));
                var wide = HoldRow(g, hold, new Point(P(Pad), y), P(Line));
                if (_joined)
                {
                    var from = P(Pad) + wide + (int)(_u * 0.4f);
                    Hotline(hold, new Rectangle(from, y, Size.Width - P(Pad) - from, P(Line)));
                    break;
                }
                y += P(Line);
                continue;
            }
            using var font = LineFont(line, Size.Width - P(2 * Pad));
            var place = new Rectangle(P(Pad), y, Size.Width - P(2 * Pad), P(Line));
            if (last)
                Hotline(font, place);
            else
                TextRenderer.DrawText(g, line, font, place, line == _title ? Theme.Accent : Theme.Text, Flags | TextFormatFlags.VerticalCenter);
            y += P(Line);
        }
        if (loose)
            using (var pen = new Pen(Theme.Accent, 3))
            {
                g.DrawRectangle(pen, 1, 1, Size.Width - 3, Size.Height - 3);
                // De hoeken zijn om vast te pakken: daar is de rand dik.
                using var thick = new Pen(Theme.Accent, Math.Max(6, _u * 0.18f));
                float far = CornerOf(Size) * 0.8f, half = thick.Width / 2;
                foreach (var (x, y1) in new[] { (0, 0), (1, 0), (0, 1), (1, 1) })
                {
                    var at = new PointF(x == 0 ? half : Size.Width - half, y1 == 0 ? half : Size.Height - half);
                    g.DrawLine(thick, at.X, y1 == 0 ? 0 : Size.Height, at.X, y1 == 0 ? far : Size.Height - far);
                    g.DrawLine(thick, x == 0 ? 0 : Size.Width, at.Y, x == 0 ? far : Size.Width - far, at.Y);
                }
            }
        return picture;
    }

    /// <summary>Zo groot is het stuk van een hoek dat je kunt vastpakken.</summary>
    public static int CornerOf(Size size) => Math.Max(20, size.Height / 9);

    internal static string HandleText => L.T("Sleep, of trek aan een hoek", "Drag, or pull a corner");

    /// <summary>Het handvat: stippen om vast te pakken en wat je ermee doet.</summary>
    void Handle(Graphics g, Rectangle where)
    {
        using var font = LineFont(HandleText, where.Width - (int)_u);
        var text = TextRenderer.MeasureText(HandleText, font, Size.Empty, Flags).Width;
        int dot = Math.Max(2, (int)(_u * 0.07f)), grip = dot * 8, edge = (int)(_u * 0.2f);
        var r = new Rectangle(where.X, where.Y, Math.Min(where.Width, text + grip + 3 * edge), where.Height - 2);
        using (var path = Theme.Round(r, r.Height / 3f))
        using (var fill = new SolidBrush(Theme.Accent))
            g.FillPath(fill, path);
        using (var dark = new SolidBrush(Back))
            for (int i = 0; i < 6; i++)
                g.FillEllipse(dark, r.X + edge + i % 3 * dot * 3, r.Y + r.Height / 2f - dot * 2 + i / 3 * dot * 2.6f, dot * 1.5f, dot * 1.5f);
        var hint = g.TextRenderingHint;
        g.TextRenderingHint = System.Drawing.Text.TextRenderingHint.AntiAliasGridFit;
        using (var ink = new SolidBrush(Back))
        using (var format = new StringFormat(StringFormat.GenericTypographic) { LineAlignment = StringAlignment.Center, FormatFlags = StringFormatFlags.NoWrap | StringFormatFlags.NoClip })
            g.DrawString(HandleText, font, ink, new RectangleF(r.X + 2 * edge + grip, r.Y, text + edge, r.Height), format);
        g.TextRenderingHint = hint;
    }

    /// <summary>De muis zelf: vast formaat, wat er ook naast staat en hoeveel regels er ook onder staan.</summary>
    RectangleF MouseBody => MouseShape.Box(MouseBox.X + MouseBox.Width / 2f, MouseBox.Y + MouseTop * _u, MouseHigh * _u);
    internal float MouseRatioForTest => MouseBody.Width / MouseBody.Height;
    internal bool MouseInsideForTest => new RectangleF(MouseBox.X, MouseBox.Y, MouseBox.Width, P(BodyH)).Contains(MouseBody);

    List<PointF[]> Arrows()
    {
        var start = (Pad + _part.Width) * _u;
        return SideLink.Paths(_links, l => Spot(l.Where), l => (Pad + _rows.Middle(l.Lane)) * _u - 0.7f, l => MouseShape.Part(MouseBody, l.Button) is var r ? new PointF(r.X - 1, r.Y + r.Height / 2) : default, (start + 0.14f * _u, start + 0.36f * _u));
    }

    /// <summary>Over welke andere toetsen of teksten bij de muis de pijlen lopen (test).</summary>
    internal IEnumerable<string> BadArrowsForTest() => Arrows().SelectMany((p, i) => _keys.Where(k => k.Name != _links[i].Key && SideLink.Touches(p, Spot(k.Where))).Select(k => k.Name)
        .Concat(MouseWords().Where(w => w.Left && SideLink.Touches(p, new RectangleF(MouseBox.X, MouseBox.Y + P(w.Y), SideW, (Linked(w.Input) ? 3 : 2) * ((int)(0.4f * _u) - 1)))).Select(w => w.Head)));

    void DrawMouse(Graphics g)
    {
        var box = MouseBox;
        var shape = MouseBody;
        Color Tone(string input) => GameActions.Of(_mouse.SlotAt(_entry, input), _situation) is { } a ? GameActions.Tone(a.Group) : Edge;
        void Fill(GraphicsPath path, Color color)
        {
            using (path)
            using (var fill = new SolidBrush(GameActions.Mix(Plain, color, 0.4f)))
            using (var pen = new Pen(color, 1.3f))
            {
                g.FillPath(fill, path);
                g.DrawPath(pen, path);
            }
        }
        using (var body = MouseShape.Body(shape))
        {
            using (var fill = new SolidBrush(Plain))
                g.FillPath(fill, body);
            var before = g.Save();
            g.SetClip(body, CombineMode.Intersect);
            foreach (var input in new[] { KeyMouse.LeftButton, KeyMouse.RightButton })
            {
                var half = new GraphicsPath();
                half.AddRectangle(MouseShape.Part(shape, input));
                Fill(half, Tone(input));
            }
            g.Restore(before);
            using var pen = new Pen(Color.FromArgb(0x5E, 0x78, 0x6E), 1.4f);
            g.DrawPath(pen, body);
        }
        foreach (var input in new[] { KeyMouse.ForwardButton, KeyMouse.BackButton, KeyMouse.MiddleButton })
            if (_buttons.Contains(input) && MouseShape.Part(shape, input) is var part)
                Fill(Theme.Round(part, part.Width * 0.45f), Tone(input));
        foreach (var (input, head, text, color, left, at) in MouseWords())
        {
            var row = (int)((left && _links.Count > 0 ? 0.4f : 0.42f) * _u);
            var r = new Rectangle(left ? box.X : (int)shape.Right + 6, box.Y + P(at), SideW, row);
            var align = Flags | TextFormatFlags.VerticalCenter | (left ? TextFormatFlags.Right : TextFormatFlags.Left);
            using var small = DoesFont(head, SideW);
            using var big = DoesFont(text, SideW);
            if (Answer(input) is { } answer)
            {
                // Aan de kant van de muis: de naam, en daarnaast het antwoord.
                var badge = Badge(null, answer, 0, 0, 0);
                using var beside = DoesFont(head, SideW - badge - 3);
                var headW = TextRenderer.MeasureText(head, beside, Size.Empty, Flags).Width;
                var from = left ? r.Right - headW - 3 - badge : r.X;
                TextRenderer.DrawText(g, head, beside, r with { X = from, Width = headW + 1 }, Theme.Muted, Flags | TextFormatFlags.VerticalCenter);
                Badge(g, answer, from + headW + 3, r.Y, row - 1);
            }
            else
                TextRenderer.DrawText(g, head, small, r, Theme.Muted, align);
            TextRenderer.DrawText(g, text, big, r with { Y = r.Y + row - 1 }, color, align);
            if (Linked(input))
            {
                using var also = DoesFont(SideLink.Available, SideW);
                TextRenderer.DrawText(g, SideLink.Available, also, r with { Y = r.Y + 2 * (row - 1) }, Theme.Text, align);
            }
        }
        SideLink.Draw(g, Arrows(), Back, Math.Max(1.4f, _u * 0.045f));
    }
}
