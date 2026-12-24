using System.Text.Json.Nodes;
using BotwCoopLauncher;

/// <summary>Reservekopie van de instellingen, in een eigen werkmap en een nagemaakte Ryujinx-map.</summary>
static class SettingsBackupTest
{
    public static void Run(Action<string, bool> check, string dir)
    {
        var before = Settings.WorkDirOverride;
        Settings.WorkDirOverride = Path.Combine(dir, "reserve-werk");
        try { Steps(check, Path.Combine(dir, "reserve")); }
        finally { Settings.WorkDirOverride = before; }
    }

    static void Steps(Action<string, bool> check, string dir)
    {
        var data = Path.Combine(dir, "data");
        var game = Path.Combine(data, "games", Setup.TitleId, "Config.json");
        var general = Path.Combine(data, "Config.json");
        var save = Path.Combine(data, "bis", "user", "save", "x.sav");
        var profiles = Path.Combine(data, "system", "Profiles.json");
        foreach (var f in new[] { game, save, profiles })
            Directory.CreateDirectory(Path.GetDirectoryName(f)!);
        File.WriteAllText(save, "save");
        File.WriteAllText(profiles, "{}");
        var exe = Path.Combine(dir, "Ryujinx.exe");
        File.WriteAllText(exe, "");
        Ryujinx(general, 1, "oud");
        Ryujinx(game, 1, "oud");

        check("reservekopie: zonder instellingen niets te bewaren", SettingsBackup.Create(new Settings(), data, null) == null && SettingsBackup.List().Count == 0);
        SettingsBackup.OnStart(data);
        check("reservekopie: eerste keer open maakt niets", SettingsBackup.List().Count == 0);

        var s = new Settings { RyujinxExe = exe, PlayerNickname = "eerst", PartnerIcon = false, InstalledVersion = "v1", Password = "geheim" };
        s.Save();
        SettingsBackup.OnStart(data);
        check("reservekopie: nieuwe launcher maakt er een bij de start", SettingsBackup.List().Count == 1);
        SettingsBackup.OnStart(data);
        check("reservekopie: maar een keer per launcher", SettingsBackup.List().Count == 1);
        check("reservekopie: hetzelfde wordt niet dubbel bewaard", SettingsBackup.Create(s, data, null) == null);
        var first = SettingsBackup.List()[0];
        check("reservekopie: alleen instellingen, geen saves of profielen", Directory.GetFiles(first.Folder, "*", SearchOption.AllDirectories).Select(Path.GetFileName)
            .Order().SequenceEqual(new[] { "launcher.json", "ryujinx-Config.json", "ryujinx-zelda-Config.json", "versie.txt" }));

        // Na een update: andere keuzes, andere versie, andere spelmap.
        s = Settings.Load();
        s.PlayerNickname = "daarna"; s.PartnerIcon = true; s.InstalledVersion = "v2"; s.InstalledModZip = "nieuw.zip";
        s.Save();
        Ryujinx(general, 2, "nieuw");
        Ryujinx(game, 2, "nieuw");
        SettingsBackup.Restore(first, data, null);
        var back = Settings.Load();
        check("terugzetten: keuzes zijn terug", back is { PlayerNickname: "eerst", PartnerIcon: false, Password: "geheim", LoadFailed: false });
        check("terugzetten: de nieuwe mod blijft de nieuwe mod", back is { InstalledVersion: "v2", InstalledModZip: "nieuw.zip" });
        check("terugzetten: Ryujinx ook, met de spelmap van nu", new[] { general, game }.All(f => JsonNode.Parse(File.ReadAllText(f)) is { } r
            && (int)r["res_scale"] == 1 && (string)r["game_dirs"][0] == "nieuw" && (bool)r["ignore_missing_services"]));
        check("terugzetten: saves en profielen onaangeraakt", File.ReadAllText(save) == "save" && File.ReadAllText(profiles) == "{}");
        check("terugzetten: de stand van daarvoor is ook bewaard", SettingsBackup.List().Any(c => File.ReadAllText(Path.Combine(c.Folder, "launcher.json")).Contains("daarna")));

        // Verhuisde Ryujinx: het pad uit de kopie bestaat niet meer.
        var moved = Path.Combine(dir, "nieuwer", "Ryujinx.exe");
        Directory.CreateDirectory(Path.GetDirectoryName(moved)!);
        File.Move(exe, moved);
        s = Settings.Load();
        s.RyujinxExe = moved;
        s.Save();
        SettingsBackup.Restore(first, data, null);
        check("terugzetten: verhuisde Ryujinx blijft gekozen", Settings.Load().RyujinxExe == moved);

        var now = File.ReadAllText(Path.Combine(Settings.WorkDir, "launcher.json"));
        File.WriteAllText(Path.Combine(first.Folder, "ryujinx-Config.json"), "{ kapot");
        var refused = false;
        try { SettingsBackup.Restore(first, data, null); } catch (InvalidDataException) { refused = true; }
        check("terugzetten: kapotte kopie verandert niets", refused && File.ReadAllText(Path.Combine(Settings.WorkDir, "launcher.json")) == now);

        for (var i = 0; i < 8; i++)
        {
            s.PlayerNickname = "keer " + i;
            s.Save();
            SettingsBackup.Create(s, data, null, new DateTime(2030, 1, 1).AddMinutes(i));
        }
        var kept = SettingsBackup.List();
        check("reservekopie: de laatste vijf blijven", kept.Count == SettingsBackup.Keep && kept[0].When.Minute == 7 && kept[4].When.Minute == 3);
        check("reservekopie: geen losse resten", Directory.GetDirectories(Path.GetDirectoryName(kept[0].Folder)!).Length == SettingsBackup.Keep);
    }

    static void Ryujinx(string file, int scale, string games) => File.WriteAllText(file,
        new JsonObject { ["res_scale"] = scale, ["game_dirs"] = new JsonArray(games), ["ignore_missing_services"] = scale == 2 }.ToJsonString());
}
