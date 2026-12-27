using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>Knopplaatjes: welke toets of knop de launcher aan de mod doorgeeft (ButtonIcons, IconFeed).</summary>
static partial class ControlsTest
{
    static Dictionary<string, string> Icons(string line, string kind)
    {
        s_check($"plaatjes: de regel begint met « I {kind} »", line == "I " + kind || line.StartsWith($"I {kind} "));
        return line.Split(' ').Skip(2).Select(p => p.Split('=', 2)).ToDictionary(p => p[0], p => p[1]);
    }

    static void ButtonPictures()
    {
        IconPads();
        IconKeys();
        IconLines();
        IconLoop();
        IconMouse();
    }

    /// <summary>Weet de launcher in het spel nog dat de muis meedoet? Bij een speler, na bijwerken van V1.2, en in de proef (MouseTry).</summary>
    static void IconMouse()
    {
        bool Mouse() => ButtonIcons.Read(s_data, s_exe, false) is { } p && p.Lines[0].Contains(" Y=m-@ml") && p.Inputs.Contains(KeyMouse.LeftButton);
        var m = Fresh();
        Write(Config(73, Entry(PadDevice.Keyboard, "Player1")));
        s_check("plaatjes: alleen toetsenbord, dan geen muisknoppen", !Mouse());
        m.Choose(PadDevice.KeyboardMouse, []);
        s_check("plaatjes: muis gekozen, dan de muisknoppen", Mouse());
        var all = ButtonIcons.Read(s_data, s_exe, false).Lines;
        s_check("plaatjes: per situatie eigen regels, na de gewone", all.Length == 8 && all[1].StartsWith("P ") && all.Skip(2).Select(l => string.Join(" ", l.Split(' ').Take(2))).SequenceEqual(["S1 I", "S1 P", "S2 I", "S2 P", "S3 I", "S3 P"])
            && all[2].Contains(" A=k-W ") && all[4].Contains(" B=k-X ") && all[6].Contains(" Du=k-R "));
        // Zoals V1.2 het achterliet: wel « muis-aan », nog geen versie.
        var file = Path.Combine(Settings.WorkDir, "besturing.json");
        var root = Load(file);
        root["muis"] = new JsonObject { ["knoppen"] = new JsonObject { ["MuisLinks"] = "Y", ["MuisRechts"] = "ZR" }, ["boog"] = 71 };
        File.WriteAllText(file, root.ToJsonString());
        s_check("plaatjes: na bijwerken van V1.2, voor de overgang", Mouse());
        m.RefreshLaterPads();
        s_check("plaatjes: en erna", Mouse() && new ControlsMemory().Mouse is { Version: KeyMouse.Newest, Aim: 71 });
        File.Delete(file);
        s_check("plaatjes: lege werkmap, dan weet de launcher niets van de muis", !Mouse());
        MouseTry.Remember();
        s_check("plaatjes: de proef schrijft het daarom eerst op", Mouse());
    }

    static void IconPads()
    {
        Dictionary<string, string> Of(PadDevice device, Action<JsonObject> change = null)
        {
            var entry = RyujinxInput.Default(device, true);
            change?.Invoke(entry);
            return Icons(ButtonIcons.Pad(entry), "pad");
        }
        static RyujinxInput.Slot At(string key) => RyujinxInput.PadSlots.First(s => s.Key == key);
        PadDevice xbox = new("0-00000003-045e-0000-0b13-000000000000", "Xbox Controller", PadKind.Xbox), ps = new("0-00000003-054c-0000-0ce6-000000000000", "PS5 Controller", PadKind.PlayStation),
            pro = new("0-00000003-057e-0000-0920-000000000000", "Nintendo Switch Pro Controller", PadKind.SwitchPro), other = new("0-00000003-1234-0000-5678-000000000000", "Pad", PadKind.Other);

        var x = Of(xbox);
        s_check("plaatjes: Xbox, A van het spel is de rechterknop en die heet daar B", x["A"] == "rrB" && x["B"] == "rdA" && x["X"] == "ruY" && x["Y"] == "rlX");
        s_check("plaatjes: Xbox, schouders en menu", x["L"] == "s-LB" && x["R"] == "s-RB" && x["ZL"] == "s-LT" && x["ZR"] == "s-RT" && x["P"] == "r-@menu" && x["M"] == "r-@view");
        s_check("plaatjes: kruis en sticks blijven van het spel", !x.Keys.Any(k => k[0] == 'D' || k.StartsWith("LS") || k.StartsWith("RS")));
        var p = Of(ps);
        s_check("plaatjes: PlayStation", p["A"] == "rr@circle" && p["B"] == "rd@cross" && p["X"] == "ru@tri" && p["Y"] == "rl@square" && p["L"] == "s-L1" && p["ZR"] == "s-R2" && p["M"] == "r-@share");
        s_check("plaatjes: Switch blijft zoals het spel het tekent", Of(pro).Count == 0);
        s_check("plaatjes: onbekende controller blijft zoals het spel het tekent", Of(other).Count == 0);
        var swapped = Of(xbox, e => { RyujinxInput.Set(e, At("A"), "A"); RyujinxInput.Set(e, At("B"), "B"); RyujinxInput.Set(e, At("X"), "DpadUp"); RyujinxInput.Set(e, At("Up"), "Y"); RyujinxInput.Set(e, At("L"), RyujinxInput.Unbound); });
        s_check("plaatjes: zelf omgezet, dan de knop die het echt is", swapped["A"] == "rdA" && swapped["B"] == "rrB" && swapped["X"] == "k-@up" && swapped["Du"] == "ruY" && !swapped.ContainsKey("L"));
        var own = Of(pro, e => { RyujinxInput.Set(e, At("A"), "B"); RyujinxInput.Set(e, At("B"), "A"); });
        s_check("plaatjes: Switch met A en B gewisseld", own.Count == 2 && own["A"] == "rdB" && own["B"] == "rrA");
    }

    static void IconKeys()
    {
        var (entry, mouse) = (KeyMouse.Layout(), KeyMouse.Default());
        var k = Icons(ButtonIcons.Keys(entry, mouse, true, false), "kb");
        s_check("plaatjes: muisknoppen gaan voor", k["Y"] == "m-@ml" && k["ZR"] == "m-@mr" && k["RSp"] == "m-@mm" && k["RS"] == "m-@mouse");
        s_check("plaatjes: gewone toetsen", k["B"] == "k-@shift" && k["LS"] == "k-WASD" && k["LSu"] == "k-W" && k["LSl"] == "k-A" && k["LSh"] == "k-AD" && k["Dl"] == "k-1" && k["Du"] == "k-2");
        s_check("plaatjes: links en rechts op het kruis leest niet als een getal", k["Dh"] == "k-1/4" && k["Dv"] == "k-2/G");
        s_check("plaatjes: rechterstick in een menu is een toets, niet de muis", k["MRSh"] == "k-NUM46" && k["MRSv"] == "k-NUM85" && k["MRSl"] == "k-NUM4" && k["RSh"] == "m-@mouse");
        s_check("plaatjes: een toets gaat voor een zijknop", RyujinxInput.Get(entry, KeyMouse.SlotOf("ZL")) == RyujinxInput.Unbound || k["ZL"].StartsWith("k-"));
        s_check("plaatjes: elke knop heeft een toets", GameActions.All.All(a => a.Slot is var s && (s.StartsWith("Left") || s.StartsWith("Right") || s is "Up" or "Down" or "Plus" or "Minus" || k.ContainsKey(s))));
        s_check("plaatjes: bogen en whistle sprinten, met hun plek", k["BW"] == "k-3" && k["WR"] == "k-T" && ButtonIcons.Places(entry, mouse, true, true) is var with && with.Contains(" BW=4") && with.Contains(" WR=20") && !ButtonIcons.Keys(entry, null, false, false).Contains("BW="));
        var (bike, onBike) = mouse.Under(entry, Situation.Motor);
        var b = Icons(ButtonIcons.Keys(bike, onBike, true, false, true), "kb");
        s_check("plaatjes: motor, gas op W, remmen op S en de stick is A en D", b["A"] == "k-W" && b["B"] == "k-S" && b["LS"] == "k-AD" && b["LSh"] == "k-AD" && b["LSd"] == "k-@shift" && b["LSu"] == "k-E" && b["X"] == k["X"]);
        s_check("plaatjes: menu is Tab", k["P"] == "k-@tab");
        s_check("plaatjes: schild en rune ook op de zijknop, verder niets", k["ZL"] == "k-Q" && k["ZL2"] == "m-@m5" && k["L"] == "k-F" && k["L2"] == "m-@m4" && k.Keys.Count(n => n[^1] == '2') == 2);
        s_check("plaatjes: zonder zijknoppen geen extra woord", !Icons(ButtonIcons.Keys(entry, mouse, false, false), "kb").Keys.Any(n => n[^1] == '2'));
        var (own, moved) = ((JsonObject)entry.DeepClone(), KeyMouse.Default());
        (moved.Extra[KeyMouse.BackButton], moved.Extra[KeyMouse.ForwardButton]) = ("ZL", "L");
        moved.Assign(own, "R", KeyMouse.ForwardButton);
        RyujinxInput.Set(own, KeyMouse.SlotOf("ZL"), RyujinxInput.Unbound);
        var o = Icons(ButtonIcons.Keys(own, moved, true, false), "kb");
        s_check("plaatjes: eigen zijknoppen, en alleen op de zijknop dan is dat het plaatje", o["R"] == "k-R" && o["R2"] == "m-@m5" && !o.ContainsKey("L2") && o["ZL"] == "m-@m4" && !o.ContainsKey("ZL2"));
        Dictionary<string, string> Spots(JsonObject e, KeyMouse m, bool physical) => ButtonIcons.Places(e, m, true, physical).Split(' ').Skip(1).Select(x => x.Split('=')).ToDictionary(x => x[0], x => x[1]);
        var at = Spots(entry, mouse, true);
        s_check("plaatjes: de plek van elke toets", at["ZL"] == "16" && at["L"] == "33" && at["LSu"] == "17" && at["LSl"] == "30" && at["P"] == "15" && at["X"] == "57" && at["B"] == "42" && at["Dl"] == "2" && !at.ContainsKey("Y") && !at.Keys.Any(n => n.StartsWith("RS")));
        s_check("plaatjes: zonder muis ook de plek van de rechterstick", Spots(entry, null, true) is var bare && bare["RSu"] == "72" && bare["Y"] == "22");
        s_check("plaatjes: niets op het toetsenbord, dan geen regel met plekken", ButtonIcons.Places([], null, false, true) == null);
        s_check("plaatjes: plek van een pijltoets is extended", ControlNames.PlaceOf("Up", true) == 0x148 && ControlNames.PlaceOf("bestaat niet", true) == 0 && ControlNames.PlaceOf("Q", false) > 0);

        entry = (JsonObject)entry.DeepClone();
        void Put(string slot, string key) => RyujinxInput.Set(entry, KeyMouse.SlotOf(slot), key);
        Put("LeftUp", "Up"); Put("LeftLeft", "Left"); Put("LeftDown", "Down"); Put("LeftRight", "Right");
        Put("A", "Keypad5"); Put("B", RyujinxInput.Unbound); Put("X", "Space"); Put("L", "BracketLeft");
        k = Icons(ButtonIcons.Keys(entry, null, false, false), "kb");
        s_check("plaatjes: alleen toetsenbord met eigen toetsen", k["LS"] == "k-@arrows" && k["LSr"] == "k-@right" && k["A"] == "k-NUM5" && !k.ContainsKey("B") && k["X"] == "k-@space" && k["L"] == "k-["
            && !k.Values.Any(v => v[0] == 'm') && !k.Keys.Any(n => n.StartsWith("MRS")));

        // Alles wat we ooit kunnen sturen moet de mod kunnen tekenen (icon_rules.hpp: hooguit 7 tekens, geen spatie).
        var bad = new List<string>();
        foreach (var en in new[] { false, true })
        {
            L.Use(en ? "en" : "nl");
            for (var code = 1; code < 0x160; code++)
                if (ControlNames.FromMessage(0, (long)code << 16, true) is { } key)
                {
                    Put("A", key);
                    foreach (var physical in new[] { false, true })
                        foreach (var (_, icon) in Icons2(ButtonIcons.Keys(entry, null, false, physical)))
                            if (icon.Length is < 3 or > 9 || icon.Any(c => c is <= ' ' or > '~'))
                                bad.Add(key + ":" + icon);
                }
        }
        L.Use("nl");
        s_check("plaatjes: elke toets past in de regel" + string.Concat(bad.Take(5).Select(b => " " + b)), bad.Count == 0);
    }

    static IEnumerable<(string, string)> Icons2(string line) => line.Split(' ').Skip(2).Select(p => p.Split('=', 2)).Select(p => (p[0], p[1]));

    static void IconLines()
    {
        var lines = Setup.PlayerLines(["host=1", "icon_port=1234"], new Settings());
        s_check("plaatjes: een oude poort gaat uit de instellingen van de mod", !lines.Any(l => l.StartsWith("icon_port=")) && lines.Contains("host=1"));
    }

    static void IconLoop()
    {
        var picture = new ButtonIcons.Picture(["I kb A=k-E"], ["E", KeyMouse.LeftButton]);
        var (held, front, ended) = (false, true, false);
        using var feed = new IconFeed(() => picture);
        var thread = new Thread(() => feed.Run(() => ended, () => front, key => held && key == 1)) { IsBackground = true };
        thread.Start();
        using (var mod = new TcpClient())
        {
            mod.Connect(IPAddress.Loopback, feed.Port);
            mod.ReceiveTimeout = 4000;
            using var reader = new StreamReader(mod.GetStream(), Encoding.ASCII);
            s_check("plaatjes: de mod krijgt eerst de plaatjes", reader.ReadLine() == "I kb A=k-E" && reader.ReadLine() == "T 0");
            held = true;
            s_check("plaatjes: een muisknop van het spel telt als toets", reader.ReadLine() == "T 1");
            front = false;
            s_check("plaatjes: niet als het spel niet vooraan staat", reader.ReadLine() == "T 0");
            s_check("plaatjes: elke seconde alles opnieuw, de mod kan iets gemist hebben", reader.ReadLine() == "I kb A=k-E" && reader.ReadLine() == "T 0");
            picture = new(["I pad A=rrB"], []);
            string line;
            while ((line = reader.ReadLine()) is "T 0" or "I kb A=k-E") { }
            s_check("plaatjes: andere instellingen gaan vanzelf mee", line == "I pad A=rrB");
        }
        using (var again = new TcpClient())
        {
            again.Connect(IPAddress.Loopback, feed.Port);
            again.ReceiveTimeout = 4000;
            using var reader = new StreamReader(again.GetStream(), Encoding.ASCII);
            s_check("plaatjes: na opnieuw verbinden weer alles", reader.ReadLine() == "I pad A=rrB");
        }
        ended = true;
        s_check("plaatjes: stopt met het spel", thread.Join(2000));
    }
}
