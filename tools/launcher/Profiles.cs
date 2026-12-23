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
        File.WriteAllText(file, root.ToJsonString(new JsonSerializerOptions { WriteIndented = true }));
    }

#if UPDATE_TEST
    /// <summary>Test: doen alsof Ryujinx wel of niet open staat.</summary>
    public static bool? RunningForTest;
#endif

    /// <summary>Draait er een Ryujinx (ook met hernoemde exe zoals Ryujinx.Ava.exe of Ryujinx-1.x.exe)?</summary>
    public static bool RyujinxRunning()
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
        var name = Path.GetFileNameWithoutExtension(chosenExe);
        if (string.IsNullOrEmpty(name))
            return false;   // nog niets gekozen (een lege naam zou elk proces geven)
        var same = Process.GetProcessesByName(name);
        foreach (var p in same)
            p.Dispose();
        return same.Length > 0;
    }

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

    /// <summary>Zet het profiel van voor de co-op terug (als dat nog moet en Ryujinx dicht is).</summary>
    public static void RestoreIfPending(Settings s, Action<string> log)
    {
        RyujinxSession.RestoreIfPending(s, log);
        if (RyujinxRunning())
            return;
        // Andere processen (hulpproces, tweede launcher) kunnen het al gedaan hebben: stand van schijf nemen.
        var disk = Settings.Load();
        s.ProfileRestoreId = disk.ProfileRestoreId;
        s.ProfileRestoreDataDir = disk.ProfileRestoreDataDir;
        if (string.IsNullOrEmpty(s.ProfileRestoreId))
            return;
        try
        {
            var dir = string.IsNullOrEmpty(s.ProfileRestoreDataDir) ? s.RyujinxDataDir() : s.ProfileRestoreDataDir;
            if (List(dir).Any(p => p.Id == s.ProfileRestoreId))
            {
                SetLastOpened(dir, s.ProfileRestoreId);
                var name = List(dir).First(p => p.Id == s.ProfileRestoreId).Name;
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

    /// <summary>Wacht tot het spel (pid) dicht is en zet dan het profiel terug. Draait zonder venster.</summary>
    public static int WaitAndRestore(int pid)
    {
        try
        {
            using var p = Process.GetProcessById(pid);
            p.WaitForExit();
        }
        catch (ArgumentException)
        {
            // Al dicht.
        }
        Thread.Sleep(2000);
        for (int i = 0; i < 30 && RyujinxRunning(); i++)
            Thread.Sleep(2000);
        RestoreIfPending(Settings.Load(), null);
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
