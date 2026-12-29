using System.Globalization;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>
/// De instellingen van Ryujinx die de snelheid van het spel bepalen (grafisch, geheugen, CPU) ; PerformancePage.cs toont ze.
/// Alleen voor Zelda : de launcher schrijft in de eigen configuratie van het spel (games\&lt;titel&gt;\Config.json, de « custom
/// configuration » van Ryujinx, gebruikt als het spel start). Bestaat die nog niet, dan wordt hij gemaakt als kopie van de
/// algemene Config.json. De andere spellen veranderen dus niet.
/// Ryujinx schrijft zijn configuratie terug bij het afsluiten. Een keuze gaat daarom eerst naar WorkDir\prestaties.json (alleen
/// de gewijzigde velden) en pas in Config.json als Ryujinx dicht is (ApplyPending).
/// Reservekopie bij de eerste wijziging : Config.json.avant-botw-coop.
/// </summary>
static class Performance
{
    /// <summary>Een keuze : tekst op de schakelaar en de waarde in Config.json.</summary>
    public sealed record Opt(string Text, JsonNode Value);

    /// <summary>Een instelling met zijn keuzes, de huidige, de aanrader (-1 = geen), hoe hij wordt weggeschreven en in welke velden.</summary>
    public sealed class Item
    {
        public string Name, Note;
        public string[] Keys;
        public List<Opt> Options;
        public int Current, Recommended = -1;
        public Action<JsonObject, Opt> Write;
    }

    public sealed record Group(string Title, List<Item> Items);

    // ----- bewaren en toepassen -----

    static readonly object s_gate = new();

    static string PendingFile => Path.Combine(Settings.WorkDir, "prestaties.json");

    /// <summary>Wacht er nog een keuze tot Ryujinx dicht is?</summary>
    public static bool HasPending => File.Exists(PendingFile);

    static string GameFile(string dataDir) => Path.Combine(dataDir, "games", Setup.TitleId, "Config.json");

    /// <summary>Wat er nu voor Zelda geldt : eigen instellingen, anders de algemene (zelfde volgorde als Ryujinx). Null = niet te lezen.</summary>
    static JsonObject Source(string exe, string dataDir)
    {
        if (File.Exists(GameFile(dataDir)))
            return RyujinxControllers.Read(GameFile(dataDir));   // stuk : niet stil vervangen door de algemene
        var local = Path.Combine(Path.GetDirectoryName(exe) ?? "", "Config.json");
        return RyujinxControllers.Read(File.Exists(local) ? local : Path.Combine(dataDir, "Config.json"));
    }

    /// <summary>De instellingen zoals ze bij de volgende start zijn, met wat nog wacht. Null = Config.json niet te lezen.</summary>
    public static List<Group> Load(string exe, string dataDir)
    {
        lock (s_gate)
        {
            if (Source(exe, dataDir) is not { } config)
                return null;
            if (Waiting(RyujinxControllers.Read(PendingFile), dataDir)?["velden"] is JsonObject fields)
                Merge(config, fields);
            return Groups(config);
        }
    }

    static JsonObject Waiting(JsonObject pending, string dataDir) => pending?[Path.GetFullPath(dataDir)] as JsonObject;

    /// <summary>
    /// Alleen velden die Ryujinx nog kent en die dezelfde vorm hebben : na een andere Ryujinx kan een getal een naam zijn, en een
    /// onbekende waarde maakt het hele bestand onleesbaar.
    /// </summary>
    static bool Merge(JsonObject config, JsonObject fields)
    {
        static JsonValueKind? Kind(JsonNode n) => n?.GetValueKind() is JsonValueKind.False ? JsonValueKind.True : n?.GetValueKind();
        bool changed = false;
        foreach (var (key, value) in fields)
        {
            if (value == null || Kind(config[key]) != Kind(value) || JsonNode.DeepEquals(config[key], value))
                continue;
            config[key] = value.DeepClone();
            changed = true;
        }
        return changed;
    }

    /// <summary>Bewaart de keuze. Zelfde als wat er al in Config.json staat : dan hoeft er niets meer te wachten.</summary>
    public static void Choose(string exe, string dataDir, Item item, int option)
    {
        lock (s_gate)
        {
            var config = Source(exe, dataDir) ?? throw new IOException(L.T("De instellingen van Ryujinx zijn niet te lezen.", "Ryujinx's settings cannot be read."));
            var wanted = (JsonObject)config.DeepClone();
            item.Write(wanted, item.Options[option]);
            var pending = RyujinxControllers.ReadOwn(PendingFile, out var busy) ?? new JsonObject();
            if (busy)   // niet leeg verdergaan: dan was een andere keuze die nog wacht weg
                throw new IOException(L.T("Je vorige keuze is nog niet te lezen. Probeer het zo weer.", "Your previous choice cannot be read yet. Try again in a moment."));
            var fields = Waiting(pending, dataDir)?["velden"]?.DeepClone() as JsonObject ?? new JsonObject();
            foreach (var key in item.Keys)
            {
                fields.Remove(key);
                if (wanted[key] != null && !JsonNode.DeepEquals(wanted[key], config[key]))
                    fields[key] = wanted[key].DeepClone();
            }
            if (fields.Count == 0)
                pending.Remove(Path.GetFullPath(dataDir));
            else
                pending[Path.GetFullPath(dataDir)] = new JsonObject { ["exe"] = exe, ["velden"] = fields };
            item.Current = option;
            WritePending(pending);
        }
    }

    static void WritePending(JsonObject pending)
    {
        if (pending.Count == 0)
        {
            File.Delete(PendingFile);
            return;
        }
        Directory.CreateDirectory(Settings.WorkDir);
        RyujinxSession.WriteJson(PendingFile, pending);
    }

    /// <summary>Zet wat wacht in Config.json, als elke Ryujinx dicht is. Waar = er wacht niets meer.</summary>
    public static bool ApplyPending(string exe, Action<string> log)
    {
        if (!HasPending)
            return true;
        // Niet midden in een start : tot Ryujinx open is verandert er niets.
        using var alone = RyujinxSession.Exclusive();
        if (alone == null || RyujinxProfiles.RyujinxRunning(exe))
            return false;
        lock (s_gate)
        {
            try
            {
                if (!HasPending)
                    return true;
                var pending = RyujinxControllers.Read(PendingFile);
                if (pending == null)
                    return false;   // even bezet
                foreach (var (dataDir, node) in pending.ToList())
                {
                    if (Directory.Exists(dataDir) && node is JsonObject waiting && waiting["velden"] is JsonObject fields)
                    {
                        var from = waiting["exe"]?.ToString() ?? "";
                        if (RyujinxProfiles.RyujinxRunning(from) || Source(from, dataDir) is not { } config)
                            continue;
                        if (Merge(config, fields))
                        {
                            WriteGame(GameFile(dataDir), config);
                            SettingsGuard.Chosen(GameFile(dataDir), fields.Select(f => f.Key).ToList());
                            log?.Invoke(L.T("Prestaties: je keuze staat klaar voor de volgende keer dat je Zelda start.", "Performance: your choice is ready for the next time you start Zelda."));
                        }
                    }
                    pending.Remove(dataDir);
                }
                WritePending(pending);
                return pending.Count == 0;
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException)
            {
                return false;   // bestand even bezet : later opnieuw
            }
        }
    }

    static void WriteGame(string game, JsonObject config)
    {
        config["ignore_missing_services"] = true;  // nodig voor BotW 1.9.0 (zie Setup.FixRyujinxConfig)
        Directory.CreateDirectory(Path.GetDirectoryName(game)!);
        if (File.Exists(game) && !File.Exists(game + ".avant-botw-coop"))
            File.Copy(game, game + ".avant-botw-coop");
        RyujinxSession.WriteJson(game, config);
    }

    // ----- lezen -----

    static string Str(JsonObject o, string key)
    {
        try
        {
            var n = o[key];
            return n == null ? null : n.GetValueKind() == JsonValueKind.String ? n.GetValue<string>() : n.ToJsonString();
        }
        catch (Exception)
        {
            return null;
        }
    }

    static bool IsNumber(JsonObject o, string key) => o[key] is JsonValue v && v.GetValueKind() == JsonValueKind.Number;

    static double? Num(JsonObject o, string key) =>
        double.TryParse(Str(o, key), NumberStyles.Float, CultureInfo.InvariantCulture, out var v) ? v : null;

    static string Raw(JsonNode n) => n?.ToJsonString().Trim('"') ?? "";

    // ----- instellingen -----

    /// <summary>Keuzes met een waarde ; een onbekende huidige waarde komt er vooraan bij, zodat niets verloren gaat.</summary>
    static Item Make(JsonObject o, string key, string name, string note, List<Opt> options, string recommended, Func<string, string, bool> same = null)
    {
        var current = Str(o, key);
        if (current == null)
            return null;
        same ??= (a, b) => a.Equals(b, StringComparison.OrdinalIgnoreCase);
        int index = options.FindIndex(x => same(Raw(x.Value), current));
        if (index < 0)
        {
            options.Insert(0, new Opt(current, o[key]!.DeepClone()));
            index = 0;
        }
        return new Item
        {
            Name = name, Note = note, Keys = [key], Options = options, Current = index,
            Recommended = recommended == null ? -1 : options.FindIndex(x => same(Raw(x.Value), recommended)),
            Write = (obj, opt) => obj[key] = opt.Value.DeepClone(),
        };
    }

    static Item Text(JsonObject o, string key, string name, string note, (string Value, string Text)[] options, string recommended) =>
        Make(o, key, name, note, options.Select(x => new Opt(x.Text, JsonValue.Create(x.Value))).ToList(), recommended);

    /// <summary>Getal of enum-naam : de vorm in het bestand blijft behouden.</summary>
    static Item Enum(JsonObject o, string key, string name, string note, (int Number, string Name, string Text)[] options, int? recommended)
    {
        if (Str(o, key) == null)
            return null;
        bool numeric = IsNumber(o, key);
        var list = options.Select(x => new Opt(x.Text, numeric ? JsonValue.Create(x.Number) : JsonValue.Create(x.Name))).ToList();
        string rec = null;
        if (recommended is int want)
        {
            var r = options.First(x => x.Number == want);
            rec = numeric ? r.Number.ToString(CultureInfo.InvariantCulture) : r.Name;
        }
        return Make(o, key, name, note, list, rec);
    }

    static Item Bool(JsonObject o, string key, string name, string note, bool? recommended, params string[] alsoOff)
    {
        if (o[key] is not JsonValue v || v.GetValueKind() is not (JsonValueKind.True or JsonValueKind.False))
            return null;
        bool on = v.GetValue<bool>() || alsoOff.Any(k => Str(o, k) == "true");
        var options = new List<Opt> { new(L.T("Aan", "On"), JsonValue.Create(true)), new(L.T("Uit", "Off"), JsonValue.Create(false)) };
        return new Item
        {
            Name = name, Note = note, Keys = [key, .. alsoOff], Options = options, Current = on ? 0 : 1,
            Recommended = recommended == null ? -1 : recommended.Value ? 0 : 1,
            Write = (obj, opt) =>
            {
                bool value = opt.Value.GetValue<bool>();
                obj[key] = value;
                if (!value)
                    foreach (var k in alsoOff)
                        if (obj[k] != null)
                            obj[k] = false;
            },
        };
    }

    /// <summary>
    /// VSync. Ryujinx 1.4 kijkt naar enable_vsync ; vsync_mode alleen (Switch = aan) liet "Aan" zien terwijl het uit stond
    /// (21-12-2026). Uit maakt menu's en laadanimaties van BotW veel te snel. Aan zet beide sleutels goed.
    /// </summary>
    static Item VSync(JsonObject o)
    {
        string note = L.T("Aan houdt het spel op normale snelheid; uit maakt menu's en animaties te snel.",
            "On keeps the game at normal speed; off makes menus and animations too fast.");
        var modeItem = Enum(o, "vsync_mode", "VSync", note, [(0, "Switch", L.T("Aan", "On")), (1, "Unbounded", L.T("Uit", "Off"))], 0);
        if (o["enable_vsync"] is not JsonValue v || v.GetValueKind() is not (JsonValueKind.True or JsonValueKind.False))
            return modeItem;
        bool numeric = IsNumber(o, "vsync_mode");
        bool on = v.GetValue<bool>() && (Str(o, "vsync_mode") is null or "0" or "Switch");
        var options = new List<Opt> { new(L.T("Aan", "On"), JsonValue.Create(true)), new(L.T("Uit", "Off"), JsonValue.Create(false)) };
        return new Item
        {
            Name = "VSync", Note = note, Keys = ["enable_vsync", "vsync_mode"], Options = options, Current = on ? 0 : 1, Recommended = 0,
            Write = (obj, opt) =>
            {
                bool value = opt.Value.GetValue<bool>();
                obj["enable_vsync"] = value;
                if (obj["vsync_mode"] != null)
                    obj["vsync_mode"] = numeric ? JsonValue.Create(value ? 0 : 1) : JsonValue.Create(value ? "Switch" : "Unbounded");
            },
        };
    }

    const string LanguageKey = "system_language";

    /// <summary>De taal waarin Zelda zelf praat (de Switch-taal van Ryujinx). De meldingen van de mod volgen de launcher.</summary>
    static Item GameLanguage(JsonObject o) => Text(o, LanguageKey, L.T("Taal van Zelda", "Zelda's language"),
        L.T("Gelijk aan de launcher: dan staat alles in één taal.", "Same as the launcher: then everything is in one language."),
        [("Dutch", "Nederlands"), ("AmericanEnglish", "English")], L.En ? "AmericanEnglish" : "Dutch");

    /// <summary>
    /// Staat Zelda in een andere taal dan de launcher (en dus de mod)? Geeft de instelling, de keuze die past en de waarde van nu.
    /// Null = gelijk, of niet te lezen. De launcher vraagt het dan één keer; zonder ja verandert er niets.
    /// </summary>
    public static (Item Item, int Option, string Now)? OtherLanguage(string exe, string dataDir)
    {
        var item = Load(exe, dataDir)?.SelectMany(g => g.Items).FirstOrDefault(i => i.Keys[0] == LanguageKey);
        if (item == null || item.Current == item.Recommended || (L.En && Raw(item.Options[item.Current].Value) == "BritishEnglish"))
            return null;
        return (item, item.Recommended, Raw(item.Options[item.Current].Value));
    }

    static List<Group> Groups(JsonObject o)
    {
        bool igpu = (Str(o, "preferred_gpu") ?? "").StartsWith("0x8086", StringComparison.OrdinalIgnoreCase);

        Item resolution = null;
        if (Num(o, "res_scale") is double res)
        {
            var options = new List<Opt> { new("1x", JsonValue.Create(1)), new("2x", JsonValue.Create(2)), new("3x", JsonValue.Create(3)), new("4x", JsonValue.Create(4)) };
            if (res < 0)
                options.Insert(0, new Opt((Num(o, "res_scale_custom") ?? 1).ToString("0.##", CultureInfo.InvariantCulture) + "x", JsonValue.Create(-1)));
            resolution = Make(o, "res_scale", L.T("Resolutie", "Resolution"),
                L.T("1x is zoals de Switch; hoger is scherper maar zwaarder.", "1x is like the Switch; higher is sharper but heavier."),
                options, "1", (a, b) => double.TryParse(a, CultureInfo.InvariantCulture, out var x) && double.TryParse(b, CultureInfo.InvariantCulture, out var y) && x == y);
        }

        Item anisotropy = null;
        if (Num(o, "max_anisotropy") != null)
        {
            var options = new List<Opt> { new(L.T("Auto", "Auto"), JsonValue.Create(-1.0)) };
            foreach (var x in new[] { 2, 4, 8, 16 })
                options.Add(new Opt(x + "x", JsonValue.Create((double)x)));
            anisotropy = Make(o, "max_anisotropy", L.T("Anisotrope filtering", "Anisotropic filtering"),
                L.T("Scherpere grond in de verte; kost een beetje.", "Sharper ground in the distance; costs a little."),
                options, "-1", (a, b) => double.TryParse(a, CultureInfo.InvariantCulture, out var x) && double.TryParse(b, CultureInfo.InvariantCulture, out var y) && Math.Abs(x - y) < 0.01);
        }

        var picture = new List<Item>
        {
            Text(o, "graphics_backend", L.T("Grafische backend", "Graphics backend"),
                L.T("Vulkan is meestal het snelst.", "Vulkan is usually the fastest."), [("Vulkan", "Vulkan"), ("OpenGl", "OpenGL")], "Vulkan"),
            resolution,
            Text(o, "anti_aliasing", L.T("Anti-aliasing", "Anti-aliasing"),
                L.T("Gladdere randen (FXAA of SMAA), kost videokaart.", "Smoother edges (FXAA or SMAA), costs graphics power."),
                [("None", L.T("Uit", "Off")), ("Fxaa", "FXAA"), ("SmaaLow", L.T("Laag", "Low")), ("SmaaMedium", L.T("Mid", "Mid")), ("SmaaHigh", L.T("Hoog", "High")), ("SmaaUltra", "Ultra")], "None"),
            anisotropy,
            Text(o, "scaling_filter", L.T("Schaalfilter", "Scaling filter"),
                L.T("Hoe het beeld je scherm vult; FSR kost wat extra.", "How the picture fills your screen; FSR costs a bit extra."),
                [("Bilinear", "Bilinear"), ("Nearest", "Nearest"), ("Fsr", "FSR")], "Bilinear"),
        };

        var loading = new List<Item>
        {
            VSync(o),
            Bool(o, "enable_shader_cache", L.T("Shader-cache", "Shader cache"),
                L.T("Minder haperen bij effecten die je al eens zag.", "Less stutter on effects you've seen before."), true),
            Bool(o, "enable_ptc", "PPTC",
                L.T("Na de eerste keer start het spel sneller.", "After the first time the game starts faster."), true),
            Bool(o, "enable_low_power_ptc", L.T("PPTC zuinig", "Low-power PPTC"),
                L.T("Rustiger voor de processor, maar langer laden.", "Easier on the CPU, but longer loading."), false),
            Text(o, "backend_threading", L.T("Multithreading", "Multithreading"),
                L.T("Verdeelt het tekenwerk over meer kernen.", "Spreads drawing work over more cores."),
                [("Auto", "Auto"), ("On", L.T("Aan", "On")), ("Off", L.T("Uit", "Off"))], "Auto"),
        };

        var memory = new List<Item>
        {
            GameLanguage(o),
            Text(o, "memory_manager_mode", L.T("Geheugenbeheer", "Memory manager"),
                L.T("Snel is het snelst, Software het traagst.", "Fast is fastest, Software is slowest."),
                [("HostMappedUnsafe", L.T("Snel", "Fast")), ("HostMapped", "Host"), ("SoftwarePageTable", "Software")], "HostMappedUnsafe"),
            Enum(o, "dram_size", L.T("Switch-geheugen", "Switch memory"),
                L.T("BotW heeft genoeg aan 4 GB, ook met de mod.", "BotW needs only 4 GB, also with the mod."),
                // Ryujinx 1.4 : 0 = 4, 1 = 6, 2 = 8, 3 = 12 GB (log : "DramSize set to: MemoryConfiguration12GiB" bij 3).
                [(0, "MemoryConfiguration4GiB", "4 GB"), (1, "MemoryConfiguration6GiB", "6 GB"), (2, "MemoryConfiguration8GiB", "8 GB"), (3, "MemoryConfiguration12GiB", "12 GB")], 0),
            Bool(o, "enable_texture_recompression", L.T("Texturen comprimeren", "Texture recompression"),
                L.T("Bespaart videogeheugen.", "Saves video memory."), igpu ? true : null),
            Bool(o, "enable_macro_hle", "Macro HLE", L.T("Sneller; laat aan.", "Faster; keep on."), true),
            Bool(o, "logging_enable_debug", L.T("Uitgebreid logboek", "Verbose logging"),
                L.T("Maakt het spel trager; alleen aan als erom gevraagd.", "Slows the game; only on when asked for."), false, "logging_enable_trace"),
        };

        return new List<Group>
        {
            new(L.T("Beeld", "Picture"), picture.Where(x => x != null).ToList()),
            new(L.T("Snelheid", "Speed"), loading.Where(x => x != null).ToList()),
            new(L.T("Geheugen en systeem", "Memory and system"), memory.Where(x => x != null).ToList()),
        }.Where(g => g.Items.Count > 0).ToList();
    }

    public static string PcSummary()
    {
        double gb = GC.GetGCMemoryInfo().TotalAvailableMemoryBytes / (1024.0 * 1024 * 1024);
        return L.T($"Deze pc heeft {gb:0} GB werkgeheugen en {Environment.ProcessorCount} processor-threads.",
                   $"This PC has {gb:0} GB of memory and {Environment.ProcessorCount} CPU threads.")
            + (gb < 12 ? L.T(" Dat is krap: sluit je browser tijdens het spelen.", " That's tight: close your browser while playing.") : "");
    }
}
