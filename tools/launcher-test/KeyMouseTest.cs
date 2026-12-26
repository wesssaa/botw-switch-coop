using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>Toetsenbord en muis (KeyMouse, MouseFeed, KeyMousePanel). De echte muis wordt nooit vastgezet: er is geen spelvenster.</summary>
static partial class ControlsTest
{
    static void KeyboardAndMouse()
    {
        MouseLayout();
        MouseAssign();
        MouseHolding();
        MouseChoosing();
        MouseLater();
        MousePage();
        MouseWords();
        MouseLine();
        MouseLoop();
    }

    static string KeyOf(JsonObject entry, string slot) => RyujinxInput.Get(entry, KeyMouse.SlotOf(slot));

    static void MouseLayout()
    {
        var (entry, mouse) = (KeyMouse.Layout(), KeyMouse.Default());
        var inputs = RyujinxInput.KeySlots.SelectMany(s => mouse.InputsOf(entry, s.Key)).ToList();
        s_check("muis: geen toets dubbel in de standaard", inputs.Distinct().Count() == inputs.Count);
        s_check("muis: elke actie heeft een toets in Ryujinx zelf", GameActions.All.All(a => KeyOf(entry, a.Slot) is not (null or RyujinxInput.Unbound)) && GameActions.All.Length == 20);
        s_check("muis: geen geweigerde toets in de standaard", inputs.Where(x => !KeyMouse.IsMouse(x)).All(x => KeyMouse.Refused(x) == null));
        s_check("muis: Ctrl, Tab, Alt, Esc, Win en F-toetsen geweigerd met uitleg, F zelf niet", new[] { "ControlLeft", "Tab", "AltRight", "Escape", "WinLeft", "F5", "F12" }.All(x => KeyMouse.Refused(x) != null) && KeyMouse.Refused("F") == null);
        s_check("muis: elke tweede toets kan de launcher lezen", mouse.Extra.Keys.Where(x => !KeyMouse.IsMouse(x)).All(x => ControlNames.VirtualKey(x) > 0));
        s_check("muis: indeling van de knoppen", mouse.SlotAt(entry, KeyMouse.LeftButton) == "Y" && mouse.SlotAt(entry, KeyMouse.RightButton) == "ZR" && mouse.SlotAt(entry, KeyMouse.BackButton) == "ZL"
            && mouse.SlotAt(entry, KeyMouse.ForwardButton) == "L" && mouse.SlotAt(entry, "Number1") == "Left" && mouse.SlotAt(entry, "Number2") == "Up" && mouse.SlotAt(entry, "Number3") == "Right");

        mouse.Side = true;
        (mouse.Speed, mouse.Aim, mouse.Invert) = (140, 30, true);
        s_check("muis: heen en terug door besturing.json", Same(KeyMouse.From((JsonObject)JsonNode.Parse(mouse.ToJson().ToJsonString())).ToJson(), mouse.ToJson()));
        var odd = KeyMouse.From(new JsonObject { ["snelheid"] = 99999, ["boog"] = "x", ["knoppen"] = new JsonObject { ["MuisLinks"] = "A", ["MuisRaar"] = "B", ["Tab"] = "X", ["Enter"] = "bestaat niet", ["Up"] = 5 } });
        s_check("muis: onzin in besturing.json valt weg", odd.Speed == KeyMouse.MaxSpeed && odd.Aim == 50 && odd.Extra.Count == 1 && odd.Extra[KeyMouse.LeftButton] == "A");
        s_check("muis: niets bewaard, dan de standaard", Same(KeyMouse.From(null).ToJson(), KeyMouse.Default().ToJson()));

        // De mod leest precies dit (test_mouse_rules.cpp leest dezelfde vorm).
        s_check("muis: de regel voor de mod", KeyMouse.Default().Line(5, uint.MaxValue, 2, 0x208, true) == "M 5 4294967295 2 208 1 100 50 20 180 0\n");
        s_check("muis: knoppen worden de bits van de Switch", KeyMouse.Default().Bits(x => x is KeyMouse.LeftButton or KeyMouse.RightButton or "Down") == (1 << 3 | 1 << 9 | 1 << 15) && KeyMouse.Bit("LeftUp") == 0);
    }

    static void MouseAssign()
    {
        (JsonObject, KeyMouse) New() => (KeyMouse.Layout(), KeyMouse.Default());
        var (entry, mouse) = New();
        s_check("muis aanpassen: vrije toets", mouse.Assign(entry, "X", "T") && KeyOf(entry, "X") == "T" && mouse.SlotAt(entry, "Space") == null);
        (entry, mouse) = New();
        s_check("muis aanpassen: toetsen ruilen", mouse.Assign(entry, "R", "E") && KeyOf(entry, "R") == "E" && KeyOf(entry, "A") == "R" && mouse.SlotAt(entry, "Enter") == "A");
        (entry, mouse) = New();
        s_check("muis aanpassen: muisknoppen ruilen, toetsen blijven", mouse.Assign(entry, "Y", KeyMouse.RightButton) && mouse.SlotAt(entry, KeyMouse.RightButton) == "Y" && mouse.SlotAt(entry, KeyMouse.LeftButton) == "ZR"
            && KeyOf(entry, "Y") == "U" && KeyOf(entry, "ZR") == "O");
        (entry, mouse) = New();
        s_check("muis aanpassen: lopen kan niet met een muisknop", !mouse.Assign(entry, "LeftUp", KeyMouse.LeftButton) && mouse.SlotAt(entry, KeyMouse.LeftButton) == "Y" && KeyOf(entry, "LeftUp") == "W");
        (entry, mouse) = New();
        mouse.Assign(entry, "X", KeyMouse.MiddleButton);
        s_check("muis aanpassen: muisknop komt naast de toets", mouse.InputsOf(entry, "X").SequenceEqual([KeyMouse.MiddleButton, "Space"]) && mouse.InputsOf(entry, "RightClick").SequenceEqual(["V"]));
        (entry, mouse) = New();
        mouse.Assign(entry, "A", "T", "Enter");
        s_check("muis aanpassen: juist de aangeklikte toets vervangen", KeyOf(entry, "A") == "E" && mouse.SlotAt(entry, "T") == "A" && mouse.SlotAt(entry, "Enter") == null);

        // Willekeurig veel wissels: nooit een toets dubbel, en lopen blijft altijd een toets houden.
        var random = new Random(12);
        string bad = null;
        for (int round = 0; round < 200 && bad == null; round++)
        {
            (entry, mouse) = New();
            for (int i = 0; i < 25 && bad == null; i++)
            {
                var slot = GameActions.All[random.Next(GameActions.All.Length)].Slot;
                string[] all = ["T", "Z", "Q", "E", "W", "Enter", "Up", "Number1", "U", "Space", .. KeyMouse.MouseInputs];
                var input = all[random.Next(all.Length)];
                var had = mouse.InputsOf(entry, slot);
                var replace = random.Next(2) == 0 && had.Count > 0 ? had[random.Next(had.Count)] : null;
                var (from, lost) = (mouse.SlotAt(entry, input), !had.Any(x => !KeyMouse.IsMouse(x)));
                var was = GameActions.All.Where(a => mouse.InputsOf(entry, a.Slot).Any(x => !KeyMouse.IsMouse(x))).Select(a => a.Slot).ToList();
                var done = mouse.Assign(entry, slot, input, replace);
                var now = RyujinxInput.KeySlots.SelectMany(s => mouse.InputsOf(entry, s.Key)).ToList();
                // Alleen wie zijn enige toets afstaat aan een actie die er geen had, blijft zonder achter; de pagina zegt dat erbij.
                var empty = was.Where(s => !mouse.InputsOf(entry, s).Any(x => !KeyMouse.IsMouse(x)) && !(s == from && lost)).ToList();
                bad = now.Distinct().Count() != now.Count ? "dubbel" : done && mouse.SlotAt(entry, input) != slot ? "niet gezet" : !mouse.Extra.All(x => KeyMouse.CanExtra(x.Value)) ? "lopen met een tweede toets"
                    : empty.Count > 0 ? "toets kwijt: " + string.Join(",", empty) : null;
                bad = bad == null ? null : $"{bad} ({slot} krijgt {input} voor {replace}, kwam van {from}, had {string.Join("+", had)})";
            }
        }
        s_check("muis aanpassen: 5000 willekeurige wissels, nooit een toets dubbel of zomaar kwijt" + (bad == null ? "" : ": " + bad), bad == null);
    }

    static void MouseHolding()
    {
        var hold = new MouseHold();
        void Step(bool playing, bool escape = false, bool clicked = false, bool down = false) => hold.Step(playing, escape, clicked, down);
        Step(false);
        s_check("muis vast: niet zolang het spel niet vooraan staat", !hold.Held);
        Step(true);
        s_check("muis vast: het spel vooraan, dan vast", hold.Held && hold.Buttons);
        Step(true, escape: true);
        Step(true);
        s_check("muis vast: Alt of Esc maakt los, en dat blijft zo", !hold.Held && !hold.Buttons);
        Step(true, clicked: true, down: true);
        s_check("muis vast: klik pakt hem weer, maar slaat niet", hold.Held && !hold.Buttons);
        Step(true, down: true);
        s_check("muis vast: ook niet zolang die klik duurt", !hold.Buttons);
        Step(true);
        Step(true, clicked: true, down: true);
        s_check("muis vast: de volgende klik slaat wel", hold.Buttons);
        Step(false);
        s_check("muis vast: ander venster of een vraag, meteen los", !hold.Held);
        Step(true);
        s_check("muis vast: terug in het spel, weer vast", hold.Held);

        var counts = new MouseCounts();
        counts.Turn(-120);
        s_check("wiel: een tik omlaag is precies een verder", counts.Wheel == 1);
        counts.Turn(120);
        counts.Turn(120);
        s_check("wiel: omhoog is terug, en de teller mag rond", counts.Wheel == uint.MaxValue);
        counts = new MouseCounts();
        for (int i = 0; i < 7; i++)
            counts.Turn(-30);
        s_check("wiel: kleine stapjes samen een tik", counts.Wheel == 1);
        counts.Turn(30);
        counts.Turn(-90);
        s_check("wiel: van richting wisselen begint opnieuw", counts.Wheel == 1);
        counts.Move(-3, 4);
        s_check("muis: tellers lopen door, ook onder nul", counts.X == uint.MaxValue - 2 && counts.Y == 4);
        s_check("muis: maten van Windows kloppen (24 en 24 bytes)", MouseFeed.RawSizeForTest == 24024);
    }

    static void MouseChoosing()
    {
        var m = Fresh();
        var own = Entry(PadDevice.Keyboard, "Player1");
        own["right_joycon"]["button_a"] = "P";
        Write(Config(73, own));
        s_check("eigen toetsen: het toetsenbord blijft gewoon het toetsenbord", m.KeyboardDevice == PadDevice.Keyboard && !RyujinxInput.HasMouse(m.Now().Entry));
        m.Choose(s_xbox, [s_xbox]);
        s_check("eigen toetsen: ook na een controller niet vanzelf de muis", m.KeyboardDevice == PadDevice.Keyboard);
        m.Choose(PadDevice.KeyboardMouse, []);
        var written = Player(Load(), "Player1");
        s_check("muis gekozen: Ryujinx krijgt WASD op het gewone toetsenbord, zonder ons merkje", (string)written["id"] == "0" && (string)written["backend"] == "WindowKeyboard" && (string)written["left_joycon_stick"]["stick_up"] == "W"
            && !File.ReadAllText(s_global).Contains("_botwcoop"));
        s_check("muis gekozen: de launcher weet het nog", m.Now().Id == KeyMouse.Id && m.KeyboardDevice == PadDevice.KeyboardMouse && new ControlsMemory().MouseOn);
        m.Choose(PadDevice.Keyboard, []);
        s_check("muis weer uit: de eigen toetsen komen precies terug", Same(Player(Load(), "Player1"), own) && !new ControlsMemory().MouseOn);
        m.Choose(PadDevice.KeyboardMouse, []);
        m.Back();
        s_check("« Terug » gaat ook naar de eigen toetsen", Same(Player(Load(), "Player1"), own));

        RyujinxProfiles.RunningForTest = true;
        m.Choose(PadDevice.KeyboardMouse, []);
        s_check("Ryujinx open: de keuze voor de muis wacht", m.Waiting && m.Now().Id == KeyMouse.Id && Same(Player(Load(), "Player1"), own));
        RyujinxProfiles.RunningForTest = false;
        s_check("Ryujinx dicht: alsnog, en nog steeds met muis", m.ApplyWaiting() && m.Now().Id == KeyMouse.Id && (string)Player(Load(), "Player1")["left_joycon_stick"]["stick_up"] == "W");

        m = Fresh();
        Write(Config(73, Entry(PadDevice.Keyboard, "Player1")));
        var before = File.ReadAllText(s_global);
        m.RefreshLaterPads();
        s_check("toetsenbord zonder keuze: er verandert niets vanzelf", !RyujinxInput.HasMouse(m.Now().Entry) && File.ReadAllText(s_global) == before);
        s_check("vraag bij Spelen zonder controller: het toetsenbord met muis staat op plek 3", ControlsWatch.MissingAnswers.Length == 5 && ControlsWatch.MissingAnswers[3].Contains(L.T("toetsenbord en muis", "keyboard and mouse")));
    }

    /// <summary>Een controller tijdens het spelen insteken: Ryujinx wisselt zelf, en dat gaat ook weer uit.</summary>
    static void MouseLater()
    {
        JsonObject Assigned() => (JsonObject)Load()["player_input_assignments"][0];
        string Ids() => string.Join(" ", Assigned()["devices"].AsArray().Select(d => (string)d["id"]));
        bool Swap() => (bool)Assigned()["enable_dynamic_input_swap"];
        void New(bool swap)
        {
            var root = Config(73, Entry(s_xbox, "Player1"));
            root["player_input_assignments"] = new JsonArray(new JsonObject
            {
                ["player_index"] = "Player1", ["enable_dynamic_input_swap"] = swap,
                ["devices"] = new JsonArray(new JsonObject { ["type"] = "Controller", ["id"] = s_xbox.Id, ["profile_name"] = null }),
            });
            Write(root);
        }
        var m = Fresh();
        New(false);
        m.Add(s_ps, [s_xbox, s_ps]);
        m.Choose(PadDevice.KeyboardMouse, []);
        s_check("later een controller: die staan er bij, met wisselen aan", Swap() && Ids() == $"0 {s_xbox.Id} {s_ps.Id}" && m.Now().Others.Count == 0);
        var profile = Path.Combine(s_data, "profiles", "controller", (string)Assigned()["devices"][1]["profile_name"] + ".json");
        s_check("later een controller: met zijn eigen knoppen in een profiel", File.Exists(profile) && (string)Load(profile)["id"] == s_xbox.Id && !File.ReadAllText(profile).Contains("_botwcoop"));
        var before = File.ReadAllText(s_global);
        m.RefreshLaterPads();
        s_check("later een controller: niets veranderd, dan ook niets geschreven", File.ReadAllText(s_global) == before);
        m.Remove(1);
        m.RefreshLaterPads();
        s_check("later een controller: uit de lijst gehaald, dan ook daar weg", Ids() == $"0 {s_xbox.Id}" && Swap());
        m.Choose(s_xbox, [s_xbox]);
        s_check("terug naar de controller: wisselen gaat weer uit", !Swap() && Ids() == s_xbox.Id && !new ControlsMemory().SwapOurs);

        New(true);
        m.Choose(PadDevice.KeyboardMouse, []);
        m.Choose(s_xbox, [s_xbox]);
        s_check("wisselen dat de speler zelf aanzette blijft aan", Swap());

        m = Fresh();
        New(false);
        m.Settings.AutoController = false;
        m.Choose(PadDevice.KeyboardMouse, []);
        s_check("vinkje « vanzelf » uit: dan ook hier niet wisselen", !Swap() && Ids() == "0");
    }

    static void MousePage()
    {
        System.Windows.Forms.WindowsFormsSynchronizationContext.AutoInstall = false;
        var m = Fresh();
        Write(Config(73, Entry(PadDevice.Keyboard, "Player1")));
        using var page = new ControlsPanel(() => m, v => v, System.Drawing.Color.Black, _ => { }, live: false);
        page.Found([]);
        s_check("pagina: zonder muis staat het vinkje uit", !page.MouseCheckedForTest && page.KeyboardTitleForTest == PadDevice.Keyboard.Title);
        page.ToggleMouseForTest();
        s_check("pagina: vinkje aan is toetsenbord en muis", page.MouseCheckedForTest && m.Now().Id == KeyMouse.Id && page.KeyboardTitleForTest == PadDevice.KeyboardMouse.Title && page.KeyboardChosenForTest);
        page.FoldForTest.Set(true, animate: false);
        var panel = page.MouseLayoutForTest;
        s_check("pagina: de getekende indeling klapt uit", panel != null && page.LayoutForTest == null);
        s_check("pagina: elke actie is op de getekende controller aan te wijzen", GameActions.All.All(a => panel.PadHitForTest(a.Slot) == a.Slot));
        panel.PointForTest("ZR");
        s_check("pagina: aanwijzen zegt toets, actie en knop", panel.HintForTest.Contains("O") && panel.HintForTest.Contains("ZR") && panel.HintForTest.Contains(L.T("Muis rechts", "Right mouse")));

        string Key(string slot) => KeyOf(Player(Load(), "Player1"), slot);
        panel.Wait("X");
        panel.Take("Tab");
        s_check("pagina: Tab geweigerd, en hij wacht nog", panel.WaitingForTest && Key("X") == "Space");
        panel.Take("T");
        s_check("pagina: vrije toets is meteen bewaard", !panel.WaitingForTest && Key("X") == "T");
        panel.Wait("R");
        panel.Take("E");
        s_check("pagina: dubbele toets vraagt eerst en verandert nog niets", panel.AskingForTest && Key("R") == "R" && Key("A") == "E");
        panel.Rest();
        s_check("pagina: annuleren laat alles zoals het was", !panel.AskingForTest && Key("R") == "R" && Key("A") == "E");
        panel.Wait("R");
        panel.Take("E");
        panel.SwapForTest();
        s_check("pagina: wisselen", Key("R") == "E" && Key("A") == "R");
        panel.Wait("LeftUp");
        panel.Take(KeyMouse.LeftButton);
        s_check("pagina: lopen met een muisknop kan niet, en hij wacht nog", panel.WaitingForTest && Key("LeftUp") == "W");
        panel.Rest();
        panel.Wait("Y");
        panel.Take(KeyMouse.MiddleButton);
        panel.SwapForTest();
        s_check("pagina: muisknop gewisseld en bewaard", new ControlsMemory().Mouse.Extra[KeyMouse.MiddleButton] == "Y" && new ControlsMemory().Mouse.Extra[KeyMouse.LeftButton] == "RightClick");
        panel.Undo();
        panel.Undo();
        s_check("pagina: ongedaan maken, twee stappen", new ControlsMemory().Mouse.Extra[KeyMouse.LeftButton] == "Y" && Key("R") == "R" && Key("X") == "T");
        panel.Restore();
        s_check("pagina: standaard terugzetten", Key("X") == "Space" && RyujinxInput.SameLayout(m.Now().Entry, KeyMouse.Layout()));
        panel.Undo();
        s_check("pagina: ook dat is ongedaan te maken", Key("X") == "T");

        page.FoldForTest.Set(false, animate: false);
        page.ToggleMouseForTest();
        s_check("pagina: vinkje uit, dan weer de gewone toetsen", !page.MouseCheckedForTest && m.Now().Id == PadDevice.Keyboard.Id && Same(Player(Load(), "Player1"), Entry(PadDevice.Keyboard, "Player1")));
        page.ToggleMouseForTest();
        s_check("pagina: vinkje weer aan, de aangepaste toets is er nog", Key("X") == "T");

        var language = L.En;
        try
        {
            foreach (var english in new[] { false, true })
                foreach (var scale in new[] { 1f, 1.25f, 1.5f })
                {
                    L.Use(english ? "en" : "nl");
                    var mouse = KeyMouse.Default();
                    mouse.Side = true;
                    m.SaveMouse(mouse);
                    using (var g = System.Drawing.Graphics.FromHwnd(IntPtr.Zero))
                        Theme.TestZoom = scale * 96 / g.DpiX;
                    using var drawn = new KeyMousePanel(m, v => (int)Math.Round(v * scale), System.Drawing.Color.Black);
                    var clipped = new List<string>();
                    foreach (var width in new[] { 768, 1000, 1199, 1200, 1251, 1500, 1900 })
                    {
                        drawn.Place(width);
                        clipped.AddRange(drawn.ClippedForTest().Select(t => $"{width}: {t}"));
                    }
                    s_check("pagina: uitleg over de kantelpuzzel", drawn.TiltForTest.StartsWith(english ? "Tilt puzzle" : "Kantelpuzzel"));
                    s_check("pagina: bij elke toets, pijltje, muisknop en knop van de controller staat wat hij doet",
                        m.LayoutOf(PadDevice.KeyboardMouse) is var usual && GameActions.All.All(x => KeyOf(usual, x.Slot) is not { Length: > 0 } key || key == "Unbound" || drawn.KeysForTest.GetValueOrDefault(key) is { Length: > 1 })
                        && new[] { "Left", "Right", "Up", "Down" }.All(k => drawn.KeysForTest.GetValueOrDefault(k) is { Length: > 1 })
                        && drawn.MouseForTest.Values.All(t => t.Length > 1) && PadPicture.Spots.All(p => drawn.PadForTest[p].Length > 1));
                    s_check($"pagina: geen afgekapte tekst ({(english ? "Engels" : "Nederlands")}, {scale:P0}){(clipped.Count == 0 ? "" : ": " + string.Join(" | ", clipped))}", clipped.Count == 0);
                }
        }
        finally
        {
            L.Use(language ? "en" : "nl");
            Theme.TestZoom = 1;
        }
    }

    // Woorden die maar in een van de twee talen bestaan. « is », « in », « of », « met » en zo staan er bewust niet allemaal in.
    static readonly HashSet<string> s_dutch = [.. "de het een en niet geen wordt staat kies klik druk toets toetsen toetsenbord muis wapen wapens schild schilden spelen terug aan uit voor van je met naar bij dan nu ook wel die dit dat zijn hem hij jouw nog zoals ongedaan maken klaar annuleren wisselen standaard terugzetten snelheid boog bogen pijl pijlen kiezen lopen vechten doen gewoon gewone zijknoppen zijknop omkeren springen rennen bukken slaan gooien fluiten kaart spullen kijker verrekijker rondkijken bewegen scrollen vooruit achteruit rechts omhoog omlaag spatie besturing knop knoppen indeling aanpassen toevoegen vernieuwen aangesloten altijd zoeken gekozen gebruiken neem andere houd laat los volgend volgende vijand richten".Split(' ')];
    static readonly HashSet<string> s_english = [.. "the and not no key keys keyboard mouse weapon weapons shield shields play back off for your with to from then now also this that are him it undo done cancel swap default restore speed bow bows arrow arrows choose choosing moving fighting use plain side invert jump run crouch attack throw whistle map items inventory scope look around forward backward right up down space controls button buttons layout change add refresh connected always searching chosen take another hold go next enemy target press click".Split(' ')];

    static IEnumerable<string> Wrong(IEnumerable<string> texts, bool english) => texts.Where(t => t != null)
        .Where(t => System.Text.RegularExpressions.Regex.Matches(t.ToLowerInvariant(), "[a-zé]+").Any(w => (english ? s_dutch : s_english).Contains(w.Value))).Distinct();

    /// <summary>Alles wat een onderdeel zegt of tekent: elke tekst-eigenschap, ook die van zelfgetekende rijen.</summary>
    static IEnumerable<string> TextsOf(System.Windows.Forms.Control c)
    {
        foreach (var p in c.GetType().GetProperties(System.Reflection.BindingFlags.Public | System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)
            .Where(p => p.PropertyType == typeof(string) && p.GetIndexParameters().Length == 0
                && p.Name is "Text" or "AccessibleName" or "AccessibleDescription" or "Title" or "Label" or "Value" or "Name2" or "Note"))
            yield return (string)p.GetValue(c);
        foreach (System.Windows.Forms.Control child in c.Controls)
            foreach (var text in TextsOf(child))
                yield return text;
    }

    /// <summary>In het Engels geen Nederlands en andersom, en overal dezelfde naam.</summary>
    static void MouseWords()
    {
        // Eerst de bron: elk paar teksten van de besturing, dus ook wat alleen soms in beeld komt.
        var source = Path.GetFullPath(Path.Combine(Path.GetDirectoryName(Here())!, "..", "launcher"));
        var pairs = new List<(string Nl, string En)>();
        foreach (var name in new[] { "KeyMouse.cs", "KeyMouseArt.cs", "KeyMousePanel.cs", "MouseFeed.cs", "ControlsWindow.cs", "ControlsWatch.cs", "ControllerScan.cs", "ControlNames.cs", "ButtonsPanel.cs", "PadPicture.cs", "ControlsGuide.cs", "AddController.cs", "MainWindowSize.cs" })
        {
            var text = File.ReadAllText(Path.Combine(source, name));
            const string quoted = "\\$?\"((?:[^\"\\\\]|\\\\.)*)\"";
            foreach (System.Text.RegularExpressions.Match m in System.Text.RegularExpressions.Regex.Matches(text, "L\\.T\\(\\s*" + quoted + "\\s*,\\s*" + quoted))
                pairs.Add((Plain(m.Groups[1].Value), Plain(m.Groups[2].Value)));
        }
        // {…} is code. Tussen « » staat de naam van een knop: die hoort gewoon mee te doen.
        static string Plain(string s) => System.Text.RegularExpressions.Regex.Replace(s.Replace("\\n", " "), "\\{[^{}]*(\\{[^{}]*\\}[^{}]*)*\\}", " ");
        pairs.AddRange(GameActions.All.SelectMany(a => new[] { (a.Nl, a.En), (a.ShortNl, a.ShortEn) }));
        // « Options > Settings > Input » en « Player 1 » zijn van Ryujinx en heten in elke taal zo.
        var dutch = Wrong(pairs.Select(p => p.En), true).ToList();
        var english = Wrong(pairs.Select(p => p.Nl), false).ToList();
        s_check($"talen: {pairs.Count} teksten in de bron, geen Nederlands in het Engels{(dutch.Count == 0 ? "" : ": " + string.Join(" | ", dutch))}", pairs.Count > 150 && dutch.Count == 0);
        s_check($"talen: geen Engels in het Nederlands{(english.Count == 0 ? "" : ": " + string.Join(" | ", english))}", english.Count == 0);

        var before = L.En;
        try
        {
            foreach (var en in new[] { true, false })
            {
                L.Use(en ? "en" : "nl");
                var name = en ? "Keyboard and mouse" : "Toetsenbord en muis";
                var said = new List<string>();
                var m = Fresh();
                Write(Config(73, Entry(s_xbox, "Player1")));
                m = new ControlsModel(s_exe, s_data, m.Settings, said.Add);
                foreach (var device in new[] { PadDevice.Keyboard, PadDevice.KeyboardMouse })
                {
                    m.Choose(s_xbox, [s_xbox]);
                    m.Choose(device, []);
                    using var page = new ControlsPanel(() => m, v => v, System.Drawing.Color.Black, said.Add, live: false);
                    page.Found([s_ps]);
                    page.FoldForTest.Set(true, animate: false);
                    s_check($"naam ({(en ? "Engels" : "Nederlands")}, muis {(device.HasMouse ? "aan" : "uit")}): « {name} » op de pagina, in de lijst en in het logboek",
                        page.KeyboardTitleForTest == name && device.Title == name && said[^1].Contains(name) && said[^1].Contains(en ? "mouse is off" : "muis staat uit") == !device.HasMouse);
                    var texts = TextsOf(page).ToList();
                    if (page.MouseLayoutForTest is { } panel)
                        foreach (var action in GameActions.All)
                        {
                            panel.PointForTest(action.Slot);
                            texts.Add(panel.HintForTest);
                            panel.Wait(action.Slot);
                            texts.Add(panel.HintForTest);
                            foreach (var key in new[] { "Tab", "ControlLeft", "AltLeft", "Escape", "WinLeft", "F5", action.Slot == "A" ? "R" : "E" })
                            {
                                panel.Take(key);
                                texts.Add(panel.HintForTest);
                            }
                            panel.Rest();
                        }
                    texts.AddRange([ControlsWatch.MissingTitle, ControlsWatch.MissingText("Xbox"), .. ControlsWatch.MissingAnswers, ControlsWatch.MouseTitle, ControlsWatch.MouseText, .. ControlsWatch.MouseAnswers, .. said]);
                    // « Left » en « Up » en zo zijn ook namen van knoppen in de code; op het scherm komen ze nooit.
                    var wrong = Wrong(texts, en).ToList();
                    s_check($"talen: {texts.Count(t => !string.IsNullOrEmpty(t))} teksten in beeld, alles {(en ? "Engels" : "Nederlands")}{(wrong.Count == 0 ? "" : ": " + string.Join(" | ", wrong))}", texts.Count > 40 && wrong.Count == 0);
                }
            }
        }
        finally { L.Use(before ? "en" : "nl"); }
    }

    static void MouseLine()
    {
        var lines = Setup.PlayerLines(["host=1", "mouse_port=1234"], new Settings());
        s_check("een oude muispoort gaat uit de instellingen van de mod", !lines.Any(l => l.StartsWith("mouse_port=")) && lines.Contains("host=1"));
    }

    static void MouseLoop()
    {
        using var game = Process.Start(new ProcessStartInfo("ping", "-n 4 127.0.0.1") { CreateNoWindow = true, UseShellExecute = false, RedirectStandardOutput = true });
        var feed = new MouseFeed(KeyMouse.Default(), null);
        var port = feed.Port;
        var open = System.Net.NetworkInformation.IPGlobalProperties.GetIPGlobalProperties().GetActiveTcpListeners().Where(l => l.Port == port).ToList();
        s_check("muis: luistert alleen op deze pc", open.Count == 1 && IPAddress.IsLoopback(open[0].Address));
        var cursor = System.Windows.Forms.Cursor.Clip;
        feed.Start(game);
        using var mod = new TcpClient();
        mod.Connect(IPAddress.Loopback, port);
        mod.ReceiveTimeout = 4000;
        using var reader = new StreamReader(mod.GetStream(), Encoding.ASCII);
        s_check("muis: de mod krijgt een regel, los en zonder knoppen", reader.ReadLine() == "M 0 0 0 0 0 100 50 20 180 0");
        s_check("muis: en daarna steeds opnieuw, ook als er niets gebeurt", reader.ReadLine() == "M 0 0 0 0 0 100 50 20 180 0");
        s_check("muis: zonder spelvenster zit de muis niet vast", System.Windows.Forms.Cursor.Clip == cursor);
        var ended = false;
        try { while (reader.ReadLine() != null) { } ended = true; }
        catch (IOException e) { ended = e.InnerException is SocketException { SocketErrorCode: SocketError.ConnectionReset }; }
        s_check("muis: spel dicht, dan stopt het lezen vanzelf", ended && game.WaitForExit(2000));
    }
}
