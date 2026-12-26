using System.Drawing.Imaging;
using System.Runtime.InteropServices;

namespace BotwCoopLauncher;

/// <summary>
/// Laat een venster pas zien als het helemaal getekend is. Windows zet een nieuw venster meteen op het scherm en tekent dan elk
/// vakje en elke knop los; dat duurde 250 tot 900 ms en was te zien als een venster dat van boven naar beneden volloopt.
/// Nu blijft het venster eerst verborgen (DWM cloak: Windows tekent het gewoon, maar toont het niet) tot alles staat.
/// Vangnet: na <see cref="MaxMs"/> komt het hoe dan ook in beeld, ook als de draad van het venster vastzit of iets fout ging.
/// </summary>
sealed class Reveal
{
    public const int MaxMs = 1500;
    /// <summary>Zo lang wacht het venster op dingen die nog iets in beeld veranderen (eigen adres opzoeken).</summary>
    public const int ReadyMs = 150;

    [DllImport("user32.dll")] static extern bool RedrawWindow(IntPtr hwnd, IntPtr rect, IntPtr region, uint flags);
    [DllImport("user32.dll")] static extern IntPtr SendMessage(IntPtr hwnd, int msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] static extern IntPtr GetDCEx(IntPtr hwnd, IntPtr clip, int flags);
    [DllImport("user32.dll")] static extern int ReleaseDC(IntPtr hwnd, IntPtr dc);

    [DllImport("gdi32.dll")] static extern bool GdiFlush();
    [DllImport("gdi32.dll")] static extern bool BitBlt(IntPtr dest, int x, int y, int w, int h, IntPtr src, int sx, int sy, int rop);
    [DllImport("gdi32.dll")] static extern IntPtr CreateCompatibleDC(IntPtr dc);
    [DllImport("gdi32.dll")] static extern IntPtr CreateCompatibleBitmap(IntPtr dc, int w, int h);
    [DllImport("gdi32.dll")] static extern IntPtr SelectObject(IntPtr dc, IntPtr what);
    [DllImport("gdi32.dll")] static extern bool DeleteDC(IntPtr dc);
    [DllImport("gdi32.dll")] static extern bool DeleteObject(IntPtr what);

    const int WmSetRedraw = 0xB, SrcCopy = 0x00CC0020;
    const uint AllChildren = 0x80, UpdateNow = 0x100;

    readonly Action<bool> _show;   // waar = door het vangnet
    readonly System.Threading.Timer _safety;
    int _shown;

    /// <param name="show">Maakt het venster zichtbaar; wordt precies één keer aangeroepen, mogelijk vanaf een andere draad.</param>
    public Reveal(Action<bool> show, int maxMs = MaxMs)
    {
        _show = show;
        _safety = new System.Threading.Timer(_ => Show(true), null, maxMs, Timeout.Infinite);
    }

    /// <summary>Nu tonen. Mag vaker en vanaf elke draad; alleen de eerste keer telt.</summary>
    public void Show(bool bySafetyNet = false)
    {
        if (Interlocked.Exchange(ref _shown, 1) != 0)
            return;
        try { _show(bySafetyNet); }
        finally { _safety.Dispose(); }
    }

    /// <summary>
    /// Dit venster in één keer laten verschijnen. Aanroepen voordat het getoond wordt. <paramref name="ready"/>: iets waar het
    /// venster nog heel even (<see cref="ReadyMs"/>) op wacht, zodat er na het verschijnen niets verspringt. De taak die je
    /// terugkrijgt is klaar als het venster te zien is.
    /// </summary>
    public static Task Attach(Form form, Func<Task> ready = null)
    {
        var visible = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        Reveal reveal = null;
        form.HandleCreated += (_, _) =>
        {
            var hwnd = form.Handle;
            Theme.DarkTitleBar(hwnd);
            // Alleen bij het openen. Maakt WinForms het venster later opnieuw aan, dan komt het gewoon meteen in beeld.
            if (reveal != null || !Theme.Cloak(hwnd, true))
            {
                visible.TrySetResult();
                return;
            }
            // Een eigen vraag of dialoog verschijnt zacht. Het hoofdvenster niet: daar loopt het beginscherm al in over.
            var soft = form is not MainForm && Anim.On;
            if (soft)
                Anim.Alpha(hwnd, Anim.Faint);
            reveal = new Reveal(safety =>
            {
                if (soft && safety)
                    Anim.Alpha(hwnd, 1);
                else if (soft)
                    Anim.Appear(form);
                if (!Probe.Active)   // test (--startup-timing): het venster blijft verborgen
                    Theme.Cloak(hwnd, false);
                StartSplash.Close();
                Probe.Mark(safety ? "reveal-vangnet" : "reveal");
                visible.TrySetResult();
            });
        };
        form.Shown += async (_, _) =>
        {
            try
            {
                if (ready != null)
                    await Task.WhenAny(ready(), Task.Delay(ReadyMs));
                if (!form.IsDisposed && form.IsHandleCreated)
                    Paint(form.Handle);
            }
            catch (Exception)
            {
                // Tonen gaat voor: wat nog niet getekend is, komt dan een tel later.
            }
            finally
            {
                reveal?.Show();
            }
        };
        form.FormClosed += (_, _) => { reveal?.Show(); visible.TrySetResult(); };
        return visible.Task;
    }

    /// <summary>
    /// Van pagina wisselen zonder dat je het nieuwe scherm knop voor knop ziet verschijnen: de nieuwe pagina komt eerst onder de
    /// oude te liggen, wordt als één plaatje getekend en dat plaatje komt in één keer in beeld, samen met de knoppen buiten de
    /// pagina die mee veranderen (<paramref name="also"/>, aangepast door <paramref name="change"/>).
    /// </summary>
    public static void Swap(Form form, Control[] pages, Control to, Action change, params Control[] also) =>
        Anim.Over(form, () => SwapNow(form, pages, to, change, also));

    static void SwapNow(Form form, Control[] pages, Control to, Action change, Control[] also)
    {
        var from = pages.FirstOrDefault(p => p != to && p.Visible);
        if (from == null || !form.IsHandleCreated || !form.Visible || form.WindowState == FormWindowState.Minimized)
        {
            foreach (var p in pages)
                p.Visible = p == to;
            change();
            return;
        }
        from.BringToFront();
        to.Visible = true;
        change();
        var sheets = new List<(Control On, Sheet Sheet)>();
        var complete = false;
        try
        {
            foreach (var c in also.Prepend(to).Where(c => c.Width > 0 && c.Height > 0))
            {
                using var picture = new Bitmap(c.Width, c.Height, PixelFormat.Format32bppRgb);
                c.DrawToBitmap(picture, new Rectangle(Point.Empty, c.Size));
                sheets.Add((c, new Sheet(picture)));
            }
            complete = true;
        }
        catch (Exception e) when (e is ArgumentException or OutOfMemoryException or ExternalException)
        {
            // Geen plaatje: dan tekent het venster zichzelf, zoals vroeger.
        }
        // De oude pagina weg zonder dat Windows eerst een lege plek tekent.
        if (complete)
            SendMessage(from.Handle, WmSetRedraw, 0, 0);
        from.Visible = false;
        if (complete && !sheets.All(s => s.Sheet.Put(s.On.Handle)))
            form.Invalidate(true);
        foreach (var s in sheets)
            s.Sheet.Dispose();
    }

    /// <summary>Een kant-en-klaar beeld dat in één keer op een venster komt (GDI: enkele ms, met GDI+ was het tot 100 ms).</summary>
    internal sealed class Sheet : IDisposable
    {
        IntPtr _bitmap;
        public IntPtr Bitmap => _bitmap;
        public Size Size { get; }

        public Sheet(Bitmap picture) => (_bitmap, Size) = (picture.GetHbitmap(), picture.Size);

        /// <summary>Wat er nu in het venster staat, met alle knoppen en vakjes.</summary>
        public Sheet(IntPtr hwnd, Size size)
        {
            Size = size;
            Blit(hwnd, (window, memory) =>
            {
                _bitmap = CreateCompatibleBitmap(window, size.Width, size.Height);
                var old = SelectObject(memory, _bitmap);
                BitBlt(memory, 0, 0, size.Width, size.Height, window, 0, 0, SrcCopy);
                SelectObject(memory, old);
            });
        }

        /// <summary>Op het venster zetten, ook over de knoppen en vakjes die erin staan.</summary>
        public bool Put(IntPtr hwnd) => _bitmap != IntPtr.Zero && Blit(hwnd, (window, memory) =>
        {
            var old = SelectObject(memory, _bitmap);
            BitBlt(window, 0, 0, Size.Width, Size.Height, memory, 0, 0, SrcCopy);
            SelectObject(memory, old);
        });

        static bool Blit(IntPtr hwnd, Action<IntPtr, IntPtr> work)
        {
            var window = GetDCEx(hwnd, IntPtr.Zero, 0x2 /* DCX_CACHE: niet om de kinderen heen */);
            if (window == IntPtr.Zero)
                return false;
            var memory = CreateCompatibleDC(window);
            try
            {
                work(window, memory);
            }
            finally
            {
                DeleteDC(memory);
                ReleaseDC(hwnd, window);
            }
            GdiFlush();
            return true;
        }

        public void Dispose()
        {
            if (_bitmap != IntPtr.Zero)
                DeleteObject(_bitmap);
            _bitmap = IntPtr.Zero;
        }
    }

    /// <summary>
    /// Terug uit de taakbalk: Windows gooit het beeld van een klein gemaakt venster weg en het tekent zich daarna weer stuk voor
    /// stuk. Daarom net voor het klein maken het beeld bewaren en het bij het terugkomen als eerste neerzetten; het venster
    /// tekent er daarna gewoon overheen, dus oude tekst blijft nooit staan.
    /// </summary>
    public sealed class Restore
    {
        const int WmSize = 0x5, WmWindowPosChanging = 0x46, StateChanged = 0x8000;
        Sheet _last;

        /// <summary>Vanuit WndProc van het venster, voor elk bericht.</summary>
        public void Watch(Form form, ref Message m)
        {
            // Windows zet een venster dat klein gemaakt wordt op -32000.
            if (m.Msg == WmWindowPosChanging && form.Visible && form.WindowState != FormWindowState.Minimized
                && Marshal.ReadInt32(m.LParam, 2 * IntPtr.Size) == -32000 && (Marshal.ReadInt32(m.LParam, 2 * IntPtr.Size + 16) & StateChanged) != 0)
                Keep(form);
            else if (m.Msg == WmSize && m.WParam is 0 or 2 /* gewoon of maximaal */ && _last != null)
            {
                var last = _last;
                _last = null;
                using (last)
                    if (last.Size == new Size((int)(m.LParam & 0xFFFF), (int)(m.LParam >> 16 & 0xFFFF)))
                        last.Put(m.HWnd);
            }
        }

        void Keep(Form form)
        {
            _last?.Dispose();
            _last = new Sheet(form.Handle, form.ClientSize);
        }
    }

    /// <summary>Alles wat nog getekend moet worden nu meteen tekenen, ook de knoppen en vakjes.</summary>
    static void Paint(IntPtr hwnd)
    {
        RedrawWindow(hwnd, IntPtr.Zero, IntPtr.Zero, AllChildren | UpdateNow);
        Theme.Flush();
    }
}
