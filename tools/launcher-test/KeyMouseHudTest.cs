using System.Runtime.InteropServices;
using System.Text.Json.Nodes;
using BotwCoopLauncher;

/// <summary>Het overzicht van toetsenbord en muis in het spel: de tekening, de plek, de sneltoets, en het venstertje op het verborgen bureaublad.</summary>
static class KeyMouseHudTest
{
    [DllImport("user32.dll")] static extern IntPtr WindowFromPoint(Point p);
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern int GetWindowLong(IntPtr hwnd, int index);
    [DllImport("user32.dll")] static extern IntPtr SendMessage(IntPtr hwnd, int msg, IntPtr w, IntPtr l);

    public static void Run(Action<string, bool> check)
    {
        // De plek
        var picture = new Rectangle(100, 50, 1920, 1080);
        var size = new Size(600, 240);
        var usual = KeyMouseHudPlace.From(null);
        check("overzicht: standaard aan, rechtsboven", usual is { On: true, X: 1000 } && usual.At(picture, size) is var first && first.X == 100 + 1920 - 19 - 600 && first.Y - 50 is > 1080 * 8 / 100 and < 1080 * 11 / 100);
        var moved = usual.To(new Point(700, 400), picture, size);
        check("overzicht: verplaatst staat het daar, en de plek komt terug uit besturing.json", Math.Abs(moved.At(picture, size).X - 700) <= 1 && Math.Abs(moved.At(picture, size).Y - 400) <= 1
            && KeyMouseHudPlace.From((JsonObject)JsonNode.Parse(moved.ToJson().ToJsonString())) == moved);
        check("overzicht: nooit buiten beeld", usual.To(new Point(-5000, 9999), picture, size) is { X: 0, Y: 1000 } && picture.Contains(new Rectangle(usual.To(new Point(-5000, 9999), picture, size).At(picture, size), size)));
        check("overzicht: een hoek blijft een hoek in een ander venster", new Rectangle(0, 0, 1280, 720).Contains(new Rectangle(usual.At(new Rectangle(0, 0, 1280, 720), size), size)));
        check("overzicht: onzin in besturing.json valt weg", KeyMouseHudPlace.From(new JsonObject { ["aan"] = "x", ["x"] = 99999, ["y"] = null }) == new KeyMouseHudPlace());

        // Naast het spel en op een tweede scherm (nagebootst)
        Rectangle[] two = [new(0, 0, 2560, 1400), new(-1920, 0, 1920, 1040)];
        var beside = usual.To(new Point(2030, 300), picture, size, [new(0, 0, 2700, 1400)]);
        check("overzicht: naast het spel blijft hij staan", beside.Free == new Point(2030, 300) && beside.At(picture, size, [new(0, 0, 2700, 1400)]) == new Point(2030, 300) && beside.X == usual.X && beside.Y == usual.Y);
        var other = usual.To(new Point(-1500, 200), picture, size, two);
        check("overzicht: op een tweede scherm, en terug uit besturing.json", other.At(picture, size, two) == new Point(-1500, 200) && KeyMouseHudPlace.From((JsonObject)JsonNode.Parse(other.ToJson().ToJsonString())) == other);
        check("overzicht: scherm weg, dan terug in het spel", other.At(picture, size, [two[0]]) == usual.At(picture, size));
        check("overzicht: scherm kleiner, dan schuift hij mee naar binnen", new Rectangle(-1280, 0, 1280, 700) is var small && small.Contains(new Rectangle((other with { Free = new Point(-900, 600) }).At(picture, size, [two[0], small]), size)));
        check("overzicht: half over de rand van een scherm, dan er helemaal op", usual.To(new Point(-2100, 900), picture, size, two).Free == new Point(-1920, 800));
        check("overzicht: buiten alle schermen kan niet", usual.To(new Point(9000, 9000), picture, size, two) == usual);
        check("overzicht: terug in het spel telt weer de plek in het beeld", other.To(new Point(700, 400), picture, size, two) == moved && moved.ToJson().Count == 3);
        check("overzicht: een oude plek blijft precies gelden", KeyMouseHudPlace.From(new JsonObject { ["aan"] = true, ["x"] = 300, ["y"] = 700 }) is { Free: null } kept && kept.At(picture, size, two) == kept.At(picture, size));
        check("overzicht: halve of rare losse plek valt weg", KeyMouseHudPlace.From(new JsonObject { ["los-x"] = 5 }).Free == null && KeyMouseHudPlace.From(new JsonObject { ["los-x"] = int.MinValue, ["los-y"] = 0 }).Free == null);

        // De sneltoets
        check("overzicht: F7, en een andere als de speler die in Ryujinx gebruikt", KeyMouseHudKey.Pick(null).Name == "F7" && KeyMouseHudKey.Pick(new JsonObject { ["hotkeys"] = new JsonObject { ["pause"] = "F7", ["turbo_mode_while_held"] = false } }).Name == "F6");
        check("overzicht: alles bezet, dan geen toets in plaats van die van de speler", KeyMouseHudKey.Pick(new JsonObject { ["hotkeys"] = new JsonObject { ["pause"] = "F7", ["show_ui"] = "F6", ["volume_up"] = "F3" } }) == (null, 0)
            && new KeyMouseHudArt(KeyMouse.Default(), KeyMouse.Layout(), true, false, null, 1920).LinesForTest.Count == 3);
        // Deze lijst staat hier nog een keer, los van de launcher: zo valt het op als iemand er een weghaalt.
        string[] ryujinx = ["F9", "F11", "Escape", "Tab", "AltLeft", "AltRight", "ControlLeft", "ControlRight"];
        check("vaste toetsen van Ryujinx: de lijst is compleet", ryujinx.All(KeyMouse.RyujinxKeys.Contains));
        check("vaste toetsen van Ryujinx: nooit voor het overzicht", KeyMouseHudKey.Free.Length > 0 && !KeyMouseHudKey.Free.Any(k => ryujinx.Contains(k.Name)) && KeyMouseHudKey.Free.All(k => ControlNames.VirtualKey(k.Name) == k.Key));
        check("vaste toetsen van Ryujinx: niet in onze standaard, behalve Tab en die gaat er nooit heen", !RyujinxInput.KeySlots.Any(s => ryujinx.Contains(RyujinxInput.Get(KeyMouse.Layout(), s))) && KeyMouse.Default().Extra.Keys.Where(ryujinx.Contains).SequenceEqual(["Tab"]));
        check("vaste toetsen van Ryujinx: ook zelf niet te kiezen, behalve Tab", ryujinx.All(k => k == "Tab" || KeyMouse.Refused(k) != null));
        var key = new KeyMouseHudKey();
        var did = new[] { key.Step(true, true, true, 0), key.Step(true, true, true, 100), key.Step(true, false, true, 200) };
        check("overzicht: kort drukken is aan of uit", did.SequenceEqual([KeyMouseHudKey.Did.Nothing, KeyMouseHudKey.Did.Nothing, KeyMouseHudKey.Did.Toggle]));
        key.Step(true, true, true, 1000);
        var steps = new[] { key.Move(3, 0), key.Move(3, 0), key.Move(3, 1), key.Move(-20, 5) };
        check("overzicht: vasthouden en bewegen verplaatst, een trilling niet", key.Holds && steps[0].IsEmpty && steps[1].IsEmpty && steps[2] == new Size(9, 1) && steps[3] == new Size(-20, 5) && key.Step(true, false, true, 1200) == KeyMouseHudKey.Did.Placed && !key.Holds);
        key.Step(true, true, true, 2000);
        check("overzicht: lang vasthouden zonder bewegen doet niets", key.Step(true, false, true, 3000) == KeyMouseHudKey.Did.Nothing);
        key.Step(true, true, false, 4000);
        check("overzicht: staat het uit, dan blijft de muis van de camera", !key.Holds && key.Move(50, 0).IsEmpty && key.Step(true, false, false, 4100) == KeyMouseHudKey.Did.Toggle);
        key.Step(true, true, true, 5000);
        check("overzicht: ander venster ervoor, dan stopt het meteen", key.Step(false, true, true, 5100) == KeyMouseHudKey.Did.Nothing && !key.Holds);

        Sizes(check);
        // De tekening, met de standaard en met veel eigen indelingen, in twee talen
        var before = L.En;
        var random = new Random(5);
        string[] free = ["H", "Z", "X", "Number7", "Keypad5", "Home", "PageDown", "P", "Semicolon", "Enter", "Up", "KeypadMultiply", .. KeyMouse.MouseInputs];
        try
        {
            foreach (var en in new[] { false, true })
            {
                L.Use(en ? "en" : "nl");
                var crossed = new List<string>();
                var (missing, clipped, big, dutch, unanswered) = (new List<string>(), new List<string>(), Size.Empty, new List<string>(), new List<string>());
                for (int round = 0; round < 40; round++)
                {
                    var (entry, mouse) = (KeyMouse.Layout(), KeyMouse.Default());
                    for (int i = 0; i < round; i++)
                        mouse.Assign(entry, GameActions.Keys[random.Next(GameActions.Keys.Length)].Slot, free[random.Next(free.Length)]);
                    foreach (var width in round < 2 ? new[] { 1280, 1536, 1920, 2560, 3840 } : [1920])
                    {
                        var art = new KeyMouseHudArt(mouse, entry, true, true, "F7", width);
                        clipped.AddRange(art.Clipped().Select(t => $"{width}: {t}"));
                        crossed.AddRange(art.BadArrowsForTest().Select(t => $"{round}/{width}: {t}"));
                        foreach (var button in new[] { KeyMouse.BackButton, KeyMouse.ForwardButton })
                            if (art.LinksForTest.GetValueOrDefault(button) is { } linked && (mouse.SlotAt(entry, linked) != mouse.SlotAt(entry, button) || !art.GreyForTest.Contains(linked)))
                                crossed.Add($"{linked} hoort niet bij {button}");
                        if (art.GreyForTest.Any(k => !art.LinksForTest.Values.Contains(k)))
                            crossed.Add("grijs zonder pijl");
                        foreach (var a in GameActions.Keys)
                            if (mouse.InputsOf(entry, a.Slot) is { Count: > 0 } inputs && !inputs.Any(KeyMouse.IsMouse) && !art.KeysForTest.Values.Contains(a.Slot) && !art.LinesForTest.Any(l => l.Contains("= " + a.Short)))
                                missing.Add(a.Slot);
                        if (en)
                            dutch.AddRange(ControlsTest.Wrong(art.TextsForTest, true));
                        foreach (var (yes, word) in new[] { (true, en ? "yes" : "ja"), (false, en ? "no" : "nee") })
                            if (mouse.HoldInput(entry, yes) is { } hold && mouse.HoldInput(entry, !yes) != hold && art.AnswersForTest.GetValueOrDefault(hold) != word && !art.LinesForTest.Any(l => l.Contains($"({word})")))
                                unanswered.Add($"{hold} {word}");
                        if (round == 0 && width == 1920)
                            big = art.Size;
                    }
                }
                check($"overzicht ({(en ? "Engels" : "Nederlands")}): elke knop staat erin, ook bij eigen indelingen{(missing.Count == 0 ? "" : ": " + string.Join(" ", missing.Distinct()))}", missing.Count == 0);
                check($"overzicht ({(en ? "Engels" : "Nederlands")}): niets afgekapt{(clipped.Count == 0 ? "" : ": " + string.Join(" | ", clipped.Distinct().Take(8)))}", clipped.Count == 0);
                check($"overzicht ({(en ? "Engels" : "Nederlands")}): klein, {big.Width} x {big.Height} op 1920 x 1080", big.Width <= 1920 * 305 / 1000 && big.Height < 1080 * 26 / 100);
                check($"overzicht ({(en ? "Engels" : "Nederlands")}): pijlen naar de zijknoppen lopen nergens overheen{(crossed.Count == 0 ? "" : ": " + string.Join(" | ", crossed.Distinct().Take(8)))}", crossed.Count == 0);
                var sides = new KeyMouseHudArt(KeyMouse.Default(), KeyMouse.Layout(), true, true, "F7", 1920);
                check($"overzicht ({(en ? "Engels" : "Nederlands")}): Q en F grijs, met een pijl en beschikbaar", sides.LinksForTest[KeyMouse.BackButton] == "F" && sides.LinksForTest[KeyMouse.ForwardButton] == "Q" && sides.GreyForTest.Order().SequenceEqual(["F", "Q"])
                    && sides.TextsForTest.Count(t => t == (en ? "available" : "beschikbaar")) == 2 && sides.LinesForTest.Any(l => l.Contains(en ? "F / side back and R / side front" : "F / zij achter en R / zij voor")));
                var standard = new KeyMouseHudArt(KeyMouse.Default(), KeyMouse.Layout(), true, false, "F7", 1920);
                check($"overzicht ({(en ? "Engels" : "Nederlands")}): zonder zijknoppen niets grijs en geen pijl", standard.LinksForTest.Count == 0 && !standard.GreyForTest.Any() && !standard.TextsForTest.Contains(en ? "available" : "beschikbaar"));
                check($"overzicht ({(en ? "Engels" : "Nederlands")}): zegt hoe je het verplaatst", standard.LinesForTest.Any(l => l.Contains(en ? "Move: Alt, then drag" : "Verplaatsen: Alt, dan slepen")));
                check($"overzicht ({(en ? "Engels" : "Nederlands")}): menu alleen op Tab, en de toetsen in het menu", !standard.KeysForTest.ContainsKey("I") && standard.KeysForTest["Tab"] == "Plus" && GameActions.Of("Plus").Short == "Menu" && standard.LinesForTest.Any(l => l.StartsWith(en ? "In the menu: F and R" : "In het menu: F en R")));
                check($"overzicht ({(en ? "Engels" : "Nederlands")}): met de regel over ingedrukt houden", standard.LinesForTest.Contains(en ? "Hold: yes = C, no = V" : "Ingedrukt houden: ja = C, nee = V"));
                check($"overzicht ({(en ? "Engels" : "Nederlands")}): ja en nee staan bij de toets zelf{(unanswered.Count == 0 ? "" : ": " + string.Join(" | ", unanswered.Distinct().Take(8)))}", unanswered.Count == 0 && standard.AnswersForTest.Count == 2 && standard.AnswersForTest["C"] == (en ? "yes" : "ja") && standard.AnswersForTest["V"] == (en ? "no" : "nee"));
                check($"overzicht ({(en ? "Engels" : "Nederlands")}): whistle sprinten bij T, voluit", string.Join(" ", standard.RowsForTest("T")) == (en ? "Whistle sprint" : "Whistle sprinten"));
                if (en)
                    check($"overzicht (Engels): geen Nederlands woord{(dutch.Count == 0 ? "" : ": " + string.Join(" | ", dutch.Distinct().Take(8)))}", dutch.Count == 0 && standard.TextsForTest.Count() > 30);
            }
        }
        finally { L.Use(before ? "en" : "nl"); }
    }

    /// <summary>De maat, en de naam en de acties per situatie.</summary>
    static void Sizes(Action<string, bool> check)
    {
        check("grootte: zonder keuze staat er niets extra's in besturing.json", new KeyMouseHudPlace().ToJson().Count == 3 && KeyMouseHudPlace.From(new KeyMouseHudPlace(Percent: 140).ToJson()) == new KeyMouseHudPlace(Percent: 140));
        check("grootte: onzin wordt een bruikbare maat", KeyMouseHudPlace.From(new JsonObject { ["grootte"] = 9999 }).Percent == KeyMouseHudPlace.Most && KeyMouseHudPlace.From(new JsonObject { ["grootte"] = "x" }).Percent == 100);
        var before = L.En;
        try
        {
            foreach (var en in new[] { false, true })
            {
                L.Use(en ? "en" : "nl");
                var (clipped, wrong) = (new List<string>(), new List<string>());
                foreach (var side in new[] { false, true })
                    foreach (var width in new[] { 1280, 1536, 1920, 2560 })
                        foreach (var s in Enum.GetValues<Situation>())
                        {
                            var (entry, mouse) = KeyMouse.Default().Under(KeyMouse.Layout(), s);
                            Size? last = null;
                            foreach (var percent in new[] { 60, 80, 100, 130, 170, 300 })
                            {
                                var art = new KeyMouseHudArt(mouse, entry, true, side, "F7", width, s, percent);
                                if (Math.Abs(art.MouseRatioForTest - 63 / 105f) > 0.01f || !art.MouseInsideForTest)
                                    wrong.Add($"muis uitgerekt: {s} {width} {percent}%");
                                clipped.AddRange(art.Clipped().Concat(art.BadArrowsForTest()).Select(t => $"{s} {width} {percent}%: {t}"));
                                if (last is { } smaller && (art.Size.Width < smaller.Width || percent > 100 && art.Size.Width <= smaller.Width))
                                    wrong.Add($"{s} {width} {percent}%");
                                last = art.Size;
                                if (percent == 100 && s == Situation.Normal && art.Size != new KeyMouseHudArt(KeyMouse.Default(), KeyMouse.Layout(), true, side, "F7", width).Size)
                                    wrong.Add("100 % is anders");
                            }
                        }
                check($"grootte ({(en ? "Engels" : "Nederlands")}): op elke maat en in elke situatie leesbaar{string.Concat(clipped.Distinct().Take(10).Select(t => " | " + t))}", clipped.Count == 0);
                check($"grootte ({(en ? "Engels" : "Nederlands")}): een hoger getal is groter, en de muis houdt de verhouding van een echte muis{string.Concat(wrong.Distinct().Take(6).Select(t => " | " + t))}", wrong.Count == 0);
                foreach (var s in new[] { Situation.Motor, Situation.Horse })
                {
                    var (e, m) = KeyMouse.Default().Under(KeyMouse.Layout(), s);
                    var ride = new KeyMouseHudArt(m, e, true, false, "F7", 1920, s);
                    check($"overzicht ({(en ? "Engels" : "Nederlands")}, {Situations.Name(s)}): geen bukken, whistle sprinten of runes, wel ja op C", !ride.KeysForTest.ContainsKey("T") && !ride.KeysForTest.ContainsKey("Number2") && ride.AnswersForTest["C"] == (en ? "yes" : "ja")
                        && !ride.TextsForTest.Any(t => t is "Bukken" or "Crouch" or "Runes" || t.StartsWith("Whistle sprint")));
                    check($"overzicht ({(en ? "Engels" : "Nederlands")}, {Situations.Name(s)}): F en spatie zoals in Basic Controls", GameActions.Of("L", s).Label == (s == Situation.Motor ? en ? "Bike jump" : "Motor laten springen" : en ? "Soothe" : "Kalmeren")
                        && GameActions.Of("R", s).Label == GameActions.Of("R").Label && GameActions.Of("X", s).Label == (en ? "Jump off" : "Eraf springen") && ride.KeysForTest["F"] == "L");
                }
                var (bike, on) = KeyMouse.Default().Under(KeyMouse.Layout(), Situation.Motor);
                var motor = new KeyMouseHudArt(on, bike, true, false, "F7", 1920, Situation.Motor);
                check($"overzicht ({(en ? "Engels" : "Nederlands")}): op de motor de naam en de motortoetsen", motor.LinesForTest[0].StartsWith(Situations.Name(Situation.Motor) + ":") && motor.TextsForTest.Contains(en ? "Brake" : "Rem") && motor.KeysForTest["W"] == "A" && motor.KeysForTest["S"] == "B"
                    && motor.LinesForTest.Count == new KeyMouseHudArt(KeyMouse.Default(), KeyMouse.Layout(), true, false, "F7", 1920).LinesForTest.Count);
            }
        }
        finally { L.Use(before ? "en" : "nl"); }
    }

    /// <summary>Op het verborgen bureaublad.</summary>
    public static void Hidden(Action<string, bool> check)
    {
        using var game = new Form { FormBorderStyle = FormBorderStyle.None, StartPosition = FormStartPosition.Manual, Bounds = new Rectangle(0, 0, 1500, 850), ShowInTaskbar = false };
        game.Show();
        game.Activate();
        var front = GetForegroundWindow();
        using var hud = new KeyMouseHud { PaceForTest = false };
        var place = new KeyMouseHudPlace();
        var (mouse, entry) = (KeyMouse.Default(), KeyMouse.Layout());
        void Show(bool loose = false, KeyMouseHudPlace at = null, Rectangle? picture = null) => hud.Put(new(mouse, entry, true, false, "F7", picture ?? game.Bounds, at ?? place, loose));
        Show();
        var middle = new Point(hud.Left + hud.Width / 2, hud.Top + hud.Height / 2);
        check("overzicht: in beeld, binnen het spel", hud.Visible && game.Bounds.Contains(hud.Bounds) && hud.Width > 300 && hud.Bounds == RealBounds(hud) && hud.Size == new KeyMouseHudArt(mouse, entry, true, false, "F7", 1500).Size);
        check("overzicht: een klik gaat er dwars doorheen naar het spel", WindowFromPoint(middle) == game.Handle && SendMessage(hud.Handle, 0x84, IntPtr.Zero, IntPtr.Zero) == -1);
        check("overzicht: neemt de focus nooit", GetForegroundWindow() == front && SendMessage(hud.Handle, 0x21, IntPtr.Zero, IntPtr.Zero) == 3 && (GetWindowLong(hud.Handle, -20) & 0x08080020) == 0x08080020);
        // Muis los: vastpakken en slepen
        var drops = 0;
        hud.Placed += to => (place, drops) = (to, drops + 1);
        hud.Grab(middle);
        hud.Pull(middle + new Size(50, 50));
        check("overzicht: met de muis vast in het spel is er niets te slepen", !hud.Dragging && drops == 0 && !hud.Seen.Takes(middle));
        Show(true);
        check("overzicht: muis los, dan vangt het de klik op, zonder de focus te nemen", WindowFromPoint(middle) == hud.Handle && hud.Seen.Takes(middle) && !hud.Seen.Takes(new Point(5, 5)) && GetForegroundWindow() == front && SendMessage(hud.Handle, 0x21, IntPtr.Zero, IntPtr.Zero) == 3);
        var start = hud.Bounds;
        hud.Grab(middle);
        hud.Drop();
        check("overzicht: alleen aanklikken verandert niets", drops == 0 && hud.Bounds == start);
        hud.Grab(middle);
        var exact = true;
        for (int i = 1; i <= 60; i++)
        {
            hud.Pull(middle + new Size(-i, i / 2));
            exact &= hud.Bounds == start with { X = start.X - i, Y = start.Y + i / 2 } && RealBounds(hud) == hud.Bounds;
        }
        check("overzicht: slepen gaat op het punt precies met de muis mee", exact && hud.Dragging && drops == 0);
        Show(true, new KeyMouseHudPlace(X: 0));
        check("overzicht: tijdens het slepen is de hand de baas", hud.Left == start.Left - 60 && hud.Dragging);
        hud.Drop();
        check("overzicht: loslaten bewaart een keer, en hij blijft staan", !hud.Dragging && drops == 1 && Math.Abs(hud.Left - start.Left + 60) <= 1 && Math.Abs(hud.Top - start.Top - 30) <= 1);
        var was = hud.Bounds;
        Show(true);
        check("overzicht: de bewaarde plek is dezelfde plek", hud.Bounds == was);
        hud.Grab(new Point(was.Left + was.Width / 2, was.Top + was.Height / 2));
        hud.Pull(new Point(was.Left + was.Width / 2 - 9, was.Top + was.Height / 2));
        Show(false);
        check("overzicht: muis weer vast, dan stopt het slepen en gaan klikken er weer doorheen", !hud.Dragging && drops == 2 && WindowFromPoint(middle + new Size(-69, 30)) == game.Handle && (GetWindowLong(hud.Handle, -20) & 0x20) != 0);
        // Met de sneltoets
        place = new KeyMouseHudPlace();
        Show();
        hud.Nudge(new Size(-200, 150));
        Show();
        hud.Nudge(new Size(-100, 50));
        check("overzicht: met de sneltoets verplaatst het mee met de muis", hud.Location == start.Location + new Size(-300, 200) && drops == 2);
        hud.Release();
        check("overzicht: sneltoets los, dan bewaard", drops == 3 && Math.Abs(hud.Left - start.Left + 300) <= 1 && !hud.Dragging);
        // Aan de rand van alle schermen blijft hij hangen.
        var all = Screen.AllScreens.Select(s => s.Bounds).Aggregate(Rectangle.Union);
        var outside = false;
        for (int i = 0; i < 40; i++)
        {
            hud.Nudge(new Size(100, 0));
            outside |= !all.Contains(hud.Bounds);
        }
        hud.Release();
        check("overzicht: ver naar rechts, dan nog helemaal op een scherm", !outside && all.Contains(hud.Bounds));
        // Aan een hoek trekken
        place = new KeyMouseHudPlace();
        Show(true);
        check("overzicht: terug op de gewone plek", hud.Bounds == start);
        drops = 0;
        var hand = new Point(start.Left + 3, start.Bottom - 4);
        hud.Grab(hand);
        hud.Pull(hand + new Size(-1, 0));
        check("overzicht: een hoek vastpakken springt niet", Math.Abs(hud.Width - start.Width) <= 2 && hud.Right == start.Right);
        var (steady, ratio) = (true, start.Width / (double)start.Height);
        for (int i = 2; i <= 150; i++)
        {
            hud.Pull(hand + new Size(-i, i / 4));
            steady &= hud.Right == start.Right && hud.Top == start.Top && hud.Width == start.Width + i && Math.Abs(hud.Width / (double)hud.Height - ratio) < 0.02 && RealBounds(hud) == hud.Bounds;
        }
        check("overzicht: een hoek trekken gaat precies mee, de hoek ertegenover blijft staan en de verhouding blijft gelijk", steady);
        var big = hud.Bounds;
        hud.Drop();
        check("overzicht: loslaten tekent scherp op die maat", drops == 1 && place.Percent > 110 && hud.Size == new KeyMouseHudArt(mouse, entry, true, false, "F7", 1500, percent: place.Percent).Size
            && Math.Abs(hud.Width - big.Width) <= big.Width / 25 && Math.Abs(hud.Right - start.Right) <= 2 && Math.Abs(hud.Top - start.Top) <= 2);
        void Corner(int x, int y)
        {
            var from = new Point(hud.Left + 3, hud.Bottom - 4);
            hud.Grab(from);
            hud.Pull(from + new Size(x, y));
        }
        Corner(-4000, 4000);
        check("overzicht: groter dan het spel kan niet", game.Bounds.Contains(hud.Bounds) && hud.Width > start.Width * 2 && hud.Visible);
        hud.Drop();
        check("overzicht: ook scherp getekend past het", game.Bounds.Contains(hud.Bounds) && hud.Width > start.Width * 2 && hud.Visible);
        Corner(4000, -4000);
        var least = hud.Size;
        hud.Drop();
        check("overzicht: niet kleiner dan leesbaar", hud.Visible && hud.Width >= 300 && hud.Width < start.Width && place.Percent < 100 && Math.Abs(hud.Width - least.Width) <= 20);
        Corner(-60, 15);
        hud.Drop();
        check("overzicht: van het kleinste weer groter kan meteen", hud.Width > least.Width + 25);
        place = new KeyMouseHudPlace(X: 1000, Y: 1000, Percent: 300);
        Show(true);
        check("overzicht: bewaarde maat past niet, dan zo groot als er past", game.Bounds.Contains(hud.Bounds) && hud.Visible);
        place = new KeyMouseHudPlace();
        Show(true);
        check("overzicht: standaard is precies de oude maat", hud.Bounds == start);
        // Hoelang een stap duurt. De tijden staan in het verslag; de grens is ruim, voor een drukke pc.
        Corner(-1, 0);
        var stretch = Times(100, i => hud.Pull(new Point(start.Left + 3 - i * 3, start.Bottom - 4)));
        hud.Drop();
        place = new KeyMouseHudPlace();
        Show(true);
        hud.Grab(middle);
        var move = Times(100, i => hud.Pull(middle + new Size(-i * 3, i)));
        hud.Drop();
        check($"overzicht: een stap kost bijna niets (verplaatsen {move.Middle:0.00} ms, hoogstens {move.Most:0.00}; trekken {stretch.Middle:0.00} ms, hoogstens {stretch.Most:0.00})", move.Middle < 10 && stretch.Middle < 40);
        Show(picture: new Rectangle(0, 0, 320, 240));
        check("overzicht: in een heel klein venster niet", !hud.Visible && !hud.Seen.Visible);
        OwnThread(check, game.Bounds);
    }

    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr hwnd, out GameWindows.Rect rect);
    static Rectangle RealBounds(Form f) => GetWindowRect(f.Handle, out var r) ? Rectangle.FromLTRB(r.Left, r.Top, r.Right, r.Bottom) : default;

    internal static (double Middle, double Most) Times(int count, Action<int> what)
    {
        var all = Enumerable.Range(1, count).Select(i => { var clock = System.Diagnostics.Stopwatch.StartNew(); what(i); return clock.Elapsed.TotalMilliseconds; }).Order().ToArray();
        return (all[count / 2], all[^1]);
    }

    /// <summary>De draad van de muis wacht nooit op het overzicht.</summary>
    static void OwnThread(Action<string, bool> check, Rectangle game)
    {
        var place = new KeyMouseHudPlace();
        var saved = new List<KeyMouseHudPlace>();
        using var host = new KeyMouseHudHost(() => Volatile.Read(ref place), to => Volatile.Write(ref place, to), to => { lock (saved) saved.Add(to); Thread.Sleep(150); });
        KeyMouseHudShown Shown() => new(KeyMouse.Default(), KeyMouse.Layout(), true, false, "F7", game, place);
        bool Soon(Func<bool> what) => SpinWait.SpinUntil(what, 5000);
        host.Show(Shown(), 0);
        check("overzicht op eigen draad: komt in beeld", Soon(() => host.Visible) && !host.Takes(new Point(game.Right - 100, 200)));
        var slowest = Times(300, i => host.Nudge(new Size(-1, 0))).Most;
        host.Release();
        slowest = Math.Max(slowest, Times(1, _ => host.Show(Shown() with { Loose = true }, 1)).Most);
        check($"overzicht op eigen draad: de muis wacht er nooit op ({slowest:0.00} ms)", slowest < 15);
        check("overzicht op eigen draad: alle stappen tellen, een keer bewaard", Soon(() => { lock (saved) return saved.Count > 0; }) && Soon(() => host.Takes(new Point(game.Right - 400, 200))) && place.X is > 600 and < 760 && saved.Count == 1 && saved[0] == place);
        host.Show(null, 2);
        check("overzicht op eigen draad: en weer weg", Soon(() => !host.Visible));
        host.Save();
        host.Dispose();
        check("overzicht op eigen draad: stopt netjes, wat nog bewaard moest worden is bewaard", saved.Count == 2);
    }
}
