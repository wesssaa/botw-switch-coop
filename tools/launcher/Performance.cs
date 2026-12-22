using System.Diagnostics;
using System.Drawing.Drawing2D;
using System.Globalization;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>
/// Venster « Prestaties » : de instellingen van Ryujinx die de snelheid van het spel bepalen (grafisch, geheugen,
/// CPU), te bekijken en aan te passen. Alleen voor Zelda : de launcher schrijft in de eigen configuratie van het spel
/// (games\&lt;titel&gt;\Config.json, de « custom configuration » van Ryujinx, gebruikt als het spel start). Bestaat die
/// nog niet, dan wordt hij gemaakt als kopie van de algemene Config.json. De andere spellen veranderen dus niet.
/// Opslaan kan alleen als Ryujinx dicht is (Ryujinx schrijft zijn configuratie terug bij het afsluiten).
/// Reservekopie bij de eerste wijziging : Config.json.avant-botw-coop.
/// </summary>
static class Performance
{
    const string TitleId = "01007ef00011e000";

    /// <summary>Een keuze : tekst op de schakelaar en de waarde in Config.json.</summary>
    sealed record Opt(string Text, JsonNode Value);

    /// <summary>Een instelling met zijn keuzes, de huidige, de aanrader (-1 = geen) en hoe hij wordt weggeschreven.</summary>
    sealed class Item
    {
        public string Name, Note;
        public List<Opt> Options;
        public int Current, Recommended = -1;
        public Action<JsonObject, Opt> Write;
        public Switch Control;
    }

    sealed record Group(string Title, List<Item> Items);

    public static void Show(IWin32Window owner, Settings s, Func<int, int> scale)
    {
        if (Eden.IsEdenExe(s.RyujinxExe))
        {
            MessageBox.Show(owner, L.T("Dit venster is er alleen voor Ryujinx. Bij Eden staan de instellingen in Eden zelf.",
                "This window is only for Ryujinx. With Eden, the settings are in Eden itself."), L.T("Prestaties", "Performance"));
            return;
        }
        var dataDir = s.RyujinxDataDir();
        var global = Path.Combine(dataDir, "Config.json");
        var game = Path.Combine(dataDir, "games", TitleId, "Config.json");
        var source = File.Exists(game) ? game : global;
        JsonObject obj = null;
        try
        {
            if (File.Exists(source))
                obj = JsonNode.Parse(File.ReadAllText(source)) as JsonObject;
        }
        catch (Exception)
        {
            obj = null;
        }
        if (obj == null)
        {
            MessageBox.Show(owner, L.T("Config.json van Ryujinx niet gevonden of niet leesbaar. Kies Ryujinx.exe bij « Emulator » en start Ryujinx één keer.",
                "Ryujinx's Config.json not found or unreadable. Choose Ryujinx.exe under « Emulator » and start Ryujinx once."), L.T("Prestaties", "Performance"));
            return;
        }
        var groups = Groups(obj);
        string where = source == game
            ? L.T("Alleen voor Zelda: je andere spellen houden hun eigen instellingen.", "Only for Zelda: your other games keep their own settings.")
            : L.T("Zelda heeft nog geen eigen instellingen; je ziet nu de algemene. Opslaan maakt eigen instellingen voor Zelda, je andere spellen veranderen niet.",
                  "Zelda has no settings of its own yet; these are the general ones. Saving creates Zelda's own settings, your other games don't change.");
        using var dialog = Build(groups, where, PcSummary(), scale);
        while (dialog.ShowDialog(owner) == DialogResult.OK)
        {
            if (Process.GetProcessesByName("Ryujinx").Length > 0 || Process.GetProcessesByName("Ryujinx.Ava").Length > 0)
            {
                MessageBox.Show(owner, L.T("Sluit eerst Ryujinx (en het spel). Ryujinx schrijft zijn instellingen terug bij het afsluiten en zou je wijzigingen overschrijven.",
                    "Close Ryujinx (and the game) first. Ryujinx writes its settings back when it closes and would overwrite your changes."), L.T("Prestaties", "Performance"));
                continue;
            }
            try
            {
                Save(obj, groups.SelectMany(g => g.Items), game);
                MessageBox.Show(owner, L.T("Opgeslagen. Het geldt vanaf de volgende keer dat je speelt.", "Saved. It applies from the next time you play."),
                    L.T("Prestaties", "Performance"));
            }
            catch (Exception e)
            {
                MessageBox.Show(owner, L.T("Opslaan mislukt: ", "Saving failed: ") + e.Message, L.T("Prestaties", "Performance"));
                continue;
            }
            break;
        }
    }

    static void Save(JsonObject obj, IEnumerable<Item> items, string game)
    {
        foreach (var item in items)
            item.Write(obj, item.Options[item.Control?.Selected ?? item.Current]);
        obj["ignore_missing_services"] = true;  // nodig voor BotW 1.9.0 (zie Setup.FixRyujinxConfig)
        Directory.CreateDirectory(Path.GetDirectoryName(game)!);
        if (File.Exists(game) && !File.Exists(game + ".avant-botw-coop"))
            File.Copy(game, game + ".avant-botw-coop");
        var temp = game + ".tmp";
        File.WriteAllText(temp, obj.ToJsonString(new JsonSerializerOptions { WriteIndented = true }));
        File.Move(temp, game, true);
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
            Name = name, Note = note, Options = options, Current = index,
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
            Name = name, Note = note, Options = options, Current = on ? 0 : 1,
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
            Name = "VSync", Note = note, Options = options, Current = on ? 0 : 1, Recommended = 0,
            Write = (obj, opt) =>
            {
                bool value = opt.Value.GetValue<bool>();
                obj["enable_vsync"] = value;
                if (obj["vsync_mode"] != null)
                    obj["vsync_mode"] = numeric ? JsonValue.Create(value ? 0 : 1) : JsonValue.Create(value ? "Switch" : "Unbounded");
            },
        };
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
            Text(o, "memory_manager_mode", L.T("Geheugenbeheer", "Memory manager"),
                L.T("Snel is het snelst, Software het traagst.", "Fast is fastest, Software is slowest."),
                [("HostMappedUnsafe", L.T("Snel", "Fast")), ("HostMapped", "Host"), ("SoftwarePageTable", "Software")], "HostMappedUnsafe"),
            Enum(o, "dram_size", L.T("Switch-geheugen", "Switch memory"),
                L.T("BotW heeft genoeg aan 4 GB; meer kost pc-geheugen.", "BotW needs only 4 GB; more costs PC memory."),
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

    static string PcSummary()
    {
        double gb = GC.GetGCMemoryInfo().TotalAvailableMemoryBytes / (1024.0 * 1024 * 1024);
        return L.T($"Deze pc heeft {gb:0} GB werkgeheugen en {Environment.ProcessorCount} processor-threads.",
                   $"This PC has {gb:0} GB of memory and {Environment.ProcessorCount} CPU threads.")
            + (gb < 12 ? L.T(" Dat is krap: sluit je browser tijdens het spelen.", " That's tight: close your browser while playing.") : "");
    }

    // ----- venster -----

    static Form Build(List<Group> groups, string where, string pc, Func<int, int> S)
    {
        const int cardW = 350, pad = 20, gap = 16, margin = 24;
        int width = margin * 2 + groups.Count * cardW + (groups.Count - 1) * gap;
        var dialog = new Form
        {
            Text = L.T("Prestaties", "Performance"), FormBorderStyle = FormBorderStyle.FixedDialog,
            StartPosition = FormStartPosition.CenterParent, MinimizeBox = false, MaximizeBox = false,
            ShowInTaskbar = false, BackColor = Theme.Bg, ForeColor = Theme.Text, Font = Theme.Font(10f),
        };
        dialog.HandleCreated += (_, _) => Theme.DarkTitleBar(dialog.Handle);

        var title = new Label { Text = L.T("Prestaties van Zelda", "Zelda performance"), Font = Theme.Display(18f), ForeColor = Theme.Text, BackColor = Theme.Bg, AutoSize = true };
        title.Location = new Point(S(margin - 2), S(18));
        var sub = new Label { Text = where + " " + pc, Font = Theme.Font(9.5f), ForeColor = Theme.Muted, BackColor = Theme.Bg, AutoSize = true, MaximumSize = new Size(S(width - margin * 2 - 230), 0) };
        sub.Location = new Point(S(margin), S(56));
        dialog.Controls.AddRange(new Control[] { title, sub });

        // Legenda : het groene stipje boven een keuze is de aanrader voor deze pc.
        var legend = new Legend { BackColor = Theme.Bg };
        legend.SetBounds(S(width - margin - 220), S(60), S(220), S(20));
        dialog.Controls.Add(legend);

        int top = Math.Max(S(96), sub.Bottom + S(16));
        var cards = new List<Card>();
        int tallest = 0;
        for (int i = 0; i < groups.Count; i++)
        {
            var card = new Card();
            int x = S(margin + i * (cardW + gap));
            dialog.Controls.Add(card);
            var heading = new Label { Text = groups[i].Title, Font = Theme.Display(12.5f), ForeColor = Theme.Text, BackColor = Theme.Surface, AutoSize = true };
            heading.Location = new Point(S(pad), S(16));
            card.Controls.Add(heading);
            int y = S(52);
            foreach (var item in groups[i].Items)
            {
                var name = new Label { Text = item.Name, Font = Theme.Font(10f, semibold: true), ForeColor = Theme.Text, BackColor = Theme.Surface, AutoSize = true };
                name.Location = new Point(S(pad), y);
                card.Controls.Add(name);
                y += name.PreferredHeight + S(2);
                var note = new Label { Text = item.Note, Font = Theme.Font(9f), ForeColor = Theme.Muted, BackColor = Theme.Surface, AutoSize = true, MaximumSize = new Size(S(cardW - pad * 2), 0) };
                note.Location = new Point(S(pad), y);
                card.Controls.Add(note);
                y += note.PreferredSize.Height + S(8);
                var sw = new Switch(item.Options.Select(x => x.Text).ToArray(), item.Current, item.Recommended) { BackColor = Theme.Surface };
                sw.SetBounds(S(pad), y, S(cardW - pad * 2), S(32));
                card.Controls.Add(sw);
                item.Control = sw;
                y += S(32) + S(14);
            }
            card.SetBounds(x, top, S(cardW), y + S(2));
            tallest = Math.Max(tallest, card.Height);
            cards.Add(card);
        }
        foreach (var card in cards)
            card.Height = tallest;

        int footer = top + tallest + S(20);
        var recommend = new FlatButton { Text = L.T("Aanraders kiezen", "Use recommended") };
        recommend.SetBounds(S(margin), footer, S(190), S(42));
        recommend.Click += (_, _) =>
        {
            foreach (var item in groups.SelectMany(g => g.Items))
                if (item.Recommended >= 0)
                    item.Control.Selected = item.Recommended;
        };
        var save = new FlatButton { Kind = FlatButton.Kinds.Primary, Text = L.T("Opslaan", "Save"), Radius = 10 };
        save.SetBounds(S(width - margin - 180), footer, S(180), S(42));
        save.Click += (_, _) => dialog.DialogResult = DialogResult.OK;
        var cancel = new FlatButton { Kind = FlatButton.Kinds.Ghost, Text = L.T("Annuleren", "Cancel") };
        cancel.SetBounds(S(width - margin - 180 - 12 - 140), footer, S(140), S(42));
        cancel.Click += (_, _) => dialog.DialogResult = DialogResult.Cancel;
        var hint = new Label
        {
            Text = L.T("Ryujinx moet dicht zijn om op te slaan.", "Ryujinx must be closed to save."),
            Font = Theme.Font(9f), ForeColor = Theme.Muted, BackColor = Theme.Bg, AutoSize = true,
        };
        hint.Location = new Point(S(margin + 190 + 16), footer + S(12));
        dialog.Controls.AddRange(new Control[] { recommend, hint, cancel, save });
        dialog.ClientSize = new Size(S(width), footer + S(42) + S(22));
        dialog.KeyPreview = true;
        dialog.KeyDown += (_, e) =>
        {
            if (e.KeyCode == Keys.Escape)
                dialog.DialogResult = DialogResult.Cancel;
        };
        return dialog;
    }

    /// <summary>Uitleg van het groene stipje, rechts boven.</summary>
    sealed class Legend : Painted
    {
        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            Theme.Smooth(g);
            g.Clear(BackColor);
            float s = DeviceDpi / 96f, d = 6 * s;
            using var font = Theme.Font(9f);
            var text = L.T("aanrader voor deze pc", "recommended for this PC");
            var size = TextRenderer.MeasureText(text, font);
            float x = Width - size.Width - d - 6 * s;
            using (var dot = new SolidBrush(Theme.Ok))
                g.FillEllipse(dot, x, (Height - d) / 2f, d, d);
            TextRenderer.DrawText(g, text, font, new Point((int)(x + d + 6 * s), (Height - size.Height) / 2), Theme.Muted, TextFormatFlags.NoPadding);
        }
    }

    /// <summary>
    /// Schakelaar met segmenten, getekend zoals « Ik host | Ik join » op het beginscherm : het gekozen segment
    /// donkerblauw met een gletsjerblauwe streep, de aanrader met een groen stipje. Pijltjestoetsen wisselen.
    /// </summary>
    sealed class Switch : Painted
    {
        readonly string[] _options;
        readonly int _recommended;
        int _selected, _hover = -1;

        public Switch(string[] options, int selected, int recommended)
        {
            _options = options;
            _selected = selected;
            _recommended = recommended;
            Cursor = Cursors.Hand;
            TabStop = true;
            Font = Theme.Display(9.5f, bold: false);
        }

        [System.ComponentModel.DesignerSerializationVisibility(System.ComponentModel.DesignerSerializationVisibility.Hidden)]
        public int Selected
        {
            get => _selected;
            set
            {
                _selected = Math.Clamp(value, 0, _options.Length - 1);
                Invalidate();
            }
        }

        int At(int x) => Math.Clamp(x * _options.Length / Math.Max(1, Width), 0, _options.Length - 1);

        protected override void OnMouseMove(MouseEventArgs e)
        {
            int h = At(e.X);
            if (h != _hover)
            {
                _hover = h;
                Invalidate();
            }
            base.OnMouseMove(e);
        }

        protected override void OnMouseLeave(EventArgs e) { _hover = -1; Invalidate(); base.OnMouseLeave(e); }

        protected override void OnMouseDown(MouseEventArgs e)
        {
            Focus();
            Selected = At(e.X);
            base.OnMouseDown(e);
        }

        protected override bool IsInputKey(Keys keyData) => keyData is Keys.Left or Keys.Right || base.IsInputKey(keyData);

        protected override void OnKeyDown(KeyEventArgs e)
        {
            if (e.KeyCode == Keys.Left)
                Selected = _selected - 1;
            else if (e.KeyCode == Keys.Right)
                Selected = _selected + 1;
            base.OnKeyDown(e);
        }

        protected override void OnGotFocus(EventArgs e) { Invalidate(); base.OnGotFocus(e); }
        protected override void OnLostFocus(EventArgs e) { Invalidate(); base.OnLostFocus(e); }

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            Theme.Smooth(g);
            g.Clear(Parent?.BackColor ?? Theme.Surface);
            float s = DeviceDpi / 96f, radius = 7 * s;
            var outer = new RectangleF(0.5f, 0.5f, Width - 1.5f, Height - 1.5f);
            using var frame = Theme.Round(outer, radius);
            using (var fill = new SolidBrush(Theme.Bg))
                g.FillPath(fill, frame);
            var oldClip = g.Clip;
            g.SetClip(frame, CombineMode.Intersect);
            float w = outer.Width / _options.Length;
            for (int i = 0; i < _options.Length; i++)
            {
                var r = new RectangleF(outer.X + i * w, outer.Y, w, outer.Height);
                bool on = i == _selected;
                if (on || i == _hover)
                {
                    using var b = new SolidBrush(on ? Color.FromArgb(0x2B, 0x40, 0x48) : Theme.Surface2);
                    g.FillRectangle(b, r);
                }
                if (on)
                {
                    using var mark = new SolidBrush(Theme.Sheikah);
                    g.FillRectangle(mark, r.X + r.Width * 0.25f, r.Bottom - 3 * s, r.Width * 0.5f, 2.5f * s);
                }
                if (i > 0)
                {
                    using var div = new Pen(Theme.Border, 1f);
                    g.DrawLine(div, r.X, r.Y + 6 * s, r.X, r.Bottom - 6 * s);
                }
                TextRenderer.DrawText(g, _options[i], Font, Rectangle.Round(r), on ? Theme.Text : Theme.Muted,
                    TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
                if (i == _recommended)
                {
                    float d = 5 * s;
                    using var dot = new SolidBrush(Theme.Ok);
                    g.FillEllipse(dot, r.Right - d - 5 * s, r.Y + 5 * s, d, d);
                }
            }
            g.Clip = oldClip;
            using (var pen = new Pen(Focused && ShowFocusCues ? Theme.Sheikah : Theme.Border, Focused && ShowFocusCues ? 1.5f : 1f))
                g.DrawPath(pen, frame);
        }
    }
}
