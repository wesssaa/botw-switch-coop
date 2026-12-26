using BotwCoopLauncher;

// Bewegingen (Anim): op de klok, uit te zetten, en nooit in de weg van wat je aanklikt.
static class AnimTest
{
    public static void Run(Action<string, bool> check)
    {
        try
        {
            Anim.ForTest = true;
            Colors(check);
            Moves(check);
            Windows(check);
            Parts(check);
            Rebuilt(check);
        }
        finally
        {
            Anim.ForTest = null;
        }
    }

    static void Pump(int ms)
    {
        var until = Environment.TickCount64 + ms;
        while (Environment.TickCount64 < until)
        {
            Application.DoEvents();
            Thread.Sleep(2);
        }
    }

    static void Colors(Action<string, bool> check)
    {
        check("kleur: begin en eind kloppen precies", Anim.Mix(Color.Red, Color.Blue, 0).ToArgb() == Color.Red.ToArgb() && Anim.Mix(Color.Red, Color.Blue, 1).ToArgb() == Color.Blue.ToArgb());
        var half = Anim.Mix(Color.Empty, Color.White, 0.5);
        check("kleur: uit doorzichtig wordt het niet eerst donker", half is { R: 255, G: 255, B: 255, A: 128 });
        check("tempo: snel weg, zacht stil", Anim.Ease(0) == 0 && Anim.Ease(1) == 1 && Anim.Ease(0.3) > 0.5 && Anim.Ease(7) == 1);
    }

    static void Moves(Action<string, bool> check)
    {
        using var form = new PartnerHudPanelTest.Unseen();
        var button = new FlatButton { Bounds = new Rectangle(0, 0, 80, 30) };
        form.Controls.Add(button);
        var glide = new Glide(button, 80);
        check("eerste keer staat het meteen goed", glide.To(3) == 3);
        check("niets in beeld: ook meteen", glide.To(5) == 5);
        form.Show();
        glide.To(5);
        var first = glide.To(6);
        Pump(160);
        check("daarna loopt het, en komt precies uit", first < 5.9f && glide.To(6) == 6);
        var tint = new Tint(button, 80);
        tint.To(Color.Black);
        check("kleur begint bij de oude", tint.To(Color.White).R < 120);
        tint.To(Color.Black);
        Pump(160);
        check("omkeren halverwege komt goed uit", tint.To(Color.Black).ToArgb() == Color.Black.ToArgb());

        var seen = new List<double>();
        Anim.Run(form, 60, seen.Add);
        Thread.Sleep(90);   // een trage pc: beelden overslaan, niet langer doen
        Pump(40);
        check("op de klok: te laat is meteen klaar", seen.SequenceEqual([1d]));
        seen.Clear();
        var move = Anim.Run(form, 60, seen.Add);
        move.Stop();
        Pump(100);
        check("gestopt is gestopt", seen.Count == 0);
        Anim.ForTest = false;
        check("animaties uit in Windows: alles staat meteen goed", glide.To(9) == 9 && tint.To(Color.Red).ToArgb() == Color.Red.ToArgb());
        Anim.ForTest = true;
        button.Dispose();
        Pump(40);
    }

    static void Windows(Action<string, bool> check)
    {
        using var form = new PartnerHudPanelTest.Unseen();
        var page = new Panel { Bounds = new Rectangle(0, 0, 200, 100), BackColor = Color.Red };
        form.Controls.Add(page);
        form.Show();
        int Count() { var n = 0; EnumThreadWindows(GetCurrentThreadId(), (h, _) => { if (IsWindowVisible(h) && GetWindow(h, 4) == form.Handle) n++; return true; }, 0); return n; }
        var changed = false;
        Anim.Over(page, () => { changed = true; page.BackColor = Color.Blue; Anim.Over(form, () => { }); });
        check("wisselen: het nieuwe staat er meteen, het oude ligt er een tel overheen", changed && Count() == 1);
        Anim.Over(page, () => { });
        check("snel achter elkaar: nooit twee oude beelden", Count() == 1);
        Pump(Anim.PageMs + 120);
        check("daarna is het oude beeld weg", Count() == 0);
        Anim.Over(page, () => { });
        form.Left += 5;
        check("venster verschuift: oude beeld meteen weg", Count() == 0);
        var failed = false;
        try { Anim.Over(page, () => throw new InvalidOperationException()); }
        catch (InvalidOperationException) { failed = true; }
        check("gaat het wisselen stuk, dan blijft er niets hangen", failed && Count() == 0);
        Anim.ForTest = false;
        Anim.Over(page, () => { });
        check("animaties uit: geen oud beeld", Count() == 0);
        Anim.ForTest = true;
        Pump(200);
    }

    // Andere taal: het venster gaat dicht en er komt een nieuwe berichtenlus. De klok moet dan nog lopen.
    static void Rebuilt(Action<string, bool> check)
    {
        var ends = 0;
        var thread = new Thread(() =>
        {
            for (int i = 0; i < 2; i++)
            {
                using var form = new PartnerHudPanelTest.Unseen();
                var stop = new System.Windows.Forms.Timer { Interval = 2000 };
                stop.Tick += (_, _) => form.Close();
                stop.Start();
                form.Shown += (_, _) => Anim.Run(form, 60, at => { if (at >= 1) { ends++; form.Close(); } });
                Application.Run(form);
                stop.Dispose();
            }
        });
        thread.SetApartmentState(ApartmentState.STA);
        thread.Start();
        thread.Join();
        check("na opnieuw opbouwen lopen de animaties nog", ends == 2);
    }

    static void Parts(Action<string, bool> check)
    {
        using var form = new PartnerHudPanelTest.Unseen();
        form.Show();
        var page = new Panel { Bounds = new Rectangle(0, 0, 200, 100), Visible = true };
        page.Controls.Add(new FlatButton { Bounds = new Rectangle(0, 2000, 80, 30) });
        form.Controls.Add(page);
        var area = ScrollArea.Wrap(page, 0, x => x);
        area.Offset = 99999;
        var end = area.Offset;
        area.Offset = 0;
        area.SlideTo(300);
        check("scrollen: begint waar hij stond", area.Offset < 300);
        Pump(Anim.PageMs + 100);
        check("scrollen: komt precies uit", area.Offset == 300);
        area.SlideTo(99999);
        Pump(Anim.PageMs + 100);
        check("scrollen: nooit voorbij het eind", end > 1000 && area.Offset == end);
        area.SlideTo(0);
        area.Offset = 500;
        Pump(Anim.PageMs + 100);
        check("scrollen: meteen zetten stopt het schuiven", area.Offset == 500);
        Anim.ForTest = false;
        area.SlideTo(100);
        check("scrollen zonder animaties: meteen", area.Offset == 100);
        Anim.ForTest = true;

        var line = new StatusLine { Bounds = new Rectangle(0, 0, 200, 24) };
        form.Controls.Add(line);
        var fresh = new Fresh(line);
        check("tekst: de eerste staat er meteen", fresh.Ink("a", Color.White, Color.Black).R == 255);
        check("tekst: een andere komt zacht op", fresh.Ink("b", Color.White, Color.Black).R < 200);
        Pump(Anim.PageMs + 60);
        check("tekst: en staat er daarna helemaal", fresh.Ink("b", Color.White, Color.Black).R == 255);
        Anim.ForTest = false;
        check("tekst zonder animaties: meteen", fresh.Ink("c", Color.White, Color.Black).R == 255);
        Anim.ForTest = true;

        int Loose() { var n = 0; EnumThreadWindows(GetCurrentThreadId(), (h, _) => { if (IsWindowVisible(h) && h != form.Handle && GetWindow(h, 4) == IntPtr.Zero) n++; return true; }, 0); return n; }
        var before = Loose();
        Anim.Leave(area);
        check("keuzelijst dicht: het beeld loopt uit", Loose() == before + 1);
        Pump(Anim.HoverMs + 100);
        check("keuzelijst dicht: daarna is het weg", Loose() == before);
        Anim.ForTest = false;
        Anim.Leave(area);
        check("keuzelijst dicht zonder animaties: niets", Loose() == before);
        Anim.ForTest = true;
        Pump(50);
    }

    delegate bool Each(IntPtr hwnd, IntPtr l);
    [System.Runtime.InteropServices.DllImport("user32.dll")] static extern bool EnumThreadWindows(int thread, Each each, IntPtr l);
    [System.Runtime.InteropServices.DllImport("kernel32.dll")] static extern int GetCurrentThreadId();
    [System.Runtime.InteropServices.DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr hwnd);
    [System.Runtime.InteropServices.DllImport("user32.dll")] static extern IntPtr GetWindow(IntPtr hwnd, int what);
}
