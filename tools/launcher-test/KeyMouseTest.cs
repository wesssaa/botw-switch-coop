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
        MouseRenew();
        MouseAnswers();
        KeyMouseHudTest.Run(s_check);
        Sides();
        EscapeTest.Run(s_check);
        MouseHolding();
        FrontClicks();
        MouseChoosing();
        MouseLater();
        MousePage();
        SituationLayouts();
        SituationPage();
        MouseWords();
        MouseLine();
        MouseLoop();
    }

    static string KeyOf(JsonObject entry, string slot) => RyujinxInput.Get(entry, KeyMouse.SlotOf(slot));

    static void MouseLayout()
    {
        var (entry, mouse) = (KeyMouse.Layout(), KeyMouse.Default());
        var inputs = RyujinxInput.KeySlots.Select(s => s.Key).Append(KeyMouse.Bows).Append(KeyMouse.WhistleRun).SelectMany(s => mouse.InputsOf(entry, s)).ToList();
        s_check("muis: geen toets dubbel in de standaard", inputs.Distinct().Count() == inputs.Count);
        s_check("muis: elke actie heeft een toets in Ryujinx zelf, behalve het menu (Tab)", GameActions.All.All(a => a.Slot == "Plus" ? KeyOf(entry, a.Slot) == RyujinxInput.Unbound : KeyOf(entry, a.Slot) is not (null or RyujinxInput.Unbound)) && GameActions.All.Length == 20);
        s_check("muis: geen geweigerde toets in de standaard", inputs.Where(x => !KeyMouse.IsMouse(x)).All(x => KeyMouse.Refused(x) == null));
        s_check("muis: Ctrl, Alt, Esc, Win en F-toetsen geweigerd met uitleg, F zelf niet", new[] { "ControlLeft", "AltRight", "Escape", "WinLeft", "F5", "F12" }.All(x => KeyMouse.Refused(x) != null) && KeyMouse.Refused("F") == null);
        s_check("muis: elke tweede toets kan de launcher lezen", mouse.Extra.Keys.Where(x => !KeyMouse.IsMouse(x)).All(x => ControlNames.VirtualKey(x) > 0));
        s_check("muis: indeling van de knoppen", mouse.SlotAt(entry, KeyMouse.LeftButton) == "Y" && mouse.SlotAt(entry, KeyMouse.RightButton) == "ZR" && mouse.SlotAt(entry, KeyMouse.BackButton) == "L"
            && mouse.SlotAt(entry, KeyMouse.ForwardButton) == "ZL" && mouse.SlotAt(entry, "Number1") == "Left" && mouse.SlotAt(entry, "Number2") == "Up" && mouse.SlotAt(entry, "Number3") == KeyMouse.Bows && mouse.SlotAt(entry, "Number4") == "Right" && mouse.SlotAt(entry, "T") == KeyMouse.WhistleRun
            && mouse.SlotAt(entry, "ShiftLeft") == "B" && mouse.SlotAt(entry, "G") == "Down");

        s_check("menu: alleen Tab, I is vrij, en Tab staat nooit in Ryujinx", mouse.InputsOf(entry, "Plus").SequenceEqual(["Tab"]) && mouse.SlotAt(entry, "I") == null && RyujinxInput.KeySlots.All(s => KeyOf(entry, s.Key) != "Tab"));

        mouse.Side = true;
        (mouse.Speed, mouse.Aim, mouse.Invert) = (140, 30, true);
        s_check("muis: heen en terug door besturing.json", Same(KeyMouse.From((JsonObject)JsonNode.Parse(mouse.ToJson().ToJsonString())).ToJson(), mouse.ToJson()));
        var odd = KeyMouse.From(new JsonObject { ["snelheid"] = 99999, ["boog"] = "x", ["knoppen"] = new JsonObject { ["MuisLinks"] = "A", ["MuisRaar"] = "B", ["F5"] = "X", ["Enter"] = "bestaat niet", ["Up"] = 5 } });
        s_check("muis: onzin in besturing.json valt weg", odd.Speed == KeyMouse.MaxSpeed && odd.Aim == 50 && odd.Extra.Count == 1 && odd.Extra[KeyMouse.LeftButton] == "A");
        s_check("muis: niets bewaard, dan de standaard", Same(KeyMouse.From(null).ToJson(), KeyMouse.Default().ToJson()));

        // De mod leest precies dit (test_mouse_rules.cpp leest dezelfde vorm).
        s_check("muis: de regel voor de mod", KeyMouse.Default().Line(5, uint.MaxValue, 2, 0x208, true) == "M 5 4294967295 2 208 1 100 65 20 180 0\n");
        s_check("muis: knoppen worden de bits van de Switch", KeyMouse.Default().Bits(x => x is KeyMouse.LeftButton or KeyMouse.RightButton or "Down") == (1 << 3 | 1 << 9 | 1 << 15 | 0x40000 | 0x80000) && KeyMouse.Bit("LeftUp") == 0);
        s_check("muis: elke muisknop geeft ook zichzelf door", KeyMouse.MouseInputs.Select(b => KeyMouse.Default().Bits(x => x == b)).SequenceEqual([0x40000u | 1 << 3, 0x80000u | 1 << 9, 0x100000u | 1 << 5, 0x200000u | 1 << 6, 0x400000u | 1 << 8]));
        var bare = KeyMouse.From(new JsonObject { ["knoppen"] = new JsonObject { ["MuisLinks"] = "A" }, ["versie"] = KeyMouse.Newest });
        s_check("muis: ook met een andere of geen knop van het spel erop", bare.Bits(x => x == KeyMouse.LeftButton) == (0x40000 | 1) && bare.Bits(x => x == KeyMouse.RightButton) == 0x80000 && bare.Bits(_ => false) == 0);
        s_check("muis: bogen kiezen en whistle sprinten zijn 0x10000 en 0x20000", KeyMouse.Default().Bits(x => x is "Number3" or "T") == 0x30000
            && KeyMouse.Default().Line(0, 0, 0, 0x30000, true).StartsWith("M 0 0 0 30000 1 "));
    }

    static void MouseAssign()
    {
        (JsonObject, KeyMouse) New() => (KeyMouse.Layout(), KeyMouse.Default());
        var (entry, mouse) = New();
        s_check("muis aanpassen: vrije toets", mouse.Assign(entry, "X", "H") && KeyOf(entry, "X") == "H" && mouse.SlotAt(entry, "Space") == null);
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
        mouse.Assign(entry, "A", "H", "Enter");
        s_check("muis aanpassen: juist de aangeklikte toets vervangen", KeyOf(entry, "A") == "E" && mouse.SlotAt(entry, "H") == "A" && mouse.SlotAt(entry, "Enter") == null);

        (entry, mouse) = New();
        s_check("muis aanpassen: Tab gaat nooit naar Ryujinx, ook niet als enige toets", mouse.Assign(entry, "X", "Tab") && KeyOf(entry, "X") == RyujinxInput.Unbound && mouse.InputsOf(entry, "X").SequenceEqual(["Tab"]));
        (entry, mouse) = New();
        s_check("muis aanpassen: lopen kan niet met Tab, ook niet door ruilen", !mouse.Assign(entry, "LeftUp", "Tab") && !mouse.Assign(entry, "Plus", "W", "Tab") && KeyOf(entry, "LeftUp") == "W" && mouse.SlotAt(entry, "Tab") == "Plus");
        (entry, mouse) = New();
        s_check("muis aanpassen: whistle sprinten op een andere toets, nooit in Ryujinx", mouse.Assign(entry, KeyMouse.WhistleRun, "H") && mouse.SlotAt(entry, "H") == KeyMouse.WhistleRun && mouse.SlotAt(entry, "T") == null && Same(entry, KeyMouse.Layout()));
        (entry, mouse) = New();
        s_check("muis aanpassen: bogen en wapens ruilen", mouse.Assign(entry, KeyMouse.Bows, "Number4") && mouse.SlotAt(entry, "Number4") == KeyMouse.Bows && KeyOf(entry, "Right") == "Number3");
        s_check("muis aanpassen: en weer terug", mouse.Assign(entry, "Right", "Number4") && KeyOf(entry, "Right") == "Number4" && mouse.Extra["Number3"] == KeyMouse.Bows && Same(entry, KeyMouse.Layout()));
        s_check("muis aanpassen: whistle sprinten kan ook met een muisknop", mouse.Assign(entry, KeyMouse.WhistleRun, KeyMouse.ForwardButton) && mouse.InputsOf(entry, KeyMouse.WhistleRun).SequenceEqual([KeyMouse.ForwardButton, "T"]));

        // Willekeurig veel wissels: nooit een toets dubbel, en lopen blijft altijd een toets houden.
        var random = new Random(12);
        string bad = null;
        for (int round = 0; round < 200 && bad == null; round++)
        {
            (entry, mouse) = New();
            for (int i = 0; i < 25 && bad == null; i++)
            {
                var slot = GameActions.Keys[random.Next(GameActions.Keys.Length)].Slot;
                string[] all = ["H", "Number3", "T", "Z", "Q", "E", "W", "Enter", "Up", "Number1", "U", "Space", .. KeyMouse.MouseInputs];
                var input = all[random.Next(all.Length)];
                var had = mouse.InputsOf(entry, slot);
                var replace = random.Next(2) == 0 && had.Count > 0 ? had[random.Next(had.Count)] : null;
                var (from, lost) = (mouse.SlotAt(entry, input), !had.Any(x => !KeyMouse.IsMouse(x)));
                var was = GameActions.Keys.Where(a => mouse.InputsOf(entry, a.Slot).Any(x => !KeyMouse.IsMouse(x))).Select(a => a.Slot).ToList();
                var done = mouse.Assign(entry, slot, input, replace);
                var now = RyujinxInput.KeySlots.Select(s => s.Key).Append(KeyMouse.Bows).Append(KeyMouse.WhistleRun).SelectMany(s => mouse.InputsOf(entry, s)).ToList();
                // Alleen wie zijn enige toets afstaat aan een actie die er geen had, blijft zonder achter; de pagina zegt dat erbij.
                var empty = was.Where(s => !mouse.InputsOf(entry, s).Any(x => !KeyMouse.IsMouse(x)) && !(s == from && lost)).ToList();
                bad = now.Distinct().Count() != now.Count ? "dubbel" : done && mouse.SlotAt(entry, input) != slot ? "niet gezet" : !mouse.Extra.All(x => KeyMouse.CanExtra(x.Value)) ? "lopen met een tweede toets"
                    : empty.Count > 0 ? "toets kwijt: " + string.Join(",", empty) : null;
                bad = bad == null ? null : $"{bad} ({slot} krijgt {input} voor {replace}, kwam van {from}, had {string.Join("+", had)})";
            }
        }
        s_check("muis aanpassen: 5000 willekeurige wissels, nooit een toets dubbel of zomaar kwijt" + (bad == null ? "" : ": " + bad), bad == null);
    }

    /// <summary>Van V1.2 naar V1.3: wie niets veranderde krijgt de nieuwe toetsen, een eigen keuze blijft precies staan.</summary>
    static void MouseRenew()
    {
        static JsonObject V12(Action<JsonObject> change = null)
        {
            // Zo schreef V1.2 het op.
            var o = (JsonObject)JsonNode.Parse("""{"knoppen":{"MuisLinks":"Y","MuisRechts":"ZR","MuisMidden":"RightClick","MuisAchter":"ZL","MuisVoor":"L","Enter":"A","Up":"Up","Down":"Down","Left":"Left","Right":"Right"},"zijknoppen":null,"omkeren":false,"snelheid":100,"boog":50,"dode-zone":20,"nadraaien-ms":180}""");
            change?.Invoke(o);
            return o;
        }
        static JsonObject OldKeys(string slot = null, string key = null)
        {
            var entry = Put(KeyMouse.Layout(), "Plus", "I");
            RyujinxInput.Set(entry, KeyMouse.SlotOf("Right"), "Number3");
            if (slot != null)
                RyujinxInput.Set(entry, KeyMouse.SlotOf(slot), key);
            return entry;
        }
        static JsonObject Put(JsonObject entry, string slot, string key) { RyujinxInput.Set(entry, KeyMouse.SlotOf(slot), key); return entry; }
        static JsonObject NoI(JsonObject entry) => Put(entry, "Plus", RyujinxInput.Unbound);
        static bool New(JsonObject layout, KeyMouse m) => RyujinxInput.SameLayout(layout, KeyMouse.Layout()) && KeyMouse.Default().Extra.All(x => m.Extra.GetValueOrDefault(x.Key) == x.Value) && m.Extra.Count == KeyMouse.Default().Extra.Count;

        var (layout, mouse) = KeyMouse.Renew(OldKeys(), V12());
        s_check("overgang: alles nog standaard, dan de nieuwe toetsen en boog 65", New(layout, mouse) && mouse.Aim == 65 && mouse.Version == KeyMouse.Newest);
        (layout, mouse) = KeyMouse.Renew(OldKeys(), null);
        s_check("overgang: nooit iets bewaard, ook", New(layout, mouse) && mouse.Aim == 65);
        (layout, mouse) = KeyMouse.Renew(OldKeys(), V12(o => o["boog"] = 71));
        s_check("overgang: boog zelf op 71 blijft 71, toetsen wel nieuw", New(layout, mouse) && mouse.Aim == 71);
        foreach (var (name, value) in new (string, JsonNode)[] { ("snelheid", 140), ("omkeren", true), ("zijknoppen", true) })
        {
            (layout, mouse) = KeyMouse.Renew(OldKeys(), V12(o => o[name] = value.DeepClone()));
            s_check($"overgang: eigen {name} blijft, en dan blijft de boog ook 50", New(layout, mouse) && mouse.Aim == 50 && JsonNode.DeepEquals(mouse.ToJson()[name], value));
        }
        (layout, mouse) = KeyMouse.Renew(OldKeys("X", "T"), V12());
        s_check("overgang: een eigen toets, dan verandert er geen een en komen de nieuwe op vrije toetsen; alleen het menu gaat naar Tab", RyujinxInput.SameLayout(layout, NoI(OldKeys("X", "T"))) && mouse.Aim == 50
            && mouse.Extra["Number4"] == KeyMouse.Bows && mouse.Extra["X"] == KeyMouse.WhistleRun && mouse.Extra.Count == 13 && mouse.Extra["Tab"] == "Plus" && mouse.SlotAt(layout, "Number3") == "Right");
        (layout, mouse) = KeyMouse.Renew(OldKeys(), V12(o => o["knoppen"]["MuisLinks"] = "A"));
        s_check("overgang: een eigen muisknop, idem", RyujinxInput.SameLayout(layout, NoI(OldKeys())) && mouse.Extra[KeyMouse.LeftButton] == "A" && mouse.SlotAt(layout, "Number4") == KeyMouse.Bows && mouse.SlotAt(layout, "T") == KeyMouse.WhistleRun);
        var again = KeyMouse.Renew(layout, mouse.ToJson());
        s_check("overgang: daarna nooit meer", Same(again.Mouse.ToJson(), mouse.ToJson()) && ReferenceEquals(again.Layout, layout));

        // Van de proefversies met bogen (2) en met I en Tab (3) naar alleen Tab.
        (JsonObject Layout, KeyMouse Mouse) Later(int version, string menu, Action<JsonObject> change = null)
        {
            var o = KeyMouse.Default().ToJson();
            o["versie"] = version;
            if (version == 2)
                ((JsonObject)o["knoppen"]).Remove("Tab");
            change?.Invoke(o);
            return KeyMouse.Renew(Put(KeyMouse.Layout(), "Plus", menu), o);
        }
        KeyMouse Second(Action<JsonObject> change = null) => Later(2, "I", change).Mouse;
        foreach (var version in new[] { 2, 3 })
        {
            (layout, mouse) = Later(version, "I");
            s_check($"overgang naar Tab: van versie {version}, I weg en Tab erbij", New(layout, mouse) && mouse.Version == KeyMouse.Newest && mouse.InputsOf(layout, "Plus").SequenceEqual(["Tab"]) && mouse.SlotAt(layout, "I") == null);
        }
        (layout, mouse) = Later(2, "P");
        s_check("overgang naar Tab: zelf een andere toets, dan komt Tab er niet bij", mouse.InputsOf(layout, "Plus").SequenceEqual(["P"]) && mouse.Version == KeyMouse.Newest);
        (layout, mouse) = KeyMouse.Renew(OldKeys("Plus", "P"), V12());
        s_check("overgang naar Tab: ook niet van V1.2", mouse.InputsOf(layout, "Plus").SequenceEqual(["P"]));
        (layout, mouse) = Later(3, "I", o => ((JsonObject)o["knoppen"]).Remove("Tab"));
        s_check("overgang naar Tab: in de proef zelf Tab weggehaald, dan blijft I", mouse.InputsOf(layout, "Plus").SequenceEqual(["I"]));
        (layout, mouse) = Later(2, "I", o => o["knoppen"]["Tab"] = "X");
        s_check("overgang naar Tab: Tab al voor iets anders, dan blijft I", mouse.InputsOf(layout, "Plus").SequenceEqual(["I"]) && mouse.Extra["Tab"] == "X");
        (layout, mouse) = Later(2, "I", o => o["knoppen"][KeyMouse.ForwardButton] = "Plus");
        s_check("overgang naar Tab: menu ook op een muisknop, dan blijft alles", mouse.InputsOf(layout, "Plus").Contains("I") && !mouse.Extra.ContainsKey("Tab"));
        (layout, mouse) = (KeyMouse.Layout(), KeyMouse.Default());
        s_check("menu: I weer zelf kiezen kan gewoon", mouse.Assign(layout, "Plus", "I") && KeyOf(layout, "Plus") == "I" && !KeyMouse.Renew(layout, mouse.ToJson()).Mouse.InputsOf(layout, "Plus").Except(mouse.InputsOf(layout, "Plus")).Any());
        s_check("overgang naar Tab: alleen Tab erbij, boog 71 en 50 blijven", Second(o => o["boog"] = 71) is { Aim: 71, Version: KeyMouse.Newest } t && t.Extra["Tab"] == "Plus" && t.Extra.Count == KeyMouse.Default().Extra.Count && Second(o => o["boog"] = 50).Aim == 50);
        s_check("overgang naar Tab: wie zelf een tweede toets voor het menu heeft houdt die", Second(o => o["knoppen"]["H"] = "Plus") is var h && !h.Extra.ContainsKey("Tab") && h.Extra["H"] == "Plus");
        s_check("overgang naar Tab: haal je Tab weg, dan blijft hij weg", Second() is var gone && gone.Extra.Remove("Tab") && !KeyMouse.Renew(KeyMouse.Layout(), gone.ToJson()).Mouse.Extra.ContainsKey("Tab"));

        // Zijknoppen omgewisseld: V1.2 (1) en de proefversies (2 tot en met 4) schreven ze altijd op.
        static (string Back, string Front) Sides(KeyMouse k) => (k.Extra.GetValueOrDefault(KeyMouse.BackButton), k.Extra.GetValueOrDefault(KeyMouse.ForwardButton));
        static JsonObject Four(Action<JsonObject> change = null)
        {
            var o = KeyMouse.Default().ToJson();
            o["versie"] = 4;
            (o["knoppen"][KeyMouse.BackButton], o["knoppen"][KeyMouse.ForwardButton]) = ("ZL", "L");
            change?.Invoke(o);
            return o;
        }
        s_check("zijknoppen: nieuw is voor schild, achter rune", Sides(KeyMouse.Default()) == ("L", "ZL"));
        foreach (var (name, saved) in new[] { ("V1.2", V12()), ("V1.2 met een eigen snelheid", V12(o => o["snelheid"] = 140)), ("V1.2 met een eigen muisknop", V12(o => o["knoppen"]["MuisLinks"] = "A")), ("V1.3-proef", Four()), ("niets bewaard", null) })
            s_check($"zijknoppen: oude standaard gaat om ({name})", Sides(KeyMouse.Renew(OldKeys(), saved).Mouse) == ("L", "ZL"));
        s_check("zijknoppen: een zelf veranderd, dan blijven ze allebei", Sides(KeyMouse.Renew(OldKeys(), V12(o => o["knoppen"]["MuisVoor"] = "R")).Mouse) == ("ZL", "R") && Sides(KeyMouse.Renew(KeyMouse.Layout(), Four(o => o["knoppen"]["MuisAchter"] = "X")).Mouse) == ("X", "L")
            && Sides(KeyMouse.Renew(KeyMouse.Layout(), Four(o => ((JsonObject)o["knoppen"]).Remove("MuisVoor"))).Mouse) == ("ZL", null));
        (layout, mouse) = (KeyMouse.Layout(), KeyMouse.Default());
        (mouse.Extra[KeyMouse.BackButton], mouse.Extra[KeyMouse.ForwardButton]) = ("ZL", "L");
        s_check("zijknoppen: daarna zelf terug naar de oude kan en blijft", Sides(KeyMouse.Renew(layout, mouse.ToJson()).Mouse) == ("ZL", "L"));
        var ride = KeyMouse.Renew(KeyMouse.Layout(), Four(o => o["situaties"] = new JsonObject { ["motor"] = new JsonObject { ["MuisVoor"] = "X" }, ["paard"] = new JsonObject { ["Z"] = "A" } })).Mouse;
        string There(Situation s, string input) => ride.Under(KeyMouse.Layout(), s) is var (e, k) ? k.SlotAt(e, input) : null;
        s_check("zijknoppen: in een situatie zelf veranderd, dan blijft die situatie", There(Situation.Motor, KeyMouse.ForwardButton) == "X" && There(Situation.Motor, KeyMouse.BackButton) == "ZL" && There(Situation.Horse, KeyMouse.ForwardButton) == "ZL" && There(Situation.Horse, KeyMouse.BackButton) == "L" && Sides(ride) == ("L", "ZL"));
        s_check("zijknoppen: van versie 4 blijft een zelf gekozen I gewoon staan", KeyMouse.Renew(Put(KeyMouse.Layout(), "Plus", "I"), Four(o => ((JsonObject)o["knoppen"]).Remove("Tab"))) is var (kept, k4) && k4.InputsOf(kept, "Plus").SequenceEqual(["I"]) && Sides(k4) == ("L", "ZL"));

        // En in het echt, met besturing.json en Config.json.
        var m = Fresh();
        void Start(JsonObject keys, JsonObject saved)
        {
            m = Fresh();
            Write(Config(73, Entry(PadDevice.Keyboard, "Player1")));
            m.Choose(PadDevice.KeyboardMouse, []);
            m.SaveLayout(PadDevice.KeyboardMouse, keys);
            var file = Path.Combine(Settings.WorkDir, "besturing.json");
            var root = Load(file);
            root["muis"] = saved;
            File.WriteAllText(file, root.ToJsonString());
        }
        Start(OldKeys(), V12(o => o["boog"] = 71));
        RyujinxProfiles.RunningForTest = true;
        var before = File.ReadAllText(s_global);
        m.RefreshLaterPads();
        s_check("overgang: niet zolang Ryujinx open is, en zolang werkt alles als eerst", File.ReadAllText(s_global) == before && !m.Waiting && new ControlsMemory().Mouse is { Version: 1, Aim: 71 } old && !old.Extra.ContainsValue(KeyMouse.Bows));
        RyujinxProfiles.RunningForTest = false;
        m.RefreshLaterPads();
        s_check("overgang: voor het spelen, in Ryujinx en in de launcher samen", KeyOf(Player(Load(), "Player1"), "Right") == "Number4" && new ControlsMemory().Mouse is { Version: KeyMouse.Newest, Aim: 71 } now && now.Extra["Number3"] == KeyMouse.Bows);
        before = File.ReadAllText(s_global);
        m.RefreshLaterPads();
        s_check("overgang: de volgende keer verandert er niets", File.ReadAllText(s_global) == before);
        Start(OldKeys("R", "Z"), V12(o => o["boog"] = 33));
        using (new KeyMousePanel(m, v => v, System.Drawing.Color.Black)) { }
        s_check("overgang: ook bij het openen van de pagina, en eigen toetsen blijven", KeyOf(Player(Load(), "Player1"), "R") == "Z" && KeyOf(Player(Load(), "Player1"), "Right") == "Number3" && new ControlsMemory().Mouse is { Aim: 33 } own && own.Extra["Number4"] == KeyMouse.Bows);
        Start(OldKeys(), null);
        s_check("overgang: niets over de muis bewaard, dan eerst de toetsen van V1.2", !new ControlsMemory().Mouse.Extra.ContainsValue(KeyMouse.Bows));
        m.Choose(PadDevice.Keyboard, []);
        m.RenewMouse();
        m.Choose(PadDevice.KeyboardMouse, []);
        s_check("overgang: ook als je nu iets anders gebruikt", KeyOf(Player(Load(), "Player1"), "Right") == "Number4" && new ControlsMemory().Mouse.Extra["Number3"] == KeyMouse.Bows);
        // « Terug » naar een oude indeling: nooit twee dingen op een toets.
        m.Apply(WithTag(OldKeys()), true);
        s_check("« Terug » naar een oude indeling: bogen neemt dan een andere toets", new ControlsMemory().Mouse is var back && back.SlotAt(KeyMouse.Layout(), "Number3") == null && back.Extra.ContainsValue(KeyMouse.Bows));
    }

    static JsonObject WithTag(JsonObject entry) { entry[KeyMouse.Tag] = true; return entry; }

    /// <summary>Regel K en de namen van de knoppen voor ja en nee.</summary>
    static void MouseAnswers()
    {
        var before = L.En;
        try
        {
            L.Use("nl");
            var (entry, mouse) = (KeyMouse.Layout(), KeyMouse.Default());
            s_check("ja en nee: regel K", mouse.HoldLine(entry, true) == "K C V\n");
            mouse.Assign(entry, "LeftClick", "Space");
            s_check("ja en nee: volgt de eigen toetsen", mouse.HoldLine(entry, true) == "K Spatie V\n");
            RyujinxInput.Set(entry, KeyMouse.SlotOf("RightClick"), RyujinxInput.Unbound);
            s_check("ja en nee: zonder toets de muisknop", mouse.HoldLine(entry, true) == "K Spatie Muiswiel\n");
            mouse.Extra.Remove(KeyMouse.MiddleButton);
            s_check("ja en nee: niets, dan een streepje", mouse.HoldLine(entry, true) == "K Spatie -\n");
            var names = new List<string>();
            foreach (var en in new[] { false, true })
            {
                L.Use(en ? "en" : "nl");
                for (int code = 1; code < 0x160; code++)
                    if (ControlNames.FromMessage(0, code << 16, true) is { } key)
                        names.AddRange([KeyMouse.Plain(key, true), KeyMouse.Plain(key, false)]);
                names.AddRange(KeyMouse.MouseInputs.Select(x => KeyMouse.Plain(x, true)));
            }
            var bad = names.Where(n => n.Length is 0 or > 12 || n is "-" or "?" || n.Any(c => c is <= ' ' or > '~')).Distinct().ToList();
            s_check($"ja en nee: elke toets past in 12 gewone tekens ({names.Count}){(bad.Count == 0 ? "" : ": " + string.Join(" ", bad))}", names.Count > 300 && bad.Count == 0);
        }
        finally { L.Use(before ? "en" : "nl"); }
    }

    static void FrontClicks()
    {
        const int Tick = 10;
        // Een kort verhaal per geval: (vooraan, speelt, knop in, op het spelbeeld)
        static int[] Grabs(params (bool Front, bool Playing, bool Down, bool On)[] story)
        {
            var click = new FrontClick();
            return story.Select((s, i) => click.Step(s.Front, s.Playing, s.Down, () => s.On, i * Tick) ? i : -1).Where(i => i >= 0).ToArray();
        }
        s_check("klik naar voren: pakt de muis zodra het spel vooraan staat, een keer", Grabs((false, false, false, true), (false, false, true, true), (true, true, true, true), (true, true, true, true), (true, true, false, true)).SequenceEqual([2]));
        s_check("klik naar voren: ook als het venster er al staat voor we keken", Grabs((false, false, false, true), (true, true, true, true), (true, true, true, true)).SequenceEqual([1]));
        s_check("klik naar voren: ook als het spel pas even later luistert, en de knop dan al los is", Grabs((false, false, true, true), (true, false, true, true), (true, false, false, true), (true, true, false, true)).SequenceEqual([3]));
        s_check("klik naar voren: titelbalk of een ander venster telt niet", Grabs((false, false, true, false), (true, true, true, false), (true, true, false, false)).Length == 0);
        s_check("klik naar voren: Alt+Tab zonder klik pakt niets", Grabs((false, false, false, true), (true, true, false, true)).Length == 0);
        s_check("klik naar voren: met de knop ergens anders ingedrukt en erheen gesleept telt niet", Grabs((false, false, true, false), (false, false, true, true), (true, true, true, true)).Length == 0);
        s_check("klik naar voren: daarna een klik ergens anders telt niet meer", Grabs((false, false, true, true), (false, false, false, true), (false, false, true, false), (true, true, false, true)).Length == 0);
        s_check("klik naar voren: staat het spel al vooraan, dan doet de gewone weg het", Grabs((true, true, false, true), (true, true, true, true)).Length == 0);
        var late = new FrontClick();
        late.Step(false, false, true, () => true, 0);
        s_check("klik naar voren: kwam het spel niet, dan vergeten", !late.Step(true, true, false, () => true, 1500));

        // Samen met het vasthouden: los door Alt, ander venster, dan een klik op het spel. Vast, en geen knop voor Link.
        var (hold, click) = (new MouseHold(), new FrontClick());
        void Step(bool front, bool escape, bool button, long now) => hold.Step(front, escape, click.Step(front, front, button, () => true, now), false);
        Step(true, true, false, 0);
        Step(false, false, false, 10);
        Step(false, false, true, 20);
        s_check("klik naar voren: nog niet vast zolang het spel niet vooraan staat", !hold.Held);
        Step(true, false, true, 30);
        s_check("klik naar voren: de eerste klik pakt de muis", hold.Held);
        hold.Step(true, true, false, false);
        hold.Step(true, false, true, false);   // Tab telt als pakken (MouseFeed._menu), zonder muisknop
        s_check("muis los en dan Tab: weer vast, en de volgende klik slaat", hold.Held && hold.Buttons);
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
        Step(true, escape: true);
        Step(true);
        Step(true, clicked: true);
        s_check("muis vast: ook een heel korte klik, al los voor we keken, pakt hem weer", hold.Held);
        Step(true, escape: true);
        Step(true, clicked: true, down: true);
        Step(true, clicked: true, down: true);
        s_check("muis vast: een tweede knop tijdens die klik slaat ook niet", !hold.Buttons);
        Step(true);
        Step(false);
        s_check("muis vast: ander venster of een vraag, meteen los", !hold.Held);
        Step(true);
        s_check("muis vast: terug in het spel, weer vast", hold.Held);

        Step(false, down: true);
        Step(true, down: true);
        s_check("muis vast: terug in het spel met een klik op het venster, ook dan geen slag", hold.Held && !hold.Buttons);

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
        panel.Take("ControlLeft");
        s_check("pagina: Ctrl geweigerd, en hij wacht nog", panel.WaitingForTest && Key("X") == "Space");
        panel.Take("H");
        s_check("pagina: vrije toets is meteen bewaard", !panel.WaitingForTest && Key("X") == "H");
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
        s_check("pagina: ongedaan maken, twee stappen", new ControlsMemory().Mouse.Extra[KeyMouse.LeftButton] == "Y" && Key("R") == "R" && Key("X") == "H");
        panel.Restore();
        s_check("pagina: standaard terugzetten", Key("X") == "Space" && RyujinxInput.SameLayout(m.Now().Entry, KeyMouse.Layout()));
        panel.Undo();
        s_check("pagina: ook dat is ongedaan te maken", Key("X") == "H");

        s_check("pagina: het overzicht staat standaard aan, rechtsboven", new ControlsMemory().MouseHud == new KeyMouseHudPlace() && panel.CornerChosenForTest(1));
        panel.CornerForTest(2);
        s_check("pagina: hoek kiezen", new ControlsMemory().MouseHud is { On: true, X: 0, Y: 1000 } && panel.CornerChosenForTest(2) && !panel.CornerChosenForTest(1));
        s_check("pagina: de sneltoets staat erbij, ook boven het toetsenbord", m.MouseHudKey == "F7" && panel.HotkeyForTest.StartsWith("F7 "));
        s_check("pagina: terug naar de standaardplek", panel.UsualPlaceForTest() && new ControlsMemory().MouseHud == new KeyMouseHudPlace());
        panel.CornerForTest(2);
        panel.HudForTest(false);
        s_check("pagina: overzicht uit, de plek blijft onthouden", new ControlsMemory().MouseHud is { On: false, X: 0, Y: 1000 });
        page.FoldForTest.Set(false, animate: false);
        page.ToggleMouseForTest();
        s_check("pagina: vinkje uit, dan weer de gewone toetsen", !page.MouseCheckedForTest && m.Now().Id == PadDevice.Keyboard.Id && Same(Player(Load(), "Player1"), Entry(PadDevice.Keyboard, "Player1")));
        page.ToggleMouseForTest();
        s_check("pagina: vinkje weer aan, de aangepaste toets is er nog", Key("X") == "H");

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
                    var (clipped, arrows) = (new List<string>(), new List<string>());
                    foreach (var width in new[] { 768, 1000, 1199, 1200, 1251, 1500, 1900 })
                    {
                        drawn.Place(width);
                        clipped.AddRange(drawn.ClippedForTest().Select(t => $"{width}: {t}"));
                        arrows.AddRange(drawn.BadArrowsForTest().Select(t => $"{width}: {t}"));
                    }
                    s_check($"pagina: Q en F grijs met een pijl naar hun zijknop, nergens overheen{string.Concat(arrows.Distinct().Take(6).Select(t => " | " + t))}", arrows.Count == 0 && drawn.GreyForTest.Order().SequenceEqual(["F", "Q"]) && drawn.LinksForTest[KeyMouse.BackButton] == "F" && drawn.LinksForTest[KeyMouse.ForwardButton] == "Q");
                    s_check("pagina: de toetsen in het menu", drawn.InMenuForTest == (english ? "In the menu: F / side back and R / side front = other tab, left-click or E = select, right-click or " : "In het menu: F / zij achter en R / zij voor = ander tabblad, links klikken of E = kiezen, rechts klikken of ") + GameActions.NameOf("ShiftLeft", true) + (english ? " = back." : " = terug."));
                    s_check("pagina: bij ja en nee staan de eigen toetsen", drawn.AnswerForTest.Contains(english ? "yes = C, no = V" : "ja = C, nee = V"));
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

    /// <summary>Weten we of de muis zijknoppen heeft, en welke pijlen horen daarbij?</summary>
    static void Sides()
    {
        var (file, reported) = (Path.Combine(Settings.WorkDir, "besturing.json"), SideButtons.Reported);
        File.Delete(file);
        try
        {
            void Says(bool? value) { SideButtons.Reported = () => value; SideButtons.ForgetForTest(); }
            var mouse = KeyMouse.Default();
            Says(true);
            s_check("zijknoppen: de muis zegt dat hij ze heeft", SideButtons.Shown(mouse));
            Says(null);
            s_check("zijknoppen: niet te zien, dan niet tonen", !SideButtons.Shown(mouse));
            Says(false);
            s_check("zijknoppen: de muis zegt van niet", !SideButtons.Shown(mouse) && !new ControlsMemory().SideSeen);
            s_check("zijknoppen: een druk is het bewijs, ook als de muis iets anders zegt", SideButtons.Press() && SideButtons.Shown(mouse) && !SideButtons.Press());
            Says(false);
            s_check("zijknoppen: en dat blijft onthouden", SideButtons.Shown(mouse) && new ControlsMemory().SideSeen);
            mouse.Side = false;
            s_check("zijknoppen: zelf Gewone muis gekozen, dan blijft het zo", !SideButtons.Shown(mouse) && mouse.Side == false && new ControlsMemory().MouseSaved == null);
        }
        finally
        {
            File.Delete(file);
            SideButtons.Reported = reported;
            SideButtons.ForgetForTest();
        }
        var (entry, own) = (KeyMouse.Layout(), KeyMouse.Default());
        own.Assign(entry, "Up", KeyMouse.BackButton);
        own.Assign(entry, "A", KeyMouse.ForwardButton);
        var links = SideLink.Find(own, entry, true, _ => true);
        s_check("zijknoppen: de pijl volgt de eigen indeling", links.Count == 2 && links.Find(l => l.Button == KeyMouse.BackButton)?.Key == "Number2" && links.Find(l => l.Button == KeyMouse.ForwardButton)?.Key == "E" && links[0].Lane != links[1].Lane
            && !SideLink.Also(own, entry, true, "Q") && SideLink.Also(own, entry, true, "E") && !SideLink.Also(own, entry, false, "E") && SideLink.Find(own, entry, false, _ => true).Count == 0);
    }

    // Woorden die maar in een van de twee talen bestaan. « is », « in », « of », « met » en zo staan er bewust niet allemaal in.
    static readonly HashSet<string> s_dutch = [.. "de het een en niet geen wordt staat kies klik druk toets toetsen toetsenbord muis wapen wapens schild schilden spelen terug aan uit voor van je met naar bij dan nu ook wel die dit dat zijn hem hij jouw nog zoals ongedaan maken klaar annuleren wisselen standaard terugzetten snelheid boog bogen pijl pijlen kiezen lopen vechten doen gewoon gewone zijknoppen zijknop omkeren springen rennen bukken slaan gooien fluiten kaart spullen kijker verrekijker rondkijken bewegen scrollen vooruit achteruit rechts omhoog omlaag spatie besturing knop knoppen indeling aanpassen toevoegen vernieuwen aangesloten altijd zoeken gekozen gebruiken neem andere houd laat los volgend volgende vijand richten".Split(' ')];
    static readonly HashSet<string> s_english = [.. "the and not no key keys keyboard mouse weapon weapons shield shields play back off for your with to from then now also this that are him it undo done cancel swap default restore speed bow bows arrow arrows choose choosing moving fighting use plain side invert jump run crouch attack throw whistle map items inventory scope look around forward backward right up down space controls button buttons layout change add refresh connected always searching chosen take another hold go next enemy target press click".Split(' ')];

    internal static IEnumerable<string> Wrong(IEnumerable<string> texts, bool english) => texts.Where(t => t != null)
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
        foreach (var name in new[] { "KeyMouse.cs", "Situations.cs", "SideButtons.cs", "KeyMouseArt.cs", "KeyMousePanel.cs", "KeyMouseHud.cs", "KeyMouseHudWindow.cs", "HiddenPointer.cs", "ReleaseKeys.cs", "MouseFeed.cs", "ControlsWindow.cs", "ControlsWatch.cs", "ControllerScan.cs", "ControlNames.cs", "ButtonsPanel.cs", "PadPicture.cs", "ControlsGuide.cs", "AddController.cs", "MainWindowSize.cs" })
        {
            var text = File.ReadAllText(Path.Combine(source, name));
            const string quoted = "\\$?\"((?:[^\"\\\\]|\\\\.)*)\"";
            foreach (System.Text.RegularExpressions.Match m in System.Text.RegularExpressions.Regex.Matches(text, "L\\.T\\(\\s*" + quoted + "\\s*,\\s*" + quoted))
                pairs.Add((Plain(m.Groups[1].Value), Plain(m.Groups[2].Value)));
        }
        // {…} is code. Tussen « » staat de naam van een knop: die hoort gewoon mee te doen.
        static string Plain(string s) => System.Text.RegularExpressions.Regex.Replace(s.Replace("\\n", " "), "\\{[^{}]*(\\{[^{}]*\\}[^{}]*)*\\}", " ");
        pairs.AddRange(GameActions.Keys.SelectMany(a => new[] { (a.Nl, a.En), (a.ShortNl, a.ShortEn) }));
        // « Options > Settings > Input » en « Player 1 » zijn van Ryujinx en heten in elke taal zo.
        var dutch = Wrong(pairs.Select(p => p.En), true).ToList();
        var english = Wrong(pairs.Select(p => p.Nl.Replace("Whistle sprinten", "")), false).ToList();   // zo noemt de gebruiker het zelf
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
                        foreach (var action in GameActions.Keys)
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
                    var wrong = Wrong(texts.Select(t => en ? t : t?.Replace("Whistle sprinten", "")), en).ToList();
                    s_check($"talen: {texts.Count(t => !string.IsNullOrEmpty(t))} teksten in beeld, alles {(en ? "Engels" : "Nederlands")}{(wrong.Count == 0 ? "" : ": " + string.Join(" | ", wrong))}", texts.Count > 40 && wrong.Count == 0);
                }
            }
        }
        finally { L.Use(before ? "en" : "nl"); }
    }

    /// <summary>Per situatie eigen toetsen (Situations.cs).</summary>
    static void SituationLayouts()
    {
        var (entry, mouse) = (KeyMouse.Layout(), KeyMouse.Default());
        var (before, beforeMouse) = (entry.ToJsonString(), mouse.ToJson().ToJsonString());
        string At(Situation s, string input) => mouse.Under(entry, s) is var (e, m) ? m.SlotAt(e, input) : null;
        s_check("situatie: motor, W gas, S remmen, sturen blijft, wheelie en voorover op Shift en E",
            At(Situation.Motor, "W") == "A" && At(Situation.Motor, "S") == "B" && At(Situation.Motor, "A") == "LeftLeft" && At(Situation.Motor, "D") == "LeftRight" && At(Situation.Motor, "ShiftLeft") == "LeftDown" && At(Situation.Motor, "E") == "LeftUp");
        s_check("situatie: motor, al het andere als Normaal", RyujinxInput.KeySlots.Where(x => x.Key is not ("A" or "B" or "LeftUp" or "LeftDown")).All(x => mouse.Under(entry, Situation.Motor).Mouse.InputsOf(mouse.Under(entry, Situation.Motor).Entry, x.Key).Order().SequenceEqual(mouse.InputsOf(entry, x.Key).Order()))
            && At(Situation.Motor, KeyMouse.LeftButton) == "Y" && At(Situation.Motor, "Number3") == KeyMouse.Bows && At(Situation.Motor, "Enter") == "A");
        s_check("situatie: paard, rennen is sneller, afstappen op een vrije toets", At(Situation.Horse, "ShiftLeft") == "A" && At(Situation.Horse, "E") == "A" && At(Situation.Horse, "X") == "B" && At(Situation.Normal, "X") == null && At(Situation.Horse, "W") == "LeftUp");
        s_check("situatie: Magnesis, R verder weg en F dichterbij", At(Situation.Magnesis, "R") == "Up" && At(Situation.Magnesis, "F") == "Down" && At(Situation.Magnesis, "Number2") == "Up" && At(Situation.Magnesis, "G") == "Down");
        s_check("situatie: Normaal verandert nergens van, en er wordt niets bewaard", entry.ToJsonString() == before && mouse.ToJson().ToJsonString() == beforeMouse && !beforeMouse.Contains("situaties") && ReferenceEquals(mouse.Under(entry, Situation.Normal).Mouse, mouse));

        // Eigen toetsen van de speler gaan voor.
        var (own, mine) = (KeyMouse.Layout(), KeyMouse.Default());
        foreach (var (slot, key) in new[] { ("LeftUp", "Up"), ("LeftDown", "Down"), ("X", "Number7"), ("R", "X"), ("L", "R") })
            mine.Assign(own, slot, key);
        string Mine(Situation s, string input) => mine.Under(own, s) is var (e, m) ? m.SlotAt(e, input) : null;
        s_check("situatie: eigen looptoetsen, dan geven die gas", Mine(Situation.Motor, "Up") == "A" && Mine(Situation.Motor, "Down") == "B" && Mine(Situation.Motor, "W") != "A");
        s_check("situatie: X al in gebruik, dan afstappen op de volgende vrije toets", Mine(Situation.Horse, "X") == "R" && Mine(Situation.Horse, "Z") == "B");
        s_check("situatie: R of F zelf veranderd, dan blijven we er bij Magnesis af", Mine(Situation.Magnesis, "R") == mine.SlotAt(own, "R") && Mine(Situation.Magnesis, "F") == mine.SlotAt(own, "F"));

        // Zelf kiezen voor een situatie
        s_check("situatie: eigen toets voor de wheelie", mouse.AssignIn(Situation.Motor, entry, "LeftDown", "Z") && At(Situation.Motor, "Z") == "LeftDown" && At(Situation.Motor, "ShiftLeft") == null && At(Situation.Normal, "ShiftLeft") == "B" && At(Situation.Horse, "ShiftLeft") == "A" && entry.ToJsonString() == before);
        s_check("situatie: alleen het verschil wordt bewaard", mouse.Changed.Keys.SequenceEqual([Situation.Motor]) && mouse.Changed[Situation.Motor].Count == 2 && mouse.Changed[Situation.Motor]["Z"] == "LeftDown" && mouse.Changed[Situation.Motor]["ShiftLeft"] == "");
        mouse = KeyMouse.From((JsonObject)JsonNode.Parse(mouse.ToJson().ToJsonString()));
        s_check("situatie: bewaren en teruglezen", At(Situation.Motor, "Z") == "LeftDown" && At(Situation.Motor, "ShiftLeft") == null && mouse.Clone().Changed.Count == 1);
        s_check("situatie: ruilen binnen de situatie", mouse.AssignIn(Situation.Motor, entry, "A", "S", "W") && At(Situation.Motor, "S") == "A" && At(Situation.Motor, "W") == "B");
        s_check("situatie: wheelie mag op een muisknop, lopen in Normaal niet", mouse.AssignIn(Situation.Motor, entry, "LeftDown", KeyMouse.MiddleButton) && At(Situation.Motor, KeyMouse.MiddleButton) == "LeftDown" && !mouse.Clone().Assign((JsonObject)entry.DeepClone(), "LeftDown", KeyMouse.MiddleButton));
        mouse.Reset(Situation.Motor);
        s_check("situatie: terug naar de standaard, dan staat er niets meer", mouse.ToJson().ToJsonString() == beforeMouse && At(Situation.Motor, "W") == "A");
        var odd = KeyMouse.From(new JsonObject { ["versie"] = 4, ["situaties"] = new JsonObject { ["motor"] = new JsonObject { ["Z"] = "Bestaat niet", ["Escape"] = "A", ["H"] = 5, ["J"] = "A" }, ["vliegtuig"] = new JsonObject { ["Z"] = "A" }, ["paard"] = 3 } });
        s_check("situatie: onzin in besturing.json valt weg", odd.Changed.Count == 1 && odd.Changed[Situation.Motor].Single() is { Key: "J", Value: "A" });

        // Wat er naar de mod gaat
        (uint, uint) Down(Situation s, params string[] keys) => mouse.Under(entry, s) is var (e, m) ? m.Pressed(e, keys.Contains) : default;
        s_check("situatie: gas en naar links", Down(Situation.Motor, "W", "A") == (1, 1) && Down(Situation.Motor, "S", "D") == (2, 4));
        s_check("situatie: wheelie en springen", Down(Situation.Motor, "ShiftLeft", "Space") == (4, 8) && Down(Situation.Motor, "E") == (0, 2));
        s_check("situatie: muisknoppen en eigen knoppen gaan mee", Down(Situation.Motor, KeyMouse.LeftButton, "Number3") == (8 | 0x40000 | 0x10000, 0) && Down(Situation.Horse, "Keypad4") == (0, 0x10) && Down(Situation.Magnesis, "R") == (1 << 13, 0));
        s_check("situatie: niets ingedrukt is niets", Down(Situation.Motor) == (0, 0));
        s_check("situatie: de regel voor de mod", mouse.Line(1, 2, 3, 0x800001, Situation.Motor, 9) == "M 1 2 3 800001 1 100 65 20 180 0 1 9\n");
        var reader = new SituationReader();
        reader.Take("B 1");
        var half = reader.Now;
        reader.Take("\nB 2\nB");
        var horse = reader.Now;
        reader.Take(" 99\n");
        var unknown = reader.Now;
        reader.Take("X 1\nB 3\n");
        s_check("situatie: melding van de mod, ook in stukken, onbekend is Normaal", half == Situation.Normal && horse == Situation.Horse && unknown == Situation.Normal && reader.Now == Situation.Magnesis);
        reader.Fresh();
        s_check("situatie: nieuwe verbinding begint bij Normaal", reader.Now == Situation.Normal);

        // Wat een speler ook koos: elke actie houdt in elke situatie een toets, en een toets doet er maar een ding.
        var (random, lost) = (new Random(7), new List<string>());
        string[] keys = ["W", "S", "E", "ShiftLeft", "X", "Z", "H", "R", "F", "Q", "Space", "Up", "Down", "Enter", "Number3", "T", "G", KeyMouse.LeftButton, KeyMouse.MiddleButton];
        for (int round = 0; round < 300; round++)
        {
            var (e, m) = (KeyMouse.Layout(), KeyMouse.Default());
            for (int i = 0; i < round % 25; i++)
                m.Assign(e, GameActions.Keys[random.Next(GameActions.Keys.Length)].Slot, keys[random.Next(keys.Length)]);
            foreach (var s in Situations.Own)
            {
                var (there, with) = m.Under(e, s);
                foreach (var a in GameActions.Keys.Where(a => m.InputsOf(e, a.Slot).Count > 0 && with.InputsOf(there, a.Slot).Count == 0))
                    if (!(s == Situation.Magnesis && a.Slot is "R" or "L"))   // gooien en de rune: even niet, met opzet
                        lost.Add($"{s} {a.Slot}");
                if (GameActions.Keys.SelectMany(a => with.InputsOf(there, a.Slot)).GroupBy(x => x).Any(g => g.Count() > 1))
                    lost.Add($"{s} dubbel");
            }
        }
        s_check("situatie: ook met eigen toetsen raakt er niets kwijt" + string.Concat(lost.Distinct().Take(6).Select(x => " | " + x)), lost.Count == 0);
    }

    static void SituationPage()
    {
        var m = Fresh();
        Write(Config(73, Entry(PadDevice.Keyboard, "Player1")));
        m.Choose(PadDevice.KeyboardMouse, []);
        using var panel = new KeyMousePanel(m, v => v, System.Drawing.Color.Black);
        panel.Place(1251);
        var normal = Player(Load(), "Player1").ToJsonString();
        s_check("situatiepagina: begint op Normaal", panel.SituationForTest == Situation.Normal && panel.KeysForTest["W"] == L.T("Vooruit", "Ahead"));
        panel.Go(Situation.Motor);
        s_check("situatiepagina: motor laat de motortoetsen zien", panel.KeysForTest["W"] == L.T("Gas", "Gas") && panel.KeysForTest["S"] == L.T("Rem", "Brake") && panel.KeysForTest["ShiftLeft"] == "Wheelie" && panel.PadForTest["A"] == "Gas" && new ControlsMemory().Mouse.Changed.Count == 0);
        panel.Wait("LeftDown");
        panel.Take("Space");
        s_check("situatiepagina: dubbele toets in dezelfde situatie vraagt eerst", panel.AskingForTest && panel.HintForTest.Contains(L.T("Eraf springen", "Jump off")) && new ControlsMemory().Mouse.Changed.Count == 0);
        panel.SwapForTest();
        s_check("situatiepagina: gewisseld, alleen voor de motor", panel.KeysForTest["Space"] == "Wheelie" && new ControlsMemory().Mouse.Changed.Keys.SequenceEqual([Situation.Motor]) && Player(Load(), "Player1").ToJsonString() == normal);
        panel.Go(Situation.Normal);
        s_check("situatiepagina: Normaal is nog hetzelfde", panel.KeysForTest["Space"] == L.T("Springen", "Jump"));
        panel.Restore();
        s_check("situatiepagina: standaard bij Normaal laat de motor staan", new ControlsMemory().Mouse.Changed.ContainsKey(Situation.Motor));
        panel.Go(Situation.Motor);
        panel.Restore();
        s_check("situatiepagina: standaard bij de motor", new ControlsMemory().Mouse.Changed.Count == 0 && panel.KeysForTest["ShiftLeft"] == "Wheelie");
        panel.Go(Situation.Horse);
        panel.Undo();
        s_check("situatiepagina: ongedaan maken gaat terug naar die situatie", panel.SituationForTest == Situation.Motor && panel.KeysForTest["Space"] == "Wheelie");
        panel.Wait("LeftUp");
        panel.Take(KeyMouse.MiddleButton);
        s_check("situatiepagina: voorover mag met een muisknop", panel.AskingForTest);
        panel.Rest();
        panel.SizeForTest(130);
        s_check("situatiepagina: grootte van het overzicht", new ControlsMemory().MouseHud == new KeyMouseHudPlace(Percent: 130) && panel.SizeChosenForTest == 130);
        panel.CornerForTest(2);
        s_check("situatiepagina: een hoek kiezen laat de grootte staan", new ControlsMemory().MouseHud is { X: 0, Y: 1000, Percent: 130 });
        s_check("situatiepagina: standaardplek zet ook de grootte terug", panel.UsualPlaceForTest() && new ControlsMemory().MouseHud == new KeyMouseHudPlace());

        var language = L.En;
        try
        {
            foreach (var en in new[] { false, true })
                foreach (var scale in new[] { 1f, 1.25f, 1.5f })
                {
                    L.Use(en ? "en" : "nl");
                    using (var g = System.Drawing.Graphics.FromHwnd(IntPtr.Zero))
                        Theme.TestZoom = scale * 96 / g.DpiX;
                    var mouse = KeyMouse.Default();
                    mouse.Side = true;
                    m.SaveMouse(mouse);
                    using var drawn = new KeyMousePanel(m, v => (int)Math.Round(v * scale), System.Drawing.Color.Black);
                    var clipped = new List<string>();
                    foreach (var s in Enum.GetValues<Situation>())
                    {
                        drawn.Go(s);
                        foreach (var width in new[] { 768, 1199, 1200, 1500, 1900 })
                        {
                            drawn.Place(width);
                            if (Math.Abs(drawn.MouseRatioForTest - 63 / 105f) > 0.01f)
                                clipped.Add("muis uitgerekt");
                            clipped.AddRange(drawn.ClippedForTest().Concat(drawn.BadArrowsForTest()).Select(t => $"{s} {width}: {t}"));
                        }
                    }
                    s_check($"situatiepagina: niets afgekapt ({(en ? "Engels" : "Nederlands")}, {scale:P0}){string.Concat(clipped.Distinct().Take(8).Select(t => " | " + t))}", clipped.Count == 0);
                }
        }
        finally
        {
            L.Use(language ? "en" : "nl");
            Theme.TestZoom = 1;
        }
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
        s_check("muis: de mod krijgt eerst de knoppen voor ja en nee", reader.ReadLine() == "K C V");
        s_check("muis: de mod krijgt een regel, los en zonder knoppen", reader.ReadLine() == "M 0 0 0 800000 0 100 65 20 180 0");
        s_check("muis: en daarna steeds opnieuw, ook als er niets gebeurt", reader.ReadLine() == "M 0 0 0 800000 0 100 65 20 180 0");
        mod.GetStream().Write("B 1\n"u8);
        s_check("muis: situatie gemeld maar de muis is los, dan de gewone regel", Enumerable.Range(0, 5).All(_ => reader.ReadLine() == "M 0 0 0 800000 0 100 65 20 180 0"));
        s_check("muis: zonder spelvenster zit de muis niet vast", System.Windows.Forms.Cursor.Clip == cursor);
        var ended = false;
        try { while (reader.ReadLine() != null) { } ended = true; }
        catch (IOException e) { ended = e.InnerException is SocketException { SocketErrorCode: SocketError.ConnectionReset }; }
        s_check("muis: spel dicht, dan stopt het lezen vanzelf", ended && game.WaitForExit(2000));
    }
}
