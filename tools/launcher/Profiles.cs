using System.Diagnostics;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>
/// Ryujinx-profielen (system\Profiles.json): lijst, nieuw profiel maken, profiel kiezen voor co-op
/// en daarna het vorige profiel terugzetten, zodat Ryujinx buiten co-op weer met het normale profiel start.
/// </summary>
static class RyujinxProfiles
{
    static string FileFor(string dataDir) => Path.Combine(dataDir, "system", "Profiles.json");

    static JsonNode Read(string dataDir)
    {
        var file = FileFor(dataDir);
        return File.Exists(file) ? JsonNode.Parse(File.ReadAllText(file)) : null;
    }

    static void Write(string dataDir, JsonNode root)
    {
        var file = FileFor(dataDir);
        File.Copy(file, file + ".bak", true);
        RyujinxSession.WriteJson(file, root);   // in een keer vervangen : stroomuitval laat geen halve profielenlijst achter
    }

#if UPDATE_TEST
    /// <summary>Test: doen alsof Ryujinx wel of niet open staat.</summary>
    public static bool? RunningForTest;
#endif

    /// <summary>Draait er een Ryujinx (ook met hernoemde exe zoals Ryujinx.Ava.exe of Ryujinx-1.x.exe)?</summary>
    public static bool RyujinxRunning()
    {
        return !LookOnly.On && AnyRunning();   // die van de kijkversie bestaat niet: een echt spel ernaast telt niet
    }

    /// <summary>Echt een Ryujinx open op deze pc, ook voor de kijkversie.</summary>
    public static bool AnyRunning()
    {
#if UPDATE_TEST
        if (RunningForTest is { } fake)
            return fake;
#endif
        foreach (var p in Process.GetProcesses())
        {
            using (p)
                if (p.ProcessName.StartsWith("Ryujinx", StringComparison.OrdinalIgnoreCase))
                    return true;
        }
        return false;
    }

    /// <summary>Zelfde, en ook de gekozen Ryujinx als de speler die een heel andere naam heeft gegeven.</summary>
    public static bool RyujinxRunning(string chosenExe)
    {
        if (RyujinxRunning())
            return true;
#if UPDATE_TEST
        if (RunningForTest != null)
            return false;
#endif
        var name = Path.GetFileNameWithoutExtension(chosenExe);
        if (string.IsNullOrEmpty(name))
            return false;   // nog niets gekozen (een lege naam zou elk proces geven)
        var same = Process.GetProcessesByName(name);
        foreach (var p in same)
            p.Dispose();
        return same.Length > 0;
    }

    /// <summary>Elke open Ryujinx die niet van deze co-op-sessie is (<paramref name="own"/> = de eigen processen).</summary>
    public static List<int> Others(IEnumerable<(int Id, string Name)> all, params int[] own) =>
        all.Where(p => p.Name.StartsWith("Ryujinx", StringComparison.OrdinalIgnoreCase) && !own.Contains(p.Id)).Select(p => p.Id).ToList();

    public static List<int> Others(params int[] own)
    {
        var all = new List<(int, string)>();
        foreach (var p in Process.GetProcesses())
            using (p)
                all.Add((p.Id, p.ProcessName));
        return Others(all, own);
    }

    /// <summary>
    /// Een tweede Ryujinx tijdens de co-op opent met het co-op-profiel. Het eigen profiel eerder terugzetten kan niet veilig:
    /// die tweede zou dan de eigen save openen terwijl de co-op-mod nog aan kan staan, en ProfileGuard ziet niet meer in
    /// welke van de twee er gewisseld wordt.
    /// </summary>
    public static string SecondOpenMessage(string coopProfile) => L.T(
        $"Je hebt een tweede Ryujinx geopend terwijl jullie co-op spelen. Die gebruikt nu ook het co-op-profiel « {coopProfile} », niet je eigen profiel.\n\n" +
            "Sluit die tweede Ryujinx weer en start er geen Zelda in. Je co-op-spel kan gewoon open blijven.\n\n" +
            "Na de co-op, als elke Ryujinx dicht is, staat je eigen profiel vanzelf weer goed.",
        $"You opened a second Ryujinx while playing co-op. It now also uses the co-op profile « {coopProfile} », not your own profile.\n\n" +
            "Close that second Ryujinx and do not start Zelda in it. Your co-op game can stay open.\n\n" +
            "After co-op, once every Ryujinx is closed, your own profile is back by itself.");

    /// <summary>Weigering als Ryujinx al open staat; de launcher sluit een open Ryujinx nooit zelf.</summary>
    public static string AlreadyOpenMessage => L.T("Ryujinx staat al open. Sla je spel op, sluit Ryujinx en probeer het dan opnieuw.\n\nAnders kan het verkeerde profiel gekozen worden. Zie je geen venster? Sluit Ryujinx dan via Taakbeheer.",
        "Ryujinx is already open. Save your game, close Ryujinx and try again.\n\nOtherwise the wrong profile could be used. No window in sight? Close Ryujinx in Task Manager.");

    public static List<(string Id, string Name)> List(string dataDir)
    {
        var result = new List<(string, string)>();
        try
        {
            foreach (var p in Read(dataDir)?["profiles"]?.AsArray() ?? new JsonArray())
            {
                var id = p?["user_id"]?.GetValue<string>();
                var name = p?["name"]?.GetValue<string>();
                if (!string.IsNullOrEmpty(id) && !string.IsNullOrEmpty(name))
                    result.Add((id, name));
            }
        }
        catch (Exception)
        {
            // Onleesbaar bestand: lege lijst.
        }
        return result;
    }

    public static string IdOf(string dataDir, string name) =>
        List(dataDir).FirstOrDefault(p => string.Equals(p.Name.Trim(), name.Trim(), StringComparison.OrdinalIgnoreCase)).Id;

    public static string LastOpened(string dataDir) => Read(dataDir)?["last_opened"]?.GetValue<string>();

    static void SetLastOpened(string dataDir, string id)
    {
        var root = Read(dataDir);
        if (root == null || root["last_opened"]?.GetValue<string>() == id)
            return;
        root["last_opened"] = id;
        Write(dataDir, root);
    }

    /// <summary>Maakt een nieuw profiel (Ryujinx moet dicht zijn). Plaatje kun je later in Ryujinx wijzigen.</summary>
    public static void Create(string dataDir, string name)
    {
        name = name.Trim();
        if (name.Length == 0 || name.Length > 32)
            throw new InvalidOperationException(L.T("De naam moet 1 tot 32 tekens zijn.", "The name must be 1 to 32 characters."));
        if (RyujinxRunning())
            throw new InvalidOperationException(L.T("Sluit Ryujinx eerst, anders overschrijft Ryujinx het nieuwe profiel.", "Close Ryujinx first, otherwise Ryujinx overwrites the new profile."));
        if (IdOf(dataDir, name) != null)
            throw new InvalidOperationException(L.T($"Er bestaat al een profiel \"{name}\".", $"A profile \"{name}\" already exists."));
        var root = Read(dataDir) ?? throw new InvalidOperationException(L.T("Profielen van Ryujinx niet gevonden. Start Ryujinx eerst één keer.", "Ryujinx profiles not found. Start Ryujinx once first."));
        var profiles = root["profiles"] as JsonArray ?? throw new InvalidOperationException(L.T("Profielen van Ryujinx onleesbaar.", "Ryujinx profiles unreadable."));
        profiles.Add(new JsonObject
        {
            ["user_id"] = Guid.NewGuid().ToString("N"),
            ["name"] = name,
            ["account_state"] = "Closed",
            ["online_play_state"] = "Closed",
            ["last_modified_timestamp"] = DateTimeOffset.UtcNow.ToUnixTimeSeconds(),
            ["image"] = Convert.ToBase64String(Avatar(name)),
        });
        Write(dataDir, root);
    }

    static byte[] Avatar(string name)
    {
        using var bmp = new Bitmap(256, 256);
        using (var g = Graphics.FromImage(bmp))
        {
            g.SmoothingMode = SmoothingMode.AntiAlias;
            g.TextRenderingHint = System.Drawing.Text.TextRenderingHint.AntiAliasGridFit;
            g.Clear(Color.FromArgb(32, 39, 49));
            using var ring = new Pen(Color.FromArgb(232, 176, 75), 10);
            g.DrawEllipse(ring, 24, 24, 208, 208);
            var initial = name.Trim().Substring(0, 1).ToUpperInvariant();
            using var font = new Font("Segoe UI", 96, FontStyle.Bold, GraphicsUnit.Pixel);
            using var brush = new SolidBrush(Color.FromArgb(232, 237, 242));
            var fmt = new StringFormat { Alignment = StringAlignment.Center, LineAlignment = StringAlignment.Center };
            g.DrawString(initial, font, brush, new RectangleF(0, 0, 256, 256), fmt);
        }
        using var ms = new MemoryStream();
        bmp.Save(ms, ImageFormat.Jpeg);
        return ms.ToArray();
    }

    /// <summary>
    /// Controle voor het starten: er moet een co-op-profiel gekozen zijn dat in Ryujinx bestaat. Anders een
    /// foutmelding en start er niets, zodat er nooit per ongeluk op een ander profiel (en een andere save) gespeeld wordt.
    /// </summary>
    public static void CheckCoopProfile(Settings s, string dataDir)
    {
        if (string.IsNullOrWhiteSpace(s.RyujinxProfile))
            throw new InvalidOperationException(L.T("Kies eerst een profiel bij « Ryujinx-profiel voor co-op » op het beginscherm (bijvoorbeeld \"botw met vriend\"). Zonder profiel start het spel niet, zodat je nooit per ongeluk op je eigen save speelt.",
                "First choose a profile under « Ryujinx profile for co-op » on the main screen (for example \"botw with friend\"). Without a profile the game does not start, so you never play on your own save by accident."));
        string id;
        try
        {
            id = IdOf(dataDir, s.RyujinxProfile);
        }
        catch (Exception e)
        {
            throw new InvalidOperationException(L.T("De Ryujinx-profielen zijn niet te lezen (", "The Ryujinx profiles cannot be read (") + e.Message + L.T("). Het spel start niet.", "). The game does not start."));
        }
        if (id == null)
            throw new InvalidOperationException(L.T($"Het co-op-profiel \"{s.RyujinxProfile}\" bestaat niet in Ryujinx. Kies op het beginscherm een bestaand profiel of maak een nieuw. Het spel start niet.",
                $"The co-op profile \"{s.RyujinxProfile}\" does not exist in Ryujinx. Choose an existing profile on the main screen or create a new one. The game does not start."));
    }

    /// <summary>
    /// Kiest het co-op-profiel voor deze start. Het vorige profiel wordt onthouden in de instellingen
    /// (ProfileRestoreId) om het na het spelen terug te zetten.
    /// </summary>
    public static void SelectForCoop(Settings s, string dataDir, Action<string> log)
    {
        CheckCoopProfile(s, dataDir);
        try
        {
            var id = IdOf(dataDir, s.RyujinxProfile)!;
            var previous = LastOpened(dataDir);
            if (previous != id && string.IsNullOrEmpty(s.ProfileRestoreId))
            {
                s.ProfileRestoreId = previous;
                s.ProfileRestoreDataDir = dataDir;
                s.Save();
            }
            SetLastOpened(dataDir, id);
            if (LastOpened(dataDir) != id)
                throw new InvalidOperationException(L.T($"Het profiel \"{s.RyujinxProfile}\" kon niet gekozen worden. Het spel start niet.", $"The profile \"{s.RyujinxProfile}\" could not be selected. The game does not start."));
            log(L.T($"Profiel voor co-op: {s.RyujinxProfile} (gecontroleerd)", $"Profile for co-op: {s.RyujinxProfile} (checked)"));
        }
        catch (Exception e)
        {
            log(L.T("Profiel niet gekozen: ", "Profile not selected: ") + e.Message);
            throw new InvalidOperationException(L.T("Het co-op-profiel kon niet gekozen worden (", "The co-op profile could not be selected (") + e.Message + L.T("). Het spel start niet.", "). The game does not start."));
        }
    }

    /// <summary>Zet het profiel van voor de co-op, de co-op-mod en een oude spellenlijst terug, als Ryujinx dicht is.</summary>
    /// <returns>Waar = er hoeft niets meer terug.</returns>
    /// <param name="stop">Zie <see cref="RestoreWhenClosed"/>; opnieuw gevraagd als niemand anders meer bezig is.</param>
    public static bool RestoreIfPending(Settings s, Action<string> log, Func<bool> stop = null)
    {
        using var alone = RyujinxSession.Exclusive();
        if (stop?.Invoke() == true)
            return true;   // net gestart: die sessie zet zelf terug
        if (alone == null || RyujinxRunning(s.RyujinxExe))
            return !RyujinxSession.NeedsRestore(s) && string.IsNullOrEmpty(Settings.Load().ProfileRestoreId);
        RyujinxSession.Restore(s, log);
        Performance.ApplyPending(s.RyujinxExe, log);   // keuzes bij Prestaties die op het sluiten van Ryujinx wachtten
        // Andere processen (hulpproces, tweede launcher) kunnen het al gedaan hebben: stand van schijf nemen.
        var disk = Settings.Load();
        if (disk.LoadFailed)
            return false;   // even niet te lezen : wat wij nog weten houden en later opnieuw
        s.ProfileRestoreId = disk.ProfileRestoreId;
        s.ProfileRestoreDataDir = disk.ProfileRestoreDataDir;
        if (!string.IsNullOrEmpty(s.ProfileRestoreId))
        {
            try
            {
                var dir = string.IsNullOrEmpty(s.ProfileRestoreDataDir) ? s.RyujinxDataDir() : s.ProfileRestoreDataDir;
                var profiles = List(dir);
                // Even niet te lezen is iets anders dan « bestaat niet meer »: dan bewaren en later opnieuw.
                if (profiles.Count == 0 && File.Exists(FileFor(dir)))
                    throw new IOException(L.T("de profielen van Ryujinx zijn nu niet te lezen", "the Ryujinx profiles cannot be read right now"));
                if (profiles.Any(p => p.Id == s.ProfileRestoreId))
                {
                    SetLastOpened(dir, s.ProfileRestoreId);
                    var name = profiles.First(p => p.Id == s.ProfileRestoreId).Name;
                    log?.Invoke(L.T($"Profiel teruggezet: {name}", $"Profile restored: {name}"));
                }
                s.ProfileRestoreId = "";
                s.ProfileRestoreDataDir = "";
                s.Save();
            }
            catch (Exception e)
            {
                log?.Invoke(L.T("Profiel niet teruggezet: ", "Profile not restored: ") + e.Message);
            }
        }
        return string.IsNullOrEmpty(s.ProfileRestoreId) && !RyujinxSession.NeedsRestore(s);
    }

    /// <summary>
    /// Zet meteen terug, of anders zodra elke Ryujinx dicht is, hoe lang dat ook duurt: na de co-op opent een speler soms
    /// direct zijn gewone Ryujinx, en die mag niet tussendoor aangepast worden.
    /// </summary>
    /// <param name="settings">Steeds opnieuw gevraagd: het hulpproces mag geen oude instellingen terugschrijven.</param>
    /// <param name="stop">Waar = een nieuwere sessie zet zelf terug.</param>
    public static void RestoreWhenClosed(Func<Settings> settings, Action<string> log, Func<bool> stop)
    {
        var told = false;
        for (int failed = 0; failed < 5 && !stop();)
        {
            var s = settings();
            if (RestoreIfPending(s, log, stop))
                return;
            if (!RyujinxRunning(s.RyujinxExe))
                failed++;   // wel dicht, maar niet gelukt (bestand even bezet)
            else if (!told)
            {
                told = true;
                log?.Invoke(L.T("Er is nog een Ryujinx open. Je eigen profiel en instellingen komen terug zodra die dicht is.",
                    "Ryujinx is still open. Your own profile and settings return as soon as it is closed."));
            }
            Thread.Sleep(1000);
        }
    }

    /// <summary>Wacht tot het spel (pid, 0 = al dicht) klaar is en zet dan het profiel terug. Draait zonder venster.</summary>
    public static int WaitAndRestore(int pid)
    {
        try
        {
            if (pid > 0)
            {
                using var p = Process.GetProcessById(pid);
                p.WaitForExit();
            }
        }
        catch (ArgumentException)
        {
            // Al dicht.
        }
        RestoreWhenClosed(Settings.Load, null, () => false);
        return 0;
    }
}

/// <summary>
/// Bewaakt tijdens een co-op-sessie of in Ryujinx van profiel wordt gewisseld (Ryujinx schrijft dan
/// last_opened in Profiles.json). Ryujinx kan andere profielen niet verbergen: als ze uit de lijst gaan,
/// maakt Ryujinx zelf « RyuPlayer » aan op de normale saves. Daarom: melden en terugzetten.
/// </summary>
static class ProfileGuard
{
    public static void Watch(Settings s, string dataDir, Process ryujinx, Action<string> onWrongProfile)
    {
        if (string.IsNullOrWhiteSpace(s.RyujinxProfile) || ryujinx == null)
            return;
        var coopId = RyujinxProfiles.IdOf(dataDir, s.RyujinxProfile);
        if (coopId == null)
            return;
        var thread = new Thread(() =>
        {
            string warned = null;
            try
            {
                while (!ryujinx.HasExited)
                {
                    Thread.Sleep(1500);
                    string current;
                    try { current = RyujinxProfiles.LastOpened(dataDir); }
                    catch (Exception) { continue; }        // Ryujinx schrijft het bestand net
                    if (current == null || current == coopId) { warned = null; continue; }
                    if (current == warned) continue;
                    warned = current;
                    var name = RyujinxProfiles.List(dataDir).FirstOrDefault(p => p.Id == current).Name ?? current;
                    onWrongProfile(name);
                }
            }
            catch (Exception)
            {
                // Bewaking is een hulpje: fouten negeren.
            }
        }) { IsBackground = true, Name = "profielbewaking" };
        thread.Start();
    }
}
