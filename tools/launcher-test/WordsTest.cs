using System.Drawing;
using System.Text.RegularExpressions;
using System.Windows.Forms;
using BotwCoopLauncher;

/// <summary>De hele launcher: elke tekst in de goede taal, verwijzingen naar knoppen die echt zo heten, en nergens afgekapte tekst.</summary>
static class WordsTest
{
    static readonly HashSet<string> Dutch = [.. "de het een niet geen wordt worden staat kies klik je jij jouw jullie met naar bij dan nu ook zijn hem hij nog zoals maken klaar annuleren terug spelen spel launcher-map vriend vrienden versie bijwerken instellingen opslaan verwijderen openen sluiten sluit probeer opnieuw kan kunnen moet eerst deze dit voor van uit aan om ja nee sleutels profiel wachtwoord bestanden".Split(' ')];
    static readonly HashSet<string> English = [.. "the and not your you with from then this that are were done cancel back play friend friends settings remove close try again can must first for yes no keys profile password files click choose game which when".Split(' ')];
    /// <summary>Namen van een ander programma of een bestand: in elke taal hetzelfde.</summary>
    static readonly string[] Names = ["Ignore Missing Services", "Options > Settings > Input", "Options > Settings > Game Directories", "Options > Manage User Profiles", "Friendly fire", "Friendly Fire", "friendly fire", "Open Ryujinx", "prod.keys", "Breath of the Wild", "Add device"];

    static string Here([System.Runtime.CompilerServices.CallerFilePath] string file = null) => Path.GetDirectoryName(file);
    static string Source => Path.GetFullPath(Path.Combine(Here(), "..", "launcher"));

    static IEnumerable<string> Wrong(IEnumerable<string> texts, HashSet<string> words) => texts.Where(t => Regex.Matches(
        Names.Aggregate(t, (s, n) => s.Replace(n, " ")).ToLowerInvariant(), @"[\p{L}]+").Any(m => words.Contains(m.Value))).Distinct();

    static List<(string Nl, string En)> Pairs()
    {
        const string one = "\\$?@?\"(?:[^\"\\\\]|\\\\.)*\"", many = $"((?:{one}\\s*\\+?\\s*)+)";
        // {…} is code; Join plakt « a" + "b » aan elkaar.
        static string Plain(string s) => Regex.Replace(Regex.Replace(string.Concat(Regex.Matches(s, "\"((?:[^\"\\\\]|\\\\.)*)\"").Select(m => m.Groups[1].Value)), @"\\n", " "), "\\{[^{}]*(\\{[^{}]*\\}[^{}]*)*\\}", " ");
        return Directory.GetFiles(Source, "*.cs").Select(File.ReadAllText).SelectMany(text => Regex.Matches(text, $"L\\.T\\(\\s*{many},\\s*{many}"))
            .Select(m => (Plain(m.Groups[1].Value), Plain(m.Groups[2].Value))).ToList();
    }

    public static void Run(Action<string, bool> check, string dir)
    {
        static string Show(List<string> wrong) => wrong.Count == 0 ? "" : ": " + string.Join(" | ", wrong);
        var pairs = Pairs();
        var dutch = Wrong(pairs.Select(p => p.En), Dutch).ToList();
        var english = Wrong(pairs.Select(p => p.Nl), English).ToList();
        check($"hele launcher: {pairs.Count} teksten, geen Nederlands in het Engels{Show(dutch)}", pairs.Count > 600 && dutch.Count == 0);
        check($"hele launcher: geen Engels in het Nederlands{Show(english)}", english.Count == 0);

        // Knoppen van Windows staan in de taal van Windows, niet in die van de launcher.
        var system = Directory.GetFiles(Source, "*.cs").Where(f => Regex.IsMatch(File.ReadAllText(f), @"MessageBoxButtons\.(YesNo|OKCancel|Retry)|TaskDialogButton\.(Cancel|Yes|No|Close|Retry)")).Select(Path.GetFileName).ToList();
        check($"vragen: nergens Ja, Nee of Annuleren in de taal van Windows{Show(system)}", system.Count == 0);
        var before = L.En;
        var zoom = Theme.TestZoom;
        var work = Settings.WorkDirOverride;
        try
        {
            foreach (var en in new[] { false, true })
            {
                L.Use(en ? L.English : L.Dutch);
                var (page, yes, no) = Ask.Build("tekst", "titel", MessageBoxIcon.Warning, no: true, cancel: true);
                check($"vragen ({(en ? "Engels" : "Nederlands")}): de knoppen spreken de taal van de launcher", string.Join("|", page.Buttons.Select(b => b.Text)) == (en ? "Yes|No|Cancel" : "Ja|Nee|Annuleren") && page.DefaultButton == no);
                foreach (var scale in new[] { 1f, 1.5f })
                    Window(check, dir, en, scale);
                Pins(check);
            }
        }
        finally
        {
            L.Use(before ? L.English : L.Dutch);
            (Theme.TestZoom, Settings.WorkDirOverride) = (zoom, work);
        }
        Places(check);
        check("venster: past het niet, dan levert alleen de kop in, en nooit te veel", MainForm.HeadCut(990, 1200, 90) == 0 && MainForm.HeadCut(990, 960, 90) == 30 && MainForm.HeadCut(990, 500, 90) == 90);
    }

    static IEnumerable<Control> Inside(Control c) => c.Controls.Cast<Control>().SelectMany(x => Inside(x).Prepend(x));

    static void Window(Action<string, bool> check, string dir, bool en, float scale)
    {
        using (var g = Graphics.FromHwnd(IntPtr.Zero))
            Theme.TestZoom = scale * 96 / g.DpiX;
        var root = Path.Combine(dir, $"{en}-{scale * 100:F0}");
        Directory.CreateDirectory(Path.Combine(root, "data", "system"));
        File.WriteAllText(Path.Combine(root, "data", "system", "Profiles.json"), """{"profiles":[{"user_id":"00000000000000010000000000000000","name":"RyuPlayer"}]}""");
        Settings.WorkDirOverride = Path.Combine(root, "werk");
        using var form = new MainForm(Path.Combine(root, "data"), Path.Combine(root, "botw-coop-mod-nl.zip"));
        Probe.CreateHidden(form);
        var bad = new List<string>();
        var buttons = new HashSet<string>();
        var seen = 0;
        void Look()
        {
            foreach (var c in Inside(form))
            {
                if (c is FlatButton && c.Text.Length > 0)
                {
                    buttons.Add(c.Text.Trim('⚙', '←', ' '));
                    if (c.Width > 0 && TextRenderer.MeasureText(c.Text, c.Font).Width > c.Width)
                        bad.Add($"knop « {c.Text} » {TextRenderer.MeasureText(c.Text, c.Font).Width} > {c.Width}");
                }
                if (c is not Label { AutoSize: false } || c.Text.Length == 0)
                    continue;
                seen++;
                var need = TextRenderer.MeasureText(c.Text, c.Font, new Size(c.Width, int.MaxValue), TextFormatFlags.WordBreak);
                var word = c.Text.Split(' ', '\n').Max(w => TextRenderer.MeasureText(w, c.Font, Size.Empty, TextFormatFlags.NoPadding).Width);
                if (need.Height > c.Height + 2 * scale || word > c.Width)
                    bad.Add($"« {c.Text} » {need} in {c.Size}");
            }
        }
        for (int i = 0; i < form.SectionsForTest; i++)
            form.ShowSectionForTest(i);
        form.ShowRoleForTest(true, "", null, vpn: true);
        Look();
        form.ShowRoleForTest(false, "", null);
        Look();
        form.ShowRoleForTest(true, "", "255.255.255.255");
        form.FriendlyFireForTest(true);
        Look();
        // Groter en weer terug: nog steeds niets afgekapt, en aan het eind alles precies waar het stond.
        string Where() => string.Join("|", Inside(form).Where(c => c.Parent is not PerformancePage).Select(c => $"{c.GetType().Name} {c.Bounds} {c.Font.Size:0.##}"));
        form.SizeForTest((int)Math.Round(1060 * scale), (int)Math.Round(660 * scale));
        var small = Where();
        var zooms = new List<float>();
        var pages = 0;
        foreach (var (w, h) in new[] { (1250, 760), (1536, 929), (1920, 1049), (2560, 1409), (3440, 1409), (1061, 1400) })
        {
            form.SizeForTest((int)Math.Round(w * scale), (int)Math.Round(h * scale));
            zooms.Add(form.ZoomForTest);
            foreach (var (page, filled, wrong) in form.CardsForTest())
            {
                pages++;
                bad.AddRange(wrong.Select(x => $"{w}x{h}, {page}: {x}"));
                // Samen spelen klapt uit over de rest; de andere pagina's vullen het venster echt (heel hoog en smal telt niet).
                if (page != L.T("Samen spelen", "Playing together") && w >= 1500 && filled is < 0.8f or > 1)
                    bad.Add($"{w}x{h}, {page}: {filled:P0} gevuld");
            }
            var had = bad.Count;
            Look();
            var out_ = Inside(form).Where(c => c.Parent == form && (c.Right > form.ClientSize.Width || c.Bottom > form.ClientSize.Height)).ToList();
            bad.AddRange(out_.Select(c => $"{c.GetType().Name} « {c.Text} » buiten beeld"));
            for (int i = had; i < bad.Count; i++)
                bad[i] = $"{w}x{h}: {bad[i]}";
        }
        check($"venster groter ({scale * 100:F0} %): eerst ruimer, dan alles groter ({string.Join(" ", zooms)})", zooms.SequenceEqual([1f, 1.2f, 1.4f, 1.9f, 1.9f, 1f], new Near()));
        form.SizeForTest((int)Math.Round(1060 * scale), (int)Math.Round(660 * scale));
        var after = Where();
        check($"venster weer klein ({scale * 100:F0} %): alles precies waar het stond{(after == small ? "" : ": " + string.Join(" ; ", after.Split('|').Zip(small.Split('|')).Where(x => x.First != x.Second).Take(5)))}", after == small);
        bad = bad.Distinct().ToList();
        check($"venster ({(en ? "Engels" : "Nederlands")}, {scale * 100:F0} %): {seen} teksten, niets afgekapt{(bad.Count == 0 ? "" : ": " + string.Join(" | ", bad))}", seen > 60 && bad.Count == 0);
        check($"venster groter ({scale * 100:F0} %): {pages} pagina's met kaarten, alles op zijn eigen kaart", pages == 15);
        if (scale != 1)
            return;
        // « … » met een knop bedoeld (klik op, met de knop, click): die knop moet er dan zijn.
        buttons.UnionWith(en ? ["Allow access" /* Windows Firewall */, "I'm hosting", "Yes", "No", "Try again"] : ["Toegang toestaan" /* Windows Firewall */, "Ik host", "Ja", "Nee", "Opnieuw proberen"]);
        var told = Pairs().Select(p => en ? p.En : p.Nl).SelectMany(t => Regex.Matches(t, en ? "(?:[Cc]licks?|clicked|with the|the) « ([^«»]+) »(?: button| again)?" : "(?:[Kk]lik(?:t|ken)?(?: \\p{L}+){0,3} op|knop|Klik(?: \\p{L}+){0,3} op) « ([^«»]+) »")).Select(m => m.Groups[1].Value.Trim()).Distinct().ToList();
        var gone = told.Where(t => t.Length > 0 && !buttons.Contains(t)).ToList();
        check($"verwijzingen ({(en ? "Engels" : "Nederlands")}): {told.Count} genoemde knoppen bestaan echt{(gone.Count == 0 ? "" : ": " + string.Join(" | ", gone))}", told.Count >= 5 && gone.Count == 0);
    }

    sealed class Near : IEqualityComparer<float>
    {
        public bool Equals(float a, float b) => Math.Abs(a - b) < 0.01f;
        public int GetHashCode(float a) => 0;
    }

    /// <summary>De plek van het venster van de vorige keer.</summary>
    static void Places(Action<string, bool> check)
    {
        Rectangle screen = new(0, 0, 1920, 1160), second = new(1920, 0, 1280, 700);
        Size frame = new(16, 39), least = new(1076, 699);
        (Rectangle Bounds, bool Max)? From(string text, params Rectangle[] on) => MainForm.PlaceFrom(text, 1, frame, least, on);
        check("vensterplek: maat, plek en gemaximaliseerd komen terug", From("100,50,1300,800,1", screen) == (new Rectangle(100, 50, 1316, 839), true) && From("100,50,1300,800,0", screen)?.Max == false);
        check("vensterplek: op 150 % is dezelfde maat meer beeldpunten", MainForm.PlaceFrom("0,0,1200,700,0", 1.5f, frame, least, [new(0, 0, 3000, 2000)])?.Bounds == new Rectangle(0, 0, 1816, 1089));
        check("vensterplek: scherm losgekoppeld of titelbalk niet te pakken: gewoon in het midden", From("2000,50,1300,800,0", screen) == null && From("100,-300,1300,800,0", screen) == null && From("2000,50,1300,800,0", screen, second) != null);
        check("vensterplek: nooit kleiner dan de kleinste maat, nooit groter dan het scherm", From("0,0,10,10,0", screen)?.Bounds.Size == least && From("0,0,9000,9000,0", screen)?.Bounds.Size == screen.Size);
        check("vensterplek: onzin telt niet", new[] { null, "", "a,b,c,d,e", "1,2,3", "NaN,0,1200,800,0", "1e30,0,1200,800,0" }.All(t => From(t, screen) == null));
        check("vensterplek: is geen keuze die een update terugzet of een nieuwe reservekopie waard is", !SettingsBackup.IsChoice("launcher.json", nameof(Settings.WindowPlace)));
        check("vergroting: pas als er echt ruimte over is, en nooit kleiner dan gewoon", MainForm.ZoomFor(1060, 660) == 1 && MainForm.ZoomFor(1250, 760) == 1 && MainForm.ZoomFor(800, 400) == 1 && Math.Abs(MainForm.ZoomFor(1536, 929) - 1.2f) < 0.001f && MainForm.ZoomFor(2480, 1560) == 2);
    }

    /// <summary>Host blauw, wie meedoet rood, zoals in het spel; ook als je zelf de gast bent.</summary>
    static void Pins(Action<string, bool> check)
    {
        using var hero = new Hero { Size = new Size(1060, 232) };
        Color At(float x, float y)
        {
            using var picture = new Bitmap(hero.Width, hero.Height);
            Probe.CreateHidden(hero);
            hero.DrawToBitmap(picture, new Rectangle(Point.Empty, hero.Size));
            return picture.GetPixel((int)(x - 7.5f), (int)(y - 11 * 1.9f));
        }
        Theme.TestZoom = 96f / hero.DeviceDpi;
        PointF left = new(1060 - 250, 232 * 0.60f), right = new(1060 - 72, 232 * 0.50f);
        bool Same(Color a, int player) => a.ToArgb() == PlayerColors.Of(player).ToArgb();
        hero.SetRoute(Hero.RouteMode.Host, "a", "b", "c", "d");
        check($"spelden: als host ben jij blauw en je vriend rood ({(L.En ? "Engels" : "Nederlands")})", Same(At(left.X, left.Y), 1) && Same(At(right.X, right.Y), 2));
        hero.SetRoute(Hero.RouteMode.Guest, "a", "b", "c", "d");
        check($"spelden: als gast ben jij rood en de host blauw ({(L.En ? "Engels" : "Nederlands")})", Same(At(left.X, left.Y), 2) && Same(At(right.X, right.Y), 1));
    }
}
