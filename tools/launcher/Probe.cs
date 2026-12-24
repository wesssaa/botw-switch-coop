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
        // --scale 1.5 : alleen de vensters over de besturing, getekend als op 150 %.
        if (Array.IndexOf(args, "--scale") is >= 0 and var at && at + 1 < args.Length)
        {
            var zoom = float.Parse(args[at + 1], System.Globalization.CultureInfo.InvariantCulture);
            using (var g = Graphics.FromHwnd(IntPtr.Zero))
                Theme.TestZoom = zoom * 96 / g.DpiX;
            RenderControls(dir, $"-{zoom * 100:F0}{suffix}", v => (int)Math.Round(v * zoom));
            return 0;
        }

        float k = 1f;
        using (var form = new MainForm(null, Path.Combine(AppContext.BaseDirectory, Setup.LocalModZipName)))
        {
            form.StartPosition = FormStartPosition.Manual;
            form.Location = new Point(-32000, -32000);
            form.ShowInTaskbar = false;
            CreateHidden(form);
            k = form.DeviceDpi / 96f;
            Save(form, Path.Combine(dir, $"main{suffix}.png"));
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
        RenderLoading(dir, suffix);
        using (var guide = ControlsGuide.Build(v => (int)Math.Round(v * k)))
        {
            guide.StartPosition = FormStartPosition.Manual;
            guide.Location = new Point(-32000, -32000);
            guide.ShowInTaskbar = false;
            Save(guide, Path.Combine(dir, $"controls{suffix}.png"));
        }
        RenderControls(dir, suffix, v => (int)Math.Round(v * k));
        return 0;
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
                panel.Found([xbox, ps]);
                using var buttons = new ButtonsWindow(model, panel, S);
                Shot(buttons, "knoppen-net-open");
                buttons.OnPressed(new PadState(xbox.Id, ["RightTrigger"], 0.6f, -0.5f, 0, 0));
                buttons.Wait(RyujinxInput.PadSlots.First(x => x.Key == "A"));
                Shot(buttons, "knoppen");
                model.Choose(ps, [xbox, second, ps]);
                panel.Found([xbox, second, ps]);
                Shot(host, "beweging");
                panel.Found([]);
                Shot(host, "niet-aangesloten");
            }
            using (var owner = new Form { ClientSize = new Size(S(900), S(600)) })
            using (var notice = new ControlsNotice(owner, S, model, xbox, true, _ => { }))
                Shot(notice, "melding");
            using (var question = ControlsQuestion.Build(S, ControlsWatch.MissingTitle, ControlsWatch.MissingText(xbox.Title), ControlsWatch.MissingAnswers, _ => { }))
                Shot(question, "geen-controller");
            Use(PadDevice.Keyboard);
            using (var host = Host(out var panel))
            {
                panel.Found([]);
                Shot(host, "toetsenbord");
                panel.Found([ps]);
                Shot(host, "toetsenbord-met-controller");
                using var buttons = new ButtonsWindow(model, panel, S);
                Shot(buttons, "toetsen");
            }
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
        var area = Inside(form).OfType<ScrollArea>().First();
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
