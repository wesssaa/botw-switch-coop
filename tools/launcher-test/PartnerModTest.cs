using System.Net;
using System.Net.Sockets;
using System.Text;
using BotwCoopLauncher;

// Verschillende modversies bij host en gast (PartnerMod.cs, Setup.TestRelayAsync), met een nep-server op 127.0.0.1.
static class PartnerModTest
{
    const string V78 = "v1.0.0-rc.5-nl.7.8", V79 = "v1.0.0-rc.5-nl.7.9", V710 = "v1.0.0-rc.5-nl.7.10";

    static string Guest(string log, ref long at) => PartnerMod.ReadLog(log, ref at) is { } lines ? PartnerMod.GuestVersion(lines) : null;

    public static async Task RunAsync(Action<string, bool> check, string dir)
    {
        Console.WriteLine("modversies van twee spelers");
        check("7.9 is ouder dan 7.10", PartnerMod.Compare(V79, V710) == PartnerMod.Diff.MineOlder && PartnerMod.Compare(V710, V79) == PartnerMod.Diff.TheirsOlder);
        check("gelijk en onvergelijkbaar", PartnerMod.Compare(V79, V79) == PartnerMod.Diff.Same && PartnerMod.Compare(V79, "local") == PartnerMod.Diff.Other);

        var (server, sent) = await Ask($"HELLO 1 7 0123456789abcdef {V78}\n", V79);
        check("versie van de host gelezen, eigen versie gestuurd", server is { Ok: true, Protocol: 7, Mod: V78 } && sent == $"MOD {V79}\n");
        check("host ouder", PartnerMod.Compare(V79, server, (7, true)) == PartnerMod.Diff.TheirsOlder);

        (server, sent) = await Ask($"HELLO 1 7 0123456789abcdef {V79}\n", null);
        check("zonder eigen versie niets gestuurd", server is { Ok: true, Mod: V79 } && sent == "");

        (server, sent) = await Ask("HELLO 1 7 0123456789abcdef\n", V79);
        check("oude server: niets gestuurd", server is { Ok: true, Mod: null, HasModField: false } && sent == "");
        check("oude server, eigen mod noemt de versie wel: host ouder", PartnerMod.Compare(V79, server, (7, true)) == PartnerMod.Diff.TheirsOlder);
        check("oude server, eigen mod ook oud: geen melding", PartnerMod.Compare(V78, server, (7, false)) == PartnerMod.Diff.Same);
        check("ander protocol", PartnerMod.Compare(V79, server, (8, true)) == PartnerMod.Diff.TheirsOlder && PartnerMod.Compare(V79, server, (6, true)) == PartnerMod.Diff.MineOlder);

        (server, _) = await Ask("HELLO 1 7 0123456789abcdef -\n", V79);
        check("server zonder bekende versie: geen melding", server is { Mod: null, HasModField: true } && PartnerMod.Compare(V79, server, (7, true)) == PartnerMod.Diff.Same);
        (server, _) = await Ask("HELLO 1 7 0123456789abcdef <b>\u0007raar\n", V79);
        check("vreemde tekens niet overgenomen", server is { Ok: true, Mod: null });

        var log = Path.Combine(dir, "relais.log");
        File.WriteAllText(log, $"10:00:00.000 MODVERSION {V78}\n");
        var at = new FileInfo(log).Length;
        check("logboek van voor deze server telt niet", Guest(log, ref at) == null);
        File.AppendAllText(log, $"10:00:01.000 relais gestart\n10:00:02.000 MODVERSION {V710}\n10:00:03.000 MODVERSION v1.0");
        check("versie van de gast gelezen", Guest(log, ref at) == V710);
        check("halve regel wacht", Guest(log, ref at) == null);
        File.AppendAllText(log, "-nl.7.9\n");
        check("... tot hij heel is", Guest(log, ref at) == "v1.0-nl.7.9");
        File.AppendAllText(log, "10:00:04.000 joueur MODVERSION x\n10:00:05.000 MODVERSION <x>\n");
        check("andere regels tellen niet", Guest(log, ref at) == null);
    }

    /// <summary>Laat de launcher de verbinding testen met een server die <paramref name="hello"/> zegt; geeft ook wat hij stuurde.</summary>
    static async Task<(ServerInfo Server, string Sent)> Ask(string hello, string myMod)
    {
        var listener = new TcpListener(IPAddress.Loopback, 0);
        listener.Start();
        try
        {
            var got = Task.Run(async () =>
            {
                using var client = await listener.AcceptTcpClientAsync();
                var stream = client.GetStream();
                await stream.WriteAsync(Encoding.ASCII.GetBytes(hello));
                using var reader = new StreamReader(stream, Encoding.ASCII);
                return await reader.ReadToEndAsync();
            });
            var server = await Setup.TestRelayAsync($"127.0.0.1:{((IPEndPoint)listener.LocalEndpoint).Port}", myMod);
            return (server, await got.WaitAsync(TimeSpan.FromSeconds(10)));
        }
        finally
        {
            listener.Stop();
        }
    }
}
