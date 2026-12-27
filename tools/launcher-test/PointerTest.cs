using System.Runtime.InteropServices;
using BotwCoopLauncher;

/// <summary>
/// De muisaanwijzer boven het spel (HiddenPointer). Op het verborgen bureaublad van WindowTest kan alles behalve de echte aanwijzer:
/// die bestaat alleen op het scherm zelf. Dat laatste meet  UpdateTest.exe --aanwijzer  in vier tellen, zonder zichtbaar venster; houd
/// de muis dan even stil. Het vergelijkt ook met de stip van V1.2.
/// </summary>
static class PointerTest
{
    public const string Option = "--aanwijzer";

    [DllImport("user32.dll")] static extern IntPtr GetCursor();
    [DllImport("user32.dll")] static extern IntPtr SetCursor(IntPtr cursor);
    [DllImport("user32.dll")] static extern IntPtr WindowFromPoint(Point p);
    [DllImport("user32.dll")] static extern IntPtr SendMessage(IntPtr hwnd, int msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] static extern int GetWindowLong(IntPtr hwnd, int index);

    /// <summary>Op het verborgen bureaublad.</summary>
    public static void Hidden(Action<string, bool> check)
    {
        var middle = new Point(400, 300);
        using var game = new Form { FormBorderStyle = FormBorderStyle.None, StartPosition = FormStartPosition.Manual, Bounds = new Rectangle(100, 100, 700, 500), ShowInTaskbar = false };
        game.Show();
        using var pointer = new HiddenPointer(null);
        pointer.Hide(middle, 1000);
        var cover = pointer.CoverForTest;
        check("aanwijzer: onze stip ligt onder de muis, en is klein", WindowFromPoint(middle) == cover.Handle && WindowFromPoint(middle + new Size(1, 0)) == cover.Handle && cover.Width <= 6 && cover.Height <= 6);
        SetCursor(Cursors.Arrow.Handle);
        var answer = SendMessage(cover.Handle, 0x20, cover.Handle, (IntPtr)(0x200 << 16 | 1));
        check("aanwijzer: vraagt Windows welke, dan is het antwoord geen", answer == 1 && GetCursor() == IntPtr.Zero);
        check("aanwijzer: de stip neemt de focus nooit", SendMessage(cover.Handle, 0x21, IntPtr.Zero, IntPtr.Zero) == 3 && (GetWindowLong(cover.Handle, -20) & 0x08000000) != 0);
        using var other = new Form { FormBorderStyle = FormBorderStyle.None, StartPosition = FormStartPosition.Manual, Bounds = new Rectangle(200, 200, 400, 300), ShowInTaskbar = false, TopMost = true };
        other.Show();
        var under = WindowFromPoint(middle) == other.Handle;
        pointer.Hide(middle, 1050);
        pointer.Hide(middle, 1200);
        check("aanwijzer: komt er iets overheen, dan is de stip binnen 0,2 s weer bovenop", under && WindowFromPoint(middle) == cover.Handle);
        pointer.Hide(new Point(300, 250), 1210);
        check("aanwijzer: spelvenster verplaatst, de stip gaat meteen mee", WindowFromPoint(new Point(300, 250)) == cover.Handle && WindowFromPoint(middle) != cover.Handle);
        pointer.Show();
        check("aanwijzer: Alt of Esc, dan is de stip weg", !cover.Visible && WindowFromPoint(new Point(300, 250)) == other.Handle);
        pointer.Hide(middle, 1300);
        check("aanwijzer: en daarna weer terug", WindowFromPoint(middle) == cover.Handle);
    }

    /// <summary>Op het echte scherm, met de echte aanwijzer. Alleen als iemand het zelf start.</summary>
    public static int Real()
    {
        Console.OutputEncoding = System.Text.Encoding.UTF8;
        Application.SetHighDpiMode(HighDpiMode.SystemAware);
        L.Use(L.Dutch);
        var (at, bad) = (Cursor.Position, 0);
        void Wait(int ms, Action each = null)
        {
            for (var end = Environment.TickCount64 + ms; Environment.TickCount64 < end; Thread.Sleep(10))
            {
                each?.Invoke();
                Application.DoEvents();
            }
        }
        var before = HiddenPointer.Look();
        Console.WriteLine($"vooraf: {before}");
        // De stip van V1.2: 5 x 5 met een lege aanwijzer, een keer neergezet, de muis vast op een punt.
        using (var icon = new Bitmap(32, 32))
        using (var old = new Form { FormBorderStyle = FormBorderStyle.None, StartPosition = FormStartPosition.Manual, ShowInTaskbar = false, TopMost = true, Opacity = 0.01, Cursor = new Cursor(icon.GetHicon()), Bounds = new Rectangle(at.X - 2, at.Y - 2, 5, 5) })
        {
            old.Show();
            Cursor.Clip = new Rectangle(at.X, at.Y, 1, 1);
            Wait(600);
            // Een lege aanwijzer telt voor Windows als zichtbaar: het gaat erom of het die van ons is.
            var blank = WindowFromPoint(at) == old.Handle && GetCursor() == old.Cursor.Handle;
            Console.WriteLine($"V1.2, muis stil: {(blank ? "leeg" : "de aanwijzer van het venster eronder staat er nog")}");
            Cursor.Clip = Rectangle.Empty;
        }
        Wait(200);
        using (var pointer = new HiddenPointer(Console.WriteLine))
            for (int i = 1; i <= 4; i++)
            {
                Wait(400, () => pointer.Hide(at, Environment.TickCount64));
                var gone = HiddenPointer.Look();
                pointer.Show();
                Wait(200);
                var back = HiddenPointer.Look();
                Console.WriteLine($"nieuw, keer {i}: tijdens het spelen {gone}, na Alt/Esc {back}");
                if (gone != HiddenPointer.Seen.Gone || back != before)
                    bad++;
            }
        Console.WriteLine(bad == 0 ? "GOED" : $"FOUT: {bad} van 4");
        return bad == 0 ? 0 : 1;
    }
}
