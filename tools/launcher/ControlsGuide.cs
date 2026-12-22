using System.Drawing.Drawing2D;

namespace BotwCoopLauncher;

/// <summary>
/// Venster « Besturing » : een schematische controller (zelf getekend, geen Nintendo-afbeelding) met lijntjes van
/// elke knop naar wat hij doet, en rechts de knopcombinaties van de co-op-mod. Oranje = van de mod, grijs = gewoon
/// spel. Alles komt uit de mod zelf (plugin/overlay/source/program) :
///  - linker stick 1,5 s : warp.cpp FilterPad (HoldMs 1500, TapMs 350) + tpa.cpp OnHoldLeft (tpa, ja zeggen) ;
///  - rechter stick 1,5 s : tpa.cpp FilterPad (tpahere, nee zeggen ; vraag vervalt na 30 s) ;
///  - linker stick bij een Divine Beast van de partner : warp.cpp AnnounceBeast (« Mee? Houd linker stick ingedrukt ») ;
///  - L + R + Y/A/B/X/pijltjes : transfers.cpp TradeChord en ActionButtons (snel geven, aannemen, weigeren,
///    terugnemen, voorwerp en aantal kiezen) ; L + R gaat dan niet naar het spel ;
///  - min (kaart) : map_marker.cpp (je vriend op de kaart) en map_share.cpp (gedeelde pins en stempels) ;
///  - ZL met schild : anim_state.cpp (Guard-pose op de pop) en pvp.cpp (blok van voren tegen klappen van de partner).
/// </summary>
static class ControlsGuide
{
    public static void Show(IWin32Window owner, Func<int, int> scale)
    {
        using var dialog = Build(scale);
        dialog.ShowDialog(owner);
    }

    internal static Form Build(Func<int, int> S)
    {
        const int margin = 24, gap = 16, padTop = 52;
        const int padW = 690, comboW = 460;
        int width = margin * 2 + padW + gap + comboW;
        float k = S(1000) / 1000f;
        var dialog = new Form
        {
            Text = L.T("Besturing", "Controls"), FormBorderStyle = FormBorderStyle.FixedDialog,
            StartPosition = FormStartPosition.CenterParent, MinimizeBox = false, MaximizeBox = false,
            ShowInTaskbar = false, BackColor = Theme.Bg, ForeColor = Theme.Text, Font = Theme.Font(10f),
        };
        dialog.HandleCreated += (_, _) => Theme.DarkTitleBar(dialog.Handle);

        var title = new Label { Text = L.T("Besturing in co-op", "Co-op controls"), Font = Theme.Display(18f), ForeColor = Theme.Text, BackColor = Theme.Bg, AutoSize = true };
        title.Location = new Point(S(margin - 2), S(18));
        var sub = new Label
        {
            Text = L.T("Wat de knoppen doen als je samen speelt. Een korte klik op een stick werkt zoals altijd; lang indrukken (1,5 s) is van de mod.",
                "What the buttons do when you play together. A short click on a stick works as usual; holding it (1.5 s) belongs to the mod."),
            Font = Theme.Font(9.5f), ForeColor = Theme.Muted, BackColor = Theme.Bg, AutoSize = true,
            MaximumSize = new Size(S(width - margin * 2 - 250), 0),
        };
        sub.Location = new Point(S(margin), S(56));
        var legend = new Legend { BackColor = Theme.Bg };
        // Legenda op dezelfde hoogte als de eerste regel van de uitleg ernaast.
        int subLine = TextRenderer.MeasureText("Ag", sub.Font).Height;
        legend.SetBounds(S(width - margin - 240), S(56) + (subLine - S(20)) / 2, S(240), S(20));
        dialog.Controls.AddRange(new Control[] { title, sub, legend });

        int top = Math.Max(S(96), sub.Bottom + S(16));

        // Kaart links : de controller.
        var padCard = new Card();
        var padHeading = new Label { Text = L.T("Knoppen", "Buttons"), Font = Theme.Display(12.5f), ForeColor = Theme.Text, BackColor = Theme.Surface, AutoSize = true };
        padHeading.Location = new Point(S(20), S(16));
        var pad = new PadView(k) { BackColor = Theme.Surface };
        padCard.Controls.AddRange(new Control[] { padHeading, pad });

        // Kaart rechts : combinaties.
        var comboCard = new Card();
        var comboHeading = new Label { Text = L.T("Combinaties", "Combinations"), Font = Theme.Display(12.5f), ForeColor = Theme.Text, BackColor = Theme.Surface, AutoSize = true };
        comboHeading.Location = new Point(S(20), S(16));
        var combos = new ComboView(k) { BackColor = Theme.Surface };
        comboCard.Controls.AddRange(new Control[] { comboHeading, combos });

        dialog.Controls.AddRange(new Control[] { padCard, comboCard });
        int comboInner = S(comboW - 40);
        int comboHeight = combos.Measure(comboInner);
        int cardH = Math.Max(S(padTop) + S(PadView.LogicalHeight) + S(10), S(padTop) + comboHeight + S(14));
        padCard.SetBounds(S(margin), top, S(padW), cardH);
        // Niet tot de rand: anders bedekt de tekening de ronde onderhoeken van de kaart.
        pad.SetBounds(S(2), S(padTop), S(padW) - S(4), cardH - S(padTop) - S(12));
        comboCard.SetBounds(S(margin + padW + gap), top, S(comboW), cardH);
        combos.SetBounds(S(20), S(padTop), comboInner, cardH - S(padTop) - S(8));

        int footer = top + cardH + S(16);
        var hint = new Label
        {
            Text = L.T("Houd je L en R samen in, dan krijgt het spel die twee niet (geen rune per ongeluk).",
                "While you hold L and R together, the game doesn't get them (no rune by accident)."),
            Font = Theme.Font(9f), ForeColor = Theme.Muted, BackColor = Theme.Bg, AutoSize = true,
        };
        var close = new FlatButton { Kind = FlatButton.Kinds.Primary, Text = L.T("Sluiten", "Close"), Radius = 10 };
        close.SetBounds(S(width - margin - 180), footer, S(180), S(42));
        close.Click += (_, _) => dialog.Close();
        hint.Location = new Point(S(margin), footer + (S(42) - hint.PreferredHeight) / 2);
        dialog.Controls.AddRange(new Control[] { hint, close });
        dialog.ClientSize = new Size(S(width), footer + S(42) + S(18));
        dialog.KeyPreview = true;
        dialog.KeyDown += (_, e) =>
        {
            if (e.KeyCode == Keys.Escape)
                dialog.Close();
        };
        dialog.Shown += (_, _) => close.Focus();
        return dialog;
    }

    /// <summary>Uitleg van de kleuren, rechts boven.</summary>
    sealed class Legend : Painted
    {
        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            Theme.Smooth(g);
            g.Clear(BackColor);
            float s = DeviceDpi / 96f, d = 7 * s;
            using var font = Theme.Font(9f);
            var items = new[] { (Theme.Accent, L.T("co-op-mod", "co-op mod")), (Theme.Muted, L.T("gewoon spel", "normal game")) };
            float x = Width;
            for (int i = items.Length - 1; i >= 0; i--)
            {
                var size = TextRenderer.MeasureText(items[i].Item2, font);
                x -= size.Width;
                TextRenderer.DrawText(g, items[i].Item2, font, new Point((int)x, (Height - size.Height) / 2), Theme.Muted, TextFormatFlags.NoPadding);
                x -= d + 6 * s;
                using (var dot = new SolidBrush(items[i].Item1))
                    g.FillEllipse(dot, x, (Height - d) / 2f, d, d);
                x -= 16 * s;
            }
        }
    }

    // ----- de controller -----

    /// <summary>
    /// Controller met lijntjes naar de uitleg. Coordinaten in logische pixels (100 %), met k vermenigvuldigd ;
    /// (0, 0) is het midden van de behuizing.
    /// </summary>
    sealed class PadView : Painted
    {
        public const int LogicalHeight = 392;
        const float OriginY = 178, ColumnGap = 150, Elbow = 140;
        readonly float _k;

        public PadView(float k) { _k = k; }

        /// <summary>Uitleg bij een knop : kop, gewoon spel (grijs) en co-op (oranje).</summary>
        sealed record Pin(PointF Anchor, bool Right, string Head, string Normal, string Coop);

        static readonly PointF LStick = new(-70, -20), RStick = new(30, 28), Dpad = new(-30, 28), Face = new(72, -20);
        static readonly PointF Minus = new(-26, -38), Plus = new(26, -38);
        const float StickR = 21, WellR = 26, FaceOff = 21, FaceR = 11;

        static List<Pin> Pins() => new()
        {
            new(new(-112, -82), false, "ZL", L.T("Doel vastzetten", "Lock on"),
                L.T("met schild: blokkeren, ook tegen je vriend", "with a shield: block, also against your friend")),
            new(new(-120, -66), false, "L", L.T("Rune gebruiken", "Use rune"), L.T("met R erbij: geven (zie rechts)", "together with R: giving (see right)")),
            new(new(LStick.X - WellR, LStick.Y), false, L.T("Linker stick", "Left stick"), L.T("Lopen · klik: hurken", "Move · click: crouch"),
                L.T("1,5 s indrukken: naar je vriend teleporteren, of ja zeggen", "Hold 1.5 s: teleport to your friend, or say yes")),
            new(new(Dpad.X - 22, Dpad.Y), false, L.T("Pijltjes", "D-pad"), L.T("Runes, uitrusting, fluiten", "Runes, gear, whistle"),
                L.T("met L+R: voorwerp en aantal kiezen", "with L+R: choose item and amount")),
            new(new(112, -82), true, "ZR", L.T("Boog spannen", "Draw bow"), null),
            new(new(120, -66), true, "R", L.T("Wapen gooien", "Throw weapon"), L.T("met L erbij: geven (zie rechts)", "together with L: giving (see right)")),
            new(new(Face.X + FaceOff + FaceR, Face.Y), true, "A  B  X  Y", L.T("A actie · B rennen\nX springen · Y slaan", "A action · B sprint\nX jump · Y attack"),
                L.T("met L+R: Y geven\nA aannemen · B weigeren\nX terugnemen", "with L+R: Y give\nA accept · B decline\nX take back")),
            new(new(RStick.X + WellR, RStick.Y), true, L.T("Rechter stick", "Right stick"), L.T("Camera · klik: verrekijker", "Camera · click: scope"),
                L.T("1,5 s indrukken: je vriend vragen te komen, of nee zeggen", "Hold 1.5 s: ask your friend to come, or say no")),
        };

        float K(float v) => v * _k;

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            Theme.Smooth(g);
            g.Clear(BackColor);
            float ox = Width / 2f, oy = K(OriginY);
            PointF P(PointF p) => new(ox + K(p.X), oy + K(p.Y));
            PointF Q(float x, float y) => new(ox + K(x), oy + K(y));
            RectangleF R(float x, float y, float w, float h) => new(ox + K(x), oy + K(y), K(w), K(h));

            using var head = Theme.Font(9.5f, semibold: true);
            using var small = Theme.Font(9f);
            using var coopFont = Theme.Font(9f);
            var coopLine = Color.FromArgb(0xC8, Theme.Accent);
            var normalLine = Color.FromArgb(0x5A, 0x6A, 0x60);

            DrawPad(g, P, Q, R);

            // Uitleg links en rechts, onder elkaar zonder overlap.
            int colW = (int)(ox - K(ColumnGap) - K(12));
            foreach (bool right in new[] { false, true })
            {
                var pins = Pins().Where(p => p.Right == right).OrderBy(p => p.Anchor.Y).ToList();
                var tops = new float[pins.Count];
                var heights = new float[pins.Count];
                var headH = new float[pins.Count];
                float prev = K(8);
                for (int i = 0; i < pins.Count; i++)
                {
                    heights[i] = Block(g, pins[i], colW, head, small, coopFont, out headH[i]);
                    float want = P(pins[i].Anchor).Y - headH[i] / 2;
                    tops[i] = Math.Max(want, prev);
                    prev = tops[i] + heights[i] + K(10);
                }
                // Te laag : alles omhoog schuiven.
                float over = prev - K(10) - (Height - K(8));
                for (int i = pins.Count - 1; i >= 0 && over > 0; i--)
                {
                    tops[i] -= over;
                    if (i > 0)
                        over = tops[i - 1] + heights[i - 1] + K(10) - tops[i];
                }
                for (int i = 0; i < pins.Count; i++)
                {
                    var pin = pins[i];
                    float edge = right ? ox + K(ColumnGap) : ox - K(ColumnGap);
                    float x = right ? edge : edge - colW;
                    var a = P(pin.Anchor);
                    float ly = tops[i] + headH[i] / 2;
                    bool coop = pin.Coop != null;
                    using (var pen = new Pen(coop ? coopLine : normalLine, K(1.4f)))
                    {
                        float elbow = right ? ox + K(Elbow) : ox - K(Elbow);
                        float start = right ? edge - K(4) : edge + K(4);
                        g.DrawLines(pen, new[] { new PointF(start, ly), new PointF(elbow, ly), a });
                    }
                    using (var dot = new SolidBrush(coop ? Theme.Accent : Theme.Muted))
                        g.FillEllipse(dot, a.X - K(3), a.Y - K(3), K(6), K(6));
                    DrawBlock(g, pin, new Rectangle((int)x, (int)tops[i], colW, (int)Math.Ceiling(heights[i])), right, head, small, coopFont);
                }
            }

            // Min en plus : uitleg erboven, lijntje recht naar beneden.
            var top = new[]
            {
                new Pin(Minus, false, L.T("−  Kaart", "−  Map"), null, L.T("je vriend staat erop; pins en stempels zijn gedeeld", "your friend is on it; pins and stamps are shared")),
                new Pin(Plus, true, L.T("+  Menu", "+  Menu"), L.T("Pauze, inventaris", "Pause, inventory"), null),
            };
            int topW = (int)K(200);
            foreach (var pin in top)
            {
                float h = Block(g, pin, topW, head, small, coopFont, out _);
                float bottom = oy + K(-108);
                float x = pin.Right ? ox + K(18) : ox - K(18) - topW;
                var rect = new Rectangle((int)x, (int)(bottom - h), topW, (int)Math.Ceiling(h));
                DrawBlock(g, pin, rect, pin.Right, head, small, coopFont);
                var a = P(pin.Anchor);
                bool coop = pin.Coop != null;
                using (var pen = new Pen(coop ? coopLine : normalLine, K(1.4f)))
                    g.DrawLine(pen, a.X, bottom + K(4), a.X, a.Y - K(6));
                using (var dot = new SolidBrush(coop ? Theme.Accent : Theme.Muted))
                    g.FillEllipse(dot, a.X - K(3), a.Y - K(6) - K(3), K(6), K(6));
            }
        }

        static TextFormatFlags Flags(bool right) =>
            TextFormatFlags.WordBreak | TextFormatFlags.NoPrefix | TextFormatFlags.NoPadding | (right ? TextFormatFlags.Left : TextFormatFlags.Right);

        float Block(Graphics g, Pin pin, int w, Font head, Font small, Font coop, out float headH)
        {
            var f = Flags(pin.Right);
            headH = TextRenderer.MeasureText(g, pin.Head, head, new Size(w, int.MaxValue), f).Height;
            float h = headH;
            if (pin.Normal != null)
                h += TextRenderer.MeasureText(g, pin.Normal, small, new Size(w, int.MaxValue), f).Height;
            if (pin.Coop != null)
                h += K(2) + TextRenderer.MeasureText(g, pin.Coop, coop, new Size(w, int.MaxValue), f).Height;
            return h;
        }

        void DrawBlock(Graphics g, Pin pin, Rectangle r, bool right, Font head, Font small, Font coop)
        {
            var f = Flags(right);
            int y = r.Y;
            void Line(string text, Font font, Color color)
            {
                int h = TextRenderer.MeasureText(g, text, font, new Size(r.Width, int.MaxValue), f).Height;
                TextRenderer.DrawText(g, text, font, new Rectangle(r.X, y, r.Width, h), color, f);
                y += h;
            }
            // Kop wit, gewoon spel grijs, co-op oranje: de kleur zegt van wie de functie is, de kop blijft rustig.
            Line(pin.Head, head, Theme.Text);
            if (pin.Normal != null)
                Line(pin.Normal, small, Theme.Muted);
            if (pin.Coop != null)
            {
                y += (int)K(2);
                Line(pin.Coop, coop, Theme.Accent);
            }
        }

        void DrawPad(Graphics g, Func<PointF, PointF> P, Func<float, float, PointF> Q, Func<float, float, float, float, RectangleF> R)
        {
            var shell = Color.FromArgb(0x2C, 0x37, 0x31);
            var edge = Color.FromArgb(0x4A, 0x58, 0x4F);
            var key = Color.FromArgb(0x1E, 0x27, 0x22);
            var coopEdge = Theme.Accent;

            void Shape(GraphicsPath path, Color fill, Color line, float width = 1.2f)
            {
                using var b = new SolidBrush(fill);
                g.FillPath(b, path);
                using var pen = new Pen(line, K(width));
                g.DrawPath(pen, path);
            }

            // Schouderknoppen (achter de behuizing).
            using (var zl = Theme.Round(R(-112, -94, 66, 26), K(11))) Shape(zl, key, coopEdge, 1.6f);
            using (var zr = Theme.Round(R(46, -94, 66, 26), K(11))) Shape(zr, key, edge);
            using (var l = Theme.Round(R(-120, -76, 84, 26), K(11))) Shape(l, key, coopEdge, 1.6f);
            using (var r = Theme.Round(R(36, -76, 84, 26), K(11))) Shape(r, key, coopEdge, 1.6f);

            // Behuizing met twee handgrepen : eerst de rand (dik), dan de vulling, zodat het een geheel lijkt.
            using var body = Theme.Round(R(-126, -60, 252, 118), K(48));
            var leftGrip = new GraphicsPath();
            leftGrip.AddEllipse(R(-130, -26, 92, 166));
            var rightGrip = new GraphicsPath();
            rightGrip.AddEllipse(R(38, -26, 92, 166));
            using (var m = new Matrix())
            {
                var c = Q(-84, 57);
                m.RotateAt(14, c);
                leftGrip.Transform(m);
            }
            using (var m = new Matrix())
            {
                var c = Q(84, 57);
                m.RotateAt(-14, c);
                rightGrip.Transform(m);
            }
            using (var pen = new Pen(edge, K(2.6f)))
            {
                g.DrawPath(pen, leftGrip);
                g.DrawPath(pen, rightGrip);
                g.DrawPath(pen, body);
            }
            using (var b = new SolidBrush(shell))
            {
                g.FillPath(b, leftGrip);
                g.FillPath(b, rightGrip);
                g.FillPath(b, body);
            }
            leftGrip.Dispose();
            rightGrip.Dispose();

            // Sticks : een kuiltje met de dop erin ; oranje rand = co-op (lang indrukken).
            foreach (var c in new[] { LStick, RStick })
            {
                var p = P(c);
                using (var well = new SolidBrush(Color.FromArgb(0x18, 0x20, 0x1C)))
                    g.FillEllipse(well, p.X - K(WellR), p.Y - K(WellR), K(WellR * 2), K(WellR * 2));
                using (var cap = new SolidBrush(key))
                    g.FillEllipse(cap, p.X - K(StickR), p.Y - K(StickR), K(StickR * 2), K(StickR * 2));
                using (var pen = new Pen(coopEdge, K(1.8f)))
                    g.DrawEllipse(pen, p.X - K(StickR), p.Y - K(StickR), K(StickR * 2), K(StickR * 2));
                using (var pen = new Pen(Color.FromArgb(0x3A, 0x47, 0x40), K(1f)))
                    g.DrawEllipse(pen, p.X - K(StickR - 6), p.Y - K(StickR - 6), K((StickR - 6) * 2), K((StickR - 6) * 2));
            }

            // Pijltjes : een kruis.
            {
                var p = P(Dpad);
                float a = K(22), b = K(7);
                using var cross = new GraphicsPath();
                cross.AddPolygon(new[]
                {
                    new PointF(p.X - b, p.Y - a), new PointF(p.X + b, p.Y - a), new PointF(p.X + b, p.Y - b), new PointF(p.X + a, p.Y - b),
                    new PointF(p.X + a, p.Y + b), new PointF(p.X + b, p.Y + b), new PointF(p.X + b, p.Y + a), new PointF(p.X - b, p.Y + a),
                    new PointF(p.X - b, p.Y + b), new PointF(p.X - a, p.Y + b), new PointF(p.X - a, p.Y - b), new PointF(p.X - b, p.Y - b),
                });
                Shape(cross, key, coopEdge, 1.4f);
                using var arrow = new SolidBrush(Theme.Muted);
                float t = K(3.5f), o = K(15);
                g.FillPolygon(arrow, new[] { new PointF(p.X, p.Y - o - t), new PointF(p.X - t, p.Y - o + t / 2), new PointF(p.X + t, p.Y - o + t / 2) });
                g.FillPolygon(arrow, new[] { new PointF(p.X, p.Y + o + t), new PointF(p.X - t, p.Y + o - t / 2), new PointF(p.X + t, p.Y + o - t / 2) });
                g.FillPolygon(arrow, new[] { new PointF(p.X - o - t, p.Y), new PointF(p.X - o + t / 2, p.Y - t), new PointF(p.X - o + t / 2, p.Y + t) });
                g.FillPolygon(arrow, new[] { new PointF(p.X + o + t, p.Y), new PointF(p.X + o - t / 2, p.Y - t), new PointF(p.X + o - t / 2, p.Y + t) });
            }

            // A B X Y : ruitvorm zoals op de Switch (X boven, A rechts, B onder, Y links).
            using (var letter = Theme.Display(9f))
            {
                foreach (var (name, dx, dy) in new[] { ("X", 0f, -FaceOff), ("A", FaceOff, 0f), ("B", 0f, FaceOff), ("Y", -FaceOff, 0f) })
                {
                    var p = Q(Face.X + dx, Face.Y + dy);
                    var rect = new RectangleF(p.X - K(FaceR), p.Y - K(FaceR), K(FaceR * 2), K(FaceR * 2));
                    using (var b = new SolidBrush(key))
                        g.FillEllipse(b, rect);
                    using (var pen = new Pen(coopEdge, K(1.4f)))
                        g.DrawEllipse(pen, rect);
                    TextRenderer.DrawText(g, name, letter, Rectangle.Round(rect), Theme.Text,
                        TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPadding);
                }
            }

            // Min en plus.
            using (var b = new SolidBrush(Theme.Text))
            {
                var m = P(Minus);
                g.FillRectangle(b, m.X - K(6), m.Y - K(1.5f), K(12), K(3));
                var p = P(Plus);
                g.FillRectangle(b, p.X - K(6), p.Y - K(1.5f), K(12), K(3));
                g.FillRectangle(b, p.X - K(1.5f), p.Y - K(6), K(3), K(12));
            }
            // Home en opname : alleen vormpjes, zonder functie in de mod.
            using (var b = new SolidBrush(key))
            using (var pen = new Pen(edge, K(1f)))
            {
                var h = Q(14, -12);
                g.FillEllipse(b, h.X - K(6), h.Y - K(6), K(12), K(12));
                g.DrawEllipse(pen, h.X - K(6), h.Y - K(6), K(12), K(12));
                var c = Q(-14, -12);
                g.FillRectangle(b, c.X - K(5), c.Y - K(5), K(10), K(10));
                g.DrawRectangle(pen, c.X - K(5), c.Y - K(5), K(10), K(10));
            }
        }
    }

    // ----- combinaties -----

    /// <summary>De lijst met combinaties : groepjes met knoppen (« chips ») en uitleg eronder.</summary>
    sealed class ComboView : Painted
    {
        readonly float _k;

        public ComboView(float k) { _k = k; }

        /// <summary>Een regel : knoppen (null = groepskop), de uitleg.</summary>
        sealed record Row(string[] Keys, string Text);

        static readonly string Stick = L.T("1,5 s", "1.5 s");

        static List<Row> Rows() => new()
        {
            new(null, L.T("Teleporteren", "Teleporting")),
            new(new[] { L.T("L-stick", "L-stick"), Stick },
                L.T("Naar je vriend: tot 250 m kom je naast je vriend uit, verder weg bij de shrine of toren die het dichtst bij je vriend is. Met «\u00A0alleen met toestemming\u00A0» vraag je het eerst.",
                    "To your friend: up to 250 m you land next to them, further away at the shrine or tower closest to them. With «\u00A0only with permission\u00A0» you ask first.")),
            new(new[] { L.T("R-stick", "R-stick"), Stick },
                L.T("Je vriend vragen: kom je naar mij?", "Ask your friend: will you come to me?")),
            new(new[] { L.T("L-stick", "L-stick"), "/", L.T("R-stick", "R-stick") },
                L.T("Vraag gekregen: links (1,5 s) is ja, rechts is nee. Zonder antwoord vervalt hij na 30 s.",
                    "Got a request: left (1.5 s) is yes, right is no. Without an answer it expires after 30 s.")),
            new(new[] { L.T("L-stick", "L-stick"), Stick },
                L.T("Je vriend is in een Divine Beast: mee naar binnen.", "Your friend is in a Divine Beast: go in too.")),
            new(null, L.T("Geven (houd L en R samen in)", "Giving (hold L and R together)")),
            new(new[] { "L", "R", "◀ ▶" },
                L.T("Voorwerp kiezen: wapen, boog, schild, materiaal, pijlen of rauw eten (niet wat je vasthebt).",
                    "Choose an item: weapon, bow, shield, material, arrows or raw food (not what you have equipped).")),
            new(new[] { "L", "R", "▲ ▼" }, L.T("Aantal kiezen bij een stapel.", "Choose the amount of a stack.")),
            new(new[] { "L", "R", "Y" },
                L.T("Geven aan je vriend. Wordt het niet binnen een minuut aangenomen, dan krijg je het terug.",
                    "Give it to your friend. If they don't accept within a minute, you get it back.")),
            new(new[] { "L", "R", "A", "/", "B" }, L.T("Aannemen of weigeren wat je vriend je geeft.", "Accept or decline what your friend gives you.")),
            new(new[] { "L", "R", "X" }, L.T("Geweigerd voorwerp terugnemen, als de melding erom vraagt.", "Take a declined item back, when the message asks for it.")),
        };

        float K(float v) => v * _k;

        const float KeysColumn = 156;

        const TextFormatFlags Wrap = TextFormatFlags.WordBreak | TextFormatFlags.NoPrefix | TextFormatFlags.NoPadding;

        /// <summary>Benodigde hoogte bij deze breedte (zelfde berekening als het tekenen).</summary>
        public int Measure(int width)
        {
            using var bmp = new Bitmap(1, 1);
            using var g = Graphics.FromImage(bmp);
            return (int)Math.Ceiling(Arrange(g, width, draw: false));
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            Theme.Smooth(g);
            g.Clear(BackColor);
            Arrange(g, Width, draw: true);
        }

        float Arrange(Graphics g, int width, bool draw)
        {
            using var group = Theme.Display(10.5f);
            using var chipFont = Theme.Display(9f, bold: false);
            using var text = Theme.Font(9f);
            float y = 0;
            bool first = true;
            // Kolom met knoppen : minstens KeysColumn, breder als de knoppen meer plaats nodig hebben.
            float keysW = K(KeysColumn);
            foreach (var row in Rows().Where(r => r.Keys != null))
                keysW = Math.Max(keysW, Chips(g, row.Keys, 0, K(22), chipFont, draw: false) + K(12));
            foreach (var row in Rows())
            {
                if (row.Keys == null)
                {
                    if (!first)
                        y += K(8);
                    var size = TextRenderer.MeasureText(g, row.Text, group, new Size(width, int.MaxValue), Wrap);
                    if (draw)
                        TextRenderer.DrawText(g, row.Text, group, new Rectangle(0, (int)y, width, size.Height), Theme.Text, Wrap);
                    y += size.Height + K(6);
                    first = false;
                    continue;
                }
                float chipH = K(22);
                Chips(g, row.Keys, y, chipH, chipFont, draw);
                // Uitleg rechts van de knoppen, eerste regel op de hoogte van de knoppen.
                int textW = width - (int)keysW;
                var ts = TextRenderer.MeasureText(g, row.Text, text, new Size(textW, int.MaxValue), Wrap);
                int line = TextRenderer.MeasureText(g, "Ag", text, Size.Empty, TextFormatFlags.NoPadding).Height;
                float ty = y + (chipH - line) / 2;
                if (draw)
                    TextRenderer.DrawText(g, row.Text, text, new Rectangle((int)keysW, (int)ty, textW, ts.Height), Theme.Text, Wrap);
                y = Math.Max(y + chipH, ty + ts.Height) + K(8);
            }
            return y;
        }

        /// <summary>Knoppen naast elkaar, met « + » ertussen (behalve rond « / » en de duur). Geeft de breedte.</summary>
        float Chips(Graphics g, string[] keys, float y, float chipH, Font chipFont, bool draw)
        {
            float x = 0;
            for (int i = 0; i < keys.Length; i++)
            {
                var k = keys[i];
                bool plain = k == "/" || k == Stick;
                if (i > 0 && !plain && keys[i - 1] != "/")
                {
                    var plus = TextRenderer.MeasureText(g, "+", chipFont);
                    if (draw)
                        TextRenderer.DrawText(g, "+", chipFont, new Point((int)(x + K(3)), (int)(y + (chipH - plus.Height) / 2)), Theme.Muted, TextFormatFlags.NoPadding);
                    x += plus.Width + K(5);
                }
                var ks = TextRenderer.MeasureText(g, k, chipFont, Size.Empty, TextFormatFlags.NoPadding);
                if (plain)
                {
                    if (draw)
                        TextRenderer.DrawText(g, k, chipFont, new Point((int)(x + K(4)), (int)(y + (chipH - ks.Height) / 2)), Theme.Muted, TextFormatFlags.NoPadding);
                    x += ks.Width + K(10);
                    continue;
                }
                float w = Math.Max(chipH, ks.Width + K(14));
                if (draw)
                {
                    var r = new RectangleF(x + 0.5f, y + 0.5f, w - 1, chipH - 1);
                    using var path = Theme.Round(r, K(6));
                    using (var b = new SolidBrush(Theme.Bg))
                        g.FillPath(b, path);
                    using (var pen = new Pen(Color.FromArgb(0x8C, Theme.Accent), K(1.2f)))
                        g.DrawPath(pen, path);
                    TextRenderer.DrawText(g, k, chipFont, Rectangle.Round(r), Theme.Accent,
                        TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix);
                }
                x += w + K(3);
            }
            return x;
        }
    }
}
