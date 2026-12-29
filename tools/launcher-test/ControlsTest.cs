using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>
/// Besturing kiezen (RyujinxInput, ControlsModel, ControllerScan) met verzonnen instellingen en verzonnen controllers. De echte
/// SDL-dll komt alleen aan bod als er een Ryujinx op deze pc staat, met nagemaakte (virtuele) controllers.
/// </summary>
static partial class ControlsTest
{
    const string XboxType = "00000003-045e-0000-0000-000000000001", PsType = "00000005-054c-0000-0000-000000000002", ProType = "00000003-057e-0000-0920-000000000003";
    static readonly PadDevice s_xbox = new("0-" + XboxType, "Xbox Test Controller", PadKind.Xbox), s_xbox2 = s_xbox with { Id = "1-" + XboxType },
        s_ps = new("0-" + PsType, "PS4 Controller", PadKind.PlayStation), s_pro = new("0-" + ProType, "Nintendo Switch Pro Controller", PadKind.SwitchPro),
        s_half = new("0-" + ProType, "Nintendo Switch Joy-Con (L)", PadKind.JoyConLeft);

    static Action<string, bool> s_check;
    static string s_data, s_exe, s_global, s_game;

    public static void Run(Action<string, bool> check, string dir)
    {
        Console.WriteLine("besturing kiezen");
        s_check = check;
        dir = Path.Combine(dir, "besturing");
        s_data = Path.Combine(dir, "data");
        s_exe = Path.Combine(dir, "ryu", "Ryujinx.exe");
        s_global = Path.Combine(s_data, "Config.json");
        s_game = Path.Combine(s_data, "games", Setup.TitleId, "Config.json");
        Directory.CreateDirectory(Path.GetDirectoryName(s_exe));
        Directory.CreateDirectory(Path.GetDirectoryName(s_game));
        File.WriteAllText(s_exe, "");
        var work = Settings.WorkDirOverride;
        Settings.WorkDirOverride = Path.Combine(dir, "werk");
        RyujinxProfiles.RunningForTest = false;
        try
        {
            Unreadable();
            Choosing();
            Assignments();
            Waiting();
            Layouts();
            Deciding();
            Later();
            Order();
            Connections();
            Adding();
            Nearby();
            Resting();
            Page();
            OtherLayout();
            KeyboardAndMouse();
            ButtonPictures();
            Motion();
            Names();
            Lines();
            Real();
        }
        finally
        {
            RyujinxProfiles.RunningForTest = null;
            Settings.WorkDirOverride = work;
        }
    }

    static ControlsModel Fresh()
    {
        if (Directory.Exists(Settings.WorkDir))
            Directory.Delete(Settings.WorkDir, true);
        var s = new Settings { RyujinxExe = s_exe };
        s.Save();
        return new ControlsModel(s_exe, s_data, s, _ => { });
    }

    static JsonObject Entry(PadDevice device, string player, bool sdl3 = false)
    {
        var entry = RyujinxInput.Default(device, sdl3);
        entry["player_index"] = player;
        if (player == "Handheld")
            entry["controller_type"] = "Handheld";
        return entry;
    }

    static JsonObject Config(int version, params JsonObject[] players) => new()
    {
        ["version"] = version, ["game_dirs"] = new JsonArray("D:\\spellen é"), ["iets_onbekends"] = new JsonObject { ["a"] = 1.5 },
        ["input_config"] = new JsonArray(players.Select(p => (JsonNode)p).ToArray()),
    };

    static void Write(JsonObject root, string file = null) => File.WriteAllText(file ?? s_global, root.ToJsonString());
    static JsonObject Load(string file = null) => (JsonObject)JsonNode.Parse(File.ReadAllText(file ?? s_global));
    static JsonObject Player(JsonObject root, string player) => root["input_config"].AsArray().Select(x => (JsonObject)x).FirstOrDefault(x => (string)x["player_index"] == player);
    static bool Same(JsonNode a, JsonNode b) => JsonNode.DeepEquals(a, b);

    static bool Throws(Action what)
    {
        try { what(); }
        catch (Exception e) when (ControlsModel.Expected(e)) { return true; }
        return false;
    }

    static void Unreadable()
    {
        var model = Fresh();
        File.Delete(s_global);
        s_check("geen Config.json: niets te lezen, en kiezen weigert", model.Now() == null && Throws(() => model.Choose(s_xbox, [s_xbox])) && !File.Exists(s_global));
        foreach (var broken in new[] { "{ kapot", "", "[]", "{}", "{\"input_config\": 5}" })
        {
            File.WriteAllText(s_global, broken);
            s_check($"kapotte Config.json ({broken}): geweigerd en niet aangeraakt", model.Now() == null && Throws(() => model.Choose(s_xbox, [s_xbox])) && File.ReadAllText(s_global) == broken);
        }
        Write(Config(73, Entry(PadDevice.Keyboard, "Player1")));
        Directory.CreateDirectory(Settings.WorkDir);
        File.WriteAllText(Path.Combine(Settings.WorkDir, "besturing.json"), "{ kapot");
        s_check("kapot geheugen (besturing.json): kiezen lukt gewoon", model.Choose(s_xbox, [s_xbox]) && model.Now().Id == s_xbox.Id);
        s_check("reservekopie van de instellingen gemaakt voor de eerste wijziging", SettingsBackup.List() is [{ } copy] && RyujinxInput.IsKeyboard(Player(Load(Path.Combine(copy.Folder, "ryujinx-Config.json")), "Player1")));
    }

    static void Choosing()
    {
        foreach (var version in new[] { 60, 70, 73 })   // 70 = Ryujinx 1.3.3, 73 = Canary 1.4.18
        {
            var model = Fresh();
            var before = Config(version, Entry(PadDevice.Keyboard, "Player1"), Entry(s_ps, "Player2"));
            Write(before);
            s_check($"config {version}: toetsenbord naar controller", model.Choose(s_xbox, [s_xbox]));
            var after = Load();
            var one = Player(after, "Player1");
            s_check($"config {version}: Player 1 heeft de controller, met de plaatsen van de Switch",
                (string)one["id"] == s_xbox.Id && (string)one["backend"] == "GamepadSDL2" && (string)one["right_joycon"]["button_a"] == "B" && (string)one["right_joycon"]["button_x"] == "Y");
            after["input_config"][0] = before["input_config"][0].DeepClone();
            s_check($"config {version}: verder is er niets veranderd (Player 2, onbekende velden, versie)", Same(after, before));
        }
        s_check("bestand begint zonder BOM en er blijft geen .tmp achter", File.ReadAllBytes(s_global)[0] == '{' && !File.Exists(s_global + ".tmp"));

        var m = Fresh();
        Write(Config(73, Entry(PadDevice.Keyboard, "Handheld"), Entry(s_ps, "Player3")));
        m.Choose(s_pro, [s_pro]);
        var hand = Player(Load(), "Handheld");
        s_check("Handheld blijft Handheld, en bij Nintendo klopt de letter", (string)hand["id"] == s_pro.Id && (string)hand["controller_type"] == "Handheld" && (string)hand["right_joycon"]["button_a"] == "A"
            && Player(Load(), "Player1") == null);

        Write(Config(73, Entry(s_ps, "Player2")));
        s_check("alleen Player 2: er is nog niets voor Player 1", m.Now() is { Entry: null });
        m.Choose(s_xbox, [s_xbox]);
        s_check("Player 1 komt erbij, Player 2 blijft", Player(Load(), "Player1") != null && Same(Player(Load(), "Player2"), Entry(s_ps, "Player2")));

        // Eigen instellingen van Zelda gaan voor; de algemene blijven dan zoals ze zijn.
        Write(Config(73, Entry(PadDevice.Keyboard, "Player1")));
        Write(Config(73, Entry(PadDevice.Keyboard, "Player1")), s_game);
        var global = File.ReadAllText(s_global);
        m.Choose(s_xbox, [s_xbox]);
        s_check("Zelda heeft eigen instellingen: alleen die veranderen", m.Now() is { ZeldaOnly: true } now && now.Id == s_xbox.Id && File.ReadAllText(s_global) == global);
        File.Delete(s_game);

        // SDL3.dll naast de exe: de nieuwe naam. De oude kent GamepadSDL3 niet en zou het hele bestand weigeren.
        File.WriteAllText(Path.Combine(Path.GetDirectoryName(s_exe), "SDL3.dll"), "");
        m.Choose(s_ps, [s_ps]);
        s_check("met SDL3.dll: GamepadSDL3", (string)Player(Load(), "Player1")["backend"] == "GamepadSDL3");
        File.Delete(Path.Combine(Path.GetDirectoryName(s_exe), "SDL3.dll"));
        m.Choose(s_xbox, [s_xbox]);
        m.Choose(s_ps, [s_ps]);
        s_check("terug naar een oude Ryujinx: onthouden knoppen krijgen weer GamepadSDL2", (string)Player(Load(), "Player1")["backend"] == "GamepadSDL2");
    }

    static void Assignments()
    {
        static JsonObject Assigned(string player, bool swap, params (string Type, string Id, string Profile)[] devices) => new()
        {
            ["player_index"] = player, ["enable_dynamic_input_swap"] = swap,
            ["devices"] = new JsonArray(devices.Select(d => (JsonNode)new JsonObject { ["type"] = d.Type, ["id"] = d.Id, ["profile_name"] = d.Profile }).ToArray()),
        };
        var model = Fresh();
        var root = Config(73, Entry(PadDevice.Keyboard, "Player1"), Entry(s_ps, "Player2"));
        root["player_input_assignments"] = new JsonArray(Assigned("Player1", false, ("Keyboard", "0", null)), Assigned("Player2", true, ("Controller", s_ps.Id, "eigen")));
        Write(root);
        model.Choose(s_xbox, [s_xbox]);
        var list = Load()["player_input_assignments"];
        s_check("apparatenlijst zonder wisselen: precies het gekozen apparaat", Same(list[0], Assigned("Player1", false, ("Controller", s_xbox.Id, null))));
        s_check("apparatenlijst van Player 2 onaangeroerd", Same(list[1], root["player_input_assignments"][1]));

        root["player_input_assignments"] = new JsonArray(Assigned("Player1", true, ("Keyboard", "0", null), ("Controller", s_ps.Id, "eigen")));
        Write(root);
        s_check("wisselen aan: ook het andere apparaat telt als werkend", model.Now().Works([s_ps]));
        model.Choose(s_xbox, [s_xbox]);
        s_check("wisselen aan: het gekozen apparaat komt erbij, de andere blijven", Same(Load()["player_input_assignments"][0],
            Assigned("Player1", true, ("Controller", s_xbox.Id, null), ("Keyboard", "0", null), ("Controller", s_ps.Id, "eigen"))));

        // Een gekoppeld profiel van Ryujinx: dat zijn de echte knoppen. Pas bij aanpassen in de launcher gaat het eraf.
        var profile = Entry(s_ps, "Player1");
        profile["right_joycon"]["button_a"] = "Paddle1";
        Directory.CreateDirectory(Path.Combine(s_data, "profiles", "controller"));
        var profileFile = Path.Combine(s_data, "profiles", "controller", "eigen.json");
        Write(profile, profileFile);
        var kept = File.ReadAllText(profileFile);
        model.Choose(s_ps, [s_ps]);
        var a = RyujinxInput.PadSlots.First(x => x.Key == "A");
        s_check("profiel van Ryujinx: die knoppen worden getoond", RyujinxInput.Get(model.Now().Entry, a) == "Paddle1" && (string)Load()["player_input_assignments"][0]["devices"][0]["profile_name"] == "eigen");
        var entry = (JsonObject)model.Now().Entry.DeepClone();
        RyujinxInput.Assign(entry, a, "Misc1");
        model.Apply(entry, true);
        s_check("na aanpassen telt de nieuwe knop, en het profiel zelf blijft bestaan", RyujinxInput.Get(model.Now().Entry, a) == "Misc1" && File.ReadAllText(profileFile) == kept);
    }

    static void Waiting()
    {
        var model = Fresh();
        Write(Config(73, Entry(PadDevice.Keyboard, "Player1")));
        var before = File.ReadAllText(s_global);
        RyujinxProfiles.RunningForTest = true;
        s_check("Ryujinx open: niets geschreven, keuze onthouden", !model.Choose(s_xbox, [s_xbox]) && File.ReadAllText(s_global) == before && model.Waiting && model.Now().Id == s_xbox.Id);
        s_check("nog open: wachten", !model.ApplyWaiting() && File.ReadAllText(s_global) == before);
        RyujinxProfiles.RunningForTest = false;
        s_check("Ryujinx dicht: alsnog opgeslagen", model.ApplyWaiting() && !model.Waiting && (string)Player(Load(), "Player1")["id"] == s_xbox.Id);
        s_check("daarna niet nog eens", !model.ApplyWaiting());
        using (File.Open(s_global, FileMode.Open, FileAccess.Read, FileShare.Read))
            s_check("bestand op slot: fout, en niets veranderd", Throws(() => model.Choose(PadDevice.Keyboard, [s_xbox])) && (string)Player(Load(), "Player1")["id"] == s_xbox.Id);
    }

    static void Layouts()
    {
        var model = Fresh();
        var own = Entry(s_xbox, "Player1");
        own["right_joycon"]["button_a"] = "A";
        own["right_joycon"]["button_b"] = "B";
        own["deadzone_left"] = 0.23;
        own["motion"] = new JsonObject { ["motion_backend"] = "CemuHook", ["slot"] = 2, ["dsu_server_port"] = 26760 };
        own["veld_van_later"] = "blijft";
        Write(Config(73, own));
        model.Choose(PadDevice.Keyboard, [s_xbox]);
        model.Choose(s_xbox, [s_xbox]);
        s_check("eigen indeling uit Ryujinx komt precies terug (ook bewegingsserver en onbekende velden)", Same(Player(Load(), "Player1"), own));
        model.Choose(s_xbox2, [s_xbox, s_xbox2]);
        s_check("tweede zelfde controller: dezelfde knoppen, eigen nummer", Player(Load(), "Player1") is { } two && (string)two["id"] == s_xbox2.Id && (string)two["right_joycon"]["button_a"] == "A");
        var otherId = s_xbox with { Id = "0-00000003-045e-0000-0000-0000000000ff" };
        s_check("zelfde model met een andere SDL-versie: dezelfde knoppen", (string)new ControlsMemory().EntryFor(otherId, true)["right_joycon"]["button_a"] == "A");
        s_check("ander merk: de standaard", (string)new ControlsMemory().EntryFor(s_ps, true)["right_joycon"]["button_a"] == "B");

        s_check("terug: weer de eerste controller, en de tweede soort niet meer vanzelf", model.Back() && model.Now().Id == s_xbox.Id && new ControlsMemory().Refused(s_xbox2));
        model.Choose(s_xbox, [s_xbox]);
        s_check("zelf gekozen: mag weer vanzelf", !new ControlsMemory().Refused(s_xbox));

        var entry = (JsonObject)model.Now().Entry.DeepClone();
        var a = RyujinxInput.PadSlots.First(x => x.Key == "A");
        var b = RyujinxInput.PadSlots.First(x => x.Key == "B");
        s_check("knop die al ergens op zat: ruilen", RyujinxInput.Assign(entry, a, "B") == b && RyujinxInput.Get(entry, b) == "A");
        s_check("leeg laten ruilt niet", RyujinxInput.Assign(entry, a, "Unbound") == null && RyujinxInput.Get(entry, a) == "Unbound" && RyujinxInput.Get(entry, b) == "A");
        RyujinxInput.Assign(entry, RyujinxInput.PadSlots.First(x => x.Key == "LeftStick"), "Right");
        s_check("sticks omgeruild", (string)entry["left_joycon_stick"]["joystick"] == "Right" && (string)entry["right_joycon_stick"]["joystick"] == "Left");
        RyujinxInput.SetDeadZone(entry, true, 15);
        RyujinxInput.SetRumble(entry, true);
        model.Apply(entry, true);
        s_check("dode zone en trillen opgeslagen", RyujinxInput.DeadZone(Player(Load(), "Player1")) == (15, 10) && RyujinxInput.Rumble(Player(Load(), "Player1")));
        model.Apply(RyujinxInput.Default(s_xbox, false), true);
        s_check("na « standaard » is de indeling uit Ryujinx er nog", new ControlsMemory().FromRyujinx(s_xbox.Id) is { } original && RyujinxInput.SameLayout(original, own));
    }

    /// <summary>Het onderdeel Besturing in de instellingen, zonder venster.</summary>
    static void Page()
    {
        // Anders blijft hier een berichtenrij achter die niemand leegt, en wachten de tests hierna voor altijd.
        System.Windows.Forms.WindowsFormsSynchronizationContext.AutoInstall = false;
        var m = Fresh();
        Write(Config(73, Entry(PadDevice.Keyboard, "Player1")));
        using var page = new ControlsPanel(() => m, v => v, System.Drawing.Color.Black, _ => { }, live: false);
        page.Found([]);
        s_check("pagina: toetsenbord gekozen, met « Indeling aanpassen » op allebei de vakken, ook zonder controller", page.KeyboardChosenForTest && !page.PadChosenForTest && page.EditForTest(true) && page.EditForTest(false));
        page.ClickForTest(false);
        s_check("pagina: klik op controller zonder controller doet niets", m.Now().Id == PadDevice.Keyboard.Id);
        page.Found([s_xbox]);
        s_check("pagina: een controller, dan geen rij om te kiezen", page.RowsForTest == 0 && page.PadTitleForTest == s_xbox.Title);
        page.ClickForTest(false);
        s_check("pagina: klik op controller kiest hem", m.Now().Id == s_xbox.Id && page.PadChosenForTest && page.EditForTest(false) && page.EditForTest(true));
        page.Found([s_xbox, s_ps]);
        s_check("pagina: twee controllers, dan een rij met twee", page.RowsForTest == 2 && page.PadTitleForTest == s_xbox.Title);
        m.Switch(s_ps);   // zo kiest de launcher vanzelf
        page.Reload();
        s_check("pagina open terwijl de launcher zelf wisselt: de nieuwe staat er", page.PadTitleForTest == s_ps.Title && page.PadChosenForTest);
        page.Found([]);
        s_check("pagina: gekozen controller weg, hij blijft gekozen", page.PadTitleForTest == s_ps.Title && page.PadChosenForTest && m.Now().Id == s_ps.Id);
        page.ClickForTest(true);
        s_check("pagina: terug naar het toetsenbord, nu met muis (er was geen eigen indeling)", m.Now().Id == KeyMouse.Id && page.KeyboardChosenForTest);
        using var none = new ControlsPanel(() => null, v => v, System.Drawing.Color.Black, _ => { }, live: false);
        none.ClickForTest(true);
        s_check("pagina zonder Ryujinx: niets te kiezen", !none.KeyboardChosenForTest && !none.EditForTest(true) && !none.EditForTest(false));
    }

    /// <summary>« Indeling aanpassen » bij het apparaat waar je niet mee speelt: bekijken en veranderen, en je speelt gewoon door zoals het was.</summary>
    static void OtherLayout()
    {
        System.Windows.Forms.WindowsFormsSynchronizationContext.AutoInstall = false;
        RyujinxInput.Slot a = RyujinxInput.PadSlots.First(x => x.Key == "A"), x = RyujinxInput.PadSlots.First(s => s.Key == "X");
        var m = Fresh();
        Write(Config(73, Entry(s_xbox, "Player1")));
        m.Choose(s_xbox, [s_xbox]);
        var config = File.ReadAllText(Path.Combine(s_data, "Config.json"));
        bool Untouched() => File.ReadAllText(Path.Combine(s_data, "Config.json")) == config;
        using var page = new ControlsPanel(() => m, v => v, System.Drawing.Color.Black, _ => { }, live: false);
        page.Found([s_xbox]);

        page.ClickEditForTest(true);
        s_check("andere kaart: de indeling van toetsenbord en muis klapt uit, je speelt nog met de controller", page.MouseLayoutForTest?.DeviceId == KeyMouse.Id && m.Now().Id == s_xbox.Id && page.PadChosenForTest && Untouched());
        s_check("andere kaart: er staat bij waar je nu mee speelt", page.UseForTest?.Contains(s_xbox.Title) == true);
        page.MouseLayoutForTest.Wait("X");
        page.MouseLayoutForTest.Take("H");
        s_check("andere kaart: toets veranderd en bewaard, de keuze en Ryujinx niet", KeyOf(m.LayoutOf(PadDevice.KeyboardMouse), "X") == "H" && page.MouseLayoutForTest.KeysForTest["H"] == L.T("Springen", "Jump") && !page.MouseLayoutForTest.KeysForTest.ContainsKey("Space") && Untouched() && m.Now().Id == s_xbox.Id);
        page.Reload();
        s_check("andere kaart: de pagina ververst zich, de indeling blijft staan", page.EditingForTest == KeyMouse.Id);
        page.ClickEditForTest(false);
        s_check("andere kaart: dan de eigen controller, zonder die regel", page.EditingForTest == s_xbox.Id && page.UseForTest == null && page.MouseLayoutForTest == null);
        page.ClickEditForTest(true);
        page.ClickUseForTest();
        s_check("hiermee spelen: nu wel gekozen, met de aangepaste toets", m.Now().Id == KeyMouse.Id && KeyOf(Player(Load(), "Player1"), "X") == "H" && page.KeyboardChosenForTest && page.UseForTest == null && page.EditingForTest == KeyMouse.Id);

        // Geen controller, en er is er nog nooit een geweest.
        m = Fresh();
        Write(Config(73, Entry(PadDevice.Keyboard, "Player1")));
        config = File.ReadAllText(Path.Combine(s_data, "Config.json"));
        page.Found([]);
        page.FoldForTest.Set(false, animate: false);
        page.ClickEditForTest(false);
        s_check("geen controller: een gewone om te bekijken, met uitleg", page.EditingForTest == PadDevice.PlainId && page.UseForTest?.Contains(L.T("nog geen controller", "no controller yet")) == true);
        page.LayoutForTest.Wait(a);
        page.LayoutForTest.Clicked("X");
        s_check("geen controller: kiezen door op de tekening te klikken, er verandert niets aan waarmee je speelt", RyujinxInput.Get(m.LayoutOf(PadDevice.Plain), a) != RyujinxInput.Get(RyujinxInput.Default(PadDevice.Plain, true), a) && Untouched() && m.Order().Count == 0);
        var chosen = RyujinxInput.Get(m.LayoutOf(PadDevice.Plain), a);
        page.Found([s_xbox]);
        page.ClickForTest(false);
        s_check("geen controller: de eerste die je aansluit krijgt die knoppen", m.Now().Id == s_xbox.Id && RyujinxInput.Get(Player(Load(), "Player1"), a) == chosen);

        // Een groot venster: alles staat er vanzelf, zonder klik en zonder scrollen.
        using (var big = new ControlsPanel(() => m, v => v, System.Drawing.Color.Black, _ => { }, live: false))
        {
            big.Found([s_xbox]);
            big.Place(new System.Drawing.Size(1240, 520), false);
            big.RoomyForTest();
            s_check("groot venster: te laag, dan niet vanzelf open", !big.FoldForTest.Open);
            big.Place(new System.Drawing.Size(1240, 536), false);
            big.RoomyForTest();
            var keys = big.MouseLayoutForTest;
            bool Seen(System.Windows.Forms.Control c) => c.Width > 0 && big.RectangleToClient(c.RectangleToScreen(c.ClientRectangle)) is var r && r.Top >= 0 && r.Bottom <= big.Height && r.Left >= 0 && r.Right <= big.Width;
            s_check("groot venster: toetsen, muis en controller vanzelf in beeld, ook als je met de controller speelt", big.FoldForTest.Open && m.Now().Id == s_xbox.Id && keys != null && keys.DrawingsForTest.All(Seen));
            big.FoldForTest.Set(false, animate: false);
            big.RoomyForTest();
            s_check("groot venster: zelf ingeklapt blijft dicht", !big.FoldForTest.Open);
        }

        // De bordjes: elke knop zegt wat hij doet, en na ruilen verandert dat mee.
        m = Fresh();
        Write(Config(73, Entry(s_xbox, "Player1")));
        page.Found([s_xbox]);
        page.FoldForTest.Set(false, animate: false);
        page.ClickEditForTest(false);
        var pad = page.LayoutForTest;
        string Sign(string spot) => pad.PictureForTest.Labels[spot].Text;
        s_check("bordjes: elke knop van de tekening heeft een actie", PadPicture.Spots.All(s => Sign(s).Length > 1) && PadPicture.Spots.Length == 18);
        s_check("lijst: naast elke knop wat hij doet, ook met de boog", pad.RowsForTest.Count == 18 && pad.RowsForTest.All(r => r.Contains(", ")) && pad.RowsForTest.Count(r => r.Contains(L.T("met boog: ", "with bow: "))) == 5);
        string before = Sign("A"), other = Sign("X");
        // Op de Xbox-tekening staat de Switch-knop A rechts en X boven; ruilen.
        pad.Wait(a);
        pad.Clicked("X");
        pad.Wait(x);
        pad.Clicked("A");
        s_check($"bordjes: na ruilen staan de acties andersom ({before}, {other})", before != other && Sign("X") == before && Sign("A") == other);
        page.FoldForTest.Set(false, animate: false);

        // Niets meer in een los venster.
        page.HelpFoldForTest.Set(true, animate: false);
        s_check("co-op-knoppen: klapt uit op de pagina en duwt de vakken omlaag", page.HelpFoldForTest.Height > 300 && page.CardTopForTest > 300);
        page.HelpFoldForTest.Set(false, animate: false);
        s_check("co-op-knoppen: ingeklapt staat alles weer waar het stond", page.CardTopForTest == 74);
        var add = page.AddingForTest(new BluetoothScan(start: false));
        s_check("controller toevoegen: klapt uit op de pagina", page.Adding && add.Window.Parent != null && page.AddFoldForTest.Height == add.Window.Height + 12);
        page.AddFoldForTest.Set(false, animate: false);
        s_check("controller toevoegen: ingeklapt stopt ook het zoeken", !page.Adding && add.Window.IsDisposed);
        var source = Path.GetFullPath(Path.Combine(Path.GetDirectoryName(Here())!, "..", "launcher"));
        s_check("besturing: geen losse vensters meer", new[] { "ControlsGuide.cs", "AddController.cs", "ButtonsPanel.cs", "KeyMousePanel.cs", "PadPicture.cs" }.All(f => !File.ReadAllText(Path.Combine(source, f)).Contains("ShowDialog")));

        var english = L.En;
        try
        {
            foreach (var en in new[] { false, true })
                foreach (var scale in new[] { 1f, 1.25f, 1.5f })
                {
                    L.Use(en ? "en" : "nl");
                    using (var g = System.Drawing.Graphics.FromHwnd(IntPtr.Zero))
                        Theme.TestZoom = scale * 96 / g.DpiX;
                    int S(int v) => (int)Math.Round(v * scale);
                    var bad = new List<string>();
                    using var host = new ControlsPanel(() => m, S, System.Drawing.Color.Black, _ => { }, live: false);
                    foreach (var device in new[] { s_xbox, s_ps, s_pro, PadDevice.Plain })
                        foreach (var width in new[] { 768, 1000, 1199, 1200, 1251, 1500, 1900 })
                        {
                            using var drawn = new ButtonsPanel(m, host, device, S);
                            drawn.Place(width);
                            bad.AddRange(drawn.ClippedForTest().Select(t => $"{device.Kind} {width}: {t}"));
                        }
                    s_check($"controllerpagina: niets afgekapt, over elkaar of gekruist ({(en ? "Engels" : "Nederlands")}, {scale:P0}){(bad.Count == 0 ? "" : ": " + string.Join(" | ", bad.Take(8)))}", bad.Count == 0);
                }
        }
        finally
        {
            L.Use(english ? "en" : "nl");
            Theme.TestZoom = 1;
        }
    }

    static void Motion()
    {
        PadDevice xbox = s_xbox with { Motion = false }, ps = s_ps with { Motion = true }, pro = s_pro with { Motion = true };
        bool On() => RyujinxInput.Motion(Player(Load(), "Player1"));
        var line = ControllerScan.ParseDevices(ControllerScan.Format([xbox, ps, s_pro]));
        s_check("bewegen: sensor wel, niet en onbekend komen door de lijst heen", line[0].Motion == false && line[1].Motion == true && line[2].Motion == null);

        var m = Fresh();
        Write(Config(73, Entry(PadDevice.Keyboard, "Player1")));
        m.Choose(ps, [ps]);
        s_check("bewegen: standaard aan met sensor", On());
        m.Switch(xbox);
        s_check("bewegen: standaard uit zonder sensor", !On());
        m.Switch(ps);
        m.SetMotion(false);
        m.Switch(pro);
        s_check("bewegen: eigen keuze uit gaat mee naar een andere controller", !On() && m.Now().Id == pro.Id);
        m.SetMotion(true);
        m.Switch(ps);
        s_check("bewegen: weer aan gaat ook mee", On());

        // Eigen instellingen van motion blijven staan.
        m = Fresh();
        var own = Entry(xbox, "Player1");
        own["motion"] = new JsonObject { ["motion_backend"] = "CemuHook", ["slot"] = 1, ["dsu_server_host"] = "test", ["sensitivity"] = 80, ["gyro_deadzone"] = 2.5, ["enable_motion"] = true };
        Write(Config(73, own));
        m.SetMotion(false);
        var after = (JsonObject)Player(Load(), "Player1")["motion"];
        var off = !On();
        after["enable_motion"] = true;
        s_check("bewegen uit: alleen enable_motion verandert (ook bij CemuHook)", off && Same(after, own["motion"]));

        using var page = new ControlsPanel(() => m, v => v, System.Drawing.Color.Black, _ => { }, live: false);
        page.Found([xbox]);
        s_check("pagina: geen sensor maar wel CemuHook, dan blijft de knop", !page.MotionLockedForTest && !page.MotionForTest);
        m = Fresh();
        Write(Config(73, Entry(PadDevice.Keyboard, "Player1")));
        page.Found([xbox, ps]);
        s_check("pagina: toetsenbord, bewegen doorgestreept", page.MotionLockedForTest && !page.MotionForTest);
        s_check("kantelen: toetsenbord noemt de looptoetsen", page.TiltForTest.EndsWith(" W A S D."));
        var turned = Entry(PadDevice.Keyboard, "Player1");
        ((JsonObject)turned["left_joycon_stick"])["stick_up"] = "Keypad8";
        var kept = turned.ToJsonString();
        s_check("kantelen: met de echt ingestelde toets", ControlsPanel.TiltText(turned, true) is var said && said.Contains(ControlNames.Of(PadKind.Keyboard, "Keypad8", true) + " A S D") && turned.ToJsonString() == kept);
        ((JsonObject)turned["left_joycon_stick"])["stick_up"] = "Unbound";
        s_check("kantelen: een toets weg, dan zonder namen", !ControlsPanel.TiltText(turned, true).Contains('('));
        m.Choose(xbox, [xbox, ps]);
        page.Reload();
        s_check("pagina: zeker geen sensor, doorgestreept", page.MotionLockedForTest && !page.MotionForTest);
        s_check("kantelen: controller zonder sensor noemt de linkerstick", page.TiltForTest.Contains(L.T("linkerstick", "left stick")));
        page.ToggleMotionForTest();
        s_check("pagina: doorgestreept is niet aan te klikken", !page.MotionForTest && !On() && new ControlsMemory().Motion == null);
        page.Found([ps]);
        s_check("pagina: gekozen controller nu uit, maar we weten nog dat hij geen sensor heeft", page.MotionLockedForTest);
        page.Found([xbox, ps]);
        m.Choose(ps, [xbox, ps]);
        page.Reload();
        s_check("pagina: sensor, knop staat aan", !page.MotionLockedForTest && page.MotionForTest);
        s_check("kantelen: met een sensor staat er niets over", page.TiltForTest == "");
        page.ToggleMotionForTest();
        s_check("pagina: knop uit staat in Ryujinx, en is onthouden", !On() && !page.MotionForTest && new ControlsMemory().Motion == false);
        RyujinxProfiles.RunningForTest = true;
        page.ToggleMotionForTest();
        s_check("Ryujinx open: de keuze wacht en staat er al", !On() && page.MotionForTest && m.Waiting);
        RyujinxProfiles.RunningForTest = false;
        s_check("Ryujinx dicht: alsnog aan", m.ApplyWaiting() && On());

        // Nog nooit gezien: uit, wel aan te zetten, en vanzelf aan zodra we de sensor zien.
        foreach (var own2 in new[] { false, true })
        {
            m = Fresh();
            Write(Config(73, Entry(PadDevice.Keyboard, "Player1")));
            m.Choose(s_ps, []);
            page.Found([]);
            s_check("bewegen: niet zeker, dan uit maar wel aan te klikken", !On() && !page.MotionLockedForTest && !page.MotionForTest);
            if (own2)
            {
                page.ToggleMotionForTest();
                s_check("bewegen: niet zeker, toch aangezet", On() && page.MotionForTest);
                page.ToggleMotionForTest();   // en weer uit: dat is dan een eigen keuze
            }
            page.Found([ps]);
            s_check(own2 ? "bewegen: eigen keuze uit blijft uit, ook met sensor" : "bewegen: sensor gezien, dan vanzelf aan", On() != own2 && page.MotionForTest != own2);
            page.Found([]);
            s_check("bewegen: controller uit, de stand blijft", page.MotionForTest != own2 && !page.MotionLockedForTest);
        }
        m = Fresh();
        Write(Config(73, Entry(PadDevice.Keyboard, "Player1")));
        m.Choose(s_ps, []);
        page.Found([s_ps with { Motion = false }]);
        s_check("bewegen: toch geen sensor, dan uit en doorgestreept", !On() && page.MotionLockedForTest);
    }

    /// <summary>Meer controllers in volgorde van voorkeur: de eerste die er is doet mee.</summary>
    static void Order()
    {
        System.Windows.Forms.WindowsFormsSynchronizationContext.AutoInstall = false;
        string Ids(IEnumerable<PadDevice> all) => string.Join(" ", all.Select(d => d.Id[..1] + d.Kind));
        var m = Fresh();
        Write(Config(73, Entry(s_xbox, "Player1")));
        s_check("lijst: wat Ryujinx nu gebruikt staat erin", Ids(m.Order()) == "0Xbox");
        s_check("lijst: een reserve komt achteraan, een keer", m.Add(s_ps, [s_xbox, s_ps]) && !m.Add(s_ps, [s_xbox, s_ps]) && Ids(m.Order()) == "0Xbox 0PlayStation" && m.Now().Id == s_xbox.Id);
        s_check("lijst: toetsenbord en losse Joy-Con horen er niet in", !m.Add(PadDevice.Keyboard, []) && !m.Add(s_half, [s_half]));
        s_check("lijst: eerste is er, niets te doen", m.FollowOrder([s_ps, s_xbox]) == null && m.Now().Id == s_xbox.Id);
        s_check("lijst: eerste is er niet, dan de reserve", m.FollowOrder([s_ps])?.Id == s_ps.Id && m.Now().Id == s_ps.Id && Ids(m.Order()) == "0Xbox 0PlayStation");
        s_check("lijst: eerste weer aan, dan die weer", m.FollowOrder([s_ps, s_xbox])?.Id == s_xbox.Id && m.Now().Id == s_xbox.Id);
        s_check("lijst: geen een aangesloten, dan blijft het zo", m.FollowOrder([]) == null && m.FollowOrder([s_pro]) == null && m.Now().Id == s_xbox.Id);
        m.Move(1, -1, [s_ps, s_xbox]);
        s_check("lijst: omhoog gezet, dan doet die meteen mee", Ids(m.Order()) == "0PlayStation 0Xbox" && m.Now().Id == s_ps.Id);
        m.Choose(s_xbox, [s_ps, s_xbox]);
        s_check("lijst: zelf gekozen komt bovenaan", Ids(m.Order()) == "0Xbox 0PlayStation");
        m.Back();
        s_check("lijst: terug zet de vorige bovenaan, dus er wordt niet weer gewisseld", Ids(m.Order()) == "0PlayStation 0Xbox" && m.FollowOrder([s_ps, s_xbox]) == null);
        m.Choose(PadDevice.Keyboard, [s_ps, s_xbox]);
        s_check("lijst: bij het toetsenbord blijft het toetsenbord", m.FollowOrder([s_ps, s_xbox]) == null && m.Order().Count == 2);

        s_check("gelijke controllers: het volgnummer mag anders zijn", ControlsModel.Match([s_xbox2], [s_xbox])[0] == s_xbox
            && ControlsModel.Match([s_xbox2, s_xbox], [s_xbox]) is [null, var one] && one == s_xbox);
        m = Fresh();
        Write(Config(73, Entry(s_xbox2, "Player1")));
        m.Add(s_ps, [s_xbox, s_xbox2, s_ps]);
        m.KeepForLater([]);
        s_check("later aanzetten: niet dubbel in de lijst", Ids(m.Order()) == "0Xbox 0PlayStation" && m.Now().Id == s_xbox.Id);

        // Ryujinx open: de keuze wacht.
        RyujinxProfiles.RunningForTest = true;
        m.Move(1, -1, [s_ps, s_xbox]);
        s_check("lijst, Ryujinx open: wisselen wacht", m.Waiting && m.Now().Id == s_ps.Id && RyujinxInput.IdOf(Player(Load(), "Player1")) == s_xbox.Id);
        RyujinxProfiles.RunningForTest = false;
        s_check("lijst, Ryujinx dicht: alsnog", m.ApplyWaiting() && RyujinxInput.IdOf(Player(Load(), "Player1")) == s_ps.Id);

        // De pagina.
        m = Fresh();
        Write(Config(73, Entry(s_xbox, "Player1")));
        using var page = new ControlsPanel(() => m, v => v, System.Drawing.Color.Black, _ => { }, live: false);
        page.Found([s_xbox]);
        s_check("toevoegen: een controller past zonder scrollen", !page.ScrollsForTest);
        page.Found([s_xbox, s_ps]);
        s_check("nieuwe controller: staat er los onder, niet in de lijst en niet gekozen", Ids(m.Order()) == "0Xbox" && page.RowsForTest == 2 && m.Now().Id == s_xbox.Id);
        page.RowButtonForTest(1, L.T("Toevoegen", "Add"));
        s_check("nieuwe controller: toevoegen op de regel zelf", Ids(m.Order()) == "0Xbox 0PlayStation" && m.Now().Id == s_xbox.Id);
        page.RowButtonForTest(1, "▲");
        s_check("pagina: omhoog", page.RowForTest(0) == s_ps.Id && page.PadTitleForTest == s_ps.Title);
        page.RowButtonForTest(1, "✕");
        s_check("pagina: uit de lijst, maar nog wel aangesloten", Ids(m.Order()) == "0PlayStation" && page.RowsForTest == 2);
        // Indeling aanpassen: uitgeklapt op de pagina zelf.
        page.FoldForTest.Set(true, animate: false);
        s_check("indeling: klapt uit op de pagina, voor de gekozen controller", page.LayoutForTest?.DeviceId == s_ps.Id && page.ScrollsForTest);
        page.LayoutForTest.Wait(RyujinxInput.PadSlots.First(x => x.Key == "A"));
        page.OnPressed(new PadState(s_ps.Id, ["X"], 0, 0, 0, 0));
        string A() => RyujinxInput.Get(Player(Load(), "Player1"), RyujinxInput.PadSlots.First(x => x.Key == "A"));
        s_check("indeling: knop gekozen en bewaard", A() == "X");
        page.ToggleMotionForTest();
        var motion = page.MotionForTest;
        page.LayoutForTest.Wait(RyujinxInput.PadSlots.First(x => x.Key == "A"));
        page.OnPressed(new PadState(s_ps.Id, ["Y"], 0, 0, 0, 0));
        s_check("indeling: bewegen ertussendoor omgezet blijft zo", A() == "Y" && page.MotionForTest == motion && RyujinxInput.Motion(Player(Load(), "Player1")) == motion);
        page.ClickForTest(true);
        s_check("indeling: ander apparaat gekozen, dan die indeling", page.MouseLayoutForTest?.DeviceId == KeyMouse.Id);
        page.ClickForTest(false);
        page.FoldForTest.Set(false, animate: false);
        s_check("indeling: ingeklapt is weer weg", page.LayoutForTest == null && page.MouseLayoutForTest == null);

        page.Refresh();
        page.Found([s_ps]);
        s_check("pagina: vernieuwen, alleen wat er is", page.RowsForTest == 0 && page.PadTitleForTest == s_ps.Title);
    }

    static void Resting()
    {
        var filter = new RestFilter();
        string At(long ms, params string[] down) => string.Join(",", filter.Clean(new PadState("x", down, 0, 0, 0, 0), ms).Down);
        s_check("in rust al ingedrukt: telt niet, een andere knop wel", At(0, "LeftTrigger") == "" && At(400, "LeftTrigger") == "" && At(500, "LeftTrigger", "A") == "A");
        s_check("na loslaten telt hij gewoon mee", At(600) == "" && At(700, "LeftTrigger") == "LeftTrigger");
        filter = new RestFilter();
        s_check("eerste melding komt later binnen: ook dat is rust", At(0) == "" && At(200, "RightTrigger") == "" && At(5000, "RightTrigger") == "");
    }

    /// <summary>Spelen terwijl de controller nog uit staat.</summary>
    static void Later()
    {
        s_check("later aan: alleen, dus nummer 0", RyujinxInput.LaterId(s_xbox2.Id, []) == s_xbox.Id && RyujinxInput.LaterId(s_xbox.Id, [s_ps]) == s_xbox.Id);
        s_check("later aan: naast een gelijke, dus nummer 1", RyujinxInput.LaterId(s_xbox2.Id, [s_xbox]) == s_xbox2.Id);
        var pair = s_xbox2.Id + "_" + s_ps.Id;
        s_check("later aan: toetsenbord, Joy-Cons samen en niets blijven gelijk", RyujinxInput.LaterId(PadDevice.Keyboard.Id, []) == PadDevice.Keyboard.Id
            && RyujinxInput.LaterId(pair, []) == pair && RyujinxInput.LaterId(null, []) == null);

        var m = Fresh();
        Write(Config(73, Entry(s_xbox, "Player1")));
        var before = File.ReadAllText(s_global);
        m.KeepForLater([]);
        s_check("Spelen zonder controller: de gekozen blijft staan, het bestand is niet aangeraakt", File.ReadAllText(s_global) == before && !m.Now().Works([]));

        m = Fresh();
        Write(Config(73, Entry(PadDevice.Keyboard, "Player1"), Entry(s_ps, "Player2")));
        m.Choose(s_xbox2, [s_xbox, s_xbox2]);
        m.KeepForLater([]);
        s_check("de tweede van twee gelijke: zelfde controller, nummer 0, Player 2 blijft", m.Now().Id == s_xbox.Id && !RyujinxInput.IsKeyboard(m.Now().Entry)
            && Same(Player(Load(), "Player2"), Entry(s_ps, "Player2")));
        s_check("en « Terug » gaat nog naar wat er daarvoor stond", m.Previous is { IsKeyboard: true });

        // De server laat vier spelers toe zonder dat de launcher er iets over zegt. MAX_PLAYERS in relay.py is de schakelaar.
        var tools = Path.GetFullPath(Path.Combine(Path.GetDirectoryName(Here())!, ".."));
        s_check("server: standaard vier spelers", File.ReadAllText(Path.Combine(tools, "relay.py")).Contains("\nMAX_PLAYERS = 4"));
        s_check("launcher: geeft nergens een ander aantal spelers mee", Directory.GetFiles(Path.Combine(tools, "launcher"), "*.cs")
            .Select(File.ReadAllText).All(x => !x.Contains("--max-players") && !x.Contains("--mates")));
    }

    static string Here([System.Runtime.CompilerServices.CallerFilePath] string file = "") => file;

    static void Deciding()
    {
        RyujinxInput.Current On(PadDevice device, params string[] others) => new("", false, device == null ? null : Entry(device, "Player1"), [.. others]);
        void Case(string name, RyujinxInput.Current current, PadDevice[] now, PadDevice[] own, PadDevice[] before, RyujinxInput.Step step, PadDevice device = null, bool asked = false,
            PadDevice refused = null, bool any = true, bool auto = true) =>
            s_check(name, RyujinxInput.Decide(current, now, own, before, d => d.Model == refused?.Model, asked, any, auto) == (step, device));
        const RyujinxInput.Step nothing = RyujinxInput.Step.Nothing, go = RyujinxInput.Step.Switch, ask = RyujinxInput.Step.Ask, offer = RyujinxInput.Step.Offer;
        var keys = On(PadDevice.Keyboard);

        // Een eigen controller: vanzelf.
        Case("geen controllers: niets", keys, [], [], null, nothing);
        Case("de gekozen controller is er: niets", On(s_xbox), [s_xbox], [s_xbox], null, nothing);
        Case("toetsenbord, net een eigen ingeplugd: die", keys, [s_xbox], [s_xbox], [], go, s_xbox);
        Case("toetsenbord, bij de start is er een eigen: die", keys, [s_xbox], [s_xbox], null, go, s_xbox);
        Case("toetsenbord, twee eigen: de bovenste", keys, [s_xbox, s_ps], [s_ps, s_xbox], null, go, s_ps);
        Case("toetsenbord zelf gekozen bij deze controller: bij de start niets", keys, [s_xbox], [s_xbox], null, nothing, asked: true);
        Case("toetsenbord, zelfde controller als net: niets", keys, [s_xbox], [s_xbox], [s_xbox], nothing);
        Case("toetsenbord, een eigen erbij naast een onbekende: de eigen", keys, [s_ps, s_xbox], [s_xbox], [s_ps], go, s_xbox);
        Case("vinkje uit: niet vanzelf", keys, [s_xbox], [s_xbox], [], nothing, auto: false);
        Case("teruggezet door de speler: nooit meer vanzelf", keys, [s_xbox], [s_xbox], [], nothing, refused: s_xbox);
        Case("wisselen in Ryujinx aan en die controller doet al mee: niets", On(PadDevice.Keyboard, "0", s_xbox.Id), [s_xbox], [s_xbox], null, nothing);

        // Een onbekende: nooit vanzelf, alleen aanbieden.
        foreach (var auto in new[] { true, false })
        {
            Case($"onbekende erbij terwijl de eigen werkt: aanbieden (vinkje {auto})", On(s_xbox), [s_xbox, s_ps], [s_xbox], [s_xbox], offer, s_ps, auto: auto);
            Case($"de gekozen is weg en er is een onbekende: aanbieden (vinkje {auto})", On(s_xbox), [s_ps], [], null, offer, s_ps, auto: auto);
            Case($"toetsenbord en een onbekende erbij: aanbieden (vinkje {auto})", keys, [s_ps], [], [], offer, s_ps, auto: auto);
        }
        Case("al aangeboden: niet nog eens", On(s_xbox), [s_xbox, s_ps], [s_xbox], [s_xbox], nothing, asked: true);
        Case("onbekende was er net ook al: niets", On(s_xbox), [s_xbox, s_ps], [s_xbox], [s_xbox, s_ps], nothing);
        Case("losse Joy-Con: niet aanbieden", keys, [s_half], [], [], nothing);
        Case("onbekende die bij een andere speler hoort: niets", On(s_xbox, s_ps.Id), [s_xbox, s_ps], [s_xbox], [s_xbox], nothing);

        // Nog nooit iets ingesteld: vragen, niet doen.
        Case("nooit iets ingesteld, een controller: vragen", keys, [s_xbox], [], null, ask, any: false);
        Case("nooit iets ingesteld, geen Player 1: vragen", On(null), [s_ps], [], null, ask, any: false);
        Case("nooit iets ingesteld, twee controllers: vragen", keys, [s_xbox, s_ps], [], null, ask, any: false);
        Case("nooit iets ingesteld, en al gevraagd: niets", keys, [s_xbox], [], null, nothing, asked: true, any: false);

        // Dezelfde met kabel in plaats van Bluetooth is geen nieuwe.
        Case("toetsenbord, eigen controller van Bluetooth naar kabel: niets", keys, [s_cable], [s_cable], [s_air], nothing);
    }

    // ---- een controller met kabel en Bluetooth ----

    const string AirType = "00000005-18d1-0000-9400-000000006800", CableType = "00000003-18d1-0000-9400-000000006800";
    static readonly PadDevice s_air = new("0-" + AirType, "Stadia Test Controller", PadKind.Other), s_cable = s_air with { Id = "0-" + CableType };

    static string Listed(ControlsModel m) => string.Join(" ", m.Order().Select(d => d.Id[..1] + d.Kind + d.Connection));

    static void Connections()
    {
        System.Windows.Forms.WindowsFormsSynchronizationContext.AutoInstall = false;
        PadDevice Second(PadDevice d) => d with { Id = "1" + d.Id[1..] };
        s_check("aansluiting: zelfde merk en model, andere id", s_air.Model == s_cable.Model && s_air.Type != s_cable.Type && s_air.OtherConnection(s_cable.Id) && !s_air.OtherConnection(Second(s_air).Id) && !s_air.OtherConnection(s_ps.Id));
        s_check("aansluiting: Xbox Series heeft per aansluiting een eigen nummer", PadDevice.ModelOf("0-00000003-045e-0000-120b-000000006800") == PadDevice.ModelOf("0-00000005-045e-0000-130b-000000006800")
            && PadDevice.ModelOf("0-00000003-045e-0000-120b-000000006800") != PadDevice.ModelOf("0-00000003-045e-0000-ea02-000000006800"));
        s_check("aansluiting: XInput zegt altijd USB, dus onbekend", PadDevice.ConnectionOf("0-00000003-045e-0000-120b-000000007801") == "");
        s_check("adres: alleen als het een Bluetooth-adres is", Sdl.AddressOf("AA-bb-01-02-03-04") == "aabb01020304" && Sdl.AddressOf("000000000000") == null && Sdl.AddressOf("SN12345") == null && Sdl.AddressOf(null) == null);

        string Merge(PadDevice[] found, params PadDevice[] own) => string.Join(" ", PadDevice.Merge(found, own).Select(d => d.Id[..1] + d.Connection));
        s_check("tegelijk kabel en Bluetooth: een, de kabel gaat voor", Merge([s_air, s_cable], s_air) == "0USB" && Merge([s_cable, s_air]) == "0USB");
        s_check("twee gelijke via Bluetooth: twee", Merge([s_air, Second(s_air)], s_air) == "0Bluetooth 1Bluetooth");
        s_check("twee gelijke met kabel: twee", Merge([s_cable, Second(s_cable)]) == "0USB 1USB");
        s_check("twee in de lijst, nu een met kabel en een met Bluetooth: twee", Merge([s_cable, s_air], s_air, Second(s_air)) == "0USB 0Bluetooth");
        s_check("drie meldingen, een dubbel: twee", Merge([s_air, Second(s_air), s_cable]) == "1Bluetooth 0USB");
        s_check("verschillende adressen: echt twee", Merge([s_cable with { Address = "aabb01020304" }, s_air with { Address = "aabb01020305" }]) == "0USB 0Bluetooth");
        s_check("zelfde adres: een, ook met twee in de lijst", Merge([s_cable with { Address = "aabb01020304" }, s_air with { Address = "aabb01020304" }], s_air, Second(s_air)) == "0USB");
        s_check("andere modellen blijven staan", Merge([s_xbox, s_ps, s_air]) == "0USB 0Bluetooth 0Bluetooth");

        // Wisselen van Bluetooth naar kabel: een regel, dezelfde knoppen, en Ryujinx krijgt de echte id.
        var m = Fresh();
        Write(Config(73, Entry(PadDevice.Keyboard, "Player1")));
        m.Choose(s_air, [s_air]);
        m.Add(s_ps, [s_air, s_ps]);
        var entry = (JsonObject)m.Now().Entry.DeepClone();
        var a = RyujinxInput.PadSlots.First(x => x.Key == "A");
        RyujinxInput.Assign(entry, a, "Misc1");
        m.Apply(entry, true);
        m.SetMotion(false);
        s_check("van Bluetooth naar kabel: zelfde controller, de echte id gaat naar Ryujinx", m.FollowOrder([s_cable, s_ps])?.Id == s_cable.Id && (string)Player(Load(), "Player1")["id"] == s_cable.Id);
        s_check("van Bluetooth naar kabel: zelfde knoppen en beweging, zelfde plek, een regel", RyujinxInput.Get(Player(Load(), "Player1"), a) == "Misc1" && !RyujinxInput.Motion(Player(Load(), "Player1"))
            && Listed(m) == "0OtherUSB 0PlayStationBluetooth");
        s_check("van Bluetooth naar kabel: « Terug » blijft naar het toetsenbord gaan", m.Previous is { IsKeyboard: true });
        entry = (JsonObject)m.Now().Entry.DeepClone();
        RyujinxInput.Assign(entry, a, "X");
        m.Apply(entry, true);
        s_check("en terug naar Bluetooth: ook wat met de kabel is aangepast", m.FollowOrder([s_air, s_ps], onlySame: true)?.Id == s_air.Id && RyujinxInput.Get(Player(Load(), "Player1"), a) == "X");
        var root = Load();   // nu in Ryujinx zelf aangepast
        root["input_config"][0]["right_joycon"]["button_a"] = "Y";
        Write(root);
        s_check("in Ryujinx zelf aangepast, dan kabel: dat gaat mee", m.FollowOrder([s_cable, s_ps])?.Id == s_cable.Id && RyujinxInput.Get(Player(Load(), "Player1"), a) == "Y");
        s_check("vinkje uit: niet naar een andere controller, wel dezelfde blijven volgen", m.FollowOrder([s_ps], onlySame: true) == null && m.Now().Id == s_cable.Id);
        s_check("kabel erbij is geen nieuwe controller", !m.Add(s_air, [s_air, s_ps]) && Listed(m) == "0OtherUSB 0PlayStationBluetooth");
        s_check("twee echte gelijke: twee regels", m.Add(Second(s_cable), [s_cable, Second(s_cable), s_ps]) && m.Order().Count == 3 && new ControlsMemory().Order.Count == 3);
        new ControlsMemory().SetRefused(s_air, true);
        s_check("niet meer vanzelf geldt voor kabel en Bluetooth, en gaat er ook samen af", new ControlsMemory().Refused(s_cable));
        new ControlsMemory().SetRefused(s_cable, false);
        s_check("weer wel vanzelf: allebei", !new ControlsMemory().Refused(s_air) && !new ControlsMemory().Refused(s_cable));
        new ControlsMemory().SeeSensors([s_ps with { Motion = true }]);
        s_check("sensor gezien via Bluetooth: ook bekend met kabel", new ControlsMemory().Sensor(s_ps with { Id = s_ps.Id.Replace("00000005", "00000003") }) == true);

        // De pagina: Ryujinx staat nog op Bluetooth, de kabel zit er net in.
        m = Fresh();
        Write(Config(73, Entry(s_air, "Player1")));
        using (var page = new ControlsPanel(() => m, v => v, System.Drawing.Color.Black, _ => { }, live: false))
        {
            page.Found([s_cable]);
            s_check("pagina: kabel in plaats van Bluetooth, een controller, gekozen", page.RowsForTest == 0 && page.PadChosenForTest && page.PadTitleForTest == s_air.Title);
            page.Found([s_air, s_cable, s_ps]);
            s_check("pagina: even dubbel is een regel", page.RowsForTest == 2 && page.RowForTest(0) == s_cable.Id);
        }

        // Oude gegevens: in de lijst van voor V1.2 stond hij twee keer.
        m = Fresh();
        Write(Config(73, Entry(PadDevice.Keyboard, "Player1")));
        var own = Entry(s_cable, "Player1");
        own["right_joycon"]["button_a"] = "Paddle1";
        JsonObject Old(params PadDevice[] order) => new()
        {
            ["volgorde"] = new JsonArray(order.Select(d => (JsonNode)new JsonObject { ["id"] = d.Id, ["naam"] = d.Name, ["soort"] = d.Kind.ToString() }).ToArray()),
            ["knoppen"] = new JsonObject { [s_cable.Id] = own.DeepClone(), [s_xbox.Id] = Entry(s_xbox, "Player1"), [s_air.Id] = Entry(s_air, "Player1") },
            ["beweging"] = true, ["iets-van-later"] = 5,
        };
        var file = Path.Combine(Settings.WorkDir, "besturing.json");
        Write(Old(s_air, s_ps, s_cable), file);
        s_check("oude lijst: samengevoegd, volgorde blijft", Listed(m) == "0OtherBluetooth 0PlayStationBluetooth");
        s_check("oude lijst: de zelf aangepaste knoppen gelden nu ook met Bluetooth", RyujinxInput.Get(new ControlsMemory().LayoutFor(s_air), a) == "Paddle1" && RyujinxInput.Get(new ControlsMemory().LayoutFor(s_cable), a) == "Paddle1");
        m.Choose(s_ps, [s_ps]);
        var saved = Load(file);
        s_check("oude lijst: niets kwijt", Same(saved["knoppen"][s_cable.Id], own) && Same(saved["knoppen"][s_air.Id], Entry(s_air, "Player1")) && saved["knoppen"][s_xbox.Id] != null && (int)saved["iets-van-later"] == 5 && (bool)saved["beweging"]);
        Write(Old(s_air, Second(s_air), s_ps, s_cable), file);
        s_check("oude lijst: twee echte gelijke blijven twee", Listed(m) == "0OtherBluetooth 1OtherBluetooth 0PlayStationBluetooth");
    }

    // ---- controller toevoegen ----

    static void Adding()
    {
        var m = Fresh();
        Write(Config(73, Entry(s_xbox, "Player1")));
        using var page = new ControlsPanel(() => m, v => v, System.Drawing.Color.Black, _ => { }, live: false);
        page.Found([s_xbox, s_ps]);
        var radio = new BluetoothScan(start: false);
        var add = page.AddingForTest(radio);
        s_check("toevoegen: wat er al aan zit staat bovenaan, en er is nog niets toegevoegd", add.RowsForTest is [var top] && top.StartsWith(s_ps.Title) && Listed(m) == "0XboxUSB");
        s_check("toevoegen: zoeken loopt", add.NearForTest == L.T("Zoeken…", "Searching…"));
        radio.Line("""{"radio":"On"}""");
        radio.Line("""{"nearby":[{"number":7,"name":"Stadia Test Controller"}]}""");
        s_check("toevoegen: controller in de buurt staat eronder", add.RowsForTest.Count == 2 && add.RowsForTest[1].StartsWith("Stadia Test Controller"));
        add.ClickForTest(0);
        s_check("toevoegen: een klik en hij staat achteraan in de lijst, niet gekozen", Listed(m) == "0XboxUSB 0PlayStationBluetooth" && m.Now().Id == s_xbox.Id && add.RowsForTest.Count == 1 && add.MessageForTest.StartsWith(s_ps.Title));

        add.ClickForTest(0);
        s_check("koppelen: bezig", add.RowsForTest[0].EndsWith(L.T("Koppelen…", "Pairing…")));
        radio.Line("""{"paired":false}""");
        s_check("koppelen mislukt: gezegd, opnieuw te proberen, niets in de lijst", add.MessageForTest.StartsWith(L.T("Koppelen lukte niet", "Pairing did not work")) && add.RowsForTest[0].EndsWith(L.T("Koppelen", "Pair")) && m.Order().Count == 2);
        add.ClickForTest(0);
        radio.Line("""{"paired":true}""");
        radio.Line("""{"nearby":[]}""");
        s_check("koppelen gelukt: wachten op de controller", add.MessageForTest.StartsWith(L.T("Gekoppeld", "Paired")) && m.Order().Count == 2);
        page.Found([s_xbox, s_ps, s_air]);
        s_check("koppelen: hij verschijnt en staat in de lijst", Listed(m) == "0XboxUSB 0PlayStationBluetooth 0OtherBluetooth" && add.MessageForTest.StartsWith(s_air.Title));
        page.Found([s_xbox, s_ps, s_air, s_cable]);
        s_check("daarna ook de kabel erin: geen tweede", m.Order().Count == 3);
        page.Found([s_xbox]);
        page.Found([s_xbox, s_pro]);
        s_check("aangesloten terwijl het venster open is (kabel of via Windows): ook toegevoegd", m.Order().Count == 4 && m.Now().Id == s_xbox.Id);
        page.Found([s_xbox, s_half]);
        s_check("een losse Joy-Con niet", m.Order().Count == 4);

        radio.Line("""{"radio":"Off"}""");
        s_check("Bluetooth uit: dat staat er", add.NearForTest.StartsWith(L.T("Bluetooth staat uit", "Bluetooth is off")));
        radio.Line("""{"radio":"None"}""");
        s_check("geen Bluetooth: dat staat er", add.NearForTest.StartsWith(L.T("Deze pc heeft geen Bluetooth", "This PC has no Bluetooth")));
        radio.Line("""{"radio":"Failed"}""");
        s_check("zoeken lukt niet: naar het venster van Windows", add.NearForTest.StartsWith(L.T("Zoeken lukt hier niet", "Searching does not work here")));
        radio.Line("onzin");
        radio.Line("[]");
    }

    /// <summary>Het echte hulpproces: alleen kijken, er wordt nooit gekoppeld. Namen van apparaten komen niet in de uitvoer.</summary>
    static void Nearby()
    {
        s_check("in de buurt: alleen controllers", new[] { "Stadia1A2B-3c4d", "Xbox Wireless Controller", "DualSense Wireless Controller", "Joy-Con (L)", "Pro Controller", "8BitDo Pro 2", "Test Gamepad" }.All(BluetoothScan.LooksLikeController)
            && !new[] { "Woonkamer TV", "iPad van iemand", "Koptelefoon", "ThinkPad", "", null }.Any(BluetoothScan.LooksLikeController));
        var info = new System.Diagnostics.ProcessStartInfo(Environment.ProcessPath, BluetoothScan.Option) { UseShellExecute = false, CreateNoWindow = true, RedirectStandardInput = true, RedirectStandardOutput = true };
        using var p = System.Diagnostics.Process.Start(info);
        var read = Task.Run(() =>
        {
            string radio = null;
            var near = false;
            while ((radio == null || !near) && p.StandardOutput.ReadLine() is { } line)
            {
                if (JsonNode.Parse(line)["radio"] is { } state)
                    radio = (string)state;
                near |= JsonNode.Parse(line)["nearby"] != null;
            }
            return near ? radio : null;
        });
        var answered = read.Wait(20000) && read.Result != null;
        s_check("echt hulpproces voor Bluetooth: meldt of het aan staat, en zoekt zonder fout", answered && read.Result is "On" or "Off" or "None");
        Console.WriteLine("  --   Bluetooth op deze pc: " + (answered ? read.Result : "geen antwoord"));
        if (answered)
        {
            var seen = 0;
            var more = Task.Run(() => { while (p.StandardOutput.ReadLine() is { } line) seen = Math.Max(seen, (int?)JsonNode.Parse(line)["seen"] ?? 0); });
            more.Wait(12000);
            Console.WriteLine($"  --   apparaten in de koppelstand in de buurt: {seen}");
        }
        s_check("hulpproces voor Bluetooth: blijft lopen terwijl het zoekt", !p.HasExited);
        p.StandardInput.Close();
        s_check("hulpproces voor Bluetooth: stopt als de launcher weg is", p.WaitForExit(3000));
        if (!p.HasExited)
            p.Kill();
    }

    static void Names()
    {
        s_check("twee dezelfde controllers krijgen een nummer", PadDevice.Titles([s_xbox, s_xbox2, s_ps]).SequenceEqual(["Xbox Test Controller (1)", "Xbox Test Controller (2)", s_ps.Title]));
        s_check("aangesloten via USB en Bluetooth", s_xbox.Connection == "USB" && s_ps.Connection == "Bluetooth");
        s_check("elke standaardtoets komt uit de lijst en terug", RyujinxInput.KeySlots.All(s => RyujinxInput.Get(RyujinxInput.Default(PadDevice.Keyboard, true), s) is { } key
            && Enumerable.Range(1, 0x1FF).Any(code => ControlNames.FromMessage(0, (long)code << 16, true) == key)));
        s_check("nieuwe Ryujinx: de plek telt", ControlNames.FromMessage('A', 16L << 16, true) == "Q" && ControlNames.PhysicalKeys(new Version(1, 4, 18)));
        s_check("oude Ryujinx: de letter telt", ControlNames.FromMessage('A', 16L << 16, false) == "A" && !ControlNames.PhysicalKeys(new Version(1, 3, 3)));
        s_check("pijltje en cijferblok uit elkaar", ControlNames.FromMessage(0, 0x148L << 16, true) == "Up" && ControlNames.FromMessage(0, 0x48L << 16, true) == "Keypad8");
    }

    static void Lines()
    {
        s_check("lijst heen en terug tussen de processen", ControllerScan.ParseDevices(ControllerScan.Format([s_xbox, s_pro])).SequenceEqual([s_xbox, s_pro]));
        var state = ControllerScan.ParseState(ControllerScan.Format(new PadState(s_xbox.Id, ["A", "JoyLeft"], 0.5f, -1, 0, 0.02f)));
        s_check("knoppen heen en terug", state.Id == s_xbox.Id && state.Down.SequenceEqual(["A", "JoyLeft"]) && state.LeftX == 0.5f && state.LeftY == -1 && state.RightY == 0.02f);
        s_check("andere regels worden overgeslagen", ControllerScan.ParseDevices("iets anders") == null && ControllerScan.ParseState("{\"id\":1}") == null);
        s_check("geen SDL-dll naast Ryujinx: netjes geen lijst", ControllerScan.OnceAsync(s_exe, s_data).GetAwaiter().GetResult() == null);
        File.WriteAllText(Path.Combine(Path.GetDirectoryName(s_exe), "SDL3.dll"), "geen dll");
        s_check("kapotte SDL-dll: netjes geen lijst", ControllerScan.OnceAsync(s_exe, s_data).GetAwaiter().GetResult() == null);
        File.Delete(Path.Combine(Path.GetDirectoryName(s_exe), "SDL3.dll"));
    }

    // ---- de echte SDL3.dll met nagemaakte controllers ----

    [StructLayout(LayoutKind.Sequential)]
    struct Virtual
    {
        public uint Size;
        public ushort Type, Padding, Vendor, Product, Axes, Buttons, Balls, Hats, Touchpads, Sensors, Padding2, Padding3;
        public uint ButtonMask, AxisMask;
        public nint Name, TouchpadList, SensorList, User, Update, SetPlayer, Rumble, RumbleTriggers, SetLed, SendEffect, SetSensors, Cleanup;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate int AttachFn(ref Virtual desc);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate nint OpenFn(int id);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate int PressFn(nint joystick, int button, byte down);

    static void Real()
    {
        var folder = RyujinxLocator.Candidates("").Select(Path.GetDirectoryName).FirstOrDefault(d => File.Exists(Path.Combine(d, "SDL3.dll")));
        if (folder == null)
        {
            Console.WriteLine("  --   geen Ryujinx met SDL3 op deze pc: test met nagemaakte controllers overgeslagen");
            return;
        }
        using var sdl = Sdl.Open(folder, s_data, new Version(1, 4, 18));
        s_check("SDL3.dll uit de map van Ryujinx start", sdl != null);
        if (sdl == null)
            return;
        var real = sdl.Settle(() => false).Count;
        var name = Marshal.StringToCoTaskMemUTF8("Test Controller");
        var desc = new Virtual { Size = (uint)Marshal.SizeOf<Virtual>(), Type = 1, Vendor = 0x045e, Product = 0x02ea, Axes = 6, Buttons = 15, ButtonMask = 0x7FFF, AxisMask = 0x3F, Name = name };
        var attach = sdl.Get<AttachFn>("SDL_AttachVirtualJoystick");
        int one = attach(ref desc), two = attach(ref desc);
        var found = sdl.Settle(() => false).Skip(real).ToList();
        s_check("twee dezelfde nagemaakte controllers gevonden", one != 0 && two != 0 && found.Count == 2);
        if (found.Count == 2)
        {
            s_check("id zoals Ryujinx: nummer, zonder CRC, merk en model leesbaar", found[0].Id.StartsWith("0-0000") && found[1].Id.StartsWith("1-0000") && found[0].Type == found[1].Type
                && found[0].Id.Contains("-045e-0000-ea02-"));
            sdl.OpenAll();
            sdl.Get<PressFn>("SDL_SetJoystickVirtualButton")(sdl.Get<OpenFn>("SDL_OpenJoystick")(two), 1, 1);   // rechts = de B van een Xbox-controller
            sdl.Pump();
            sdl.Pump();
            var states = sdl.States().Skip(real).ToList();
            s_check("een druk op de tweede: alleen die, en als B", states[0].Down.Count == 0 && states[1].Down.SequenceEqual(["B"]));
        }
        Marshal.FreeCoTaskMem(name);
    }
}
