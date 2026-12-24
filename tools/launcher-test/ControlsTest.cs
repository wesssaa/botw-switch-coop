using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>
/// Besturing kiezen (RyujinxInput, ControlsModel, ControllerScan) met verzonnen instellingen en verzonnen controllers. De echte
/// SDL-dll komt alleen aan bod als er een Ryujinx op deze pc staat, met nagemaakte (virtuele) controllers.
/// </summary>
static class ControlsTest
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
            Resting();
            Page();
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
        s_check("pagina: toetsenbord gekozen, met « Indeling aanpassen » alleen daar", page.KeyboardChosenForTest && !page.PadChosenForTest && page.EditForTest(true) && !page.EditForTest(false));
        page.ClickForTest(false);
        s_check("pagina: klik op controller zonder controller doet niets", m.Now().Id == PadDevice.Keyboard.Id);
        page.Found([s_xbox]);
        s_check("pagina: een controller, dan geen rij om te kiezen", page.ChipsForTest == 0 && page.PadTitleForTest == s_xbox.Title);
        page.ClickForTest(false);
        s_check("pagina: klik op controller kiest hem", m.Now().Id == s_xbox.Id && page.PadChosenForTest && page.EditForTest(false) && !page.EditForTest(true));
        page.Found([s_xbox, s_ps]);
        s_check("pagina: twee controllers, dan een rij met twee", page.ChipsForTest == 2 && page.PadTitleForTest == s_xbox.Title);
        m.Switch(s_ps);   // zo kiest de launcher vanzelf
        page.Reload();
        s_check("pagina open terwijl de launcher zelf wisselt: de nieuwe staat er", page.PadTitleForTest == s_ps.Title && page.PadChosenForTest);
        page.Found([]);
        s_check("pagina: gekozen controller weg, hij blijft gekozen", page.PadTitleForTest == s_ps.Title && page.PadChosenForTest && m.Now().Id == s_ps.Id);
        page.ClickForTest(true);
        s_check("pagina: terug naar het toetsenbord", m.Now().Id == PadDevice.Keyboard.Id && page.KeyboardChosenForTest);
        using var none = new ControlsPanel(() => null, v => v, System.Drawing.Color.Black, _ => { }, live: false);
        none.ClickForTest(true);
        s_check("pagina zonder Ryujinx: niets te kiezen", !none.KeyboardChosenForTest && !none.EditForTest(true));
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
        s_check("pagina: geen sensor maar wel CemuHook, dan blijft de knop", page.HasMotion && !page.MotionForTest);
        m = Fresh();
        Write(Config(73, Entry(PadDevice.Keyboard, "Player1")));
        page.Found([xbox, ps]);
        s_check("pagina: toetsenbord, geen knop", !page.HasMotion && page.MotionNoteForTest.Length > 0);
        m.Choose(xbox, [xbox, ps]);
        page.Reload();
        s_check("pagina: geen sensor, geen knop maar uitleg", !page.HasMotion && page.MotionNoteForTest.Length > 0);
        page.Found([ps]);
        s_check("pagina: gekozen controller niet aangesloten, geen knop maar uitleg", !page.HasMotion && page.MotionNoteForTest.Length > 0);
        page.Found([xbox, ps]);
        m.Choose(ps, [xbox, ps]);
        page.Reload();
        s_check("pagina: sensor, knop staat aan", page.HasMotion && page.MotionForTest);
        page.ToggleMotionForTest();
        s_check("pagina: knop uit staat in Ryujinx, en is onthouden", !On() && !page.MotionForTest && new ControlsMemory().Motion == false);
        RyujinxProfiles.RunningForTest = true;
        page.ToggleMotionForTest();
        s_check("Ryujinx open: de keuze wacht en staat er al", !On() && page.MotionForTest && m.Waiting);
        RyujinxProfiles.RunningForTest = false;
        s_check("Ryujinx dicht: alsnog aan", m.ApplyWaiting() && On());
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

        // De server laat twee spelers toe zolang de launcher er niets over zegt. Meer: MAX_PLAYERS in relay.py is de schakelaar.
        var tools = Path.GetFullPath(Path.Combine(Path.GetDirectoryName(Here())!, ".."));
        s_check("server: standaard twee spelers", File.ReadAllText(Path.Combine(tools, "relay.py")).Contains("\nMAX_PLAYERS = 2"));
        s_check("launcher: geeft nergens een ander aantal spelers mee", Directory.GetFiles(Path.Combine(tools, "launcher"), "*.cs")
            .Select(File.ReadAllText).All(x => !x.Contains("--max-players") && !x.Contains("--mates")));
    }

    static string Here([System.Runtime.CompilerServices.CallerFilePath] string file = "") => file;

    static void Deciding()
    {
        RyujinxInput.Current On(PadDevice device, params string[] others) => new("", false, device == null ? null : Entry(device, "Player1"), [.. others]);
        void Case(string name, RyujinxInput.Current current, PadDevice[] now, PadDevice[] before, RyujinxInput.Step step, PadDevice device = null, bool asked = false, PadDevice refused = null) =>
            s_check(name, RyujinxInput.Decide(current, now, before, d => d.Type == refused?.Type, asked) == (step, device));
        const RyujinxInput.Step nothing = RyujinxInput.Step.Nothing, go = RyujinxInput.Step.Switch, ask = RyujinxInput.Step.Ask;

        Case("geen controllers: niets", On(PadDevice.Keyboard), [], null, nothing);
        Case("geen controllers en de gekozen is weg: niets (Spelen waarschuwt)", On(s_xbox), [], null, nothing);
        Case("de gekozen controller is er: niets", On(s_xbox), [s_xbox], null, nothing);
        Case("de gekozen is weg en er is er een: die", On(s_xbox), [s_ps], null, go, s_ps);
        Case("nog geen Player 1 en er is er een: die", On(null), [s_ps], null, go, s_ps);
        Case("zelfde controller met een ander nummer: die", On(s_xbox2), [s_xbox], null, go, s_xbox);
        Case("de gekozen is weg en er zijn er twee: vragen", On(s_ps), [s_xbox, s_xbox2], null, ask);
        Case("zelfde vraag al gehad: niet nog eens", On(s_ps), [s_xbox, s_xbox2], null, nothing, asked: true);
        Case("toetsenbord, net een ingeplugd: die", On(PadDevice.Keyboard), [s_xbox], [], go, s_xbox);
        Case("toetsenbord, bij de start al een controller: die", On(PadDevice.Keyboard), [s_xbox], null, go, s_xbox);
        Case("toetsenbord, bij de start twee controllers: vragen", On(PadDevice.Keyboard), [s_xbox, s_ps], null, ask);
        Case("toetsenbord, en die vraag al gehad: niets", On(PadDevice.Keyboard), [s_xbox], null, nothing, asked: true);
        Case("toetsenbord, zelfde controller als net: niets", On(PadDevice.Keyboard), [s_xbox], [s_xbox], nothing);
        Case("er werkt er al een en er komt er een bij: de nieuwe", On(s_xbox), [s_xbox, s_ps], [s_xbox], go, s_ps);
        Case("er komen er twee tegelijk bij: vragen", On(s_xbox), [s_xbox, s_xbox2, s_ps], [s_xbox], ask);
        Case("nieuwe erbij, maar bij deze twee koos de speler al zelf: niets", On(s_xbox), [s_xbox, s_ps], [s_xbox], nothing, asked: true);
        Case("nieuwe erbij die de speler terugzette: niets", On(s_xbox), [s_xbox, s_ps], [s_xbox], nothing, refused: s_ps);
        Case("de gekozen controller zelf komt terug naast een andere: niets", On(s_xbox), [s_xbox, s_ps], [s_ps], nothing);
        Case("nieuwe erbij die bij een andere speler hoort: niets", On(s_xbox, s_ps.Id), [s_xbox, s_ps], [s_xbox], nothing);
        Case("twee dezelfde, de eerste gekozen: niets", On(s_xbox), [s_xbox, s_xbox2], null, nothing);
        Case("teruggezet door de speler: nooit meer vanzelf", On(PadDevice.Keyboard), [s_xbox], [], nothing, refused: s_xbox);
        Case("losse Joy-Con: nooit vanzelf", On(PadDevice.Keyboard), [s_half], [], nothing);
        Case("wisselen in Ryujinx aan en die controller doet al mee: niets", On(PadDevice.Keyboard, "0", s_xbox.Id), [s_xbox], null, nothing);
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
