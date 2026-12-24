using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;

namespace BotwCoopLauncher;

/// <summary>Kijkt van buitenaf naar de vensters van Ryujinx, zonder er iets aan te veranderen.</summary>
static class GameWindows
{
    delegate bool EnumProc(IntPtr hwnd, IntPtr data);
    [StructLayout(LayoutKind.Sequential)] public struct Rect { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)] struct MonitorInfo { public int Size; public Rect Monitor, Work; public int Flags; }

    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc callback, IntPtr data);
    [DllImport("user32.dll")] static extern bool EnumChildWindows(IntPtr parent, EnumProc callback, IntPtr data);
    [DllImport("user32.dll")] static extern int GetWindowThreadProcessId(IntPtr hwnd, out int pid);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr hwnd);
    [DllImport("user32.dll")] static extern bool IsWindowEnabled(IntPtr hwnd);
    [DllImport("user32.dll")] static extern bool IsIconic(IntPtr hwnd);
    [DllImport("user32.dll")] static extern bool IsWindow(IntPtr hwnd);
    [DllImport("user32.dll")] static extern IntPtr GetWindow(IntPtr hwnd, int what);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr hwnd, out Rect rect);
    [DllImport("user32.dll")] static extern bool GetClientRect(IntPtr hwnd, out Rect rect);
    [DllImport("user32.dll")] static extern bool ClientToScreen(IntPtr hwnd, ref Point point);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassName(IntPtr hwnd, StringBuilder name, int max);
    [DllImport("user32.dll")] static extern IntPtr MonitorFromWindow(IntPtr hwnd, int flags);
    [DllImport("user32.dll")] static extern bool GetMonitorInfo(IntPtr monitor, ref MonitorInfo info);
    [DllImport("user32.dll")] static extern int GetDpiForWindow(IntPtr hwnd);

    const int Owner = 4;
    /// <summary>Bovenste strook van Ryujinx (titel, menu en de knoppen om te verplaatsen, klein te maken of te sluiten).</summary>
    const int TitleStrip = 36;

    public static float Scale(IntPtr hwnd) => GetDpiForWindow(hwnd) is > 0 and var dpi ? dpi / 96f : 1f;
    public static bool Exists(IntPtr hwnd) => hwnd != IntPtr.Zero && IsWindow(hwnd);
    public static bool Hidden(IntPtr hwnd) => !IsWindowVisible(hwnd) || IsIconic(hwnd);
    public static int ProcessOf(IntPtr hwnd) { GetWindowThreadProcessId(hwnd, out int pid); return pid; }
    public static Rectangle Bounds(IntPtr hwnd) => GetWindowRect(hwnd, out var r) ? Rectangle.FromLTRB(r.Left, r.Top, r.Right, r.Bottom) : Rectangle.Empty;

    static string ClassOf(IntPtr hwnd)
    {
        var name = new StringBuilder(128);
        GetClassName(hwnd, name, name.Capacity);
        return name.ToString();
    }

    /// <summary>
    /// Het hoofdvenster en wat er te zien is. Elk ander zichtbaar venster van Ryujinx telt als vraag: zo laat het al zijn
    /// meldingen zien (geen sleutels, geen firmware, controller kiezen, fout), en het hoofdvenster is dan meestal geblokkeerd.
    /// </summary>
    /// <param name="ignore">Eigen venster dat niet meetelt (test: alles in één proces).</param>
    public static (IntPtr Main, bool Question, bool Picture) Look(int pid, IntPtr ignore = default)
    {
        var tops = new List<(IntPtr Window, long Area)>();
        EnumWindows((hwnd, _) =>
        {
            if (hwnd != ignore && IsWindowVisible(hwnd) && ProcessOf(hwnd) == pid)
            {
                var b = Bounds(hwnd);
                if (IsIconic(hwnd) || (b.Width > 1 && b.Height > 1))
                    tops.Add((hwnd, IsIconic(hwnd) ? long.MaxValue : (long)b.Width * b.Height));
            }
            return true;
        }, IntPtr.Zero);
        // Hoofdvenster: zonder eigenaar en groot (Ryujinx is nooit kleiner dan 800 x 500); een los foutvenster is kleiner.
        var main = tops.Where(t => t.Area >= 600 * 400 && GetWindow(t.Window, Owner) == IntPtr.Zero)
            .OrderByDescending(t => t.Area).Select(t => t.Window).FirstOrDefault();
        var question = tops.Any(t => t.Window != main) || (main != IntPtr.Zero && !IsWindowEnabled(main));
        var picture = false;
        if (main != IntPtr.Zero)
            EnumChildWindows(main, (hwnd, _) =>
            {
                picture |= IsWindowVisible(hwnd) && ClassOf(hwnd).StartsWith("NativeWindow", StringComparison.Ordinal);
                return !picture;
            }, IntPtr.Zero);
        return (main, question, picture);
    }

    /// <summary>
    /// De plek voor het laadvenster: over de inhoud van Ryujinx, maar nooit over de strook bovenaan, zodat verplaatsen, klein
    /// maken en sluiten altijd kan. Op volledig scherm is er geen strook. Leeg = daar past het niet.
    /// </summary>
    public static Rectangle Content(IntPtr main)
    {
        var origin = Point.Empty;
        if (!GetClientRect(main, out var c) || !ClientToScreen(main, ref origin))
            return Rectangle.Empty;
        var info = new MonitorInfo { Size = Marshal.SizeOf<MonitorInfo>() };
        var screen = GetMonitorInfo(MonitorFromWindow(main, 2), ref info)
            ? Rectangle.FromLTRB(info.Monitor.Left, info.Monitor.Top, info.Monitor.Right, info.Monitor.Bottom) : Rectangle.Empty;
        return Content(Bounds(main), new Rectangle(origin, new Size(c.Right, c.Bottom)), screen, Scale(main));
    }

    internal static Rectangle Content(Rectangle window, Rectangle client, Rectangle screen, float k)
    {
        if (client != screen)
        {
            var top = Math.Max(client.Top, Math.Max(window.Top, screen.Top) + (int)Math.Ceiling(TitleStrip * k));
            client = Rectangle.FromLTRB(client.Left, top, client.Right, Math.Max(top, client.Bottom));
        }
        return client.Width < 300 * k || client.Height < 200 * k ? Rectangle.Empty : client;
    }
}
