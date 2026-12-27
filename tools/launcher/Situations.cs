using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>Waar de speler nu mee bezig is. De nummers zijn een afspraak met de mod (situation_rules.hpp): alleen achteraan erbij.</summary>
enum Situation { Normal, Motor, Horse, Magnesis }

static class Situations
{
    /// <summary>Alles behalve de gewone toetsen.</summary>
    public static readonly Situation[] Own = [Situation.Motor, Situation.Horse, Situation.Magnesis];

    public static string Name(Situation s) => s switch
    {
        Situation.Motor => L.T("Motor", "Motorcycle"), Situation.Horse => L.T("Paard", "Horse"), Situation.Magnesis => "Magnesis", _ => L.T("Normaal", "Normal"),
    };

    /// <summary>Zo heet hij in besturing.json.</summary>
    internal static string Saved(Situation s) => s switch { Situation.Motor => "motor", Situation.Horse => "paard", Situation.Magnesis => "magnesis", _ => null };
}

/// <summary>
/// Per situatie eigen toetsen. Een situatie heeft alles van Normaal, op een paar toetsen na: eerst onze standaard (<see cref="Usual"/>), die de
/// eigen toetsen van de speler volgt, en daarop wat hij zelf voor die situatie koos. Alleen dat laatste wordt bewaard. Normaal zelf en de
/// toetsen in Ryujinx veranderen hier nooit door.
/// </summary>
sealed partial class KeyMouse
{
    /// <summary>Wat de speler per situatie zelf koos: toets of muisknop, naar de knop van de Switch. "" = doet daar niets.</summary>
    public Dictionary<Situation, Dictionary<string, string>> Changed { get; private init; } = [];
    /// <summary>Dit is de indeling van een situatie. Die geeft de launcher helemaal zelf door, dus ook sturen kan met een muisknop.</summary>
    public bool Within { get; private init; }

    /// <summary>Kan deze toets of muisknop hiervoor?</summary>
    public bool Can(string input, string slot) => Within || !OnlyExtra(input) || CanExtra(slot);

    /// <summary>Alle toetsen en muisknoppen die iets doen, en wat.</summary>
    Dictionary<string, string> Map(JsonObject entry)
    {
        var all = new Dictionary<string, string>();
        foreach (var slot in RyujinxInput.KeySlots)
            if (RyujinxInput.Get(entry, slot) is var key && key != RyujinxInput.Unbound)
                all[key] = slot.Key;
        foreach (var (input, slot) in Extra)
            all[input] = slot;
        return all;
    }

    /// <summary>
    /// Onze standaard voor een situatie, als verschil met Normaal. Volgt de eigen toetsen van de speler.
    /// Motor: vooruit is gas (A) en achteruit is remmen (B); wat A en B zaten doet dan de stick: voorover en wheelie. Het spel zelf doet de wheelie met
    /// de stick naar achteren. Paard: rennen (B) is daar afstappen, dus die toets is sneller (A), en afstappen zit op een toets die nog niets doet.
    /// Magnesis: verder weg en dichterbij (het kruis) naast de looptoetsen, als die twee nog op hun gewone plek zitten.
    /// </summary>
    Dictionary<string, string> Usual(JsonObject entry, Situation s)
    {
        string Key(string slot) => InputsOf(entry, slot).Find(x => !IsMouse(x));
        var next = new Dictionary<string, string>();
        switch (s)
        {
            case Situation.Motor when Key("LeftUp") is { } ahead && Key("LeftDown") is { } back:
                (next[ahead], next[back]) = ("A", "B");
                if (Key("A") is { } use)
                    next[use] = "LeftUp";
                if (Key("B") is { } run)
                    next[run] = "LeftDown";
                break;
            case Situation.Horse when Key("B") is { } fast && new[] { "X", "Z", "H", "Y", "B", "J", "K", "N" }.FirstOrDefault(k => SlotAt(entry, k) == null) is { } free:
                (next[fast], next[free]) = ("A", "B");
                break;
            case Situation.Magnesis when SlotAt(entry, "R") == "R" && SlotAt(entry, "F") == "L":
                (next["R"], next["F"]) = ("Up", "Down");
                break;
        }
        return next;
    }

    /// <summary>De indeling in deze situatie, in dezelfde vorm als Normaal: zo werken de tekeningen, de plaatjes en de lijsten er gewoon mee.</summary>
    public (JsonObject Entry, KeyMouse Mouse) Under(JsonObject entry, Situation s)
    {
        if (s == Situation.Normal)
            return (entry, this);
        var all = Map(entry);
        var first = new List<string>();   // wat hier anders is noemen we het eerst
        foreach (var (input, slot) in Usual(entry, s).Concat(Changed.GetValueOrDefault(s) ?? []))
        {
            all[input] = slot;
            first.Remove(input);
            if (slot.Length > 0)
                first.Insert(0, input);
        }
        return Build(entry, all, first);
    }

    (JsonObject, KeyMouse) Build(JsonObject entry, Dictionary<string, string> all, List<string> first)
    {
        var next = (JsonObject)entry.DeepClone();
        var extra = new Dictionary<string, string>();
        foreach (var slot in RyujinxInput.KeySlots)
        {
            var keys = all.Where(x => x.Value == slot.Key && !OnlyExtra(x.Key)).Select(x => x.Key).ToList();
            var was = RyujinxInput.Get(entry, slot);
            var main = first.Find(keys.Contains) ?? (keys.Contains(was) ? was : keys.FirstOrDefault());
            RyujinxInput.Set(next, slot, main ?? RyujinxInput.Unbound);
            foreach (var input in all.Where(x => x.Value == slot.Key && x.Key != main).Select(x => x.Key))
                extra[input] = slot.Key;
        }
        foreach (var (input, slot) in all.Where(x => IsOwn(x.Value)))
            extra[input] = slot;
        return (next, new KeyMouse
        {
            Version = Version, Extra = extra, Side = Side, Invert = Invert, Speed = Speed, Aim = Aim, DeadZone = DeadZone, TailMs = TailMs, Changed = Changed, Within = true,
        });
    }

    /// <summary>Als <see cref="Assign"/>, maar alleen voor deze situatie. Normaal blijft precies zoals het is.</summary>
    public bool AssignIn(Situation s, JsonObject entry, string slot, string input, string replace = null)
    {
        if (s == Situation.Normal)
            return Assign(entry, slot, input, replace);
        var (there, mouse) = Under(entry, s);
        if (ReferenceEquals(there, entry) || !mouse.Assign(there, slot, input, replace))
            return false;
        // Bewaren wat anders is dan onze standaard: verandert Normaal later, dan verandert de rest gewoon mee.
        var (usual, now) = (Map(entry), mouse.Map(there));
        foreach (var (key, does) in Usual(entry, s))
            usual[key] = does;
        var changed = usual.Keys.Union(now.Keys).Where(k => usual.GetValueOrDefault(k) != now.GetValueOrDefault(k)).ToDictionary(k => k, k => now.GetValueOrDefault(k) ?? "");
        Changed.Remove(s);
        if (changed.Count > 0)
            Changed[s] = changed;
        return true;
    }

    /// <summary>Deze situatie weer op onze standaard.</summary>
    public void Reset(Situation s) => Changed.Remove(s);

    // ---- bewaren ----

    static Dictionary<Situation, Dictionary<string, string>> ChangedFrom(JsonObject json)
    {
        var all = new Dictionary<Situation, Dictionary<string, string>>();
        foreach (var s in Situations.Own)
            if (json?[Situations.Saved(s)] is JsonObject own)
            {
                var good = own.Where(x => x.Value is JsonValue v && v.TryGetValue(out string slot) && (slot == "" || IsOwn(slot) || RyujinxInput.KeySlots.Any(k => k.Key == slot))
                    && (MouseInputs.Contains(x.Key) || !IsMouse(x.Key) && Refused(x.Key) == null)).ToDictionary(x => x.Key, x => (string)x.Value);
                if (good.Count > 0)
                    all[s] = good;
            }
        return all;
    }

    JsonObject ChangedToJson() => new(Changed.Select(x => KeyValuePair.Create(Situations.Saved(x.Key), (JsonNode)new JsonObject(x.Value.Select(k => KeyValuePair.Create(k.Key, (JsonNode)k.Value))))));

    // ---- naar de mod ----

    /// <summary>De mod mag de situatie melden (mouse_rules.hpp, Situations). Een oudere mod slaat deze bit over.</summary>
    public const uint KnowsSituations = 0x800000;

    /// <summary>De richtingen van de sticks: links, omhoog, rechts, omlaag; eerst de linkerstick.</summary>
    static uint StickBit(string slot) => slot switch
    {
        "LeftLeft" => 1, "LeftUp" => 2, "LeftRight" => 4, "LeftDown" => 8, "RightLeft" => 0x10, "RightUp" => 0x20, "RightRight" => 0x40, "RightDown" => 0x80, _ => 0,
    };

    /// <summary>Alles wat er volgens deze indeling is ingedrukt, dus ook wat Ryujinx anders zelf doorgeeft.</summary>
    public (uint Buttons, uint Sticks) Pressed(JsonObject entry, Func<string, bool> down)
    {
        var (buttons, sticks) = (MouseInputs.Where(down).Aggregate(0u, (bits, x) => bits | MouseBit(x)), 0u);
        foreach (var slot in Map(entry).Where(x => down(x.Key)).Select(x => x.Value))
            (buttons, sticks) = (buttons | Bit(slot), sticks | StickBit(slot));
        return (buttons, sticks);
    }

    /// <summary>De regel voor de mod in een situatie: twee velden erbij. Alleen aan een mod die zelf een situatie meldde; een oudere keurt de regel anders af.</summary>
    public string Line(uint x, uint y, uint wheel, uint buttons, Situation s, uint sticks) =>
        $"{Line(x, y, wheel, buttons, true).TrimEnd('\n')} {(int)s} {sticks:x}\n";
}

/// <summary>Leest wat de mod terugzegt: « B n », n = de situatie. Wat we niet kennen telt als Normaal.</summary>
sealed class SituationReader
{
    string _rest = "";
    public Situation Now { get; private set; }

    public void Fresh() => (_rest, Now) = ("", Situation.Normal);

    public void Take(string text)
    {
        var lines = (_rest + text).Split('\n');
        _rest = lines[^1].Length > 64 ? "" : lines[^1];
        foreach (var line in lines[..^1])
            if (line.StartsWith("B ", StringComparison.Ordinal))
                Now = int.TryParse(line.AsSpan(2), out var n) && Enum.IsDefined((Situation)n) ? (Situation)n : Situation.Normal;
    }
}
