using System.ComponentModel;
using System.Drawing.Drawing2D;

namespace BotwCoopLauncher;

/// <summary>
/// De controller uit <see cref="ControlsGuide"/> (dezelfde maten) met alle knoppen: oranje = gekozen, blauw = ingedrukt, bruin =
/// aangewezen. Met <see cref="Labels"/> staat bij elke knop een bordje met wat hij doet, met een lijntje naar de knop.
/// </summary>
sealed class PadPicture : Painted
{
    /// <summary>De kleur van de groep per knop; null = gewoon.</summary>
    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)] public Dictionary<string, Color> Colors { get; set; }
    /// <summary>Per knop wat hij doet; null = geen bordjes.</summary>
    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)] public Dictionary<string, (string Text, Color Tone)> Labels { get => _labels; set => (_labels, _plan) = (value, null); }
    Dictionary<string, (string Text, Color Tone)> _labels;
    /// <summary>Wat er op de knoppen van deze controller staat; null = de Switch.</summary>
    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)] public Dictionary<string, string> Names { get; set; }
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
        AccessibleName = L.T("Tekening van de controller; alles staat ook in de lijst", "Drawing of the controller; everything is also in the list");
    }

    Color? Own(string key) => Colors != null && Colors.TryGetValue(key, out var color) ? color : null;
    Color Fill(string key, Color normal) => Hot == key && Chosen ? Own(key) ?? (Colors == null ? Theme.Accent : Theme.Sheikah)
        : Down.Contains(key) ? Theme.Sheikah : Hot == key ? Pointed : Own(key) is { } own ? GameActions.Mix(normal, own, 0.45f) : normal;

    static readonly (string Key, float X, float Y, float W, float H)[] s_spots =
    [
        ("ZL", 420, 62, 96, 41), ("ZR", 684, 62, 96, 41), ("L", 392, 103, 136, 17), ("R", 672, 103, 136, 17),
        ("LeftClick", 426, 184, 44, 44), ("RightClick", 640, 274, 44, 44),
        ("LeftUp", 420, 156, 56, 28), ("LeftDown", 420, 228, 56, 28), ("LeftLeft", 398, 178, 28, 56), ("LeftRight", 470, 178, 28, 56), ("RightStick", 612, 246, 100, 100),
        ("Up", 524, 260, 28, 24), ("Down", 524, 308, 28, 24), ("Left", 502, 282, 24, 28), ("Right", 550, 282, 24, 28),
        ("X", 734, 152, 36, 36), ("Y", 697, 188, 36, 36), ("B", 734, 224, 36, 36), ("A", 771, 188, 36, 36), ("Minus", 546, 150, 32, 32), ("Plus", 622, 150, 32, 32),
    ];

    // ---- de bordjes ----

    // Waar het lijntje van elk bordje eindigt, in de maten van het plaatje. De volgorde is die van boven naar onder: zo kruisen ze niet.
    static readonly (string Key, float X, float Y)[] s_left = [("ZL", 422, 86), ("L", 434, 111), ("LeftStick", 405, 198), ("LeftClick", 432, 210),
        ("Up", 527, 268), ("Left", 505, 297), ("Down", 527, 316), ("Right", 556, 309)];
    static readonly (string Key, float X, float Y)[] s_right = [("ZR", 778, 86), ("R", 766, 111), ("X", 769, 171), ("A", 807, 208),
        ("Y", 733, 203), ("B", 769, 246), ("RightStick", 706, 306), ("RightClick", 680, 306)];
    static readonly (string Key, float X, float Y)[] s_top = [("Minus", 562, 152), ("Plus", 638, 152)];

    /// <summary>Elke knop die een bordje heeft. De linker stick telt een keer: de vier kanten samen zijn lopen.</summary>
    public static readonly string[] Spots = [.. s_left.Concat(s_right).Concat(s_top).Select(x => x.Key)];

    const float X0 = 322, Y0 = 62, WideX = 556, HighY = 416, TopRoom = 40;
    const float Biggest = 9f, Smallest = 7.5f;
    const TextFormatFlags Flags = TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix;

    /// <summary>Hoe groot de controller wordt en waar de bordjes staan, voor de maat van nu.</summary>
    (float K, PointF At, float Font, List<(string Key, RectangleF Chip, PointF From, PointF To)> Chips) Plan()
    {
        // Bewaren: teksten meten is traag, en de muis vraagt dit bij elke beweging.
        var now = (Size, Theme.Scale(this));
        if (_plan == null || _planFor != now)
            using (Theme.In(LayoutPanel.SqueezeOf(this)))
                (_plan, _planFor) = (MakePlan(), now);
        return _plan.Value;
    }
    (float K, PointF At, float Font, List<(string Key, RectangleF Chip, PointF From, PointF To)> Chips)? _plan;
    (Size, float) _planFor;

    (float K, PointF At, float Font, List<(string Key, RectangleF Chip, PointF From, PointF To)> Chips) MakePlan()
    {
        if (Labels == null)
        {
            var whole = Math.Min(Width / WideX, Height / HighY);
            return (whole, new PointF((Width - WideX * whole) / 2, (Height - HighY * whole) / 2), Biggest, []);
        }
        float s = Theme.Scale(this), size = Biggest;
        while (true)
        {
            using var font = Theme.Font(size, semibold: true);
            SizeF Measure(string key) => TextRenderer.MeasureText(Labels.TryGetValue(key, out var x) ? x.Text : "", font, Size.Empty, Flags);
            float chipH = Measure("ZL").Height + 5 * s, wide = s_left.Concat(s_right).Max(x => Measure(x.Key).Width) + 12 * s, gap = 16 * s;
            float k = Math.Min((Width - 2 * (wide + gap)) / WideX, Height / (HighY + TopRoom));
            if ((k * WideX < 170 * s || chipH * 8 > Height) && size > Smallest)
            {
                size -= 0.5f;
                continue;
            }
            k = Math.Max(k, 0.05f);
            var at = new PointF((Width - WideX * k) / 2, (Height - (HighY + TopRoom) * k) / 2 + TopRoom * k);
            PointF P(float x, float y) => new(at.X + (x - X0) * k, at.Y + (y - Y0) * k);
            // De bordjes over de hoogte van de tekening, met altijd wat lucht ertussen.
            float span = Math.Min(Height, Math.Max((HighY + TopRoom) * k, 8 * (chipH + 3 * s))), step = (span - chipH) / 7, first = (Height - span) / 2;
            var chips = new List<(string, RectangleF, PointF, PointF)>();
            for (int i = 0; i < 8; i++)
            {
                var y = first + i * step;
                var (l, r) = (s_left[i], s_right[i]);
                float lw = Measure(l.Key).Width + 12 * s, rw = Measure(r.Key).Width + 12 * s, lx = at.X - gap, rx = at.X + WideX * k + gap;
                chips.Add((l.Key, new RectangleF(lx - lw, y, lw, chipH), new PointF(lx, y + chipH / 2), P(l.X, l.Y)));
                chips.Add((r.Key, new RectangleF(rx, y, rw, chipH), new PointF(rx, y + chipH / 2), P(r.X, r.Y)));
            }
            // Min en Plus staan in het midden: hun bordjes boven de tekening, tussen de schouderknoppen, elk aan een kant.
            var middle = P(600, 0).X;
            foreach (var (key, x, y) in s_top)
            {
                float w = Measure(key).Width + 12 * s, left = key == "Minus" ? middle - 3 * s - w : middle + 3 * s, top = Math.Max(0, P(0, 60).Y - chipH);
                chips.Add((key, new RectangleF(left, top, w, chipH), new PointF(P(x, 0).X, top + chipH), P(x, y)));
            }
            return (k, at, size, chips);
        }
    }

    /// <summary>De knop op deze plek van de tekening of met dit bordje, of null.</summary>
    public string HitTest(Point p)
    {
        var plan = Plan();
        if (plan.Chips.FirstOrDefault(c => c.Chip.Contains(p)).Key is { } chip)
            return chip;
        float x = (p.X - plan.At.X) / plan.K + X0, y = (p.Y - plan.At.Y) / plan.K + Y0;
        var key = s_spots.FirstOrDefault(s => new RectangleF(s.X, s.Y, s.W, s.H).Contains(x, y)).Key;
        // Op een echte controller is de stick een geheel; bij toetsen heeft elke kant zijn eigen toets.
        return Names != null && IsSide(key) ? "LeftStick" : key;
    }

    static bool IsSide(string key) => key is "LeftUp" or "LeftDown" or "LeftLeft" or "LeftRight";

    /// <summary>Bordjes die niet passen, over elkaar vallen of buiten de tekening staan, en lijntjes die kruisen.</summary>
    internal IEnumerable<string> Clipped()
    {
        var plan = Plan();
        var all = new RectangleF(-0.5f, -0.5f, Width + 1, Height + 1);
        for (int i = 0; i < plan.Chips.Count; i++)
        {
            var (key, chip, from, to) = plan.Chips[i];
            if (!all.Contains(chip))
                yield return $"bordje {key} buiten beeld: {chip} in {Width}x{Height}";
            for (int j = i + 1; j < plan.Chips.Count; j++)
            {
                var other = plan.Chips[j];
                if (chip.IntersectsWith(other.Chip))
                    yield return $"bordjes {key} en {other.Key} over elkaar in {Width}x{Height}";
                if (Cross(from, to, other.From, other.To))
                    yield return $"lijntjes {key} en {other.Key} kruisen in {Width}x{Height}";
            }
        }
    }

    static bool Cross(PointF a, PointF b, PointF c, PointF d)
    {
        static float Side(PointF p, PointF q, PointF r) => (q.X - p.X) * (r.Y - p.Y) - (q.Y - p.Y) * (r.X - p.X);
        return Side(a, b, c) * Side(a, b, d) < 0 && Side(c, d, a) * Side(c, d, b) < 0;
    }

    /// <summary>Wat er op de knop zelf staat: kort, want het is een klein rondje. De vier vormen van PlayStation worden getekend.</summary>
    public static string NameOf(PadKind kind, string value) => value switch
    {
        "A" or "B" or "X" or "Y" => kind == PadKind.PlayStation ? "ps" + value : value,
        "LeftShoulder" or "RightShoulder" or "LeftTrigger" or "RightTrigger" => ControlNames.Of(kind, value, true),
        _ => null,
    };

    // ---- tekenen ----

    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics;
        Theme.Smooth(g);
        g.Clear(Parent?.BackColor ?? Theme.Bg);
        var plan = Plan();
        var before = g.Save();
        g.TranslateTransform(plan.At.X - X0 * plan.K, plan.At.Y - Y0 * plan.K);
        g.ScaleTransform(plan.K, plan.K);
        Pad(g);
        g.Restore(before);
        if (Labels == null)
            return;
        using var font = Theme.Font(plan.Font, semibold: true);
        float s = Theme.Scale(this);
        foreach (var (key, chip, from, to) in plan.Chips.OrderBy(c => IsHot(c.Key)))
        {
            var (text, tone) = Labels[key];
            var lit = IsHot(key);
            using (var line = new Pen(lit ? tone : Color.FromArgb(190, tone), (lit ? 2 : 1.2f) * s))
                g.DrawLine(line, from, to);
            using (var dot = new SolidBrush(tone))
                g.FillEllipse(dot, to.X - 2.2f * s, to.Y - 2.2f * s, 4.4f * s, 4.4f * s);
            using (var path = Theme.Round(chip, 4 * s))
            using (var fill = new SolidBrush(lit ? tone : GameActions.Mix(Theme.Surface2, tone, 0.16f)))
            using (var edge = new Pen(Color.FromArgb(200, tone), s))
            {
                g.FillPath(fill, path);
                g.DrawPath(edge, path);
            }
            TextRenderer.DrawText(g, text, font, Rectangle.Round(chip), lit ? Ink : Theme.Text, Flags | TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter);
        }
    }

    bool IsHot(string key) => Lit(key) || key == "LeftStick" && Names == null && (IsSide(Hot) || Down.Any(IsSide));

    void Pad(Graphics g)
    {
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
            if (Hot != key && !Down.Contains(key) && Own(key) == null)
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
            if (Hot == key || Down.Contains(key) || Own(key) != null)
                using (var b = new SolidBrush(Fill(key, Key)))
                    g.FillRectangle(b, x, y, 24, 24);
        Button(g, "X", 752, 170, 18);
        Button(g, "Y", 715, 206, 18);
        Button(g, "B", 752, 242, 18);
        Button(g, "A", 789, 206, 18);
        Button(g, "Minus", 562, 166, 14);
        Button(g, "Plus", 638, 166, 14);
        // De namen van de schouderknoppen: op de grote knop zelf, en onder de smalle.
        using var font = new Font("Segoe UI Semibold", 24, GraphicsUnit.Pixel);
        using var middle = new StringFormat { Alignment = StringAlignment.Center, LineAlignment = StringAlignment.Center };
        foreach (var (key, text, x, y) in new[] { ("ZL", "ZL", 468f, 85f), ("ZR", "ZR", 732f, 85f), ("L", "L", 476f, 138f), ("R", "R", 724f, 138f) })
        {
            using var brush = new SolidBrush(key is "L" or "R" ? Own(key) ?? Soft : Lit(key) ? Ink : Color.White);
            g.DrawString(Names?.GetValueOrDefault(key) ?? text, font, brush, x, y, middle);
        }
    }

    bool Lit(string key) => Hot == key || Down.Contains(key);

    void Button(Graphics g, string key, float x, float y, float r)
    {
        using (var b = new SolidBrush(Fill(key, Key)))
            g.FillEllipse(b, x - r, y - r, 2 * r, 2 * r);
        var ink = Hot == key && Chosen || Down.Contains(key) ? Ink : Colors == null ? Soft : Color.White;
        using var pen = new Pen(ink, 3.5f);
        if (key is "Minus" or "Plus")
        {
            g.DrawLine(pen, x - 7, y, x + 7, y);
            if (key == "Plus")
                g.DrawLine(pen, x, y - 7, x, y + 7);
            return;
        }
        var name = Names?.GetValueOrDefault(key) ?? key;
        switch (name)
        {
            case "psA":   // kruisje
                g.DrawLine(pen, x - 7, y - 7, x + 7, y + 7);
                g.DrawLine(pen, x - 7, y + 7, x + 7, y - 7);
                return;
            case "psB":
                g.DrawEllipse(pen, x - 8, y - 8, 16, 16);
                return;
            case "psX":
                g.DrawRectangle(pen, x - 7, y - 7, 14, 14);
                return;
            case "psY":
                g.DrawPolygon(pen, new[] { new PointF(x, y - 9), new PointF(x + 9, y + 6), new PointF(x - 9, y + 6) });
                return;
        }
        using var font = new Font("Segoe UI Semibold", 24, GraphicsUnit.Pixel);
        using var brush = new SolidBrush(ink);
        using var format = new StringFormat { Alignment = StringAlignment.Center, LineAlignment = StringAlignment.Center };
        g.DrawString(name, font, brush, x + 0.5f, y + 1, format);
    }

    /// <summary>De hele stick licht op bij « Linker stick » en de vier kanten, alleen de dop bij indrukken.</summary>
    void Stick(Graphics g, float x, float y, string side, (float X, float Y) at)
    {
        using (var well = new SolidBrush(Well))
            g.FillEllipse(well, x - 45, y - 45, 90, 90);
        var ring = Lit(side + "Stick") || Own(side + "Stick") != null ? Fill(side + "Stick", Edge) : Edge;
        using (var pen = new Pen(ring, ring == Edge ? 2 : 6))
            g.DrawEllipse(pen, x - 41, y - 41, 82, 82);
        foreach (var (key, dx, dy) in new[] { ("Up", 0, -1), ("Down", 0, 1), ("Left", -1, 0), ("Right", 1, 0) })
            if (Lit(side + key) || Own(side + key) != null)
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
