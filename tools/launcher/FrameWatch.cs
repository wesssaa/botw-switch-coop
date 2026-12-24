using System.Diagnostics;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;

namespace BotwCoopLauncher;

/// <summary>
/// Testhulp (--startup-timing): kijkt vanaf een eigen draad elke paar milliseconden naar wat er van een venster al getekend is.
/// Het venster zelf is verborgen voor de gebruiker (DWM cloak), maar Windows tekent het wel. Zo is te meten of een venster in
/// een keer verschijnt of in stukken.
/// </summary>
sealed class FrameWatch
{
    [DllImport("user32.dll")] static extern IntPtr GetDCEx(IntPtr window, IntPtr clip, int flags);
    [DllImport("user32.dll")] static extern int ReleaseDC(IntPtr window, IntPtr dc);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr window);
    [DllImport("gdi32.dll")] static extern int SetStretchBltMode(IntPtr dc, int mode);
    [DllImport("gdi32.dll")] static extern bool StretchBlt(IntPtr dest, int x, int y, int w, int h, IntPtr src, int sx, int sy, int sw, int sh, int rop);

    const int Scale = 4;
    readonly IntPtr _window;
    readonly Size _size;
    readonly Func<double> _clock;
    readonly List<(double At, byte[] Pixels)> _frames = new();
    readonly Thread _thread;
    volatile bool _stop;

    public FrameWatch(IntPtr window, Size size, Func<double> clock)
    {
        (_window, _size, _clock) = (window, size, clock);
        _thread = new Thread(Run) { IsBackground = true, Priority = ThreadPriority.AboveNormal, Name = "beelden" };
        _thread.Start();
    }

    int W => _size.Width / Scale;
    int H => _size.Height / Scale;

    void Run()
    {
        using var bmp = new Bitmap(W, H, PixelFormat.Format32bppRgb);
        while (!_stop)
        {
            if (IsWindowVisible(_window))
            {
                var at = _clock();
                using (var g = Graphics.FromImage(bmp))
                {
                    var dest = g.GetHdc();
                    var src = GetDCEx(_window, IntPtr.Zero, 0x2 /* DCX_CACHE, ook de kinderen */);
                    SetStretchBltMode(dest, 3 /* COLORONCOLOR */);
                    StretchBlt(dest, 0, 0, W, H, src, 0, 0, W * Scale, H * Scale, 0x00CC0020);
                    ReleaseDC(_window, src);
                    g.ReleaseHdc(dest);
                }
                var data = bmp.LockBits(new Rectangle(0, 0, W, H), ImageLockMode.ReadOnly, PixelFormat.Format32bppRgb);
                var pixels = new byte[W * H * 4];
                Marshal.Copy(data.Scan0, pixels, 0, pixels.Length);
                bmp.UnlockBits(data);
                lock (_frames)
                    if (_frames.Count < 400 && (_frames.Count == 0 || !_frames[^1].Pixels.AsSpan().SequenceEqual(pixels)))
                        _frames.Add((at, pixels));
            }
            Thread.Sleep(1);
        }
    }

    /// <summary>De verschillende beelden sinds de vorige keer: wanneer, hoeveel er al klopt met het laatste beeld, en hoeveel wit.</summary>
    public List<string> Take(string name, string dir)
    {
        List<(double At, byte[] Pixels)> frames;
        lock (_frames)
        {
            frames = _frames.ToList();
            if (_frames.Count > 1)
                _frames.RemoveRange(0, _frames.Count - 1);   // het laatste beeld is het begin van de volgende meting
        }
        var lines = new List<string>();
        for (int n = 0; n < frames.Count; n++)
        {
            var (at, px) = frames[n];
            int same = 0, white = 0;
            for (int i = 0; i < px.Length; i += 4)
            {
                if (px[i] == frames[^1].Pixels[i] && px[i + 1] == frames[^1].Pixels[i + 1] && px[i + 2] == frames[^1].Pixels[i + 2]) same++;
                if (px[i] > 235 && px[i + 1] > 235 && px[i + 2] > 235) white++;
            }
            lines.Add($"{name}-{n:00}\t{at:F0}\tklaar {same * 400L / px.Length}%\twit {white * 400L / px.Length}%");
            using var bmp = new Bitmap(W, H, PixelFormat.Format32bppRgb);
            var data = bmp.LockBits(new Rectangle(0, 0, W, H), ImageLockMode.WriteOnly, PixelFormat.Format32bppRgb);
            Marshal.Copy(px, 0, data.Scan0, px.Length);
            bmp.UnlockBits(data);
            bmp.Save(Path.Combine(dir, $"{name}-{n:00}.png"), ImageFormat.Png);
        }
        return lines;
    }

    public void Stop() { _stop = true; _thread.Join(1000); }
}
