using System.Drawing.Drawing2D;
using System.Drawing.Text;
using System.Runtime.InteropServices;

namespace BotwCoopLauncher;

/// <summary>
/// Klein beginscherm dat er meteen na het dubbelklikken is, terwijl het echte venster nog gebouwd wordt, en dan zacht in dat
/// venster overloopt. Het wacht nergens op en houdt niets op: eigen draad, geen focus, klikken gaan erdoorheen. Staan animaties
/// uit in Windows, dan verschijnt en verdwijnt het zonder overgang.
/// </summary>
static class StartSplash
{
    delegate IntPtr WndProc(IntPtr hwnd, int msg, IntPtr w, IntPtr l);
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct WindowClass { public int Style; public WndProc Proc; public int Extra, WindowExtra; public IntPtr Instance, Icon, Cursor, Background; public string Menu, Name; }
    [StructLayout(LayoutKind.Sequential)] struct Pt { public int X, Y; }
    [StructLayout(LayoutKind.Sequential)] struct Rect { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)] struct MonitorInfo { public int Size; public Rect Monitor, Work; public int Flags; }
    [StructLayout(LayoutKind.Sequential, Pack = 1)] struct Blend { public byte Op, Flags, Alpha, Format; }
    [StructLayout(LayoutKind.Sequential)] struct Msg { public IntPtr Hwnd; public int Message; public IntPtr W, L; public int Time; public Pt At; public int Private; }

    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern short RegisterClass(ref WindowClass c);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr CreateWindowEx(int ex, string cls, string title, int style, int x, int y, int w, int h, IntPtr parent, IntPtr menu, IntPtr instance, IntPtr param);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr DefWindowProc(IntPtr hwnd, int msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] static extern bool DestroyWindow(IntPtr hwnd);
    [DllImport("user32.dll")] static extern bool SetWindowPos(IntPtr hwnd, IntPtr after, int x, int y, int w, int h, uint flags);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern bool PeekMessage(out Msg msg, IntPtr hwnd, int min, int max, int remove);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr DispatchMessage(ref Msg msg);
    [DllImport("user32.dll")] static extern bool UpdateLayeredWindow(IntPtr hwnd, IntPtr screen, IntPtr at, ref Size size, IntPtr source, ref Pt from, int key, ref Blend blend, int flags);
    [DllImport("user32.dll")] static extern bool GetCursorPos(out Pt at);
    [DllImport("user32.dll")] static extern IntPtr MonitorFromPoint(Pt at, int flags);
    [DllImport("user32.dll")] static extern bool GetMonitorInfo(IntPtr monitor, ref MonitorInfo info);
    [DllImport("user32.dll")] static extern int GetDpiForSystem();
    [DllImport("user32.dll")] static extern bool SetProcessDpiAwarenessContext(IntPtr context);
    [DllImport("user32.dll")] static extern bool SystemParametersInfo(int what, int w, out int value, int flags);
    [DllImport("gdi32.dll")] static extern IntPtr CreateCompatibleDC(IntPtr dc);
    [DllImport("gdi32.dll")] static extern IntPtr SelectObject(IntPtr dc, IntPtr what);
    [DllImport("gdi32.dll")] static extern bool DeleteDC(IntPtr dc);
    [DllImport("gdi32.dll")] static extern bool DeleteObject(IntPtr what);

    const int Layered = 0x80000, TopMost = 0x8, ToolWindow = 0x80, NoActivate = 0x08000000, ClickThrough = 0x20;
    /// <summary>Langer blijft het er nooit staan, ook niet als het echte venster niet komt.</summary>
    const int MaxMs = 15000;
    internal const int FadeInMs = 110, FadeOutMs = 200;
    static readonly Size Card = new(380, 132);

    static readonly ManualResetEventSlim Ready = new();
    static readonly TaskCompletionSource<Bitmap> Loaded = new(TaskCreationOptions.RunContinuationsAsynchronously);
    static Thread s_thread;

    /// <summary>Het spelicoon uit de cache, door het beginscherm al gelezen (null = er is er nog geen). Voor het venster zelf.</summary>
    public static Task<Bitmap> Icon => s_thread == null ? null : Loaded.Task;

    public static void Open()
    {
        // Zelfde keuze als ApplicationHighDpiMode in het project; moet vaststaan voordat er een venster is.
        SetProcessDpiAwarenessContext(new IntPtr(-2));
        s_thread = new Thread(Run) { IsBackground = true, Name = "beginscherm" };
        s_thread.SetApartmentState(ApartmentState.STA);
        s_thread.Start();
    }

    /// <summary>Het echte venster staat er: zacht verdwijnen. Mag altijd, ook als er geen beginscherm is.</summary>
    public static void Close() => Ready.Set();

    /// <summary>Test: wacht tot het beginscherm helemaal klaar is. false als dat te lang duurt.</summary>
    internal static bool WaitForTest(int ms) => s_thread == null || s_thread.Join(ms);

    /// <summary>Animaties aan in Windows (Instellingen, Toegankelijkheid, Visuele effecten)?</summary>
    internal static bool Animations() => !SystemParametersInfo(0x1042, 0, out int on, 0) || on != 0;

    static void Run()
    {
        try
        {
            Bitmap icon = null;
            try
            {
                var file = Path.Combine(Settings.WorkDir, "cache", "game-icon.jpg");
                if (File.Exists(file))
                    using (var data = new MemoryStream(File.ReadAllBytes(file)))
                    using (var image = Image.FromStream(data))
                    {
                        icon = new Bitmap(image, 128, 128);
                        Loaded.TrySetResult(new Bitmap(image));   // een eigen kopie: twee draden mogen niet hetzelfde plaatje gebruiken
                    }
            }
            catch (Exception) { }   // onleesbaar: dan zonder
            Loaded.TrySetResult(null);
            using (icon)
                Show(icon);
        }
        catch (Exception)
        {
            // Alleen versiering: het echte venster komt gewoon.
        }
        finally
        {
            Loaded.TrySetResult(null);
        }
    }

    static void Show(Bitmap icon)
    {
        GetCursorPos(out var mouse);
        var info = new MonitorInfo { Size = Marshal.SizeOf<MonitorInfo>() };
        if (!GetMonitorInfo(MonitorFromPoint(mouse, 2), ref info))   // hier zet Windows Forms straks ook het venster
            return;
        var k = GetDpiForSystem() / 96f;
        var size = new Size((int)(Card.Width * k), (int)(Card.Height * k));
        WndProc proc = DefWindowProc;
        var cls = new WindowClass { Proc = proc, Name = "BotwCoopSplash" };
        RegisterClass(ref cls);
        var hwnd = CreateWindowEx(Layered | TopMost | ToolWindow | NoActivate | ClickThrough, cls.Name, "BOTW Coop", unchecked((int)0x80000000),
            info.Work.Left + (info.Work.Right - info.Work.Left - size.Width) / 2, info.Work.Top + (info.Work.Bottom - info.Work.Top - size.Height) / 2,
            size.Width, size.Height, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero);
        if (hwnd == IntPtr.Zero)
            return;
        var dc = CreateCompatibleDC(IntPtr.Zero);
        try
        {
            if (Probe.Active)
                Theme.Cloak(hwnd, true);
            var smooth = Animations();
            using var still = new Bitmap(size.Width, size.Height, System.Drawing.Imaging.PixelFormat.Format32bppPArgb);
            using (var g = Graphics.FromImage(still))
                DrawStill(g, size, k, icon);
            using var frame = new Bitmap(size.Width, size.Height, System.Drawing.Imaging.PixelFormat.Format32bppPArgb);
            var clock = System.Diagnostics.Stopwatch.StartNew();
            long leave = -1;
            var first = true;
            while (true)
            {
                var now = clock.ElapsedMilliseconds;
                if (leave < 0 && (Ready.IsSet || now > MaxMs))
                    leave = now;
                var alpha = Alpha(now, leave < 0 ? -1 : now - leave, smooth);
                if (leave >= 0 && alpha <= 0)
                    break;
                using (var g = Graphics.FromImage(frame))
                {
                    g.CompositingMode = CompositingMode.SourceCopy;
                    g.DrawImageUnscaled(still, 0, 0);
                    g.CompositingMode = CompositingMode.SourceOver;
                    DrawMoving(g, size, k, smooth ? now / 1000f : 0.6f, icon != null);
                }
                Put(hwnd, dc, frame, (byte)(255 * alpha));
                if (first)
                {
                    SetWindowPos(hwnd, IntPtr.Zero, 0, 0, 0, 0, 0x1 | 0x2 | 0x4 | 0x10 | 0x40 /* tonen, zonder focus */);
                    Theme.Flush();
                    Probe.Mark("beginscherm");
                    first = false;
                }
                while (PeekMessage(out var m, IntPtr.Zero, 0, 0, 1))
                    DispatchMessage(ref m);
                if (leave >= 0)
                    Thread.Sleep(10);
                else
                    Ready.Wait(16);
            }
        }
        finally
        {
            DestroyWindow(hwnd);
            DeleteDC(dc);
            GC.KeepAlive(proc);
        }
    }

    /// <summary>Hoe dekkend (0 tot 1). <paramref name="leaving"/>: ms sinds het echte venster er is, of -1.</summary>
    internal static float Alpha(long shown, long leaving, bool smooth)
    {
        if (!smooth)
            return leaving >= 0 ? 0 : 1;
        var a = Math.Clamp((shown + 16) / (float)FadeInMs, 0, 1);
        if (leaving >= 0)
        {
            var t = Math.Clamp(1 - leaving / (float)FadeOutMs, 0, 1);
            a *= t * t * (3 - 2 * t);
        }
        return a;
    }

    static void Put(IntPtr hwnd, IntPtr dc, Bitmap picture, byte alpha)
    {
        var bitmap = picture.GetHbitmap(Color.FromArgb(0));
        var old = SelectObject(dc, bitmap);
        var size = picture.Size;
        var from = new Pt();
        var blend = new Blend { Alpha = alpha, Format = 1 };
        UpdateLayeredWindow(hwnd, IntPtr.Zero, IntPtr.Zero, ref size, dc, ref from, 0, ref blend, 2);
        SelectObject(dc, old);
        DeleteObject(bitmap);
    }

    internal static void DrawStill(Graphics g, Size size, float k, Image icon)
    {
        Theme.Smooth(g);
        g.TextRenderingHint = TextRenderingHint.AntiAliasGridFit;
        var all = new RectangleF(0.5f, 0.5f, size.Width - 1, size.Height - 1);
        using (var shape = Theme.Round(all, 14 * k))
        using (var fill = new LinearGradientBrush(new Rectangle(Point.Empty, size), Color.FromArgb(0x24, 0x36, 0x2E), Theme.Bg, LinearGradientMode.ForwardDiagonal))
        using (var edge = new Pen(Theme.Border, 1f))
        {
            g.FillPath(fill, shape);
            g.DrawPath(edge, shape);
        }
        var x = 28 * k;
        if (icon != null)
        {
            var card = new RectangleF(24 * k, 24 * k, 84 * k, 84 * k);
            using var shape = Theme.Round(card, 12 * k);
            var state = g.Save();
            g.SetClip(shape);
            g.DrawImage(icon, card);
            g.Restore(state);
            using var edge = new Pen(Color.FromArgb(60, Theme.Text), 1f);
            g.DrawPath(edge, shape);
            x = card.Right + 22 * k;
        }
        using var family = Theme.Display(30f);
        using var title = new Font(family.FontFamily, 36 * k, FontStyle.Regular, GraphicsUnit.Pixel);
        using var text = new SolidBrush(Theme.Text);
        g.DrawString("BOTW Coop", title, text, x - 4 * k, 26 * k);
        using var dots = new Pen(Color.FromArgb(110, Theme.Text), 2f * k) { DashPattern = new[] { 2.2f, 2.6f } };
        var (a, b) = Road(size, k, icon != null);
        g.DrawLine(dots, a, b);
    }

    /// <summary>Test (--render-test): zonder en met icoon, op 100 en 150 %.</summary>
    internal static void RenderForTest(string dir)
    {
        using var icon = Setup.CachedGameIcon() is { } file ? Image.FromFile(file) : null;
        foreach (var k in new[] { 1f, 1.5f })
            foreach (var with in new[] { false, true })
            {
                if (with && icon == null)
                    continue;
                var size = new Size((int)(Card.Width * k), (int)(Card.Height * k));
                using var picture = new Bitmap(size.Width, size.Height, System.Drawing.Imaging.PixelFormat.Format32bppPArgb);
                using (var g = Graphics.FromImage(picture))
                {
                    DrawStill(g, size, k, with ? icon : null);
                    DrawMoving(g, size, k, 0.6f, with);
                }
                picture.Save(Path.Combine(dir, $"beginscherm{(with ? "" : "-zonder-icoon")}-{k * 100:F0}.png"));
            }
    }

    static (PointF From, PointF To) Road(Size size, float k, bool icon) =>
        (new PointF((icon ? 134 : 32) * k, 92 * k), new PointF(size.Width - 32 * k, 92 * k));

    /// <summary>Een lichtje dat rustig heen en weer over de weg loopt: er gebeurt iets.</summary>
    internal static void DrawMoving(Graphics g, Size size, float k, float seconds, bool icon)
    {
        Theme.Smooth(g);
        var (a, b) = Road(size, k, icon);
        var t = (float)(0.5 - 0.5 * Math.Cos(seconds * Math.PI / 1.1));
        var x = a.X + (b.X - a.X) * t;
        using var glow = new SolidBrush(Color.FromArgb(60, Theme.Accent));
        using var dot = new SolidBrush(Theme.Accent);
        g.FillEllipse(glow, x - 10 * k, a.Y - 10 * k, 20 * k, 20 * k);
        g.FillEllipse(dot, x - 5 * k, a.Y - 5 * k, 10 * k, 10 * k);
    }
}
