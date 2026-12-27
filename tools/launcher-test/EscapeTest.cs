using System.Diagnostics;
using System.Runtime.InteropServices;
using BotwCoopLauncher;

/// <summary>
/// Esc en Alt maken alleen de muis los (EscapeRule, ReleaseKeys). De regels kan elke test nalopen. Of Windows Esc echt bij het venster
/// weghoudt is alleen op het scherm zelf te meten:  UpdateTest.exe --esc  zet zes tellen een klein venster neer en drukt zelf de toetsen in.
/// </summary>
static class EscapeTest
{
    public const string Option = "--esc";

    [DllImport("user32.dll")] static extern void mouse_event(uint flags, int x, int y, uint data, IntPtr extra);
    [DllImport("user32.dll")] static extern void keybd_event(byte key, byte scan, uint flags, IntPtr extra);
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern short GetAsyncKeyState(int key);

    public static void Run(Action<string, bool> check)
    {
        var rule = new EscapeRule();
        check("Esc: muis los, dan is hij van Ryujinx", !rule.Step(true, false, false, 0) && !rule.Step(true, false, true, 10));
        rule = new EscapeRule();
        check("Esc: muis vast, dan van ons", rule.Step(true, true, false, 1000));
        check("Esc: de druk die losmaakt, en nog een vlak erna", rule.Step(true, false, true, 1010) && rule.Step(true, false, false, 1100) && rule.Step(true, false, true, 2000) && rule.Step(true, false, false, 3400));
        check("Esc: 1,5 s na de laatste druk weer van Ryujinx", !rule.Step(true, false, false, 3500) && !rule.Step(true, false, true, 3600) && !rule.Step(true, false, true, 3700));
        rule.Step(true, true, false, 5000);
        var all = true;
        for (long t = 5010; t < 15000; t += 10)
            all &= rule.Step(true, false, true, t);
        check("Esc: tien tellen ingedrukt houden komt nooit bij Ryujinx, en vlak na het loslaten ook niet", all && rule.Step(true, false, false, 16400) && !rule.Step(true, false, false, 16600));
        rule.Step(true, true, false, 20000);
        check("Esc: ander programma ervoor, dan meteen niet meer van ons", !rule.Step(false, false, true, 20010) && !rule.Step(true, false, true, 20020));
        rule.Step(true, true, false, 30000);
        check("Alt: een keer per druk, alleen als de muis van ons is", rule.KeepMenuShut(true) && !rule.KeepMenuShut(true) && !rule.KeepMenuShut(false) && rule.KeepMenuShut(true));
        rule.KeepMenuShut(false);
        rule.Step(true, false, false, 40000);
        check("Alt: staat de muis al langer los, dan werkt Alt in Ryujinx gewoon", !rule.KeepMenuShut(true));
        check("Esc is geen vrije toets, met de goede uitleg", KeyMouse.Refused("Escape") != null);
    }

    /// <summary>Het venster dat Ryujinx nadoet: het schrijft op welke toetsen het krijgt.</summary>
    sealed class Game : Form
    {
        public readonly List<string> Got = [];
        public int Hotkeys;
        protected override void WndProc(ref Message m)
        {
            if (m.Msg is >= 0x100 and <= 0x105 && m.Msg is not (0x102 or 0x103))
                Got.Add((m.Msg is 0x100 or 0x104 ? "+" : "-") + ((int)m.WParam).ToString("X2"));
            if (m.Msg == ReleaseKeys.HotkeyMessage)
                Hotkeys++;
            if (m.Msg == 0x112 && ((int)m.WParam & 0xFFF0) == 0xF100)
                return;   // net als Ryujinx: Windows opent geen systeemmenu bij Alt
            base.WndProc(ref m);
        }
    }

    /// <summary>Op het echte scherm. Alleen als iemand het zelf start; er gaat geen toets naar een ander venster.</summary>
    public static int Real()
    {
        Console.OutputEncoding = System.Text.Encoding.UTF8;
        L.Use(L.Dutch);
        var bad = 0;
        using var game = new Game { Text = "Proef met Esc", StartPosition = FormStartPosition.CenterScreen, Size = new Size(420, 160), TopMost = true };
        game.Show();
        game.Activate();
        // Windows laat een programma op de achtergrond niet zelf naar voren : een klik in het venster mag wel. Daarna gaat de muis terug.
        Application.DoEvents();
        if (GetForegroundWindow() != game.Handle)
        {
            var at = Cursor.Position;
            Cursor.Position = game.PointToScreen(new Point(game.ClientSize.Width / 2, game.ClientSize.Height / 2));
            mouse_event(2, 0, 0, 0, IntPtr.Zero);
            mouse_event(4, 0, 0, 0, IntPtr.Zero);
            Thread.Sleep(50);
            Application.DoEvents();
            Cursor.Position = at;
        }
        using var keys = new ReleaseKeys(game.Handle, Console.WriteLine);
        void Wait(int ms)
        {
            for (var watch = Stopwatch.StartNew(); watch.ElapsedMilliseconds < ms; Thread.Sleep(5))
                Application.DoEvents();
        }
        bool Press(byte key, bool down)
        {
            if (GetForegroundWindow() != game.Handle)
                return false;
            keybd_event(key, 0, down ? 0u : 2u, IntPtr.Zero);
            Wait(60);
            return true;
        }
        void Check(string what, bool good)
        {
            Console.WriteLine($"{(good ? "GOED" : "FOUT")}  {what}; het venster kreeg: {string.Join(" ", game.Got)}; sneltoets {game.Hotkeys}x");
            bad += good ? 0 : 1;
            game.Got.Clear();
            game.Hotkeys = 0;
        }
        Wait(300);
        if (GetForegroundWindow() != game.Handle)
        {
            Console.WriteLine("Het proefvenster kwam niet vooraan: niets gemeten.");
            return 2;
        }
        Press(0x1B, true); Press(0x1B, false);
        Check("zonder ons: Esc komt gewoon binnen", game.Got.Contains("+1B"));
        keys.Take(true);
        Press(0x1B, true); Press(0x1B, true); Press(0x1B, true); Press(0x1B, false);
        Console.WriteLine($"  loslaten van Esc komt {(game.Got.Contains("-1B") ? "WEL" : "niet")} bij het venster");
        Check("muis vast: Esc met herhaling, geen enkele druk komt binnen", !game.Got.Contains("+1B") && game.Hotkeys >= 1);
        Press(0x10, true); Press(0x1B, true); Press(0x1B, false); Press(0x10, false);
        Check("ook niet met Shift erbij", !game.Got.Contains("+1B") && game.Hotkeys >= 1);
        Press(0x57, true); Press(0x57, false);
        Check("andere toetsen komen gewoon binnen", game.Got.SequenceEqual(["+57", "-57"]));
        if (Press(0x12, true))
        {
            ReleaseKeys.KeepMenuShut();
            Wait(60);
            keybd_event(0x12, 0, 2, IntPtr.Zero);   // altijd loslaten
            Wait(60);
        }
        Check("Alt komt binnen, met de lege toets ertussen", game.Got.SequenceEqual(["+12", "+FC", "-FC", "-12"]));
        keys.TakeTab(true);
        Press(0x09, true);
        var held = (GetAsyncKeyState(0x09) & 0x8000) != 0;
        Press(0x09, false);
        var let = (GetAsyncKeyState(0x09) & 0x8000) == 0;
        Console.WriteLine($"  de launcher ziet zelf dat Tab vast is: {(held && let ? "ja" : "NEE")}");
        Check("Tab in het spel: naar de launcher, niet naar het venster", !game.Got.Contains("+09") && game.Hotkeys >= 1);
        keys.TakeTab(false);
        Press(0x09, true); Press(0x09, false);
        Check("daarna is Tab weer van het venster", game.Got.Contains("+09"));
        keys.TakeOverview(0x76);
        Press(0x76, true);
        held = (GetAsyncKeyState(0x76) & 0x8000) != 0;
        Press(0x76, false);
        Console.WriteLine($"  de launcher ziet zelf dat F7 vast is: {(held ? "ja" : "NEE")}");
        Check("F7 voor het overzicht: naar de launcher, niet naar het venster", held && !game.Got.Contains("+76") && game.Hotkeys >= 1);
        keys.TakeOverview(0);
        keys.Take(false);
        Press(0x1B, true); Press(0x1B, false);
        Check("daarna is Esc weer van het venster", game.Got.Contains("+1B"));
        Console.WriteLine(bad == 0 ? "GOED" : $"FOUT: {bad}");
        return bad == 0 ? 0 : 1;
    }
}
