using System.Diagnostics;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Text;
using BotwCoopLauncher;

/// <summary>
/// Zelf toetsenbord en muis proberen in een testspel, zonder de launcher:  UpdateTest.exe --muis-zelf [map van het testspel]
/// Zet de standaardtoetsen in de Config.json van dat testspel, geeft de echte muis door (de MouseFeed van de launcher, poort 47977) en
/// zet Config.json na afloop byte voor byte terug. Alleen mappen in BotwCoop-build\runs mogen; de echte Ryujinx nooit. Starten voor het
/// spel, want Ryujinx leest de toetsen bij het opstarten; in botw-coop.txt van het testspel staat mouse_port=47977.
/// Met --terug erachter: alleen terugzetten (als de proef hard is afgesloten).
/// </summary>
static class MouseTry
{
    public const string Option = "--muis-zelf";
    const int Port = 47977;
    const string Mark = ".voor-muis";

    static string s_data;
    static Process s_game;
    static readonly object Gate = new();

    static void Say(string text) => Console.WriteLine($"{DateTime.Now:HH:mm:ss} {text}");

    public static int Run(string[] args)
    {
        Console.OutputEncoding = Encoding.UTF8;
        s_data = Path.GetFullPath(args[1]).TrimEnd('\\');
        var allowed = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "BotwCoop-build", "runs") + "\\";
        if (!s_data.StartsWith(allowed, StringComparison.OrdinalIgnoreCase) || !File.Exists(Path.Combine(s_data, "Config.json")))
        {
            Say($"STOP: {s_data} is geen testspel in {allowed}");
            return 2;
        }
        var name = args.FirstOrDefault(a => a.StartsWith("--proces="))?[9..] ?? "Ryujinx";
        if (Find(name) is { } open)
        {
            Say($"STOP: het testspel draait al (proces {open.Id}). Sluit het eerst; Ryujinx leest de toetsen alleen bij het opstarten.");
            return 3;
        }
        Application.SetHighDpiMode(HighDpiMode.SystemAware);   // zoals de launcher
        L.Use(L.Dutch);
        var work = Path.Combine(Path.GetTempPath(), "botwcoop-muis-" + Guid.NewGuid().ToString("N"));
        Settings.WorkDirOverride = work;   // de instellingen van de echte launcher blijven buiten beeld
        MouseFeed feed;
        try { feed = new MouseFeed(KeyMouse.Default(), Say, Port, KeyMouse.Layout(), place: new KeyMouseHudPlace()); }   // eerst de poort: zo loopt er nooit een tweede proef doorheen
        catch (SocketException)
        {
            Say($"STOP: poort {Port} is al bezet. Loopt er nog een proef? Er is niets veranderd.");
            return 5;
        }
        Restore();   // van een proef die hard is afgesloten
        if (args.Contains("--terug"))
        {
            feed.Dispose();
            return 0;
        }
        AppDomain.CurrentDomain.ProcessExit += (_, _) => Restore();
        Console.CancelKeyPress += (_, _) => Restore();
        try
        {
            Remember();
            foreach (var file in Configs())
                File.Copy(file, file + Mark);
            RyujinxInput.Save(s_data, Path.Combine(s_data, "Ryujinx.exe"), KeyMouse.Layout(), true, running: false);
            var mouse = KeyMouse.Default();
            Say($"KLAAR: toetsen staan in het testspel, de muis wacht op poort {feed.Port} (snelheid {mouse.Speed}, dode zone {mouse.DeadZone}). Start nu het testspel.");
            var side = SideButtons.Known();
            using var icons = new IconFeed(() => ButtonIcons.Read(s_data, Path.Combine(s_data, "Ryujinx.exe"), side), 47978);
            var until = Environment.TickCount64 + 20 * 60_000;
            while ((s_game = Find(name)) == null)
            {
                if (Environment.TickCount64 > until)
                {
                    Say("STOP: na 20 minuten nog geen testspel.");
                    return 4;
                }
                Thread.Sleep(300);
            }
            feed.Start(s_game);
            icons.Start(s_game);   // en de knopplaatjes, zoals de launcher (icon_port=47978)
            Say($"Gekoppeld aan proces {s_game.Id}. Klik in het spel; Alt of Esc maakt de muis los.");
            s_game.WaitForExit();
            Say("Testspel is dicht.");
            Thread.Sleep(1000);
            return 0;
        }
        catch (Exception e)
        {
            Say("FOUT: " + e.Message);
            return 1;
        }
        finally
        {
            if (s_game == null)
                feed.Dispose();   // anders ruimt de draad zelf op zodra het spel dicht is
            Restore();
            if (Directory.Exists(work))
                Directory.Delete(work, true);
        }
    }

    /// <summary>In een lege werkmap opschrijven dat we met de muis spelen, zoals de launcher bij het kiezen. Anders zijn de knopplaatjes die van alleen een toetsenbord.</summary>
    internal static void Remember() => new ControlsMemory().After(KeyMouse.Layout());

    /// <summary>De algemene instellingen en die van alleen Zelda.</summary>
    static IEnumerable<string> Configs() => new[] { Path.Combine(s_data, "Config.json"), Path.Combine(s_data, "games", Setup.TitleId, "Config.json") }.Where(File.Exists);

    /// <summary>Draait het testspel nog, dan blijft de kopie staan: Ryujinx schrijft bij het sluiten zelf ook.</summary>
    static void Restore()
    {
        lock (Gate)
            foreach (var file in Configs().Where(f => File.Exists(f + Mark)).ToList())
            {
                if (s_game is { HasExited: false })
                {
                    Say($"Config.json nog niet terug: het spel draait. Later: UpdateTest.exe {Option} \"{s_data}\" --terug");
                    return;
                }
                File.Move(file + Mark, file, true);
                Say("Teruggezet: " + Path.GetRelativePath(s_data, file));
            }
    }

    /// <summary>Het proces dat met de map van dit testspel is gestart; een gewone Ryujinx dus nooit.</summary>
    static Process Find(string name)
    {
        foreach (var p in Process.GetProcessesByName(name))
        {
            if (CommandLine(p).Contains(s_data + "\"", StringComparison.OrdinalIgnoreCase) || CommandLine(p).EndsWith(s_data, StringComparison.OrdinalIgnoreCase))
                return p;
            p.Dispose();
        }
        return null;
    }

    static string CommandLine(Process p)
    {
        var buffer = Marshal.AllocHGlobal(66000);
        try
        {
            return NtQueryInformationProcess(p.Handle, 60, buffer, 66000, out _) == 0 ? Marshal.PtrToStringUni(Marshal.ReadIntPtr(buffer, 8), (ushort)Marshal.ReadInt16(buffer) / 2) : "";
        }
        catch (Exception e) when (e is InvalidOperationException or System.ComponentModel.Win32Exception) { return ""; }
        finally { Marshal.FreeHGlobal(buffer); }
    }

    [DllImport("ntdll.dll")] static extern int NtQueryInformationProcess(IntPtr process, int what, IntPtr data, int size, out int used);
}
