using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Text;
using BotwCoopLauncher;

// Server starten als host (Setup.cs): poort bezet, trage server, server die meteen stopt, en verdwenen bestanden.
// Met nepservers op 127.0.0.1; een lang levend "ping" speelt het proces van de server.
static class RelayStartTest
{
    static Process Start(string file, string args) => Process.Start(new ProcessStartInfo(file, args) { UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true });

    public static async Task Run(Action<string, bool> check, string dir)
    {
        Console.WriteLine("server van de host");
        if (Setup.RelayPortInUse())
        {
            Console.WriteLine("  overgeslagen: poort 47800 is echt in gebruik op deze pc");
        }
        else
        {
            await Setup.RequireRelayPortFreeAsync(0);
            var other = new TcpListener(IPAddress.Loopback, Setup.RelayPort);
            other.Start();
            string refused = null;
            try { await Setup.RequireRelayPortFreeAsync(300); } catch (InvalidOperationException e) { refused = e.Message; }
            check("poort bezet door een andere server: geweigerd met uitleg", refused?.Contains("47800") == true);
            var wait = Setup.RequireRelayPortFreeAsync(5000);
            await Task.Delay(400);
            other.Stop();
            await wait;
            check("vorige server die nog opslaat: even gewacht", !Setup.RelayPortInUse());
        }

        using var alive = Start("ping", "-n 60 127.0.0.1");
        try
        {
            var slow = new TcpListener(IPAddress.Loopback, 0);
            slow.Start();
            var port = ((IPEndPoint)slow.LocalEndpoint).Port;
            slow.Stop();
            var answer = Task.Run(async () =>
            {
                await Task.Delay(2500);   // langer dan de vaste 1,5 s van vroeger
                slow = new TcpListener(IPAddress.Loopback, port);
                slow.Start();
                using var c = await slow.AcceptTcpClientAsync();
                await c.GetStream().WriteAsync(Encoding.ASCII.GetBytes("HELLO 1 7 abc v1.0.0-rc.5-nl.7.14\n"));
                await Task.Delay(300);
            });
            check("trage server: gewacht tot hij antwoordt", (await Setup.WaitForRelayAsync(alive, $"127.0.0.1:{port}")).Ok);
            await answer;
            slow.Stop();
            check("server antwoordt nooit: na de wachttijd een fout", !(await Setup.WaitForRelayAsync(alive, $"127.0.0.1:{port}", 500)).Ok);
        }
        finally
        {
            alive.Kill();
        }
        using (var dead = Start("cmd", "/c exit 3"))
        {
            dead.WaitForExit();
            var clock = Stopwatch.StartNew();
            var (ok, message) = await Setup.WaitForRelayAsync(dead, "127.0.0.1:1");
            check("server stopt meteen: gemeld met de code, zonder lang wachten", !ok && message.Contains("code 3") && clock.ElapsedMilliseconds < 5000);
        }

        // Mod staat in de emulator, maar de server is weg: de host installeert opnieuw, de gast speelt gewoon door.
        var data = Path.Combine(dir, "data-server");
        var subsdk = Path.Combine(Setup.ModTarget(data), "exefs", "subsdk9");
        Directory.CreateDirectory(Path.GetDirectoryName(subsdk)!);
        File.WriteAllText(subsdk, "x");
        async Task<bool> Reinstalls(bool host)
        {
            var log = new List<string>();
            var s = new Settings { Host = host, InstalledVersion = "v1.0.0-rc.5-nl.7.14" };
            try { await new Setup(log.Add, _ => { }).UpdateIfNeededAsync(new Setup.Options { Settings = s, DataDirOverride = data }); }
            catch (InvalidOperationException) { }   // geen spel gekozen: verder komt deze test niet
            return log.Any(x => x.Contains("opnieuw installeren"));
        }
        check("server of Python verdwenen: host installeert opnieuw", !Setup.RelayFilesPresent() && await Reinstalls(true));
        check("... de gast heeft die niet nodig", !await Reinstalls(false));
        foreach (var f in new[] { @"python\python.exe", @"mod\scripts\relay.py" })
        {
            Directory.CreateDirectory(Path.GetDirectoryName(Path.Combine(Settings.WorkDir, f))!);
            File.WriteAllText(Path.Combine(Settings.WorkDir, f), "x");
        }
        check("... en niets als alles er staat", !await Reinstalls(true));
        foreach (var f in new[] { "python", "mod" })
            Directory.Delete(Path.Combine(Settings.WorkDir, f), true);
    }
}
