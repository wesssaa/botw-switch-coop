using System.Diagnostics;
using BotwCoopLauncher;

// Host weg, van begin tot eind: een nep-Ryujinx schrijft de regel van de mod en blijft dan met zijn venster staan (zoals in het
// spel gezien), ook als je netjes vraagt om te sluiten. Alleen de Ryujinx die de launcher zelf startte mag dan dicht.
static class HostGoneTest
{
    public const string Option = "--nep-ryujinx";

    /// <summary>De nep-Ryujinx: een onzichtbaar venster dat niet dicht wil.</summary>
    public static int Fake()
    {
        using var form = new PartnerHudPanelTest.Unseen { Text = "Ryujinx (nep)", ShowInTaskbar = true };   // zonder eigenaar, dan telt het als hoofdvenster
        form.FormClosing += (_, e) =>
        {
            e.Cancel = true;   // "Weet je zeker dat je wilt stoppen?"
            Console.WriteLine("nep: vraag om te sluiten");
        };
        form.Shown += (_, _) =>
        {
            Console.WriteLine("[botw-coop] host weg : opgeslagen");
            Console.WriteLine(HostAway.ClosedLine + ", het spel sluit nu");
        };
        var limit = new System.Windows.Forms.Timer { Interval = 60000 };   // nooit blijven hangen als de test stukgaat
        limit.Tick += (_, _) => Environment.Exit(3);
        limit.Start();
        Application.Run(form);
        return 0;
    }

    static ProcessStartInfo Me()
    {
        var info = new ProcessStartInfo(Environment.ProcessPath) { UseShellExecute = false, CreateNoWindow = true };
        if (Path.GetFileNameWithoutExtension(Environment.ProcessPath).Equals("dotnet", StringComparison.OrdinalIgnoreCase))
            info.ArgumentList.Add(typeof(HostGoneTest).Assembly.Location);
        info.ArgumentList.Add(Option);
        return info;
    }

    static bool Until(Func<bool> done, int ms)
    {
        var clock = Stopwatch.StartNew();
        while (!done())
        {
            if (clock.ElapsedMilliseconds > ms)
                return false;
            Thread.Sleep(10);
        }
        return true;
    }

    public static void Run(Action<string, bool> check, string root)
    {
        Console.WriteLine("host weg: nep-Ryujinx blijft staan");
        Directory.CreateDirectory(Settings.WorkDir);
        HostAway.Closed = null;
        var own = Me();
        own.RedirectStandardOutput = true;
        using var other = Process.Start(own);   // de gewone Ryujinx van de speler: zelfde venster, zelfde regel, niet van ons
        var said = new List<string>();
        var restored = 0;
        using var mine = new Setup(_ => { }, _ => { }).StartLoggedGame(Me(), new Settings(), Path.Combine(root, "nep-data"), null, "nep-ryujinx", () => Interlocked.Increment(ref restored));
        try
        {
            check("de launcher ziet de regel van de mod", Until(() => HostAway.Closed != null, 20000) && HostAway.Closed.Game == mine);
            var closed = HostAway.Closed;
            HostAway.Closed = null;
            Until(() => { mine.Refresh(); other.Refresh(); return mine.MainWindowHandle != 0 && other.MainWindowHandle != 0; }, 20000);
            check("het venster blijft uit zichzelf staan", mine.MainWindowHandle != 0 && other.MainWindowHandle != 0 && !mine.HasExited);
            if (closed == null)
                return;
            closed.Speed = 20;   // 40 seconden in 2
            closed.CloseAsync(false, said.Add).Wait(20000);
            check("onze Ryujinx is dicht", mine.WaitForExit(5000));
            check("de andere Ryujinx blijft open", !other.HasExited);
            var log = Path.Combine(Settings.WorkDir, "nep-ryujinx.log");
            string Read() { using var r = new StreamReader(new FileStream(log, FileMode.Open, FileAccess.Read, FileShare.ReadWrite)); return r.ReadToEnd(); }
            check("eerst twee keer netjes gevraagd", Until(() => Read().Split("vraag om te sluiten").Length == 3, 3000));
            check("het staat in het logboek van de launcher", said.Count == 1);
            check("profiel en mods worden daarna gewoon teruggezet", Until(() => restored == 1, 3000));
        }
        finally
        {
            foreach (var p in new[] { mine, other })
                if (!p.HasExited)
                    p.Kill();
        }
    }
}
