using System.Diagnostics;
using System.Drawing;
using System.Runtime.InteropServices;
using System.Windows.Forms;
using BotwCoopLauncher;
using Verdict = BotwCoopLauncher.LoadingState.Verdict;

// Het venster in één keer in beeld (Reveal), het laadvenster (LoadingState, GameWindows, LoadingWindow) en het icoon na een update
// (OwnIcon). De testvensters zijn verborgen (DWM cloak), staan niet in de taakbalk en krijgen geen focus: er is niets te zien.
static class StartScreenTest
{
    delegate IntPtr WndProc(IntPtr hwnd, int msg, IntPtr w, IntPtr l);
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct WindowClass { public int Style; public WndProc Proc; public int Extra, WindowExtra; public IntPtr Instance, Icon, Cursor, Background; public string Menu, Name; }

    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern short RegisterClass(ref WindowClass c);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr CreateWindowEx(int ex, string cls, string title, int style, int x, int y, int w, int h, IntPtr parent, IntPtr menu, IntPtr instance, IntPtr param);
    [DllImport("user32.dll")] static extern IntPtr DefWindowProc(IntPtr hwnd, int msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] static extern bool ShowWindow(IntPtr hwnd, int command);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr FindWindow(string cls, string title);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr hwnd);
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern int GetWindowLong(IntPtr hwnd, int index);
    [DllImport("user32.dll")] static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);
    [DllImport("user32.dll")] static extern IntPtr GetDCEx(IntPtr hwnd, IntPtr clip, int flags);
    [DllImport("user32.dll")] static extern int ReleaseDC(IntPtr hwnd, IntPtr dc);
    [DllImport("gdi32.dll")] static extern int GetPixel(IntPtr dc, int x, int y);
    [DllImport("dwmapi.dll")] static extern int DwmGetWindowAttribute(IntPtr hwnd, int what, out int value, int size);

    public static void Run(Action<string, bool> check, string dir)
    {
        Directory.CreateDirectory(dir);
        Splash(check);
        State(check);
        Places(check);
        Icons(check, dir);
        Exception error = null;
        // Reveal en het laadvenster laten vensters verborgen zolang er een meetbestand is (Probe.Active).
        var before = Probe.TimingFile;
        Probe.TimingFile = Path.Combine(dir, "meting.txt");
        var thread = new Thread(() =>
        {
            try
            {
                SetThreadDpiAwarenessContext(new IntPtr(-4));
                Reveals(check);
                Pages(check);
                Loading(check);
            }
            catch (Exception e) { error = e; }
        });
        thread.SetApartmentState(ApartmentState.STA);
        thread.Start();
        thread.Join();
        Probe.TimingFile = before;
        if (error != null)
            Console.WriteLine(error);
        check("vensters: geen fout", error == null);
    }

    static void Splash(Action<string, bool> check)
    {
        Console.WriteLine("beginscherm");
        var steps = Enumerable.Range(0, 30).Select(i => StartSplash.Alpha(i * 10, -1, true)).ToList();
        check("komt zacht op en blijft dan staan", steps[0] is > 0 and < 0.5f && steps.SequenceEqual(steps.Order()) && steps[^1] == 1);
        steps = Enumerable.Range(0, 30).Select(i => StartSplash.Alpha(1000, i * 10, true)).ToList();
        check("loopt zacht over in het venster", steps[0] == 1 && steps[5] is > 0.5f and < 1 && steps.SequenceEqual(steps.OrderDescending()) && steps[^1] == 0);
        check("venster er al tijdens het opkomen: geen sprong omhoog", StartSplash.Alpha(40, 10, true) < StartSplash.Alpha(40, -1, true));
        check("animaties uit in Windows: meteen aan en meteen weg", StartSplash.Alpha(0, -1, false) == 1 && StartSplash.Alpha(500, 0, false) == 0);
        StartSplash.Close();   // zonder beginscherm: geen fout
        check("geen beginscherm: het venster leest het icoon zelf", StartSplash.Icon == null);
        // Echt openen, onzichtbaar (Probe.Active houdt het verborgen): het sluit zichzelf als het venster er is.
        var before = Probe.TimingFile;
        Probe.TimingFile = Path.Combine(Settings.WorkDir, "meting-beginscherm.txt");
        try
        {
            StartSplash.Open();
            check("icoon klaar of niets", StartSplash.Icon.Wait(5000));
            var clock = Stopwatch.StartNew();
            while (FindWindow("BotwCoopSplash", null) != IntPtr.Zero && clock.ElapsedMilliseconds < 5000)
                Thread.Sleep(20);
            Thread.Sleep(300);
            check("ruimt zichzelf op", FindWindow("BotwCoopSplash", null) == IntPtr.Zero);
        }
        finally
        {
            Probe.TimingFile = before;
        }
    }

    // ---- het denkwerk van het laadvenster ----

    const string At = "00:00:16.655 |I| ";
    static GameLook Seen(bool window = true, bool question = false, bool picture = false, double cpu = 0) => new(false, window, question, picture, TimeSpan.FromSeconds(cpu));

    static void State(Action<string, bool> check)
    {
        Console.WriteLine("laadvenster: wanneer in beeld");
        var s = new LoadingState();
        check("begint bij Ryujinx start", s.Step == LoadingState.Steps.Emulator && s.Decide(Seen(window: false), 0) == Verdict.Show);
        var spots = new List<float> { s.Stretch.From };
        void Next(string line) { s.Feed(line); spots.Add(s.Stretch.From); }
        s.Decide(Seen(cpu: 1), 1);
        spots.Add(s.Stretch.From);
        Next(At + "Application LoadGuestApplication: Using Firmware Version: 22.0.0");
        check("daarna: spel laadt", s.Step == LoadingState.Steps.Game);
        // Heel even beeld voordat de shaders laden, zoals gezien in de code van Ryujinx: dat telt niet als begonnen.
        check("kort beeld voor het laden telt niet", s.Decide(Seen(picture: true, cpu: 3), 3) == Verdict.Show && s.Decide(Seen(cpu: 5), 5) == Verdict.Show);
        Next(At + "Loader Start: Application Loaded: Spel v1.9.0");
        Next(At + "GPU.MainThread Gpu LoadShaders: Loading 11732 shaders from the cache...");
        Next(At + "GPU.MainThread Gpu LoadShaders: Shader cache loaded.");
        for (int t = 6; t < 60; t++)
            if (s.Decide(Seen(cpu: t * 2), t) != Verdict.Show)
                check($"blijft staan tijdens het laden ({t} s)", false);
        Next(At + "KernelSvc OutputDebugString: [botw-coop] plugin geladen (build X)");
        check("mod geladen maar nog geen beeld: nog even", s.Decide(Seen(cpu: 130), 60) == Verdict.Show);
        check("eerste beeld: weg", s.Decide(Seen(picture: true, cpu: 131), 61) == Verdict.Close && s.Reason.Contains("in beeld"));
        spots.Add(s.Stretch.To);
        check("de markering gaat nooit terug", spots.SequenceEqual(spots.Order()) && spots[^1] <= 1);

        s = new LoadingState();
        s.Feed("[botw-coop] config: bestand gelezen (288 bytes)");
        check("de mod draait: weg, ook als het beeld niet te zien is", s.Step == LoadingState.Steps.Done && s.Decide(Seen(cpu: 1), 40) == Verdict.Close);
        s = new LoadingState();
        s.Feed("[botw-coop] net: verbonden met de relay");
        check("of als de mod verbinding maakt", s.Decide(Seen(cpu: 1), 40) == Verdict.Close);

        s = new LoadingState();
        var stays = true;
        for (int t = 0; t < 15; t++)
            stays &= s.Decide(Seen(picture: true, cpu: t), t) == Verdict.Show;
        check("zonder logboek: weg na 15 s beeld", stays && s.Decide(Seen(picture: true, cpu: 15), 15) == Verdict.Close);

        s = new LoadingState();
        s.Decide(Seen(cpu: 1), 1);
        check("vraag van Ryujinx: meteen opzij", s.Decide(Seen(question: true, cpu: 2), 2) == Verdict.Aside && s.Reason.Contains("vraagt"));
        for (int t = 3; t < 60; t++)
            stays &= s.Decide(Seen(question: true, cpu: 2), t) == Verdict.Aside;
        check("en zo lang de vraag openstaat", stays);
        check("pas terug als het even rustig is", s.Decide(Seen(cpu: 3), 59.5) == Verdict.Aside && s.Decide(Seen(cpu: 4), 60.5) == Verdict.Show);
        check("vraag nog voor het hoofdvenster er is", new LoadingState().Decide(Seen(window: false, question: true), 1) == Verdict.Aside);

        s = new LoadingState();
        stays = true;
        for (int t = 0; t < 10; t++)
            stays &= s.Decide(Seen(cpu: 1 + t * 0.01), t) == Verdict.Show;
        check("Ryujinx doet 10 s niets: weg", stays && s.Decide(Seen(cpu: 1.1), 10.1) == Verdict.Close && s.Reason.Contains("niets"));
        check("Ryujinx gestopt: weg", new LoadingState().Decide(new GameLook(true, false, false, false, default), 5) == Verdict.Close);
        s = new LoadingState();
        stays = true;
        for (int t = 0; t < 300; t++)
            stays &= s.Decide(Seen(cpu: t), t) == Verdict.Show;
        check("nooit langer dan 5 minuten", stays && s.Decide(Seen(cpu: 300), 300) == Verdict.Close && s.Reason.Contains("vangnet"));

        s = new LoadingState();
        s.Note("een");
        s.Note("twee");
        check("eigen regels gaan één keer mee in ryujinx.log", s.Feed("x") == "een" + Environment.NewLine + "twee" && s.Feed("y") == null && s.Feed(null) == null);
    }

    static void Places(Action<string, bool> check)
    {
        Console.WriteLine("laadvenster: plek");
        var screen = new Rectangle(0, 0, 1920, 1080);
        var window = new Rectangle(100, 100, 1280, 780);
        // Nieuwe Ryujinx: menu en titel zitten samen in de bovenste 35 punten van de inhoud. Oude: gewone titelbalk erboven.
        check("strook bovenaan blijft vrij", GameWindows.Content(window, new Rectangle(101, 100, 1278, 779), screen, 1f) == Rectangle.FromLTRB(101, 136, 1379, 879));
        check("ook op 150%", GameWindows.Content(window, new Rectangle(101, 100, 1278, 779), screen, 1.5f).Top == 154);
        check("met een gewone titelbalk: niet eroverheen", GameWindows.Content(window, new Rectangle(108, 140, 1264, 732), screen, 1f).Top == 140);
        check("gemaximaliseerd (steekt boven het scherm uit)", GameWindows.Content(new Rectangle(-8, -8, 1936, 1056), new Rectangle(0, -8, 1920, 1048), screen, 1f).Top == 36);
        check("volledig scherm: alles", GameWindows.Content(screen, screen, screen, 1f) == screen);
        check("te klein: niets", GameWindows.Content(new Rectangle(0, 0, 200, 100), new Rectangle(0, 0, 200, 100), screen, 1f).IsEmpty);
        foreach (var k in new[] { 1f, 1.25f, 1.5f, 2f })
        {
            var size = new Size((int)(640 * k), (int)(360 * k));
            var all = new Rectangle(Point.Empty, size);
            if (!all.Contains(LoadingArt.HideButton(size, k)) || !all.Contains(LoadingArt.Moving(size, k)) || LoadingArt.Moving(size, k).IntersectsWith(LoadingArt.HideButton(size, k)))
                check($"alles past op {k * 100:0}%", false);
        }
    }

    // ---- icoon na een update ----

    static void Icons(Action<string, bool> check, string dir)
    {
        Console.WriteLine("icoon na een update");
        var exe = Path.Combine(dir, "BotwCoopLauncher.exe");
        var other = Path.Combine(dir, "ander.exe");
        File.WriteAllText(exe, "x");
        File.WriteAllText(other, "x");
        var links = Directory.CreateDirectory(Path.Combine(dir, "Quick Launch", "User Pinned", "TaskBar")).FullName;
        Setup.WriteShortcut(Path.Combine(dir, "BOTW Coop.lnk"), exe);
        Setup.WriteShortcut(Path.Combine(links, "Launcher.lnk"), exe);
        Setup.WriteShortcut(Path.Combine(dir, "Ander.lnk"), other);
        File.WriteAllText(Path.Combine(dir, "Kapot.lnk"), "geen snelkoppeling");
        var found = OwnIcon.Files(new[] { dir, Path.Combine(dir, "bestaat-niet") }, exe);
        check("alleen de eigen exe en eigen snelkoppelingen", found[0] == exe
            && found.Skip(1).Select(Path.GetFileName).Order().SequenceEqual(new[] { "BOTW Coop.lnk", "Launcher.lnk" }));
        var source = Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, "..", "..", "..", "..", "launcher"));
        if (!Directory.Exists(source))
            source = Path.GetFullPath(Path.Combine(Environment.CurrentDirectory, "..", "launcher"));
        var code = Directory.GetFiles(source, "*.cs").Select(File.ReadAllText).ToArray();
        check("nergens meer alle iconen van het bureaublad opnieuw laten lezen", code.Length > 20
            && !code.Any(c => c.Contains("ASSOCCHANGED") || c.Contains("SHChangeNotify(0x08000000") || c.Contains("SHChangeNotify(0x8000000")));
    }

    // ---- vensters (verborgen) ----

    sealed class Unseen : Form
    {
        public Unseen(int w, int h)
        {
            FormBorderStyle = FormBorderStyle.None;
            StartPosition = FormStartPosition.Manual;
            Bounds = new Rectangle(60, 60, w, h);
            HandleCreated += (_, _) => Theme.Cloak(Handle, true);
        }
        protected override bool ShowWithoutActivation => true;
        protected override CreateParams CreateParams { get { var cp = base.CreateParams; cp.ExStyle |= 0x08000000 | 0x80; return cp; } }
    }

    static bool Wait(Func<bool> done, int ms = 5000)
    {
        var clock = Stopwatch.StartNew();
        while (!done())
        {
            if (clock.ElapsedMilliseconds > ms)
                return false;
            Application.DoEvents();
            Thread.Sleep(10);
        }
        return true;
    }

    static bool Cloaked(IntPtr hwnd) => DwmGetWindowAttribute(hwnd, 14, out int value, 4) >= 0 && value != 0;

    static void Reveals(Action<string, bool> check)
    {
        Console.WriteLine("venster in één keer in beeld");
        var calls = new List<bool>();
        var net = new Reveal(calls.Add, 60);
        check("vangnet: komt vanzelf in beeld", Wait(() => calls.Count == 1, 2000) && calls[0]);
        net.Show();
        check("maar één keer", calls.Count == 1);
        net = new Reveal(calls.Add, 60);
        net.Show();
        Thread.Sleep(150);
        check("op tijd klaar: het vangnet doet niets meer", calls.Count == 2 && !calls[1]);

        // Een vastzittend venster: het vangnet moet het vanaf een andere draad zichtbaar kunnen maken. Buiten beeld gezet.
        using (var form = new Unseen(20, 20) { Location = new Point(-32000, -32000) })
        {
            form.Show();
            var hidden = Cloaked(form.Handle);
            var hwnd = form.Handle;
            Task.Run(() => Theme.Cloak(hwnd, false)).Wait();
            check("zichtbaar maken kan ook als de draad van het venster vastzit", hidden && Wait(() => !Cloaked(hwnd), 1000));
        }

        using (var form = new Unseen(300, 200))
        {
            var painted = false;
            var inner = new Panel { Dock = DockStyle.Fill };
            inner.Paint += (_, _) => painted = true;
            form.Controls.Add(inner);
            var ready = new TaskCompletionSource();
            var visible = Reveal.Attach(form, () => ready.Task);
            var clock = Stopwatch.StartNew();
            form.Show();
            check("wacht hoogstens even op wat nog komt", !visible.IsCompleted && Wait(() => visible.IsCompleted, Reveal.MaxMs + 1500) && clock.ElapsedMilliseconds >= Reveal.ReadyMs - 20);
            check("en is dan helemaal getekend", painted);
        }
        using (var form = new Unseen(300, 200))
        {
            var visible = Reveal.Attach(form, () => throw new InvalidOperationException("test"));
            form.Show();
            check("een fout onderweg: toch in beeld", Wait(() => visible.IsCompleted, 3000));
        }
    }

    static int Pixel(IntPtr hwnd, int x, int y)
    {
        var dc = GetDCEx(hwnd, IntPtr.Zero, 2 /* ook over de kinderen */);
        try { return GetPixel(dc, x, y); }
        finally { ReleaseDC(hwnd, dc); }
    }

    static void Pages(Action<string, bool> check)
    {
        Console.WriteLine("van pagina wisselen");
        using var form = new Unseen(400, 300) { BackColor = Color.Black };
        Panel Page(Color color, bool visible)
        {
            var page = new Panel { Bounds = new Rectangle(0, 50, 400, 250), BackColor = color, Visible = visible };
            page.Controls.Add(new Panel { Bounds = new Rectangle(20, 20, 100, 100), BackColor = Color.White });
            form.Controls.Add(page);
            return page;
        }
        var pages = new Control[] { Page(Color.Red, true), Page(Color.Blue, false), Page(Color.Lime, false) };
        var button = new Label { Bounds = new Rectangle(0, 0, 50, 50), BackColor = Color.Red };
        form.Controls.Add(button);
        form.Show();
        Wait(() => false, 200);
        bool Only(Control page) => pages.All(p => p.Visible == (p == page));
        Reveal.Swap(form, pages, pages[1], () => button.BackColor = Color.Blue, button);
        // Nog geen enkel bericht verwerkt: alles moet er al staan, ook het vakje op de pagina en de knop erbuiten.
        check("nieuwe pagina staat er meteen helemaal", Only(pages[1]) && Pixel(form.Handle, 300, 200) == 0xFF0000 && Pixel(form.Handle, 60, 120) == 0xFFFFFF && Pixel(form.Handle, 10, 10) == 0xFF0000);
        Wait(() => false, 100);
        check("en blijft staan", Pixel(form.Handle, 300, 200) == 0xFF0000 && Pixel(form.Handle, 60, 120) == 0xFFFFFF);
        Reveal.Swap(form, pages, pages[0], () => { }, button);
        Reveal.Swap(form, pages, pages[0], () => { }, button);
        Wait(() => false, 100);
        check("terug, en twee keer dezelfde", Only(pages[0]) && Pixel(form.Handle, 300, 200) == 0x0000FF && Pixel(form.Handle, 60, 120) == 0xFFFFFF);
        pages[0].BackColor = Color.Yellow;
        Wait(() => false, 100);
        check("de pagina tekent daarna gewoon door", Pixel(form.Handle, 300, 200) == 0x00FFFF);
        form.Hide();
        Reveal.Swap(form, pages, pages[2], () => { }, button);
        form.Show();
        Wait(() => false, 100);
        check("ook als het venster niet te zien is", Only(pages[2]) && Pixel(form.Handle, 300, 200) == 0x00FF00);
    }

    static void Loading(Action<string, bool> check)
    {
        Console.WriteLine("laadvenster bij een nagedaan Ryujinx (verborgen)");
        L.Use(L.Dutch);
        using var me = Process.GetCurrentProcess();
        IntPtr Window() => FindWindow(null, "Zelda wordt geladen");
        bool Seen(IntPtr hwnd) => hwnd != IntPtr.Zero && IsWindowVisible(hwnd);
        var said = new List<string>();
        void Log(string text) { lock (said) said.Add(text); }
        string Said() { lock (said) return string.Join(" | ", said); }

        using (var game = Process.GetProcessById(me.Id))
        {
            var state = LoadingState.Of(game);
            var thread = LoadingWindow.Open(game, IntPtr.Zero, Log);
            check("in beeld nog voor Ryujinx er is", Wait(() => Seen(Window())));
            var load = Window();
            check("nooit focus, niet in de taakbalk", (GetWindowLong(load, -20) & 0x08000080) == 0x08000080);
            using var main = new Unseen(1000, 700);
            main.Show();
            var place = GameWindows.Content(main.Handle);
            check("ligt daarna over de inhoud, strook bovenaan vrij", Wait(() => GameWindows.Bounds(load) == place) && place.Top > main.Top && place.Bottom == GameWindows.Bounds(main.Handle).Bottom);
            main.Location = new Point(90, 80);
            check("gaat mee als Ryujinx verplaatst wordt", Wait(() => GameWindows.Bounds(load) == GameWindows.Content(main.Handle)));
            main.Enabled = false;   // zoals bij elke vraag van Ryujinx
            check("vraag: opzij", Wait(() => !Seen(load), 1000));
            main.Enabled = true;
            check("vraag weg: weer terug", Wait(() => Seen(load)));
            using (var error = new Unseen(300, 150))
            {
                error.Show();
                check("los foutvenster: opzij", Wait(() => !Seen(load), 1000));
            }
            check("fout weg: weer terug", Wait(() => Seen(load)));
            main.WindowState = FormWindowState.Minimized;
            check("Ryujinx klein: ook weg", Wait(() => !Seen(load), 1000));
            main.WindowState = FormWindowState.Normal;
            check("Ryujinx terug: ook terug", Wait(() => Seen(load)));

            WndProc proc = DefWindowProc;
            var cls = new WindowClass { Proc = proc, Name = "NativeWindow-test" };
            RegisterClass(ref cls);
            var child = CreateWindowEx(0, cls.Name, "NativeWindow", 0x40000000, 0, 40, 900, 600, main.Handle, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero);
            state.Feed("SurfaceFlinger CreateLayerFromId: Creating layer 1");
            Wait(() => false, 400);
            check("spel geladen, nog geen beeld: blijft", child != IntPtr.Zero && Seen(load));
            ShowWindow(child, 8);
            check("eerste beeld: weg", Wait(() => !thread.IsAlive, 2000) && Window() == IntPtr.Zero && Said().Contains("het spel is in beeld"));
            check("en de reden komt in ryujinx.log", state.Feed("x")?.Contains("[launcher] Laadvenster weg na") == true);
            GC.KeepAlive(proc);
        }
        check("nooit de focus gepakt", GameWindows.ProcessOf(GetForegroundWindow()) != me.Id);

        // Een spel dat al weg is: geen venster en geen fout.
        using (var gone = Process.Start(new ProcessStartInfo("cmd.exe", "/c exit") { CreateNoWindow = true, UseShellExecute = false }))
        {
            gone.WaitForExit();
            var thread = LoadingWindow.Open(gone, IntPtr.Zero, Log);
            check("spel meteen gestopt: niets blijft staan", Wait(() => !thread.IsAlive, 5000) && Window() == IntPtr.Zero);
        }
        using (var brief = Process.Start(new ProcessStartInfo("ping.exe", "-n 3 127.0.0.1") { CreateNoWindow = true, UseShellExecute = false, RedirectStandardOutput = true }))
        {
            var thread = LoadingWindow.Open(brief, IntPtr.Zero, Log);
            var was = Wait(() => Seen(Window()));
            check("Ryujinx stopt tijdens het laden: weg", was && Wait(() => !thread.IsAlive, 8000) && Said().Contains("gestopt"));
        }
    }
}
