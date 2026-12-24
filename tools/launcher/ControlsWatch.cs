using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>
/// De besturing van Player 1 lezen en veranderen: <see cref="RyujinxInput"/> met de reservekopie, het geheugen per apparaat en het
/// wachten op een open Ryujinx erbij. Zonder vensters, zodat de test alles kan nalopen.
/// </summary>
sealed class ControlsModel(string exe, string dataDir, Settings settings, Action<string> log)
{
    public string Exe => exe;
    public string DataDir => dataDir;
    public Settings Settings => settings;
    public bool PhysicalKeys => ControlNames.PhysicalKeys(RyujinxLocator.VersionOf(exe));

    /// <summary>Een kopie van alle instellingen per keer dat de launcher open is: bij elke wissel zou de vijf oudere kopieën wegduwen.</summary>
    static bool s_backedUp;

    public static bool Running(string exe) => RyujinxProfiles.RyujinxRunning(exe);

    /// <summary>Wat er geldt, met een keuze die nog wacht al meegeteld. Null = niets te lezen.</summary>
    public RyujinxInput.Current Now()
    {
        var now = RyujinxInput.Read(dataDir, exe);
        return now != null && new ControlsMemory().Waiting is { } waiting ? now with { Entry = waiting.Entry, Others = [] } : now;
    }

    public bool Waiting => new ControlsMemory().Waiting != null;

    /// <summary>
    /// Schrijft de knoppen voor Player 1. Onwaar = Ryujinx is open of bezig: de keuze is onthouden en komt er vanzelf in zodra dat kan.
    /// Een fout bij het lezen of schrijven komt eruit; dan is er niets veranderd.
    /// </summary>
    public bool Apply(JsonObject entry, bool layoutChanged, bool sameDevice = false)
    {
        var memory = new ControlsMemory();
        if (memory.Waiting is { LayoutChanged: true })
            layoutChanged = true;
        if (Running(exe))
        {
            memory.SetWaiting(entry, layoutChanged);
            return false;
        }
        using var alone = RyujinxSession.Exclusive();
        if (alone == null)
        {
            memory.SetWaiting(entry, layoutChanged);
            return false;
        }
        var now = RyujinxInput.Read(dataDir, exe) ?? throw new InvalidOperationException(Unreadable);
        if (!s_backedUp)
            SettingsBackup.Create(settings, dataDir, log);
        s_backedUp = true;
        memory.Before(now.Entry, entry, sameDevice);
        RyujinxInput.Save(dataDir, exe, entry, layoutChanged, false);
        memory.After(entry);
        return true;
    }

    /// <summary>Een keuze van toen Ryujinx open stond alsnog opslaan. Waar = dat is nu gebeurd.</summary>
    public bool ApplyWaiting()
    {
        if (new ControlsMemory().Waiting is not { } waiting || Running(exe))
            return false;
        if (!Apply(waiting.Entry, waiting.LayoutChanged))
            return false;
        log(L.T($"Besturing: Ryujinx is dicht, Player 1 gebruikt nu: {KindOf(waiting.Entry)}.", $"Controls: Ryujinx is closed, Player 1 now uses: {KindOf(waiting.Entry)}."));
        return true;
    }

    public static string KindOf(JsonObject entry) => RyujinxInput.DeviceOf(entry)?.KindName ?? L.T("niets", "nothing");

    /// <summary>Zelfde merk met een ander volgnummer telt niet als wissel in de naam; daarom de soort, nooit de eigen naam.</summary>
    void LogChoice(JsonObject entry, bool saved, string why) => log(
        L.T($"Besturing: {KindOf(entry)} gekozen voor Player 1{why}.", $"Controls: {KindOf(entry)} chosen for Player 1{why}.")
        + (saved ? "" : L.T(" Ryujinx is nog open: dit gebeurt zodra hij dicht is.", " Ryujinx is still open: this happens once it is closed.")));

    /// <summary>De speler kiest zelf een apparaat. De knoppen die dat apparaat eerder had komen mee.</summary>
    public bool Choose(PadDevice device, IReadOnlyList<PadDevice> devices)
    {
        var entry = new ControlsMemory().EntryFor(device, RyujinxInput.Sdl3(exe));
        var saved = Apply(entry, false);
        var memory = new ControlsMemory();
        memory.SetAsked(devices);
        if (!device.IsKeyboard)
            memory.SetRefused(device, false);
        LogChoice(entry, saved, "");
        return saved;
    }

    /// <summary>De launcher kiest: alleen na <see cref="RyujinxInput.Decide"/>.</summary>
    public bool Switch(PadDevice device)
    {
        var entry = new ControlsMemory().EntryFor(device, RyujinxInput.Sdl3(exe));
        var saved = Apply(entry, false);
        LogChoice(entry, saved, L.T(", vanzelf omdat die is aangesloten", ", automatically because it is connected"));
        return saved;
    }

    /// <summary>
    /// Spelen terwijl de controller nog uit staat: hij blijft gekozen, nooit het toetsenbord. Ryujinx pakt hem zelf op zodra hij aangaat,
    /// als het nummer voor de id dan klopt.
    /// </summary>
    public void KeepForLater(IReadOnlyList<PadDevice> found)
    {
        if (Now()?.Entry?.DeepClone() is not JsonObject entry || RyujinxInput.LaterId(RyujinxInput.IdOf(entry), found) is not { } id || id == RyujinxInput.IdOf(entry))
            return;
        entry["id"] = id;
        Apply(entry, false, sameDevice: true);
    }

    /// <summary>Bewegingsbesturing aan of uit. Geldt ook voor elke controller die de launcher hierna kiest.</summary>
    public bool SetMotion(bool on)
    {
        if (Now()?.Entry?.DeepClone() is not JsonObject entry || RyujinxInput.IsKeyboard(entry))
            return false;
        RyujinxInput.SetMotion(entry, on);
        var saved = Apply(entry, true);   // een gekoppeld profiel van Ryujinx zou anders voorgaan
        new ControlsMemory().SetMotion(on);
        log((on ? L.T("Bewegingsbesturing staat aan.", "Motion controls are on.") : L.T("Bewegingsbesturing staat uit.", "Motion controls are off."))
            + (saved ? "" : L.T(" Ryujinx is nog open: dit gebeurt zodra hij dicht is.", " Ryujinx is still open: this happens once it is closed.")));
        return saved;
    }

    /// <summary>Waar « Terug » naartoe gaat, of null.</summary>
    public PadDevice Previous => new ControlsMemory().Previous is { } entry && RyujinxInput.IdOf(entry) != Now()?.Id ? RyujinxInput.DeviceOf(entry) : null;

    /// <summary>Terug naar wat er voor de laatste wissel stond. Het apparaat van nu wordt daarna niet meer vanzelf gekozen.</summary>
    public bool Back()
    {
        if (new ControlsMemory().Previous?.DeepClone() is not JsonObject entry)
            return false;
        var now = RyujinxInput.DeviceOf(Now()?.Entry);
        var saved = Apply(new ControlsMemory().WithMotion(entry), false);
        if (now is { IsKeyboard: false })
            new ControlsMemory().SetRefused(now, true);
        LogChoice(entry, saved, L.T(" (terug)", " (back)"));
        return saved;
    }

    public static string Unreadable => L.T("De instellingen van Ryujinx zijn er nog niet of zijn niet te lezen. Open Ryujinx een keer met « Ryujinx openen », sluit hem weer en probeer het opnieuw.",
        "Ryujinx's settings do not exist yet or cannot be read. Open Ryujinx once with « Open Ryujinx », close it and try again.");

    public static bool Expected(Exception e) => e is IOException or UnauthorizedAccessException or InvalidOperationException;
}

/// <summary>
/// Houdt vanuit het hoofdvenster de controllers bij: na het openen, als er iets wordt aangesloten of losgehaald, en bij « Spelen ».
/// Kijkt niet terwijl Ryujinx open is, om het spel en de controller met rust te laten.
/// </summary>
sealed class ControlsWatch : IDisposable
{
    readonly Form _owner;
    readonly Func<ControlsModel> _model;
    readonly Action<string> _log;
    readonly Func<bool> _free;
    readonly Func<int, int> _scale;
    readonly Func<bool> _pageOpen;
    readonly Action _showPage;
    readonly Listener _listener;
    readonly System.Windows.Forms.Timer _timer = new() { Interval = 1000 };
    List<PadDevice> _last;
    ControlsNotice _notice;
    long _lookAt;           // dan kijken (TickCount64), 0 = niets te doen
    bool _looking, _disposed;
    int _ticks;

    /// <summary>De launcher heeft zelf iets gekozen, of een wachtende keuze is ingegaan.</summary>
    public event Action Changed;

    /// <param name="model">Null = hier valt niets te regelen (geen Ryujinx gekozen, of Eden).</param>
    /// <param name="free">De launcher is klaar met opstarten en nergens mee bezig.</param>
    /// <param name="pageOpen">Het onderdeel Besturing staat in beeld: daar staat de vraag al.</param>
    /// <param name="showPage">Dat onderdeel openen.</param>
    public ControlsWatch(Form owner, Func<ControlsModel> model, Func<bool> free, Func<int, int> scale, Action<string> log, Func<bool> pageOpen, Action showPage)
    {
        (_pageOpen, _showPage) = (pageOpen, showPage);
        (_owner, _model, _free, _scale, _log) = (owner, model, free, scale, log);
        _listener = new Listener(() => _lookAt = Environment.TickCount64 + 1200);   // een controller meldt zich in stukjes
        _timer.Tick += async (_, _) => await TickAsync();
        _timer.Start();
        _lookAt = 1;
    }

    async Task TickAsync()
    {
        if (_disposed || _looking || !_free() || !_owner.CanFocus)   // CanFocus: er staat geen vraag voor het venster
            return;
        var look = _lookAt != 0 && Environment.TickCount64 >= _lookAt;
        if (!look && ++_ticks % 3 != 0)
            return;
        _looking = true;
        try
        {
            if (_model() is not { } model || !look && !model.Waiting || ControlsModel.Running(model.Exe))
                return;
            Try(() =>
            {
                if (model.ApplyWaiting())
                    Changed?.Invoke();
            });
            if (!look)
                return;
            _lookAt = 0;
            var found = await ControllerScan.OnceAsync(model.Exe, model.DataDir);
            if (_disposed)
                return;
            if (!_free() || !_owner.CanFocus || ControlsModel.Running(model.Exe))
            {
                _lookAt = 1;   // intussen op Spelen geklikt, Ryujinx geopend of een vraag open: straks opnieuw
                return;
            }
            Consider(model, found, ask: !_pageOpen());
        }
        finally
        {
            _looking = false;
        }
    }

    bool Try(Action what)
    {
        try
        {
            what();
            return true;
        }
        catch (Exception e) when (ControlsModel.Expected(e))
        {
            _log(L.T("Besturing niet aangepast: ", "Controls not changed: ") + e.Message);
            return false;
        }
    }

    /// <summary>Beslist na het kijken, en doet of vraagt het.</summary>
    void Consider(ControlsModel model, List<PadDevice> found, bool ask = true)
    {
        if (found == null)
            return;
        var before = _last;
        _last = found;
        if (!model.Settings.AutoController || model.Now() is not { } now)
            return;
        var memory = new ControlsMemory();
        var (step, device) = RyujinxInput.Decide(now, found, before, memory.Refused, memory.Asked(found));
        if (step == RyujinxInput.Step.Switch)
            Try(() =>
            {
                var saved = model.Switch(device);
                ShowNotice(model, device, saved);
                Changed?.Invoke();
            });
        else if (step == RyujinxInput.Step.Ask && ask)
            Ask(model, now, found);
    }

    void ShowNotice(ControlsModel model, PadDevice device, bool saved)
    {
        _notice?.Close();
        _notice = new ControlsNotice(_owner, _scale, model, device, saved, _log);
        _notice.FormClosed += (_, _) =>
        {
            _notice = null;
            Changed?.Invoke();   // misschien op « Terug » geklikt
        };
        _notice.Show(_owner);
    }

    void Ask(ControlsModel model, RyujinxInput.Current now, List<PadDevice> found)
    {
        var pads = found.Where(d => d.Usable).ToList();
        var titles = PadDevice.Titles(pads);
        var current = RyujinxInput.DeviceOf(now.Entry);
        var stays = current == null ? L.T("Nu niets kiezen", "Choose nothing now") : L.T($"Zo laten: {current.Title}", $"Keep: {current.Title}");
        // De keuze van nu staat al onderaan bij « Zo laten ».
        var others = pads.Select((d, i) => (Device: d, Title: titles[i])).Where(x => x.Device.Id != now.Id).Take(5).ToList();
        var keyboard = now.Works(found) ? 0 : 1;
        var options = others.Select(x => x.Title).Concat(keyboard == 1 ? [PadDevice.Keyboard.Title] : []).Append(stays).ToArray();
        var answer = ControlsQuestion.Show(_owner, _scale, L.T("Waarmee speel je Zelda?", "What do you play Zelda with?"),
            pads.Count == 1
                ? L.T("Er is een controller aangesloten, maar Zelda staat op iets anders. Wil je die gebruiken? Deze vraag komt maar een keer.", "A controller is connected, but Zelda is set to something else. Do you want to use it? This question is asked only once.")
                : L.T("Er is meer dan een controller aangesloten. Kies waarmee je speelt. Deze vraag komt maar een keer; later kies je het met « Besturing… ».", "More than one controller is connected. Choose what you play with. This question is asked only once; later use « Controls… »."),
            options);
        if (answer >= 0 && answer < options.Length - 1)
            Try(() => model.Choose(answer < others.Count ? others[answer].Device : PadDevice.Keyboard, found));
        else
            Try(() => new ControlsMemory().SetAsked(found));
    }

    /// <summary>De speler koos zelf iets op de pagina: de melding over de vorige keuze is dan voorbij.</summary>
    public void CloseNotice() => _notice?.Close();

    /// <summary>
    /// Vlak voor het starten, als Ryujinx dicht is: heeft Player 1 iets dat werkt? Zo niet, dan kiezen, opnieuw kijken of toch
    /// doorgaan. Onwaar = niet starten.
    /// </summary>
    public async Task<bool> BeforePlayAsync(bool openGui)
    {
        if (_model() is not { } model)
            return true;
        Try(() => model.ApplyWaiting());
        while (true)
        {
            var found = await ControllerScan.OnceAsync(model.Exe, model.DataDir);
            _lookAt = 0;
            Consider(model, found);
            if (openGui || model.Now() is not { } now || (found == null ? now.Entry != null : now.Works(found)))
            {
                if (!openGui && found != null && !found.Any(d => d.Usable) && RyujinxInput.IsKeyboard(model.Now()?.Entry))
                    _log(L.T("Zelda staat op het toetsenbord. Wil je met een controller spelen, zet die dan aan voor je op Spelen klikt.",
                        "Zelda is set to the keyboard. To play with a controller, turn it on before you click Play."));
                return true;
            }
            var name = RyujinxInput.DeviceOf(now.Entry)?.Title;
            _log(now.Entry == null
                ? L.T("Let op: in Ryujinx staat voor Player 1 geen controller of toetsenbord aan.", "Note: no controller or keyboard is turned on for Player 1 in Ryujinx.")
                : L.T($"Let op: de controller voor Zelda ({ControlsModel.KindOf(now.Entry)}) is niet aangesloten.", $"Note: the controller for Zelda ({ControlsModel.KindOf(now.Entry)}) is not connected."));
            var answer = ControlsQuestion.Show(_owner, _scale,
                now.Entry == null ? L.T("Er is nog geen besturing gekozen", "No controls chosen yet") : MissingTitle,
                now.Entry == null
                    ? L.T("Zelda heeft zo geen besturing en kan afsluiten. Kies eerst een controller of het toetsenbord.", "Zelda has no controls this way and may close. Choose a controller or the keyboard first.")
                    : MissingText(name),
                now.Entry == null ? NoneAnswers : MissingAnswers);
            switch (answer)
            {
                case 0:
                    _log(L.T("Kies je besturing en klik daarna weer op Spelen.", "Choose your controls, then click Play again."));
                    _showPage();
                    return false;
                case 1: break;
                case 2:
                    if (now.Entry != null)
                    {
                        Try(() => model.KeepForLater(found));
                        _log(L.T("De controller blijft gekozen: zet hem gerust later aan, Ryujinx pakt hem dan op.",
                            "The controller stays chosen: feel free to turn it on later, Ryujinx then picks it up."));
                    }
                    return true;
                default:
                    _log(L.T("Niet gestart: er is geen controller voor Zelda.", "Not started: there is no controller for Zelda."));
                    return false;
            }
        }
    }

    internal static string MissingTitle => L.T("Je controller is er niet", "Your controller is missing");
    internal static string MissingText(string name) => L.T(
        $"Zelda staat op: {name}. Die is nu niet aangesloten. Je kunt gewoon spelen en hem later aanzetten: hij doet dan vanzelf mee. Verbind hem wel zoals altijd (kabel of draadloos).\n\nWordt het een andere controller? Zet die nu aan, of kies hem tijdens het spelen in Ryujinx: Options > Settings > Input.",
        $"Zelda is set to: {name}. It is not connected now. You can just play and turn it on later: it then joins in by itself. Do connect it the usual way (cable or wireless).\n\nUsing a different controller? Turn it on now, or choose it while playing in Ryujinx: Options > Settings > Input.");
    internal static string[] MissingAnswers => [L.T("Besturing kiezen", "Choose controls"), L.T("Opnieuw kijken", "Look again"), L.T("Spelen, ik zet hem later aan", "Play, I'll turn it on later"), L.T("Niet spelen", "Do not play")];
    static string[] NoneAnswers => [MissingAnswers[0], MissingAnswers[1], L.T("Toch spelen", "Play anyway"), MissingAnswers[3]];

    public void Dispose()
    {
        _disposed = true;
        _timer.Dispose();
        _listener.DestroyHandle();
        _notice?.Close();
    }

    /// <summary>Windows meldt aan elk hoofdvenster dat er een apparaat bij of af is; dit onzichtbare venster luistert daarnaar.</summary>
    sealed class Listener : NativeWindow
    {
        const int WM_DEVICECHANGE = 0x219, DBT_DEVNODES_CHANGED = 7;
        readonly Action _changed;

        public Listener(Action changed)
        {
            _changed = changed;
            CreateHandle(new CreateParams());
        }

        protected override void WndProc(ref Message m)
        {
            if (m.Msg == WM_DEVICECHANGE && m.WParam == DBT_DEVNODES_CHANGED)
                _changed();
            base.WndProc(ref m);
        }
    }
}
