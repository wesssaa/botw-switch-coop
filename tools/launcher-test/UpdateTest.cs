using System.IO.Compression;
using System.Net;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using BotwCoopLauncher;

// Test van het bijwerken via GitHub, zonder venster en zonder internet: een nep-release op 127.0.0.1 en bestanden in
// een eigen tijdelijke map (na afloop weg). Raakt launcher.json, Ryujinx en de echte launcher niet aan.
// Gebruik:  dotnet run -c Release --project tools\launcher-test      (code 0 = alles goed)
static class UpdateTest
{
    const string OldMod = "v1.0.0-rc.5-nl.7.8", NewMod = "v1.0.0-rc.5-nl.7.9";
    const string OldExe = "oude launcher", NewExe = "nieuwe launcher";
    static int s_ok, s_bad;
    static string s_dir, s_zip, s_exe;

    /// <summary>Wat de nep-server aanbiedt; elke test begint met een kloppende release en maakt er één ding stuk aan.</summary>
    sealed class Offer
    {
        public string Mod = NewMod, Launcher = "9.0.0", Body = "- Nieuw";
        public byte[] Zip = MakeZip(NewMod), Exe = Encoding.UTF8.GetBytes(NewExe);
        public bool Digests = true, LieInDigest, LieInExeDigest, LieInInfoDigest, OtherHost;
        public Action<string, byte[], NetworkStream> Send = (_, data, stream) => stream.Write(data);
    }

    static Offer s_offer;

    static int Main()
    {
        s_dir = Path.Combine(Path.GetTempPath(), "botwcoop-updatetest-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(s_dir);
        Settings.WorkDirOverride = Path.Combine(s_dir, "werk");
        s_zip = Path.Combine(s_dir, "botw-coop-mod-nl.zip");
        s_exe = Path.Combine(s_dir, "BotwCoopLauncher.exe");
        var server = new TcpListener(IPAddress.Loopback, 0);
        server.Start();
        var root = $"http://127.0.0.1:{((IPEndPoint)server.LocalEndpoint).Port}/";
        SelfUpdate.ApiUrl = root + "latest";
        SelfUpdate.DownloadPrefix = root + "download/";
        SelfUpdate.OwnExe = s_exe;
        SelfUpdate.StallLimit = TimeSpan.FromSeconds(2);
        _ = Task.Run(() => Serve(server, root));
        try
        {
            RunAsync().GetAwaiter().GetResult();
            Check("geen Ryujinx gekozen telt niet als open", RyujinxProfiles.RyujinxRunning("") == RyujinxProfiles.RyujinxRunning());
            PartnerModTest.RunAsync(Check, s_dir).GetAwaiter().GetResult();
            ExperimentsTest.Run(Check, s_dir);
        }
        catch (Exception e)
        {
            Check("onverwachte fout: " + e, false);
        }
        finally
        {
            server.Stop();
            Directory.Delete(s_dir, true);
        }
        Console.WriteLine($"{s_ok} goed, {s_bad} fout");
        return s_bad == 0 ? 0 : 1;
    }

    static async Task RunAsync()
    {
        var info = await Case("alles nieuwer", new Offer());
        Check("mod en launcher aangeboden", info is { NewerMod: true, NewerLauncher: true, Refused: false });
        Check("mod bijgewerkt", await SelfUpdate.UpdateModAsync(info, s_zip, null) == NewMod && Setup.ZipVersion(s_zip) == NewMod);
        Check("oude mod bewaard als .oud", Setup.ZipVersion(s_zip + ".oud") == OldMod);
        Check("launcher bijgewerkt", await SelfUpdate.UpdateLauncherAsync(info, null) == s_exe && File.ReadAllText(s_exe) == NewExe);
        Check("oude launcher bewaard als .oud", File.ReadAllText(s_exe + ".oud") == OldExe);
        Check("geen halve downloads", NoLeftovers());

        await SelfUpdate.UpdateLauncherAsync(info, null);
        Check("nog een keer bijwerken lukt ook", File.ReadAllText(s_exe) == NewExe && File.ReadAllText(s_exe + ".oud") == NewExe);

        info = await Case("alleen mod nieuwer", new Offer { Launcher = Setup.LauncherVersion.ToString() });
        Check("alleen mod aangeboden", info is { NewerMod: true, NewerLauncher: false });

        info = await Case("alleen launcher nieuwer", new Offer { Mod = OldMod, Zip = MakeZip(OldMod) });
        Check("alleen launcher aangeboden", info is { NewerMod: false, NewerLauncher: true });

        info = await Case("niets nieuwer", new Offer { Mod = OldMod, Zip = MakeZip(OldMod), Launcher = "0.1.0" });
        Check("niets aangeboden", info is { NewerMod: false, NewerLauncher: false, Refused: false });

        info = await Case("release zonder digest", new Offer { Digests = false });
        Check("aangeboden op grond van update.json", info is { NewerMod: true, NewerLauncher: true });

        info = await Case("digest en update.json verschillen", new Offer { LieInDigest = true });
        Check("geweigerd", info is { Refused: true, NewerMod: false, NewerLauncher: false });

        info = await Case("digest van de launcher verschilt", new Offer { LieInExeDigest = true });
        Check("geweigerd", info is { Refused: true, NewerMod: false, NewerLauncher: false });

        info = await Case("update.json zelf klopt niet", new Offer { LieInInfoDigest = true });
        Check("geweigerd", info is { Refused: true, NewerMod: false, NewerLauncher: false });

        info = await Case("bestanden van een ander adres", new Offer { OtherHost = true });
        Check("niets aangeboden", info == null);

        info = await Case("trage download die wel doorloopt", new Offer
        {
            Send = (name, data, stream) =>
            {
                // Samen langer dan StallLimit, maar nooit zo lang stil.
                for (int i = 0, part = data.Length / 6 + 1; i < data.Length; i += part)
                {
                    stream.Write(data, i, Math.Min(part, data.Length - i));
                    if (name == "botw-coop-mod-nl.zip")
                        Thread.Sleep(600);
                }
            },
        });
        Check("lukt", await SelfUpdate.UpdateModAsync(info, s_zip, null) == NewMod);

        info = await Case("verkeerde inhoud (hash)", new Offer
        {
            Send = (name, data, stream) =>
            {
                var bad = (byte[])data.Clone();
                if (name != "latest" && name != "update.json")
                    bad[0] ^= 1;
                stream.Write(bad);
            },
        });
        await RefusesBoth<InvalidDataException>(info);

        info = await Case("afgebroken download", new Offer
        {
            Send = (name, data, stream) => stream.Write(data, 0, name is "latest" or "update.json" ? data.Length : data.Length / 2),
        });
        await RefusesBoth<IOException>(info);

        info = await Case("download staat stil", new Offer
        {
            Send = (name, data, stream) =>
            {
                var whole = name is "latest" or "update.json";
                stream.Write(data, 0, whole ? data.Length : data.Length / 2);
                stream.Flush();
                if (!whole)
                    Thread.Sleep(8000);
            },
        });
        var clock = System.Diagnostics.Stopwatch.StartNew();
        await Refuses<IOException>("mod", () => SelfUpdate.UpdateModAsync(info, s_zip, null));
        Check("door de eigen tijdslimiet, niet doordat de server ophangt", clock.Elapsed < TimeSpan.FromSeconds(6));
        Untouched();

        info = await Case("goede hash, maar geen modarchief", new Offer { Zip = Encoding.UTF8.GetBytes("geen zip") });
        await Refuses<InvalidDataException>("mod", () => SelfUpdate.UpdateModAsync(info, s_zip, null));
        Untouched();

        await Case("restant van een vorige keer", new Offer());
        File.WriteAllText(s_zip + ".download", "half");
        File.WriteAllText(s_exe + ".download", "half");
        SelfUpdate.CleanLeftovers(s_zip);
        Check("opgeruimd", NoLeftovers());
        Untouched();

        Console.WriteLine("tekst van de release");
        Check("leeg", SelfUpdate.PlainNotes(null) == "" && SelfUpdate.PlainNotes(" \r\n---\n") == "");
        Check("opmaak weg", SelfUpdate.PlainNotes("## Nieuw\r\n\r\n- **Vet** en `code`\n* [link](http://x.y/z) <b>html</b>\n<!-- weg\nook -->1.5 * 2")
            == "Nieuw\n• Vet en code\n• link html\n1.5 * 2");
        Check("kleiner dan en groter dan blijven staan", SelfUpdate.PlainNotes("Ping < 50 ms\nKaart\nwas > 200 ms") == "Ping < 50 ms\nKaart\nwas > 200 ms");
        var lines = SelfUpdate.PlainNotes(string.Join("\n", Enumerable.Repeat(new string('a', 500), 50))).Split('\n');
        Check("hoogstens 6 regels van 90 tekens en \"…\"", lines.Length == 7 && lines.Take(6).All(l => l.Length == 90 && l.EndsWith('…')) && lines[6] == "…");
        info = await Case("tekst komt mee", new Offer { Body = "# Kop\n- punt" });
        Check("in het aanbod", info.Notes == "Kop\n• punt");
    }

    /// <summary>Zet de oude mod en launcher klaar en vraagt de nep-release op.</summary>
    static async Task<SelfUpdate.Info> Case(string name, Offer offer)
    {
        Console.WriteLine(name);
        foreach (var file in Directory.GetFiles(s_dir))
            File.Delete(file);
        File.WriteAllBytes(s_zip, MakeZip(OldMod));
        File.WriteAllText(s_exe, OldExe);
        s_offer = offer;
        return await SelfUpdate.CheckAsync(OldMod);
    }

    static async Task RefusesBoth<T>(SelfUpdate.Info info) where T : Exception
    {
        await Refuses<T>("mod", () => SelfUpdate.UpdateModAsync(info, s_zip, null));
        await Refuses<T>("launcher", () => SelfUpdate.UpdateLauncherAsync(info, null));
        Untouched();
    }

    static async Task Refuses<T>(string what, Func<Task> update) where T : Exception
    {
        try
        {
            await update();
            Check(what + " geweigerd", false);
        }
        catch (Exception e)
        {
            Check($"{what} geweigerd ({e.GetType().Name})", e is T);
        }
    }

    static void Untouched() => Check("oude bestanden heel, geen halve downloads",
        Setup.ZipVersion(s_zip) == OldMod && File.ReadAllText(s_exe) == OldExe && NoLeftovers());

    static bool NoLeftovers() => Directory.GetFiles(s_dir, "*.download").Length == 0;

    static void Check(string what, bool ok)
    {
        Console.WriteLine((ok ? "  OK   " : "  FOUT ") + what);
        if (ok) s_ok++; else s_bad++;
    }

    static byte[] MakeZip(string version)
    {
        using var ms = new MemoryStream();
        using (var zip = new ZipArchive(ms, ZipArchiveMode.Create, true))
        using (var w = new StreamWriter(zip.CreateEntry("VERSION").Open()))
            w.Write(version);
        return ms.ToArray();
    }

    static string Sha(byte[] data) => Convert.ToHexString(SHA256.HashData(data));

    static void Serve(TcpListener server, string root)
    {
        while (true)
        {
            TcpClient client;
            try { client = server.AcceptTcpClient(); }
            catch (Exception) { return; }   // test klaar
            // Eigen draad: een slapend antwoord houdt dan geen andere verbinding op.
            var thread = new Thread(() =>
            {
                using (client)
                {
                    try { Answer(client.GetStream(), root); }
                    catch (IOException) { /* de launcher heeft opgehangen */ }
                }
            }) { IsBackground = true };
            thread.Start();
        }
    }

    static void Answer(NetworkStream stream, string root)
    {
        var reader = new StreamReader(stream, Encoding.ASCII, false, 1024, true);
        var name = (reader.ReadLine() ?? "").Split(' ').ElementAtOrDefault(1)?.Split('/').Last() ?? "";
        while (!string.IsNullOrEmpty(reader.ReadLine())) { }
        var o = s_offer;
        var infoJson = JsonSerializer.SerializeToUtf8Bytes(new { mod = o.Mod, launcher = o.Launcher, zip_sha256 = Sha(o.Zip), exe_sha256 = Sha(o.Exe) });
        var data = name switch
        {
            "latest" => Latest(o, infoJson, root),
            "update.json" => infoJson,
            "botw-coop-mod-nl.zip" => o.Zip,
            "BotwCoopLauncher.exe" => o.Exe,
            _ => Array.Empty<byte>(),
        };
        stream.Write(Encoding.ASCII.GetBytes($"HTTP/1.1 200 OK\r\nContent-Length: {data.Length}\r\nConnection: close\r\n\r\n"));
        o.Send(name, data, stream);
    }

    static byte[] Latest(Offer o, byte[] infoJson, string root)
    {
        object Asset(string name, byte[] data, bool lie) => new
        {
            name,
            browser_download_url = root + (o.OtherHost ? "elders/" : "download/") + name,
            digest = o.Digests ? "sha256:" + (lie ? new string('0', 64) : Sha(data).ToLowerInvariant()) : null,
        };
        return JsonSerializer.SerializeToUtf8Bytes(new
        {
            tag_name = o.Mod,
            body = o.Body,
            assets = new[]
            {
                Asset("botw-coop-mod-nl.zip", o.Zip, o.LieInDigest), Asset("BotwCoopLauncher.exe", o.Exe, o.LieInExeDigest),
                Asset("update.json", infoJson, o.LieInInfoDigest),
            },
        });
    }
}
