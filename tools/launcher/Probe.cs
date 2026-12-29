using System.Diagnostics;

namespace BotwCoopLauncher;

/// <summary>
/// Testhulp zonder venster op het scherm (verborgen opties, doen niets in normaal gebruik):
///  --startup-timing &lt;bestand&gt; : tijden vanaf de start van het proces (venster buiten beeld, geen online vragen),
///    daarna meteen sluiten ; --render-test &lt;map&gt; [--work-dir &lt;map&gt;] [--lang nl|en] [--scale 1.5] : PNG's van het hoofdvenster, de
///    open keuzelijst, « Je vriend in beeld » en het venster Besturing, getekend met DrawToBitmap zonder iets te tonen.
/// </summary>
static class Probe
{
    public static string TimingFile;
    static readonly List<string> Lines = new();

    static bool s_write;
    /// <summary>Alleen tijden, geen beelden: het kijken kost zelf ook tijd (--startup-timing-kort).</summary>
    public static bool Short;

    public static bool Active => TimingFile != null;

    static readonly DateTime Started = StartTime();
    static DateTime StartTime() { using var p = Process.GetCurrentProcess(); return p.StartTime; }
    static double SinceProcessStart() => (DateTime.Now - Started).TotalMilliseconds;

    public static void Mark(string what)
    {
        if (TimingFile == null)
            return;
        lock (Lines)
        {
            Lines.Add($"{what}\t{SinceProcessStart():F0}");
            if (s_write)   // tijdens het opstarten niet: schrijven telt dan mee
                File.WriteAllLines(TimingFile, Lines);
        }
    }

    /// <summary>
    /// Het venster krijgt zijn gewone plek maar blijft onzichtbaar (DWM cloak, geen taakbalk, geen focus). Meet wanneer welk deel
    /// getekend is (FrameWatch, beelden naast het meetbestand), wisselt dan van pagina en sluit.
    /// </summary>
    public static void Attach(MainForm form)
    {
        var dir = Path.Combine(Path.GetDirectoryName(TimingFile)!, Path.GetFileNameWithoutExtension(TimingFile) + "-beelden");
        Directory.CreateDirectory(dir);
        foreach (var old in Directory.GetFiles(dir, "*.png"))
            File.Delete(old);
        form.ShowInTaskbar = false;
        FrameWatch watch = null;
        form.HandleCreated += (_, _) =>
        {
            Mark("handle-created");
            Theme.Cloak(form.Handle, true);
            watch?.Stop();
            if (Short)
                return;
            watch = new FrameWatch(form.Handle, form.ClientSize, SinceProcessStart);
        };
        void Take(string name)
        {
            Lines.AddRange(watch.Take(name, dir));
            File.WriteAllLines(TimingFile, Lines);
        }
        form.Shown += (_, _) =>
        {
            Mark("shown");
            form.BeginInvoke(async () =>
            {
                s_write = true;
                Mark("idle-after-shown");
                if (Short)
                {
                    await Task.Delay(700);
                    Mark("close-requested");
                    form.Close();
                    return;
                }
                await Task.Delay(1500);
                Take("start");
                foreach (var page in new[] { "settings", "log", "main" })
                {
                    Mark("naar-" + page);
                    form.ShowPageForTest(page);
                    await Task.Delay(400);
                    Take(page);
                }
                form.WindowState = FormWindowState.Minimized;
                await Task.Delay(400);
                watch.Take("klein", dir);
                Mark("terug-uit-taakbalk");
                form.WindowState = FormWindowState.Normal;
                await Task.Delay(400);
                Take("terug");
                watch.Stop();
                Mark("close-requested");
                form.Close();
            });
        };
        form.FormClosed += (_, _) => Mark("form-closed");
    }

    public static int Render(string dir, string[] args)
    {
        for (int i = 0; i < args.Length - 1; i++)
        {
            if (args[i] == "--work-dir")
                Settings.WorkDirOverride = Path.GetFullPath(args[i + 1]);
            else if (args[i] == "--lang")
                L.Use(args[i + 1] == "en" ? L.English : L.Dutch);
        }
        if (!args.Contains("--lang"))
            L.Use(Settings.Load().Language);
        Directory.CreateDirectory(dir);
        ApplicationConfiguration.Initialize();
        var suffix = L.En ? "-en" : "";
        StartSplash.RenderForTest(dir);
        // --scale 1.5 : getekend als op een scherm op 150 %.
        if (Array.IndexOf(args, "--scale") is >= 0 and var at && at + 1 < args.Length)
        {
            var zoom = float.Parse(args[at + 1], System.Globalization.CultureInfo.InvariantCulture);
            using (var g = Graphics.FromHwnd(IntPtr.Zero))
                Theme.TestZoom = zoom * 96 / g.DpiX;
            suffix = $"-{zoom * 100:F0}{suffix}";
        }

        float k = 1f;
        // Verzonnen profielen en instellingen: nooit die van deze pc in beeld.
        var fake = Path.Combine(Path.GetTempPath(), "botwcoop-render-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(Path.Combine(fake, "system"));
        File.WriteAllText(Path.Combine(fake, "system", "Profiles.json"), """{"profiles":[{"user_id":"00000000000000010000000000000000","name":"RyuPlayer"},{"user_id":"00000000000000020000000000000000","name":"Zelda co-op"}],"last_opened":"00000000000000010000000000000000"}""");
        File.WriteAllText(Path.Combine(fake, "Config.json"), """{"version":73,"res_scale":1,"max_anisotropy":-1,"graphics_backend":"Vulkan","anti_aliasing":"None","scaling_filter":"Bilinear","enable_vsync":true,"vsync_mode":"Switch","enable_shader_cache":true,"enable_ptc":true,"enable_low_power_ptc":false,"backend_threading":"Auto","memory_manager_mode":"HostMappedUnsafe","system_language":"AmericanEnglish","dram_size":"MemoryConfiguration4GiB","enable_texture_recompression":false,"enable_macro_hle":true,"input_config":[]}""");
        // --alleen besturing : alleen de pagina Besturing en het overzicht in het spel.
        if (Array.IndexOf(args, "--alleen") is >= 0 and var just && just + 1 < args.Length && args[just + 1] == "besturing")
        {
            Directory.Delete(fake, true);
            var size = Array.IndexOf(args, "--scale") is >= 0 and var s && s + 1 < args.Length ? float.Parse(args[s + 1], System.Globalization.CultureInfo.InvariantCulture) : 1;
            RenderControls(dir, suffix, v => (int)Math.Round(v * size));
            return 0;
        }
        // --alleen groot : alleen het venster op alle maten.
        if (Array.IndexOf(args, "--alleen") >= 0 && Settings.WorkDirOverride != null)
        {
            MainForm.RoomForTest = int.MaxValue;
            using (var form = new MainForm(fake, Path.Combine(AppContext.BaseDirectory, Setup.LocalModZipName)))
                k = Theme.Scale(form);
            RenderSizes(fake, dir, suffix, k);
            Directory.Delete(fake, true);
            return 0;
        }
        // Een scherm waar het venster net niet op past (1920x1080 op 150 %): alleen de kop is lager.
        MainForm.RoomForTest = (int)(660 * (Theme.TestZoom == 0 ? 1 : Theme.TestZoom)) - 30;
        using (var form = new MainForm(fake, Path.Combine(AppContext.BaseDirectory, Setup.LocalModZipName)))
        {
            CreateHidden(form);
            form.ShowRoleForTest(true, "", "192.168.1.20");
            form.ShowPageForTest("main");
            Save(form, Path.Combine(dir, $"main-laag-scherm{suffix}.png"));
        }
        MainForm.RoomForTest = int.MaxValue;   // beelden: altijd even hoog, wat het scherm van deze pc ook is
        using (var form = new MainForm(fake, Path.Combine(AppContext.BaseDirectory, Setup.LocalModZipName)))
        {
            form.StartPosition = FormStartPosition.Manual;
            form.Location = new Point(-32000, -32000);
            form.ShowInTaskbar = false;
            CreateHidden(form);
            k = Theme.Scale(form);
            form.ShowRoleForTest(true, "", "192.168.1.20");
            form.ShowPageForTest("main");
            Save(form, Path.Combine(dir, $"main{suffix}.png"));
            foreach (var guests in new[] { 1, 2, 3, 0 })
            {
                form.Guests(guests);
                if (guests > 0)
                    Save(form, Path.Combine(dir, $"main-{guests + 1}-spelers{suffix}.png"));
            }
            form.HostGoneForTest(true);
            Save(form, Path.Combine(dir, $"main-host-weg{suffix}.png"));
            form.HostGoneForTest(false);
            RenderRoles(form, dir, suffix);
            for (int section = 0; section < form.SectionsForTest; section++)
            {
                form.ShowSectionForTest(section);
                Save(form, Path.Combine(dir, $"instellingen-{section + 1}{suffix}.png"));
                // Langer dan het venster : ook het midden en het einde.
                foreach (var list in form.Controls.Find(nameof(PerformancePage), true).OfType<Panel>().Where(_ => section == 3))
                    for (int part = 2; part <= 4; part++)
                    {
                        list.AutoScrollPosition = new Point(0, (part - 1) * list.Height);
                        Save(form, Path.Combine(dir, $"instellingen-{section + 1}-deel{part}{suffix}.png"));
                    }
            }
            if (Settings.WorkDirOverride != null)   // het deel bewaart meteen: nooit in de echte instellingen
                RenderFolds(form, dir, suffix);
            form.RenderProfileDropDownForTest(Path.Combine(dir, $"dropdown{suffix}.png"));
        }
        if (Settings.WorkDirOverride != null)
            RenderSizes(fake, dir, suffix, k);
        Directory.Delete(fake, true);
        RenderLoading(dir, suffix);
        RenderProfiles(dir, suffix, v => (int)Math.Round(v * k));
        foreach (var wide in new[] { 789, 1100 })
            using (var guide = new ControlsGuide.Picture(v => (int)Math.Round(v * k)) { BackColor = Theme.Surface })
            {
                guide.Fit((int)Math.Round(wide * k));
                Save(guide, Path.Combine(dir, $"besturing-coop-knoppen-{wide}{suffix}.png"));
            }
        RenderControls(dir, suffix, v => (int)Math.Round(v * k));
        return 0;
    }

    /// <summary>Het venster groter, gemaximaliseerd op 1920x1080 en 2560x1440, en zo groot als een laptop van 1920x1200 op 125 %.</summary>
    static void RenderSizes(string fake, string dir, string suffix, float k)
    {
        var exe = Path.Combine(fake, "Ryujinx.exe");
        File.WriteAllText(exe, "");
        PadDevice xbox = new("0-00000003-045e-0000-0000-000000000001", "Xbox Series X Controller", PadKind.Xbox) { Motion = false };
        void Use(PadDevice device)
        {
            // Wat er verder in staat blijft: de pagina Prestaties leest het ook.
            var file = Path.Combine(fake, "Config.json");
            var config = File.Exists(file) ? System.Text.Json.Nodes.JsonNode.Parse(File.ReadAllText(file))!.AsObject() : new();
            config["input_config"] = new System.Text.Json.Nodes.JsonArray(RyujinxInput.Default(device, true));
            RyujinxSession.WriteJson(file, config);
        }
#if UPDATE_TEST
        RyujinxProfiles.RunningForTest = false;
#endif
        // Een venster voor alle maten: dan is ook te zien of het teruggaan klopt.
        using var form = new MainForm(fake, Path.Combine(AppContext.BaseDirectory, Setup.LocalModZipName));
        form.StartPosition = FormStartPosition.Manual;
        form.Location = new Point(-32000, -32000);
        form.ShowInTaskbar = false;
        CreateHidden(form);
        form.ShowRoleForTest(true, "", "192.168.1.20");
        var model = new ControlsModel(exe, fake, new Settings { RyujinxExe = exe }, _ => { });
        form.ModelForTest = model;
        var panel = form.ControlsForTest;
        // De maat van het scherm in beeldpunten, zonder titelbalk (31 bij 100 %).
        foreach (var (name, w, h) in new[] { ("1920x1080", 1920, 1080 - (int)(31 * k)), ("F11", 1920, 1080), ("scherm", (int)(1536 * k), (int)(960 * k)), ("2560x1440", 2560, 1440 - (int)(31 * k)), ("laptop", (int)(1536 * k), (int)(929 * k)), ("half", (int)(1250 * k), (int)(760 * k)), ("terug", (int)Math.Round(1060 * k), (int)Math.Round(660 * k)) })
        {
            if (w < 1060 * k || h < 600 * k)
                continue;
            form.SizeForTest(w, h);
            void Shot(string what) => Save(form, Path.Combine(dir, $"groot-{name}-{what}{suffix}.png"));
            form.ShowPageForTest("main");
            Shot("begin");
            form.ShowPageForTest("log");
            Shot("logboek");
            form.DialogForTest = d => { using (d) Save(d, Path.Combine(dir, $"groot-{name}-venster-{(d.Controls.OfType<InputBox>().First().Box.MaxLength == 32 ? "profielnaam" : "ontwikkelaar")}{suffix}.png")); };
            form.ShowDialogsForTest(developer: false);
            form.DialogForTest = null;
            for (int section = 0; section < form.SectionsForTest; section++)
            {
                form.ShowSectionForTest(section);
                if (section != 1)
                    Shot("instellingen-" + (section + 1));
            }
            form.ShowSectionForTest(1);
            Use(PadDevice.Keyboard);
            model.Choose(PadDevice.KeyboardMouse, []);
            panel.Found([xbox]);
            Shot("besturing");
            panel.RoomyForTest(again: true);
            Shot("besturing-vanzelf");
            panel.ClickEditForTest(true);
            panel.FoldForTest.Set(true, animate: false);
            Shot("toetsenbord");
            panel.ClickEditForTest(false);
            panel.FoldForTest.Set(true, animate: false);
            Shot("controller");
            panel.FoldForTest.Set(false, animate: false);
            panel.HelpFoldForTest.Set(true, animate: false);
            Shot("coop-knoppen");
            panel.HelpFoldForTest.Set(false, animate: false);
        }
        form.ModelForTest = null;
    }

    /// <summary>Host en gast in alle standen, de regels over de mod, het logboek en de kleine vensters.</summary>
    static void RenderRoles(MainForm form, string dir, string suffix)
    {
        void Shot(string name) => Save(form, Path.Combine(dir, $"{name}{suffix}.png"));
        form.ShowRoleForTest(false, "", null);
        Shot("gast-leeg");
        form.ShowRoleForTest(false, "192.168.1.20", null);
        Shot("gast-adres");
        form.ShowRoleForTest(true, "", null);
        Shot("host-geen-netwerk");
        form.ShowRoleForTest(true, "", null, vpn: true);
        Shot("host-geen-vpn");
        form.ShowRoleForTest(true, "", "192.168.1.20");
        form.FriendlyFireForTest(true);
        Shot("host-friendly-fire");
        form.FriendlyFireForTest(false);
        // Lange versienamen: die regels zijn het langst.
        foreach (var (name, change, zip) in new (string, Action<Settings>, string)[]
        {
            ("status-geen-bestanden", s => s.InstalledVersion = "", null),
            ("status-half", s => { s.InstalledVersion = "0.6.0-rc5-nl.7.14"; s.InstallPending = true; }, "0.6.0-rc5-nl.7.14"),
            ("status-behouden", s => { s.InstallPending = false; s.HoldVersion = true; }, "0.6.0-rc5-nl.7.15"),
            ("status-nieuwer", s => s.HoldVersion = false, "0.6.0-rc5-nl.7.15"),
        })
        {
            form.ShowStatusForTest(change, zip);
            Shot(name);
        }
        form.DialogForTest = d => { using (d) Save(d, Path.Combine(dir, $"venster-{(d.Controls.OfType<InputBox>().First().Box.MaxLength == 32 ? "profielnaam" : "ontwikkelaar")}{suffix}.png")); };
        form.ShowDialogsForTest(developer: false);
        form.DialogForTest = d => { using (d) Save(d, Path.Combine(dir, $"venster-ontwikkelaar-aan{suffix}.png")); };
        form.ShowDialogsForTest(developer: true);
        Shot("host-ontwikkelaar");
        form.DialogForTest = d => d.Dispose();
        form.ShowDialogsForTest(developer: false);
        form.DialogForTest = null;
        form.ShowStatusForTest(s => s.InstalledVersion = "", null);
        form.LogForTest(L.T("Voorbeeldregel in het logboek.", "Sample line in the log."));
        form.ShowPageForTest("log");
        Shot("logboek");
        form.ShowPageForTest("main");
    }

    /// <summary>« Profiel voor co-op » en de vraag erna, met verzonnen profielen.</summary>
    static void RenderProfiles(string dir, string suffix, Func<int, int> S)
    {
        var temp = Path.Combine(Path.GetTempPath(), "botwcoop-render-" + Guid.NewGuid().ToString("N"));
        void Shot(Form form, string name)
        {
            using (form)
            {
                form.StartPosition = FormStartPosition.Manual;
                form.Location = new Point(-32000, -32000);
                Save(form, Path.Combine(dir, $"profiel-{name}{suffix}.png"));
            }
        }
        try
        {
            Directory.CreateDirectory(Path.Combine(temp, "system"));
            File.WriteAllText(Path.Combine(temp, "system", "Profiles.json"), """{"profiles":[{"user_id":"00000000000000010000000000000000","name":"RyuPlayer"}],"last_opened":"00000000000000010000000000000000"}""");
            Form Build(string exe, string profile, bool language = false) => ProfileSetup.Build(new Settings { RyujinxExe = exe, RyujinxProfile = profile }, temp, S, _ => "", _ => "", language);
            Shot(Build("Ryujinx.exe", "", true), "kiezen");
            var error = Build("Ryujinx.exe", "Zelda co-op");
            error.Controls.Find("fout", true)[0].Text = Message(() => RyujinxProfiles.Create(temp, "RyuPlayer"));
            Shot(error, "weg-en-fout");
            Shot(Build("eden.exe", ""), "eden");
            foreach (var save in Enum.GetValues<ProfileSetup.Zelda>())
                Shot(ProfileSetup.BuildConfirm("RyuPlayer", save, S), "zeker-" + save);
        }
        finally
        {
            Directory.Delete(temp, true);
        }
    }

    static string Message(Action action)
    {
        try { action(); return ""; }
        catch (Exception e) { return e.Message; }
    }

    /// <summary>Het onderdeel Besturing en wat erbij hoort, met verzonnen controllers en een eigen lege gegevensmap.</summary>
    static void RenderControls(string dir, string suffix, Func<int, int> S)
    {
        var temp = Path.Combine(Path.GetTempPath(), "botwcoop-render-" + Guid.NewGuid().ToString("N"));
        var work = Settings.WorkDirOverride;
        void Shot(Form form, string name)
        {
            form.StartPosition = FormStartPosition.Manual;
            form.Location = new Point(-32000, -32000);
            Save(form, Path.Combine(dir, $"besturing-{name}{suffix}.png"));
        }
        try
        {
            Settings.WorkDirOverride = Path.Combine(temp, "werk");
#if UPDATE_TEST
            RyujinxProfiles.RunningForTest = false;   // ook als er net een spel loopt dezelfde beelden
#endif
            var exe = Path.Combine(temp, "ryujinx", "Ryujinx.exe");
            Directory.CreateDirectory(Path.GetDirectoryName(exe)!);
            File.WriteAllText(exe, "");
            var config = Path.Combine(temp, "data", "Config.json");
            Directory.CreateDirectory(Path.GetDirectoryName(config)!);
            PadDevice xbox = new("0-00000003-045e-0000-0000-000000000001", "Xbox Series X Controller", PadKind.Xbox) { Motion = false }, second = xbox with { Id = "1-" + xbox.Type },
                ps = new("0-00000005-054c-0000-0000-000000000002", "DualSense Wireless Controller", PadKind.PlayStation) { Motion = true };
            void Use(PadDevice device) => RyujinxSession.WriteJson(config, new System.Text.Json.Nodes.JsonObject { ["input_config"] = new System.Text.Json.Nodes.JsonArray(RyujinxInput.Default(device, true)) });
            var model = new ControlsModel(exe, Path.GetDirectoryName(config), new Settings { RyujinxExe = exe }, _ => { });
            Use(PadDevice.Keyboard);
            model.Choose(xbox, [xbox]);
            Form Host(out ControlsPanel panel)
            {
                panel = new ControlsPanel(() => model, S, Theme.Surface, _ => { }, live: false);
                var form = new Form { FormBorderStyle = FormBorderStyle.None, BackColor = Theme.Surface, ClientSize = new Size(S(803), S(332)) };
                form.Controls.Add(panel);
                return form;
            }
            using (var host = Host(out var panel))
            {
                panel.Found([xbox]);
                Shot(host, "kiezen");
                panel.Found([xbox, second, ps]);
                panel.OnPressed(new PadState(second.Id, ["A"], 0, 0, 0, 0));
                Shot(host, "drie-controllers");
                model.Add(ps, [xbox, ps]);
                panel.Found([xbox]);
                foreach (var (name, state, near) in new[] { ("toevoegen", "On", """{"nearby":[{"number":1,"name":"Stadia Test Controller"},{"number":2,"name":"Xbox Wireless Controller"}]}"""), ("toevoegen-zoeken", "On", ""), ("toevoegen-uit", "Off", "") })
                {
                    PadDevice extra = new("0-00000003-1234-0000-5678-000000000003", "Test Gamepad", PadKind.Other);
                    panel.Found(near == "" ? [xbox] : [xbox, extra]);
                    var radio = new BluetoothScan(start: false);
                    var add = panel.AddingForTest(radio);
                    radio.Line($$"""{"radio":"{{state}}"}""");
                    radio.Line(near);
                    Save(add.Window, Path.Combine(dir, $"besturing-{name}{suffix}.png"));
                    Shot(host, name + "-pagina");
                }
                panel.AddFoldForTest.Set(false, animate: false);
                panel.Found([xbox, ps]);
                panel.HelpFoldForTest.Set(true, animate: false);
                Shot(host, "coop-knoppen-open");
                panel.HelpFoldForTest.Set(false, animate: false);
                panel.ClickEditForTest(true);
                Shot(host, "andere-kaart");
                Save(panel.LayoutHostForTest, Path.Combine(dir, $"besturing-andere-indeling{suffix}.png"));
                panel.ClickEditForTest(false);
                Shot(host, "knoppen-net-open");
                var buttons = panel.LayoutForTest;
                buttons.OnPressed(new PadState(xbox.Id, ["RightTrigger"], 0.6f, -0.5f, 0, 0));
                buttons.Wait(RyujinxInput.PadSlots.First(x => x.Key == "A"));
                Save(buttons, Path.Combine(dir, $"besturing-knoppen{suffix}.png"));
                panel.FoldForTest.Set(false, animate: false);
                model.Choose(ps, [xbox, second, ps]);
                panel.Found([xbox, second, ps]);
                Shot(host, "beweging");
                panel.Found([]);
                Shot(host, "niet-aangesloten");
            }
            using (var owner = new Form { ClientSize = new Size(S(900), S(600)) })
            using (var notice = new ControlsNotice(owner, S, model, xbox, true, _ => { }))
                Shot(notice, "melding");
            using (var owner = new Form { ClientSize = new Size(S(900), S(600)) })
            using (var notice = ControlsNotice.New(owner, S, ps, () => { }))
                Shot(notice, "melding-nieuw");
            using (var question = ControlsQuestion.Build(S, ControlsWatch.MissingTitle, ControlsWatch.MissingText(xbox.Title), ControlsWatch.MissingAnswers, _ => { }))
                Shot(question, "geen-controller");
            Use(PadDevice.Keyboard);
            using (var host = Host(out var panel))
            {
                panel.Found([]);
                Shot(host, "toetsenbord");
                panel.ClickEditForTest(false);
                Save(panel.LayoutHostForTest, Path.Combine(dir, $"besturing-gewone-controller{suffix}.png"));
                panel.FoldForTest.Set(false, animate: false);
                panel.ScrollForTest(10000);
                Shot(host, "toetsenbord-onder");
                panel.ScrollForTest(0);
                panel.Found([ps]);
                Shot(host, "toetsenbord-met-controller");
                PadDevice unsure = new("0-00000003-1234-0000-0000-000000000003", "Test Gamepad", PadKind.Other);
                model.Choose(unsure, []);
                panel.Found([]);
                Shot(host, "sensor-niet-zeker");
                Use(PadDevice.Keyboard);
                panel.Found([ps]);
                panel.ClickEditForTest(true);
                panel.FoldForTest.Set(true, animate: false);
                Save(panel.LayoutForTest, Path.Combine(dir, $"besturing-toetsen{suffix}.png"));
            }
            model.Choose(PadDevice.KeyboardMouse, []);
            using (var host = Host(out var panel))
            {
                panel.Found([]);
                Shot(host, "muis");
                panel.ScrollForTest(10000);
                Shot(host, "muis-onder");
                panel.ScrollForTest(0);
                foreach (var side in new[] { false, true })
                {
                    var mouse = KeyMouse.Default();
                    mouse.Side = side;
                    model.SaveMouse(mouse);
                    panel.FoldForTest.Set(true, animate: false);
                    if (side)
                        Shot(host, "muis-open");
                    Save(panel.MouseLayoutForTest, Path.Combine(dir, $"besturing-muis-{(side ? "zijknoppen" : "gewoon")}{suffix}.png"));
                    if (side)
                    {
                        // Breed: toetsenbord, muis en controller naast elkaar.
                        panel.MouseLayoutForTest.Place(1251);
                        Save(panel.MouseLayoutForTest, Path.Combine(dir, $"besturing-muis-zijknoppen-breed{suffix}.png"));
                        continue;
                    }
                    var layout = panel.MouseLayoutForTest;
                    layout.PointForTest("ZL");
                    Save(layout, Path.Combine(dir, $"besturing-muis-aangewezen{suffix}.png"));
                    layout.Wait("R");
                    layout.Take("E");
                    Save(layout, Path.Combine(dir, $"besturing-muis-dubbel{suffix}.png"));
                    panel.FoldForTest.Set(false, animate: false);
                }
            }
            using (var host = Host(out var panel))
            {
                panel.Found([]);
                panel.FoldForTest.Set(true, animate: false);
                foreach (var s in Situations.Own)
                {
                    panel.MouseLayoutForTest.Go(s);
                    panel.MouseLayoutForTest.Place(1251);
                    Save(panel.MouseLayoutForTest, Path.Combine(dir, $"besturing-situatie-{Situations.Saved(s)}{suffix}.png"));
                    if (s == Situation.Motor)
                    {
                        panel.MouseLayoutForTest.Place(768);
                        Save(panel.MouseLayoutForTest, Path.Combine(dir, $"besturing-situatie-{Situations.Saved(s)}-smal{suffix}.png"));
                    }
                    var (entry, mouse) = KeyMouse.Default().Under(KeyMouse.Layout(), s);
                    foreach (var percent in new[] { 80, 100, 170 })
                        using (var picture = new KeyMouseHudArt(mouse, entry, true, true, "F7", 1920, s, percent).Draw(loose: percent == 170))
                            picture.Save(Path.Combine(dir, $"overzicht-{Situations.Saved(s)}-{percent}{suffix}.png"));
                }
            }
            foreach (var wide in new[] { 1536, 1597, 1920 })
                foreach (var side in new[] { true, false })
                    using (var picture = new KeyMouseHudArt(KeyMouse.Default(), KeyMouse.Layout(), true, side, "F7", wide).Draw(loose: wide == 1597))
                        picture.Save(Path.Combine(dir, $"overzicht-{wide}{(side ? "" : "-gewoon")}{suffix}.png"));
            using (var question = ControlsQuestion.Build(S, ControlsWatch.MouseTitle, ControlsWatch.MouseText, ControlsWatch.MouseAnswers, _ => { }))
                Shot(question, "muis-vraag");
        }
        finally
        {
            Settings.WorkDirOverride = work;
            Directory.Delete(temp, true);
        }
    }

    static IEnumerable<Control> Inside(Control c) => c.Controls.Cast<Control>().SelectMany(x => Inside(x).Prepend(x));

    /// <summary>« Je vriend in beeld » (FoldOut): dicht, halverwege de beweging, open en doorgescrold.</summary>
    static void RenderFolds(MainForm form, string dir, string suffix)
    {
        form.ShowSectionForTest(2);
        var fold = Inside(form).OfType<FoldOut>().First(f => f.Controls[0] is PartnerHudPanel);
        void Shot(string name) => Save(form, Path.Combine(dir, $"vriend-{name}{suffix}.png"));
        Shot("1-dicht");
        fold.Set(true, animate: true);
        fold.Frame(0.2);
        Shot("2-halverwege");
        fold.Frame(1);
        Shot("3-open");
        var area = Inside(form).OfType<ScrollArea>().First(a => Inside(a).Contains(fold));
        area.Offset = area.ContentHeight;
        Shot("4-onderaan");
        Inside(fold).OfType<Toggle>().Skip(3).First().Checked = true;   // het losse venstertje, met alles wat erbij hoort
        fold.Frame(1);
        Save(fold, Path.Combine(dir, $"vriend-5-alles{suffix}.png"));
        area.Offset = area.ContentHeight;
        Shot("6-venstertje-onderaan");
        fold.Set(false, animate: false);
        Shot("7-weer-dicht");
    }

    /// <summary>Het laadvenster: klein (voor Ryujinx er is) en over Ryujinx heen, op 100% en 150%, bij elke stap.</summary>
    static void RenderLoading(string dir, string suffix)
    {
        using var icon = Setup.CachedGameIcon() is { } path ? Image.FromFile(path) : null;
        foreach (var k in new[] { 1f, 1.5f })
            foreach (var (name, size, step, spot, slow) in new[]
            {
                ("1-ryujinx-start", new Size(640, 360), LoadingState.Steps.Emulator, 0.14f, false),
                ("2-spel-laadt", new Size(1280, 743), LoadingState.Steps.Game, 0.68f, false),
                ("3-duurt-lang", new Size(1280, 743), LoadingState.Steps.Game, 0.88f, true),
            })
            {
                var pixels = new Size((int)(size.Width * k), (int)(size.Height * k));
                using var bmp = new Bitmap(pixels.Width, pixels.Height);
                using (var g = Graphics.FromImage(bmp))
                {
                    LoadingArt.DrawStill(g, pixels, k, step, slow, icon);
                    LoadingArt.DrawMoving(g, pixels, k, spot, 0.9f);
                }
                bmp.Save(Path.Combine(dir, $"laadvenster-{name}-{k * 100:0}{suffix}.png"), System.Drawing.Imaging.ImageFormat.Png);
            }
    }

    /// <summary>Alle vensters aanmaken zonder iets te tonen (CreateControl slaat onzichtbare kinderen anders over).</summary>
    public static void CreateHidden(Control c)
    {
        var create = typeof(Control).GetMethod("CreateControl", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance,
            null, new[] { typeof(bool) }, null);
        if (create != null)
            create.Invoke(c, new object[] { true });
        else
            c.CreateControl();
        foreach (Control child in c.Controls)
            CreateHidden(child);
    }

    static void Save(Control c, string path)
    {
        CreateHidden(c);
        using var bmp = new Bitmap(c is Form f ? f.ClientSize.Width : c.Width, c is Form g ? g.ClientSize.Height : c.Height);
        // Alleen het clientgebied (zonder titelbalk van het systeem).
        using (var full = new Bitmap(c.Width, c.Height))
        {
            c.DrawToBitmap(full, new Rectangle(Point.Empty, c.Size));
            if (c is Form form)
            {
                var origin = form.PointToScreen(Point.Empty);
                int dx = origin.X - form.Left, dy = origin.Y - form.Top;
                using var gr = Graphics.FromImage(bmp);
                gr.DrawImage(full, new Rectangle(0, 0, bmp.Width, bmp.Height), new Rectangle(dx, dy, bmp.Width, bmp.Height), GraphicsUnit.Pixel);
            }
            else
            {
                using var gr = Graphics.FromImage(bmp);
                gr.DrawImage(full, 0, 0);
            }
        }
        bmp.Save(path, System.Drawing.Imaging.ImageFormat.Png);
    }
}
