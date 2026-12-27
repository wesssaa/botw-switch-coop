using System.Drawing.Drawing2D;
using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>
/// Heeft de muis zijknoppen? Windows geeft alleen een aantal knoppen dat de muis zelf opgeeft, en dat klopt niet altijd: veel muizen zeggen
/// gewoon 5 of 16, en een muis met eigen software soms te weinig. Een druk op een zijknop is het bewijs; dat onthouden we. Kiest de
/// speler zelf « Gewone muis » of « Met zijknoppen », dan gaat dat altijd voor.
/// </summary>
static class SideButtons
{
    const int KeepMs = 2000;
    static readonly object s_gate = new();
    static long s_at;
    static bool s_known, s_pressed;
    /// <summary>Wat de muizen zelf opgeven (test: nagebootst).</summary>
    internal static Func<bool?> Reported = MouseFeed.SideButtons;

    public static bool Shown(KeyMouse mouse) => mouse.Side ?? Known();

    /// <summary>Weten we het niet, dan nee: zodra er een zijknop ingedrukt wordt staat hij er alsnog. Een andere muis telt binnen twee seconden mee.</summary>
    public static bool Known()
    {
        lock (s_gate)
        {
            if (s_pressed)
                return true;
            if (s_at == 0 || Environment.TickCount64 - s_at >= KeepMs)
                (s_known, s_at) = (new ControlsMemory().SideSeen || (Reported() ?? false), Environment.TickCount64);
            return s_known;
        }
    }

    /// <summary>Er is een zijknop ingedrukt. Waar = dat wisten we nog niet.</summary>
    public static bool Press()
    {
        lock (s_gate)
        {
            if (s_pressed)
                return false;
            var fresh = !Known();
            s_pressed = true;
            var memory = new ControlsMemory();
            if (!memory.SideSeen)
                try { memory.SetSideSeen(); }
                catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }   // dan de volgende keer
            return fresh;
        }
    }

    internal static void ForgetForTest() { lock (s_gate) (s_at, s_known, s_pressed) = (0, false, false); }
}

/// <summary>Een toets die ook op een zijknop zit: van die toets loopt een pijl naar de zijknop. Lane = de regel waar hij langs loopt, boven die rij.</summary>
sealed record SideLink(string Button, string Key, RectangleF Where, int Lane)
{
    /// <summary>Welke pijlen er horen bij deze indeling. Geen zijknoppen, of de toets staat niet op de tekening: geen pijl.</summary>
    /// <param name="drawn">Staat deze toets op de tekening?</param>
    public static List<SideLink> Find(KeyMouse mouse, JsonObject entry, bool side, Func<string, bool> drawn)
    {
        var found = new List<SideLink>();
        if (!side)
            return found;
        foreach (var button in new[] { KeyMouse.BackButton, KeyMouse.ForwardButton })
            if (mouse.SlotAt(entry, button) is { } slot && mouse.InputsOf(entry, slot).Find(x => !KeyMouse.IsMouse(x) && drawn(x) && KeyPlan.All.Exists(k => k.Name == x)) is { } key)
                found.Add(new(button, key, KeyPlan.All.Find(k => k.Name == key).Where, -1));
        // Elk zijn eigen regel, liefst die onder de toets. Een half hoge pijltoets heeft er maar een.
        static int[] Lanes(RectangleF r) => [.. new[] { r.Bottom, r.Y }.Where(y => y == MathF.Floor(y)).Select(y => (int)y)];
        if (found.Count == 1)
            return [found[0] with { Lane = Lanes(found[0].Where)[0] }];
        if (found.Count == 2)
            foreach (var a in Lanes(found[0].Where))
                foreach (var b in Lanes(found[1].Where))
                    if (a != b)
                        return [found[0] with { Lane = a }, found[1] with { Lane = b }];
        return found;
    }

    /// <summary>Doet deze toets iets dat ook op een zijknop zit?</summary>
    public static bool Also(KeyMouse mouse, JsonObject entry, bool side, string key) =>
        side && !KeyMouse.IsMouse(key) && mouse.SlotAt(entry, key) is { } slot && mouse.SidesOf(slot).Any();

    public static string Available => L.T("beschikbaar", "available");
    /// <summary>De kleur van een toets die ook op een zijknop zit: grijs, maar goed te lezen en lichter dan een toets die niets doet.</summary>
    public static readonly Color Grey = Color.FromArgb(0x9A, 0xA6, 0xA0), GreyInk = Color.FromArgb(0xC4, 0xCE, 0xC8);

    /// <summary>Loopt deze lijn door dit vlak (test)?</summary>
    internal static bool Touches(PointF[] path, RectangleF r) => path.Skip(1).Zip(path, (b, a) => RectangleF.FromLTRB(Math.Min(a.X, b.X) - 0.1f, Math.Min(a.Y, b.Y) - 0.1f, Math.Max(a.X, b.X) + 0.1f, Math.Max(a.Y, b.Y) + 0.1f)).Any(r.IntersectsWith);

    static int Crossings(PointF[] a, PointF[] b)
    {
        static bool Cross(PointF p, PointF q, PointF r, PointF s)
        {
            if (p.Y != q.Y)
                (p, q, r, s) = (r, s, p, q);
            return p.Y == q.Y && r.X == s.X && r.X > Math.Min(p.X, q.X) && r.X < Math.Max(p.X, q.X) && p.Y > Math.Min(r.Y, s.Y) && p.Y < Math.Max(r.Y, s.Y);
        }
        var n = 0;
        for (int i = 1; i < a.Length; i++)
            for (int j = 1; j < b.Length; j++)
                n += Cross(a[i - 1], a[i], b[j - 1], b[j]) ? 1 : 0;
        return n;
    }

    /// <summary>De lijnen: van de toets naar zijn regel, langs de rij, op en neer in de goot voor de muis en dan naar de knop.</summary>
    /// <param name="gutters">Twee plekken voor het stuk op en neer; welke pijl welke krijgt hangt af van wat het minst kruist.</param>
    public static List<PointF[]> Paths(IReadOnlyList<SideLink> links, Func<SideLink, RectangleF> key, Func<SideLink, float> lane, Func<SideLink, PointF> target, (float, float) gutters)
    {
        PointF[] Path(SideLink link, float x)
        {
            var (r, y, to) = (key(link), lane(link), target(link));
            var from = r.X + r.Width / 2;
            return [new(from, y > r.Y + r.Height / 2 ? r.Bottom : r.Y), new(from, y), new(x, y), new(x, to.Y), to];
        }
        if (links.Count < 2)
            return [.. links.Select(l => Path(l, (gutters.Item1 + gutters.Item2) / 2))];
        List<PointF[]> one = [Path(links[0], gutters.Item1), Path(links[1], gutters.Item2)], two = [Path(links[0], gutters.Item2), Path(links[1], gutters.Item1)];
        return Crossings(one[0], one[1]) <= Crossings(two[0], two[1]) ? one : two;
    }

    /// <summary>Kruisen er twee, dan gaat de tweede er met een randje overheen, zodat je ze uit elkaar houdt.</summary>
    public static void Draw(Graphics g, IReadOnlyList<PointF[]> paths, Color back, float width)
    {
        for (int i = 0; i < paths.Count; i++)
        {
            var p = paths[i];
            var color = i == 0 ? Color.FromArgb(0xF2, 0xF6, 0xF3) : Color.FromArgb(0x7F, 0xD6, 0xF2);
            var tip = p[^1];
            var head = width * 3.2f;
            var line = p.ToArray();
            line[^1] = tip with { X = tip.X - head * 0.8f };
            using (var round = new Pen(back, width * 2.6f) { LineJoin = LineJoin.Round })
                g.DrawLines(round, line[1..]);
            using (var pen = new Pen(color, width) { LineJoin = LineJoin.Round })
                g.DrawLines(pen, line);
            using var fill = new SolidBrush(color);
            g.FillEllipse(fill, p[0].X - width * 1.3f, p[0].Y - width * 1.3f, width * 2.6f, width * 2.6f);
            g.FillPolygon(fill, [tip, new(tip.X - head, tip.Y - head * 0.6f), new(tip.X - head, tip.Y + head * 0.6f)]);
        }
    }
}

/// <summary>Waar de rijen staan als er tussen sommige rijen ruimte is voor een pijl. Alles vanaf de bovenkant van de tekening.</summary>
readonly record struct LaneMap(int[] Used, float Row, float Lane, float Top = 0, float Start = 0)
{
    public float Y(float y) { var row = (int)y; return Start + (y - Top) * Row + Lane * Used.Count(l => l <= row); }
    public float Middle(int lane) => Start + (lane - Top) * Row + Lane * (Used.Count(l => l < lane) + 0.5f);
}
