using System.Drawing.Drawing2D;

namespace BotwCoopLauncher;

/// <summary>
/// « Co-op-knoppen », uitgeklapt op de pagina Besturing : een zelf getekende controller zonder merk, met alleen wat de co-op-mod toevoegt. Zelfde plaatje als
/// in de README en op de website (maten uit hun SVG van 1200 x 660) : verander je hier iets, dan daar ook. Blauw = links,
/// oranje = rechts. Elke zin komt uit de mod zelf (plugin/overlay/source/program) :
///  - stick 1,5 s : hold_button.hpp (HoldMs) ; korter gaat als gewone klik naar het spel ;
///  - links : warp.cpp FilterPad en tpa.cpp OnHoldLeft (vraagt eerst toestemming, tp_consent staat standaard aan), of ja ;
///  - rechts : tpa.cpp FilterPad (vraagt de ander te komen), of nee ; beide antwoorden ook op een cadeau (transfers.cpp AnswerHeld) ;
///  - geven : menu_give.cpp (« Aan … geven » in het keuzemenu) en give_count.hpp (1 en 10) ; de ander moet ja zeggen (transfers.cpp) ;
///  - kaart : map_marker.cpp (je vriend) en map_share.cpp (gedeelde pins en stempels).
/// </summary>
static class ControlsGuide
{
    /// <summary>De tekening. Alle maten zijn die van het plaatje van 1200 x 660, bij het tekenen vermenigvuldigd met k.</summary>
    internal sealed class Picture : Painted
    {
        public const int LogicalWidth = 1200;
        static readonly Color Shell = Color.FromArgb(0x28, 0x37, 0x30), Edge = Color.FromArgb(0x4D, 0x63, 0x58), Key = Color.FromArgb(0x33, 0x44, 0x3B),
            Cap = Color.FromArgb(0x3E, 0x52, 0x48), Well = Color.FromArgb(0x14, 0x1C, 0x18), Rule = Color.FromArgb(0x35, 0x47, 0x3D),
            Ink = Color.FromArgb(0x1B, 0x14, 0x09), Soft = Color.FromArgb(0xB3, 0xC0, 0xB5);
        static readonly Color Left = Theme.Sheikah, Right = Theme.Accent;
        readonly Func<int, int> S;

        /// <summary>De toetsen van iemand die met toetsenbord en muis speelt: hoe die heten voor ja, nee, de kaart en A. Null = een controller.</summary>
        public sealed record KeyNames(string Yes, string No, string Map, string Use);
        KeyNames _keys;
        public void Use(KeyNames keys)
        {
            if (_keys == keys)
                return;
            _keys = keys;
            Describe();
            Invalidate();
        }
        // Schaal en verschuiving: volgen de breedte, met de tekening in het midden.
        float _k = 1, _left, _top;

        public Picture(Func<int, int> scale)
        {
            S = scale;
            AccessibleRole = AccessibleRole.Graphic;
            Describe();
        }

        void Describe()
        {
            AccessibleName = _keys != null ? L.T($"{_keys.Yes} 1,5 seconde indrukken: vraag of je naar je vriend mag, of antwoord Ja. {_keys.No} 1,5 seconde indrukken: vraag je vriend te komen, of antwoord Nee. {_keys.Use} op iets in je tas: kies Aan je vriend geven. {_keys.Map}: de kaart, met je vriend en de gedeelde pins.",
                $"Hold {_keys.Yes} for 1.5 seconds: ask to go to your friend, or answer Yes. Hold {_keys.No} for 1.5 seconds: ask your friend to come, or answer No. {_keys.Use} on an item in your bag: choose Give to your friend. {_keys.Map}: the map, with your friend and the shared pins.")
                : L.T("Linker stick 1,5 seconde indrukken: vraag of je naar je vriend mag, of antwoord Ja. Rechter stick 1,5 seconde indrukken: vraag je vriend te komen, of antwoord Nee. A op iets in je tas: kies Aan je vriend geven. Min: de kaart, met je vriend en gedeelde pins.",
                "Hold the left stick for 1.5 seconds: ask to go to your friend, or answer Yes. Hold the right stick for 1.5 seconds: ask your friend to come, or answer No. A on an item in your bag: choose Give to your friend. Minus: the map, with your friend and shared pins.");
        }

        /// <summary>Zo breed; de hoogte volgt. Niet groter dan nodig om alles goed te lezen.</summary>
        public void Fit(int width)
        {
            _k = Math.Min(width, S(1008)) / (float)LogicalWidth;
            (_left, _top) = ((LogicalWidth * _k - width) / 2, 14 * _k);
            Size = new Size(width, (int)(660 * _k));
            Invalidate();
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            Theme.Smooth(g);
            g.Clear(BackColor);
            var before = g.Save();
            g.TranslateTransform(-_left, -_top);
            g.ScaleTransform(_k, _k);
            Pad(g);
            g.Restore(before);
            Texts(g);
        }

        // ----- de controller -----

        /// <summary>De schouderknoppen en de behuizing, zonder knoppen erop (ook voor « Indeling aanpassen »).</summary>
        internal static void Body(Graphics g)
        {
            using var edge = new Pen(Edge, 2);
            using (var shoulders = new GraphicsPath())
            {
                foreach (var side in new[] { 1, -1 })   // links, en gespiegeld rechts
                {
                    PointF P(float x, float y) => new(600 + side * (x - 600), y);
                    shoulders.StartFigure();
                    shoulders.AddBezier(P(412, 150), P(414, 112), P(432, 100), P(470, 100));
                    shoulders.AddLine(P(470, 100), P(516, 102));
                    shoulders.AddBezier(P(516, 102), P(528, 103), P(534, 112), P(536, 124));
                }
                Fill(g, Key, shoulders);
                g.DrawPath(edge, shoulders);
            }
            using (var body = BodyPath())
            {
                Fill(g, Shell, body);
                g.DrawPath(edge, body);
            }
        }

        /// <summary>De omtrek van de controller, ook voor het kleine icoon.</summary>
        internal static GraphicsPath BodyPath()
        {
            var body = new GraphicsPath();
            body.AddBeziers(new PointF[] { new(438, 130), new(470, 116), new(520, 120), new(548, 126) });
            body.AddLine(548, 126, 652, 126);
            body.AddBeziers(new PointF[] { new(652, 126), new(680, 120), new(730, 116), new(762, 130), new(806, 148), new(824, 190), new(838, 250),
                new(856, 322), new(872, 392), new(858, 436), new(846, 474), new(802, 470), new(776, 428), new(756, 394), new(738, 366), new(706, 360) });
            body.AddLine(706, 360, 494, 360);
            body.AddBeziers(new PointF[] { new(494, 360), new(462, 366), new(444, 394), new(424, 428), new(398, 470), new(354, 474), new(342, 436),
                new(328, 392), new(344, 322), new(362, 250), new(376, 190), new(394, 148), new(438, 130) });
            body.CloseFigure();
            return body;
        }

        static void Pad(Graphics g)
        {
            Body(g);
            Stick(g, 448, 206, Left);
            Stick(g, 662, 296, Right);
            using (var cross = new GraphicsPath { FillMode = FillMode.Winding })
            {
                cross.AddRectangle(new RectangleF(526, 262, 24, 68));
                cross.AddRectangle(new RectangleF(504, 284, 68, 24));
                Fill(g, Key, cross);
            }
            Dot(g, 752, 170, 18, Key);
            Dot(g, 715, 206, 18, Key);
            Dot(g, 752, 242, 18, Key);
            Dot(g, 789, 206, 18, Right);
            Dot(g, 562, 166, 15, Left);
            Dot(g, 582, 212, 8, Key);
            Dot(g, 618, 212, 8, Key);
            Line(g, Ink, 3.5f, 554, 166, 570, 166);
            Line(g, Soft, 3.5f, 630, 166, 646, 166);
            Line(g, Soft, 3.5f, 638, 158, 638, 174);
            // Van de knop naar de uitleg: vier rechte lijnen die elkaar nergens kruisen.
            Line(g, Left, 2.5f, 398, 206, 322, 206);
            Line(g, Right, 2.5f, 712, 296, 878, 296);
            Line(g, Right, 2.5f, 811, 206, 878, 206);
            Line(g, Left, 2.5f, 562, 147, 562, 88);
            Line(g, Rule, 2, 48, 498, 1152, 498);
        }

        /// <summary>Stick met een ring die voor driekwart vol is: vasthouden.</summary>
        static void Stick(Graphics g, float x, float y, Color color)
        {
            Dot(g, x, y, 45, Well);
            Dot(g, x, y, 29, Key);
            Dot(g, x, y, 20, Cap);
            using (var rest = new Pen(Color.FromArgb(71, color), 7))
                g.DrawEllipse(rest, x - 38, y - 38, 76, 76);
            using var ring = new Pen(color, 7) { StartCap = LineCap.Round, EndCap = LineCap.Round };
            g.DrawArc(ring, x - 38, y - 38, 76, 76, -90, 270);
        }

        static void Fill(Graphics g, Color color, GraphicsPath path)
        {
            using var b = new SolidBrush(color);
            g.FillPath(b, path);
        }

        static void Dot(Graphics g, float x, float y, float r, Color color)
        {
            using var b = new SolidBrush(color);
            g.FillEllipse(b, x - r, y - r, 2 * r, 2 * r);
        }

        static void Line(Graphics g, Color color, float width, float x1, float y1, float x2, float y2)
        {
            using var pen = new Pen(color, width);
            g.DrawLine(pen, x1, y1, x2, y2);
        }

        // ----- de tekst -----

        void Texts(Graphics g)
        {
            using Font head = Display(30), headSmall = Display(25), number = Display(38), key = Display(20), body = Plain(20), small = Plain(17.5f);
            Color text = Theme.Text, soft = Theme.Muted;

            Say(g, _keys == null ? L.T("Kaart", "Map") : L.T($"Kaart: {_keys.Map}", $"Map: {_keys.Map}"), head, text, 562, 50, 0);
            Say(g, L.T("Toont je vriend en gedeelde pins", "Shows your friend and shared pins"), body, soft, 562, 77, 0);

            var hold = L.T("1,5 s indrukken", "hold 1.5 s");
            Say(g, Named(g, head, _keys?.Yes, L.T("linker stick", "left stick"), L.T("Linker stick", "Left stick"), 270), head, text, 306, 184, 1);
            Chip(g, hold, small, Left, 306, 198, true);
            Say(g, L.T("Vraag of je naar je vriend mag", "Ask to go to your friend"), body, text, 306, 264, 1);
            Say(g, L.T("of antwoord Ja", "or answer Yes"), body, soft, 306, 292, 1);

            Say(g, _keys == null ? L.T("A op iets in je tas", "A on an item in your bag") : L.T($"{_keys.Use} op iets in je tas", $"{_keys.Use} on an item in your bag"), headSmall, text, 894, 200, -1);
            Say(g, L.T("Kies « Aan je vriend geven »", "Choose « Give to your friend »"), body, text, 894, 228, -1);

            Say(g, Named(g, head, _keys?.No, L.T("rechter stick", "right stick"), L.T("Rechter stick", "Right stick"), 270), head, text, 894, 306, -1);
            Chip(g, hold, small, Right, 894, 320, false);
            Say(g, L.T("Vraag je vriend te komen", "Ask your friend to come"), body, text, 894, 386, -1);
            Say(g, L.T("of antwoord Nee", "or answer No"), body, soft, 894, 414, -1);

            foreach (var (name, x, y, color) in new[] { ("X", 752, 177, Soft), ("Y", 715, 213, Soft), ("A", 789, 213, Ink), ("B", 752, 249, Soft) })
                Say(g, name, key, color, x, y, 0);

            Say(g, L.T("Iets geven", "Giving something"), headSmall, text, 48, 572, -1);
            void Step(string n, float x, string first, string second)
            {
                Say(g, n, number, Right, x, 566, -1);
                Say(g, first, body, text, x + 32, 553, -1);
                Say(g, second, body, text, x + 32, 579, -1);
            }
            Step("1", 268, L.T("Open je tas,", "Open your bag,"), _keys == null ? L.T("druk A op een voorwerp", "press A on an item") : L.T($"druk {_keys.Use} op een voorwerp", $"press {_keys.Use} on an item"));
            Step("2", 540, L.T("Kies hoeveel: links en", "Choose how many:"), L.T("rechts 1, omhoog en omlaag 10", "left and right 1, up and down 10"));
            Step("3", 884, _keys == null ? L.T("A geeft het, B gaat terug.", "A gives it, B goes back.") : L.T($"{_keys.Use} geeft het.", $"{_keys.Use} gives it."), L.T("Je vriend zegt eerst Ja.", "Your friend says Yes first."));
            Say(g, _keys == null ? L.T("Kort drukken op een stick werkt gewoon zoals in het spel.", "A short press on a stick still does what it does in the normal game.")
                : L.T("Kort drukken op die toetsen werkt gewoon zoals in het spel.", "A short press on those keys still does what it does in the normal game."), small, soft, 48, 646, -1);
        }

        // Letters in punten: die volgen de schaal van Windows al, dus alleen de verkleining van het plaatje telt mee.
        float Points(float px) => px * _k * 72 / 96 / Theme.Scale(this);
        Font Display(float px) => Theme.Display(Points(px));
        Font Plain(float px) => Theme.Font(Points(px));

        const TextFormatFlags Flags = TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix | TextFormatFlags.SingleLine;

        /// <summary>« C (linker stick) »; past dat niet, dan alleen de toets. Zonder toets de stick zelf.</summary>
        string Named(Graphics g, Font font, string key, string stick, string plain, int room) => key == null ? plain
            : TextRenderer.MeasureText(g, $"{key} ({stick})", font, Size.Empty, Flags).Width <= room * _k ? $"{key} ({stick})" : key;

        /// <summary>Tekst met de voet van de letters op y. Kant: -1 begint bij x, 0 staat in het midden, 1 eindigt bij x.</summary>
        void Say(Graphics g, string text, Font font, Color color, float x, float y, int side)
        {
            var size = TextRenderer.MeasureText(g, text, font, new Size(int.MaxValue, int.MaxValue), Flags);
            var family = font.FontFamily;
            float ascent = size.Height * family.GetCellAscent(font.Style) / (float)(family.GetCellAscent(font.Style) + family.GetCellDescent(font.Style));
            float left = x * _k - _left - (side + 1) * size.Width / 2f;
            TextRenderer.DrawText(g, text, font, new Point((int)Math.Round(left), (int)Math.Round(y * _k - _top - ascent)), color, Flags);
        }

        void Chip(Graphics g, string text, Font font, Color color, float x, float y, bool endsAtX)
        {
            var size = TextRenderer.MeasureText(g, text, font, new Size(int.MaxValue, int.MaxValue), Flags);
            float h = 34 * _k, w = size.Width + h, left = x * _k - _left - (endsAtX ? w : 0), top = y * _k - _top;
            using (var path = Theme.Round(new RectangleF(left, top, w, h), h / 2))
            using (var pen = new Pen(color, 2 * _k))
                g.DrawPath(pen, path);
            TextRenderer.DrawText(g, text, font, new Point((int)Math.Round(left + h / 2), (int)Math.Round(top + (h - size.Height) / 2)), color, Flags);
        }
    }
}
