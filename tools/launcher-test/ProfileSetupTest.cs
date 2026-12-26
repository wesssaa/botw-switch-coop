using System.Buffers.Binary;
using System.Text.Json;
using System.Windows.Forms;
using BotwCoopLauncher;

// Venster « Profiel voor co-op » (ProfileSetup.cs) met een nep-datamap van Ryujinx in de tijdelijke map; er wordt niets getoond.
static class ProfileSetupTest
{
    const string OwnId = "00000000000000010000000000000002", OtherId = "0123456789abcdef0011223344556677";

    public static void Run(Action<string, bool> check, string dir)
    {
        Console.WriteLine("profiel voor co-op");
        var data = Path.Combine(dir, "ryujinx-data");
        var file = Path.Combine(data, "system", "Profiles.json");
        Directory.CreateDirectory(Path.GetDirectoryName(file));
        void Fresh() => File.WriteAllText(file, JsonSerializer.Serialize(new
        {
            profiles = new[] { new { user_id = OwnId, name = "Eigen spel" }, new { user_id = OtherId, name = "Ander" } }, last_opened = OwnId,
        }));
        Fresh();
        RyujinxProfiles.RunningForTest = false;
        bool Refuses(Settings x)
        {
            try { RyujinxProfiles.CheckCoopProfile(x, data); return false; }
            catch (InvalidOperationException) { return true; }
        }

        var s = new Settings();
        check("nieuwe gebruiker: nog geen profiel, venster nodig, Spelen geweigerd", s.RyujinxProfile == "" && ProfileSetup.Needed(s, data) && Refuses(s));
        check("bestaand profiel: geen venster", !ProfileSetup.Needed(new Settings { RyujinxProfile = "ander" }, data) && !Refuses(new Settings { RyujinxProfile = "ander" }));
        check("verdwenen profiel: wel venster, Spelen geweigerd", ProfileSetup.Needed(new Settings { RyujinxProfile = "weg" }, data) && Refuses(new Settings { RyujinxProfile = "weg" }));
        check("Eden: geen keuze", !ProfileSetup.Needed(new Settings { RyujinxExe = @"C:\x\eden.exe" }, data));

        // Het venster zelf: knoppen indrukken zonder het te tonen.
        Form Open() => ProfileSetup.Build(s, data, x => x, name => ProfileSetup.Create(s, data, name), name => ProfileSetup.Choose(s, data, name, (_, _) => true));
        T Find<T>(Form d, string name) where T : Control => (T)d.Controls.Find(name, true).Single();
        void Press(Control c) => typeof(Control).GetMethod("OnClick", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)!
            .Invoke(c, new object[] { EventArgs.Empty });
        using (var d = ProfileSetup.Build(s, data, x => x, _ => null, _ => null, language: true))
        {
            Press(Find<FlatButton>(d, "taal"));
            check("knop voor de andere taal in het venster", d.DialogResult == DialogResult.Retry && s.RyujinxProfile == "");
        }
        using (var d = Open())
        {
            check("naam is al ingevuld", Find<InputBox>(d, "naam").Text == "Zelda co-op");
            foreach (var (what, name) in new[] { ("lege naam", "   "), ("te lange naam", new string('x', 33)), ("naam die al bestaat", " eigen SPEL ") })
            {
                var before = File.ReadAllText(file);
                Find<InputBox>(d, "naam").Text = name;
                Press(Find<FlatButton>(d, "maken"));
                check($"{what}: uitleg, venster blijft, niets veranderd", Find<Label>(d, "fout").Text.Length > 0 && d.DialogResult == DialogResult.None
                    && File.ReadAllText(file) == before && s.RyujinxProfile == "");
            }
            RyujinxProfiles.RunningForTest = true;
            var untouched = File.ReadAllText(file);
            Find<InputBox>(d, "naam").Text = "Zelda co-op";
            Press(Find<FlatButton>(d, "maken"));
            check("Ryujinx open: uitleg en niets veranderd", Find<Label>(d, "fout").Text.Contains("Ryujinx") && File.ReadAllText(file) == untouched && s.RyujinxProfile == "");
            RyujinxProfiles.RunningForTest = false;
            Press(Find<FlatButton>(d, "maken"));
            check("nieuw profiel gemaakt en gekozen", d.DialogResult == DialogResult.OK && s.RyujinxProfile == "Zelda co-op" && !Refuses(s) && !ProfileSetup.Needed(s, data));
        }
        var after = RyujinxProfiles.List(data);
        check("andere profielen en het laatst geopende blijven", after.Count == 3 && after[0] == (OwnId, "Eigen spel") && after[1] == (OtherId, "Ander") && RyujinxProfiles.LastOpened(data) == OwnId);
        check("keuze is bewaard", Settings.Load().RyujinxProfile == "Zelda co-op");
        check("volgende voorstel krijgt een nummer", ProfileSetup.FreeName(data) == "Zelda co-op 2");

        s = new Settings();
        using (var d = Open())
        {
            check("bestaand: knop pas aan na een keuze", !Find<FlatButton>(d, "kiezen").Enabled);
            Find<DarkCombo>(d, "lijst").SelectedIndex = 2;
            Press(Find<FlatButton>(d, "kiezen"));
            check("bestaand profiel gekozen", d.DialogResult == DialogResult.OK && s.RyujinxProfile == "Ander");
        }
        s = new Settings();
        check("Nee op de extra vraag: niets gekozen", ProfileSetup.Choose(s, data, "Ander", (_, _) => false) == "" && s.RyujinxProfile == "");
        check("intussen verdwenen profiel: uitleg", ProfileSetup.Choose(s, data, "weg", (_, _) => true)?.Length > 0 && s.RyujinxProfile == "");

        // Staat er al een Zelda-spel in? Uit de index van Ryujinx, en alleen of de map bestaat.
        check("geen index: onbekend", ProfileSetup.HasZeldaSave(data, OwnId) == ProfileSetup.Zelda.Unknown);
        var index = Path.Combine(data, "bis", "system", "save", "8000000000000000", "0", "imkvdb.arc");
        Directory.CreateDirectory(Path.GetDirectoryName(index));
        File.WriteAllBytes(index, Index((Setup.TitleId, 1, 2, 5), ("0100000000001000", 0x0123456789abcdef, 0x0011223344556677, 6)));
        check("save in de index maar geen map: nee", ProfileSetup.HasZeldaSave(data, OwnId) == ProfileSetup.Zelda.No);
        Directory.CreateDirectory(Path.Combine(data, "bis", "user", "save", "0000000000000005"));
        Directory.CreateDirectory(Path.Combine(data, "bis", "user", "save", "0000000000000006"));
        check("eigen spel gevonden", ProfileSetup.HasZeldaSave(data, OwnId) == ProfileSetup.Zelda.Yes);
        check("ander profiel met een ander spel: nee", ProfileSetup.HasZeldaSave(data, OtherId) == ProfileSetup.Zelda.No);
        ProfileSetup.Zelda asked = ProfileSetup.Zelda.No;
        ProfileSetup.Choose(new Settings(), data, "Eigen spel", (_, save) => { asked = save; return false; });
        check("de extra vraag weet het", asked == ProfileSetup.Zelda.Yes);
        File.WriteAllBytes(index, File.ReadAllBytes(index)[..40]);
        check("kapotte index: onbekend", ProfileSetup.HasZeldaSave(data, OwnId) == ProfileSetup.Zelda.Unknown);

        File.WriteAllText(file, "kapot");
        check("profielen onleesbaar: Spelen geweigerd", RyujinxProfiles.List(data).Count == 0 && Refuses(new Settings { RyujinxProfile = "Ander" }));
        RyujinxProfiles.RunningForTest = null;
    }

    /// <summary>imkvdb.arc zoals Ryujinx (LibHac KeyValueArchive) hem schrijft: sleutel van 64 bytes, waarde van 64 bytes.</summary>
    internal static byte[] Index(params (string Title, ulong High, ulong Low, ulong Save)[] saves)
    {
        var ms = new MemoryStream();
        void U32(uint v) { var b = new byte[4]; BinaryPrimitives.WriteUInt32LittleEndian(b, v); ms.Write(b); }
        U32(0x564B4D49); U32(0); U32((uint)saves.Length);
        foreach (var x in saves)
        {
            U32(0x4E454D49); U32(64); U32(64);
            var data = new byte[128];
            BinaryPrimitives.WriteUInt64LittleEndian(data, Convert.ToUInt64(x.Title, 16));
            BinaryPrimitives.WriteUInt64LittleEndian(data.AsSpan(8), x.High);
            BinaryPrimitives.WriteUInt64LittleEndian(data.AsSpan(16), x.Low);
            BinaryPrimitives.WriteUInt64LittleEndian(data.AsSpan(64), x.Save);
            ms.Write(data);
        }
        return ms.ToArray();
    }
}
