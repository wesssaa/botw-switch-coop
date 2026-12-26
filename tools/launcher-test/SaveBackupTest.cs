using System.Text.Json;
using BotwCoopLauncher;

// Reservekopie van de co-op-save (SaveBackup.cs) met een nep-datamap en verzonnen saves in de tijdelijke map.
static class SaveBackupTest
{
    const string OwnId = "00000000000000010000000000000002", CoopId = "00000000000000030000000000000004";
    const string OwnSave = "0000000000000005", CoopSave = "0000000000000006", OtherGame = "0000000000000007";

    public static void Run(Action<string, bool> check, string dir)
    {
        Console.WriteLine("reservekopie van de co-op-save");
        var data = Path.Combine(dir, "ryujinx-saves");
        var saves = Path.Combine(data, "bis", "user", "save");
        string File0(string save) => Path.Combine(saves, save, "0", "coop", "0", "game_data.sav");
        void Put(string save, string text) { Directory.CreateDirectory(Path.GetDirectoryName(File0(save))!); File.WriteAllText(File0(save), text); }
        Directory.CreateDirectory(Path.Combine(data, "system"));
        File.WriteAllText(Path.Combine(data, "system", "Profiles.json"), JsonSerializer.Serialize(new
        {
            profiles = new[] { new { user_id = OwnId, name = "Eigen spel" }, new { user_id = CoopId, name = "Samen" } }, last_opened = OwnId,
        }));
        RyujinxProfiles.RunningForTest = false;
        var s = new Settings { RyujinxProfile = "Samen", InstalledVersion = "V1.2" };

        check("co-op-save: zonder index van Ryujinx geen kopie", SaveBackup.Create(s, data, null) == null);
        var index = Path.Combine(data, "bis", "system", "save", "8000000000000000", "0", "imkvdb.arc");
        Directory.CreateDirectory(Path.GetDirectoryName(index)!);
        File.WriteAllBytes(index, ProfileSetupTest.Index((Setup.TitleId, 1, 2, 5), (Setup.TitleId, 3, 4, 6), ("0100000000001000", 3, 4, 7)));
        check("co-op-save: nieuw profiel zonder save, niets te bewaren", SaveBackup.Create(s, data, null) == null && SaveBackup.List(s, data).Count == 0);
        Put(OwnSave, "eigen"); Put(CoopSave, "eerste"); Put(OtherGame, "ander spel");

        SaveBackup.BeforePlay(s, data, null);
        var first = SaveBackup.List(s, data).Single();
        check("co-op-save: voor de eerste keer een kopie, alleen van dit profiel en dit spel",
            Directory.GetDirectories(first.Folder).Select(Path.GetFileName).SequenceEqual(new[] { CoopSave })
            && File.ReadAllText(Path.Combine(first.Folder, CoopSave, "0", "coop", "0", "game_data.sav")) == "eerste");
        Put(CoopSave, "verder");
        SaveBackup.BeforePlay(s, data, null);
        check("co-op-save: maar een keer per versie van de mod", SaveBackup.List(s, data).Count == 1);
        s.InstalledVersion = "V1.3";
        SaveBackup.BeforePlay(s, data, null);
        check("co-op-save: nieuwe versie, nieuwe kopie", SaveBackup.List(s, data) is { Count: 2 } two && two[0].Mod == "V1.3");
        check("co-op-save: zonder of met een onbekend profiel niets", SaveBackup.Create(new Settings(), data, null) == null
            && SaveBackup.Create(new Settings { RyujinxProfile = "weg" }, data, null) == null);

        SaveBackup.Restore(s, data, first, null);
        check("co-op-save: teruggezet, en die van daarvoor is bewaard", File.ReadAllText(File0(CoopSave)) == "eerste"
            && SaveBackup.List(s, data).Any(c => File.ReadAllText(Path.Combine(c.Folder, CoopSave, "0", "coop", "0", "game_data.sav")) == "verder")
            && Directory.GetDirectories(saves).Length == 3);
        check("co-op-save: eigen save en ander spel onaangeraakt", File.ReadAllText(File0(OwnSave)) == "eigen" && File.ReadAllText(File0(OtherGame)) == "ander spel");

        for (int i = 0; i < 5; i++)
            SaveBackup.Create(s, data, null, DateTime.Now.AddMinutes(i + 1));
        check("co-op-save: de laatste drie en de allereerste blijven", SaveBackup.List(s, data) is { Count: SaveBackup.Keep + 1 } left && left[^1].Folder == first.Folder);

        bool Refuses(Action action) { try { action(); return false; } catch (InvalidOperationException) { return true; } }
        RyujinxProfiles.RunningForTest = true;
        check("co-op-save: niet met Ryujinx open", Refuses(() => SaveBackup.Restore(s, data, first, null)) && Refuses(() => SaveBackup.Create(s, data, null)));
        RyujinxProfiles.RunningForTest = false;
        check("co-op-save: kopie van een ander profiel geweigerd", Refuses(() => SaveBackup.Restore(new Settings { RyujinxProfile = "Eigen spel" }, data, first, null))
            && File.ReadAllText(File0(OwnSave)) == "eigen");
        RyujinxProfiles.RunningForTest = null;
    }
}
