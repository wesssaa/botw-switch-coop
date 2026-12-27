using System.Runtime.InteropServices;
using System.Text;

namespace BotwCoopLauncher;

/// <summary>
/// Haalt de muisaanwijzer weg zolang de muis de camera draait. Windows laat het venster onder de muis de aanwijzer kiezen, en vraagt dat
/// pas als de muis beweegt. Daarom een stip van ons zelf onder de vastgezette muis, die daar altijd bovenop blijft, en een zetje als er
/// niets beweegt. Elke 0,1 s kijken we of het ook echt zo is. De stip vangt ook de klikken op, zodat een dubbelklik niet het volledige
/// scherm van Ryujinx omzet.
/// </summary>
sealed class HiddenPointer : IDisposable
{
    readonly Action<string> _log;
    readonly Cover _cover = new();
    Point _at;
    bool _on, _told;
    long _checked, _since;

    public HiddenPointer(Action<string> log) => _log = log;

    /// <summary>Wat er boven het spel te zien is.</summary>
    public enum Seen { Gone, Showing, Unknown }

    /// <summary>De aanwijzer weg en de muis vast op dit punt. Mag bij elke tik; alleen wat niet klopt gebeurt opnieuw.</summary>
    public void Hide(Point middle, long now)
    {
        var spot = new Rectangle(middle.X - 2, middle.Y - 2, 6, 6);
        // Twee punten breed in plaats van een: dan komt elke beweging van de muis bij onze stip aan.
        var clip = new RECT { Left = middle.X, Top = middle.Y, Right = middle.X + 2, Bottom = middle.Y + 2 };
        var start = !_on || middle != _at;
        if (start)
        {
            (_on, _at, _checked, _since) = (true, middle, now, 0);
            _cover.Put(spot);
        }
        // Windows laat de muis bij elke wissel van venster weer vrij: dan opnieuw.
        if (start || !GetClipCursor(out var is_) || is_.Left != clip.Left || is_.Top != clip.Top || is_.Right != clip.Right || is_.Bottom != clip.Bottom)
        {
            ClipCursor(ref clip);
            Nudge(middle);
        }
        if (start || now - _checked < 100)
            return;
        _checked = now;
        var above = WindowFromPoint(middle);
        if (above != _cover.Handle)
            _cover.Put(spot);
        if (above == _cover.Handle && Look() != Seen.Showing)
        {
            _since = 0;
            return;
        }
        Nudge(middle);
        if (_since == 0)
            _since = now;
        else if (now - _since > 1500 && !_told && Look() == Seen.Showing)
        {
            _told = true;
            _log?.Invoke(L.T($"De muisaanwijzer blijft in beeld. Eronder ligt: {Describe(WindowFromPoint(middle))}.", $"The mouse pointer stays visible. Below it is: {Describe(WindowFromPoint(middle))}."));
        }
    }

    /// <summary>Muis los en de aanwijzer terug.</summary>
    public void Show()
    {
        if (!_on)
            return;
        _on = false;
        ClipCursor(IntPtr.Zero);
        _cover.Hide();
        Nudge(_at);   // anders komt hij pas terug als je beweegt
    }

    /// <summary>Alleen de muis los, vanaf elke draad (het programma stopt).</summary>
    public static void Release() => ClipCursor(IntPtr.Zero);

    /// <summary>Is de aanwijzer op dit moment te zien? Dit is wat Windows echt toont, van welk programma ook.</summary>
    public static Seen Look()
    {
        var info = new CURSORINFO { Size = Marshal.SizeOf<CURSORINFO>() };
        if (!GetCursorInfo(ref info))
            return Seen.Unknown;   // vergrendeld scherm of een ander bureaublad
        return (info.Flags & 1) != 0 && info.Cursor != IntPtr.Zero ? Seen.Showing : Seen.Gone;
    }

    static string Describe(IntPtr hwnd)
    {
        if (hwnd == IntPtr.Zero)
            return "?";
        var name = new StringBuilder(80);
        _ = GetClassNameW(hwnd, name, name.Capacity);
        try
        {
            using var process = System.Diagnostics.Process.GetProcessById(GameWindows.ProcessOf(hwnd));
            return $"{process.ProcessName} ({name})";
        }
        catch (Exception e) when (e is ArgumentException or InvalidOperationException) { return name.ToString(); }
    }

    /// <summary>Windows opnieuw laten vragen welke aanwijzer het moet zijn. Dit draait de camera niet: die leest de muis zelf.</summary>
    static void Nudge(Point p)
    {
        SetCursorPos(p.X + 1, p.Y);
        SetCursorPos(p.X, p.Y);
    }

    public void Dispose()
    {
        Show();
        _cover.Dispose();
    }

    internal Form CoverForTest => _cover;

    /// <summary>De stip: bijna doorzichtig, neemt nooit de toetsen over.</summary>
    sealed class Cover : Form
    {
        public Cover()
        {
            FormBorderStyle = FormBorderStyle.None;
            StartPosition = FormStartPosition.Manual;
            ShowInTaskbar = false;
            TopMost = true;
            BackColor = Color.Black;
            Opacity = 0.01;
        }

        /// <summary>Hier, zichtbaar en helemaal bovenop, zonder de focus te nemen.</summary>
        public void Put(Rectangle where)
        {
            if (!Visible)
                Show();
            SetWindowPos(Handle, new IntPtr(-1), where.X, where.Y, where.Width, where.Height, 0x10 /* geen focus */);
        }

        protected override bool ShowWithoutActivation => true;

        protected override CreateParams CreateParams
        {
            get
            {
                var p = base.CreateParams;
                p.ExStyle |= 0x08000000 | 0x80;   // neemt de focus niet, niet in Alt+Tab
                return p;
            }
        }

        protected override void WndProc(ref Message m)
        {
            switch (m.Msg)
            {
                case 0x20:   // WM_SETCURSOR: helemaal geen aanwijzer
                    SetCursor(IntPtr.Zero);
                    m.Result = 1;
                    return;
                case 0x21:   // WM_MOUSEACTIVATE: niet activeren
                    m.Result = 3;
                    return;
                case 0x24:   // WM_GETMINMAXINFO: Windows maakt een venster anders niet zo klein
                    base.WndProc(ref m);
                    Marshal.WriteInt64(m.LParam, 24, 0);
                    return;
            }
            base.WndProc(ref m);
        }
    }

    [StructLayout(LayoutKind.Sequential)] struct RECT { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)] struct CURSORINFO { public int Size, Flags; public IntPtr Cursor; public Point At; }
    [DllImport("user32.dll")] static extern bool GetCursorInfo(ref CURSORINFO info);
    [DllImport("user32.dll")] static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] static extern IntPtr SetCursor(IntPtr cursor);
    [DllImport("user32.dll")] static extern IntPtr WindowFromPoint(Point p);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassNameW(IntPtr hwnd, StringBuilder name, int max);
    [DllImport("user32.dll")] static extern bool SetWindowPos(IntPtr hwnd, IntPtr after, int x, int y, int w, int h, uint flags);
    [DllImport("user32.dll")] static extern bool ClipCursor(ref RECT rect);
    [DllImport("user32.dll")] static extern bool ClipCursor(IntPtr none);
    [DllImport("user32.dll")] static extern bool GetClipCursor(out RECT rect);
}
