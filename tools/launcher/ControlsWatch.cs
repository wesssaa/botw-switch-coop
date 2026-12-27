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
        var memory = new ControlsMemory();
        if (now != null && memory.Waiting is { } waiting)
            return now with { Entry = waiting.Entry, Others = [] };
        memory.Mark(now?.Entry);
        return now != null && memory.SwapOurs ? now with { Others = [] } : now;   // dat wisselen koos de speler niet zelf
    }

    /// <summary>Het toetsenbord dat hoort bij « Toetsenbord » op de pagina: met de muis, tenzij de speler het anders heeft.</summary>
    public PadDevice KeyboardDevice
    {
        get
        {
            if (RyujinxInput.DeviceOf(Now()?.Entry) is { IsKeyboard: true } current)
                return current;
            var memory = new ControlsMemory();
            // Een eigen indeling voor alleen het toetsenbord gaat nooit zomaar opzij.
            var own = memory.LayoutFor(PadDevice.Keyboard) is { } layout && !RyujinxInput.SameLayout(layout, RyujinxInput.Default(PadDevice.Keyboard, true));
            return memory.KeyboardWithMouse ?? !own ? PadDevice.KeyboardMouse : PadDevice.Keyboard;
        }
    }

    /// <summary>
    /// Toetsenbord en muis, maar sluit de speler tijdens het spelen een van zijn controllers aan, dan doet die gewoon mee. Dat kan
    /// Ryujinx zelf (vanaf Canary 1.3.323); de knoppen van die controllers staan dan in een eigen profiel.
    /// </summary>
    List<(string Id, string Profile)> LaterPads()
    {
        var pads = new List<(string, string)>();
        if (!settings.AutoController || RyujinxInput.Assigned(dataDir, exe) == null)
            return pads;
        var memory = new ControlsMemory();
        foreach (var pad in memory.Order.Where(d => d.Usable && !memory.Refused(d)).Take(4))
        {
            var entry = memory.EntryFor(pad, RyujinxInput.Sdl3(exe));
            pads.Add((pad.Id, RyujinxInput.WriteProfile(dataDir, entry, pads.Count + 1)));
        }
        return pads;
    }

    /// <summary>Vlak voor het spelen: staan de controllers van nu er nog goed bij?</summary>
    public void RefreshLaterPads()
    {
        RenewMouse();
        if (Now()?.Entry is not { } entry || !RyujinxInput.HasMouse(entry) || Running(exe) || RyujinxInput.Assigned(dataDir, exe) is not { } assigned)
            return;
        var memory = new ControlsMemory();
        var pads = settings.AutoController ? memory.Order.Where(d => d.Usable && !memory.Refused(d)).Take(4).Select(d => d.Id).ToList() : [];
        if ((memory.SwapOurs || assigned.Count <= 1) && !assigned.Skip(1).SequenceEqual(pads))
            Apply(entry, false, sameDevice: true);
        else if (memory.SwapOurs)
            LaterPads();   // dezelfde controllers, maar hun knoppen kunnen intussen zijn aangepast
    }

    // ---- de indeling van een apparaat, ook als je daar nu niet mee speelt ----

    public bool IsCurrent(PadDevice device) => Now()?.Entry is { } entry && RyujinxInput.IdOf(entry) == device.Id;

    /// <summary>De knoppen van dit apparaat, zonder iets te kiezen of te bewaren.</summary>
    public JsonObject LayoutOf(PadDevice device) => Now()?.Entry is { } entry && RyujinxInput.IdOf(entry) == device.Id ? entry
        : new ControlsMemory().EntryFor(device, RyujinxInput.Sdl3(exe), remember: false);

    /// <summary>
    /// Een aangepaste indeling bewaren. Speel je met dit apparaat, dan komt hij meteen in Ryujinx. Anders onthoudt de launcher hem voor
    /// als je het kiest; waarmee je speelt en wat er in Ryujinx staat verandert dan niet.
    /// </summary>
    public void SaveLayout(PadDevice device, JsonObject entry)
    {
        if (IsCurrent(device))
        {
            Apply(entry, true);
            return;
        }
        new ControlsMemory().SetLayout(device, entry);
        if (!device.IsKeyboard && new ControlsMemory().SwapOurs && !Running(exe))
            LaterPads();   // met toetsenbord en muis kan deze controller er tijdens het spelen bij komen
    }

    /// <summary>
    /// De knoppen van V1.3 erbij (<see cref="KeyMouse.Renew"/>), een keer. De toetsen in Ryujinx en die van de launcher gaan samen, dus niet
    /// zolang Ryujinx open is. Wie nooit toetsenbord en muis had: niets.
    /// </summary>
    public void RenewMouse()
    {
        var memory = new ControlsMemory();
        var current = Now()?.Entry is { } entry && RyujinxInput.HasMouse(entry) ? entry : null;
        var layout = current ?? memory.LayoutFor(PadDevice.KeyboardMouse);
        if (memory.Busy || memory.MouseSaved == null && layout == null || KeyMouse.From(memory.MouseSaved ?? []).Version >= KeyMouse.Newest || Running(exe))
            return;
        var (next, mouse) = KeyMouse.Renew(layout ?? KeyMouse.OldLayout(), memory.MouseSaved);
        if (layout != null && !RyujinxInput.SameLayout(next, layout))
        {
            if (current == null)
                memory.SetLayout(PadDevice.KeyboardMouse, next);
            else if (!Apply(next, false, sameDevice: true))
                return;
        }
        SaveMouse(mouse);
    }

    /// <summary>De muis en de tweede toetsen bewaren. Dat staat los van Ryujinx en werkt dus meteen, ook tijdens het spelen.</summary>
    public void SaveMouse(KeyMouse mouse)
    {
        new ControlsMemory().SetMouse(mouse);
        MouseFeed.Reload();
    }

    /// <summary>Het overzicht in het spel: aan of uit en waar. Werkt meteen, ook tijdens het spelen.</summary>
    public void SaveMouseHud(KeyMouseHudPlace place)
    {
        new ControlsMemory().SetMouseHud(place);
        MouseFeed.Reload();
    }

    /// <summary>De sneltoets van dat overzicht: een die Ryujinx zelf niet gebruikt.</summary>
    public string MouseHudKey => KeyMouseHudKey.Pick(RyujinxControllers.Read(RyujinxControllers.Effective(dataDir, exe).Item1)).Name;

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
        SettingsGuard.Chosen(now.File, "input_config", "player_input_assignments");   // dit is een keuze, geen gevolg van het bijwerken
        memory.Mark(now.Entry);
        memory.Before(now.Entry, entry, sameDevice);
        var swaps = RyujinxInput.Save(dataDir, exe, entry, layoutChanged, false, RyujinxInput.HasMouse(entry) ? LaterPads() : null, memory.SwapOurs);
        memory = new ControlsMemory();   // EntryFor kan intussen iets over een sensor hebben onthouden
        memory.After(entry);
        memory.SetSwapOurs(swaps);
        if (RyujinxInput.HasMouse(entry) && memory.Mouse is { Version: >= KeyMouse.Newest } mouse && mouse.Settle(entry))
            SaveMouse(mouse);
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

    // ---- eigen controllers, in volgorde van voorkeur ----

    /// <summary>De lijst van de speler. De controller die Zelda nu gebruikt staat er altijd in, ook als die in Ryujinx zelf is gekozen.</summary>
    public List<PadDevice> Order()
    {
        var order = new ControlsMemory().Order;
        if (RyujinxInput.DeviceOf(Now()?.Entry) is not { IsKeyboard: false } current || order.Any(d => d.Id == current.Id))
            return order;
        // Alleen een ander volgnummer (« later aanzetten »), of nu met kabel in plaats van Bluetooth: dezelfde controller.
        if (order.Where(d => d.Type == current.Type).ToList() is [var same])
            order[order.IndexOf(same)] = current;
        else if (order.FindIndex(d => d.OtherConnection(current.Id)) is >= 0 and var at)
            order[at] = current;
        else
            order.Insert(0, current);
        return order;
    }

    /// <summary>
    /// Bij elke plek in de lijst de aangesloten controller, of null. Eerst op de id; een controller die alleen een ander volgnummer
    /// kreeg telt ook, want dat hangt af van wie er het eerst is aangesloten. Net zo voor hetzelfde model met een andere aansluiting.
    /// </summary>
    public static List<PadDevice> Match(IReadOnlyList<PadDevice> order, IReadOnlyList<PadDevice> found)
    {
        var matched = order.Select(d => found.FirstOrDefault(f => f.Id == d.Id)).ToList();
        for (int i = 0; i < matched.Count; i++)
            matched[i] ??= found.FirstOrDefault(f => f.Type == order[i].Type && !matched.Contains(f));
        for (int i = 0; i < matched.Count; i++)
            matched[i] ??= found.FirstOrDefault(f => f.OtherConnection(order[i].Id) && !matched.Contains(f));
        return matched;
    }

    /// <summary>De gevonden controllers, met wat met kabel en Bluetooth tegelijk gemeld wordt als een.</summary>
    public List<PadDevice> Join(List<PadDevice> found) => found == null ? null : PadDevice.Merge(found, Order());

    /// <summary>De plek van de gekozen controller in de lijst; -1 = toetsenbord of niets.</summary>
    public static int CurrentAt(IReadOnlyList<PadDevice> order, PadDevice current) => current is not { IsKeyboard: false } ? -1 : order.ToList().FindIndex(d => d.Id == current.Id);

    /// <summary>Bovenaan: hiermee speel je.</summary>
    void Prefer(PadDevice device, IReadOnlyList<PadDevice> found)
    {
        var order = Order();
        if (device.IsKeyboard)
        {
            new ControlsMemory().SetOrder(order);   // een controller die in Ryujinx zelf is gekozen blijft er zo in staan
            return;
        }
        var at = Match(order, found).FindIndex(f => f?.Id == device.Id);
        if (at < 0)
            at = order.FindIndex(d => d.Id == device.Id);
        if (at >= 0)
            order.RemoveAt(at);
        order.Insert(0, device);
        new ControlsMemory().SetOrder(order);
    }

    /// <summary>Achteraan erbij: een reserve. Onwaar = stond er al in.</summary>
    public bool Add(PadDevice device, IReadOnlyList<PadDevice> found)
    {
        var order = Order();
        if (device.IsKeyboard || !device.Usable || Match(order, found).Any(f => f?.Id == device.Id))
            return false;
        order.Add(device);
        new ControlsMemory().SetOrder(order);
        log(L.T($"Besturing: {device.KindName} toegevoegd aan de lijst.", $"Controls: {device.KindName} added to the list."));
        return true;
    }

    public void Remove(int at)
    {
        var order = Order();
        if (at < 0 || at >= order.Count)
            return;
        order.RemoveAt(at);
        new ControlsMemory().SetOrder(order);
    }

    /// <summary>Een plek omhoog of omlaag. Wie daardoor de eerste aangesloten wordt, doet meteen mee.</summary>
    public void Move(int at, int step, IReadOnlyList<PadDevice> found)
    {
        var order = Order();
        if (at < 0 || at >= order.Count || at + step < 0 || at + step >= order.Count)
            return;
        (order[at], order[at + step]) = (order[at + step], order[at]);
        new ControlsMemory().SetOrder(order);
        FollowOrder(found);
    }

    /// <summary>
    /// De eerste aangesloten controller uit de lijst voor Player 1. Null = niets te doen: het is hem al, er is er geen, of de speler
    /// koos het toetsenbord of laat Ryujinx zelf wisselen.
    /// </summary>
    /// <param name="onlySame">Niet naar een andere controller: alleen dezelfde volgen, met een ander nummer of een andere aansluiting.</param>
    public PadDevice FollowOrder(IReadOnlyList<PadDevice> found, bool onlySame = false)
    {
        if (Now() is not { Entry: not null } now || RyujinxInput.IsKeyboard(now.Entry) || now.Others.Count > 1 && now.Works(found))
            return null;
        var order = Order();
        var here = Match(order, found);
        if ((onlySame ? here.ElementAtOrDefault(CurrentAt(order, RyujinxInput.DeviceOf(now.Entry))) : here.FirstOrDefault(d => d is { Usable: true })) is not { Usable: true } first || first.Id == now.Id)
            return null;
        Switch(first, found, byOrder: true);
        return first;
    }

    public static string KindOf(JsonObject entry) => RyujinxInput.DeviceOf(entry) is not { } device ? L.T("niets", "nothing")
        : device is { IsKeyboard: true, HasMouse: false } ? device.KindName + L.T(" (muis staat uit)", " (mouse is off)") : device.KindName;

    /// <summary>Zelfde merk met een ander volgnummer telt niet als wissel in de naam; daarom de soort, nooit de eigen naam.</summary>
    void LogChoice(JsonObject entry, bool saved, string why) => log(
        L.T($"Besturing: {KindOf(entry)} gekozen voor Player 1{why}.", $"Controls: {KindOf(entry)} chosen for Player 1{why}.")
        + (saved ? "" : L.T(" Ryujinx is nog open: dit gebeurt zodra hij dicht is.", " Ryujinx is still open: this happens once it is closed.")));

    /// <summary>
    /// De knoppen voor dit apparaat. Is het de controller van nu met een andere aansluiting, en is de indeling intussen in Ryujinx zelf
    /// veranderd, dan gaat die mee.
    /// </summary>
    JsonObject EntryFor(PadDevice device)
    {
        var memory = new ControlsMemory();
        if (Now()?.Entry is { } now && device.OtherConnection(RyujinxInput.IdOf(now)) && RyujinxInput.DeviceOf(now) is { } same
            && memory.LayoutFor(same) is var known && !RyujinxInput.SameLayout(now, known))
        {
            var entry = (JsonObject)now.DeepClone();
            entry["id"] = device.Id;
            return entry;
        }
        return memory.EntryFor(device, RyujinxInput.Sdl3(exe));
    }

    /// <summary>De speler kiest zelf een apparaat. De knoppen die dat apparaat eerder had komen mee.</summary>
    public bool Choose(PadDevice device, IReadOnlyList<PadDevice> devices)
    {
        SeeSensors(devices);
        var entry = EntryFor(device);
        var same = device.OtherConnection(Now()?.Id);
        Prefer(device, devices);
        var saved = Apply(entry, false, same);
        var memory = new ControlsMemory();
        memory.SetAsked(devices);
        if (device.IsKeyboard)
            memory.SetKeyboardWithMouse(device.HasMouse);
        else
            memory.SetRefused(device, false);
        LogChoice(entry, saved, "");
        return saved;
    }

    /// <summary>De launcher kiest: alleen na <see cref="RyujinxInput.Decide"/> of <see cref="FollowOrder"/>.</summary>
    public bool Switch(PadDevice device, IReadOnlyList<PadDevice> found = null, bool byOrder = false)
    {
        if (!byOrder)
            Prefer(device, found ?? []);
        var entry = EntryFor(device);
        var saved = Apply(entry, false, device.OtherConnection(Now()?.Id));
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

    /// <summary>Kan deze controller bewegingen doorgeven? Null = niet zeker (nog nooit aangesloten gezien).</summary>
    public bool? Sensor(PadDevice device) => device is not { IsKeyboard: false } ? false
        : RyujinxInput.MotionFromElsewhere(Now()?.Entry) ? true : new ControlsMemory().Sensor(device);

    /// <summary>Nu we deze controllers zien: bewegen alsnog aan als het alleen uit stond omdat de sensor nog niet zeker was. Waar = veranderd.</summary>
    public bool SeeSensors(IEnumerable<PadDevice> found)
    {
        var on = new ControlsMemory().SeeSensors(found);
        if (on.Count == 0 || Now()?.Entry?.DeepClone() is not JsonObject entry || RyujinxInput.IsKeyboard(entry)
            || !on.Contains(PadDevice.TypeOf(RyujinxInput.IdOf(entry) ?? "")) || RyujinxInput.Motion(entry))
            return false;
        RyujinxInput.SetMotion(entry, true);
        Apply(entry, true, sameDevice: true);
        return true;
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
        if (RyujinxInput.DeviceOf(entry) is { } back)
            Prefer(back, []);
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
    readonly Func<bool> _adding;
    readonly Listener _listener;
    readonly System.Windows.Forms.Timer _timer = new() { Interval = 1000 };
    List<PadDevice> _last;
    ControlsNotice _notice;
    long _lookAt;           // dan kijken (TickCount64), 0 = niets te doen
    bool _looking, _disposed;
    int _ticks;

    /// <summary>De launcher heeft zelf iets gekozen, of een wachtende keuze is ingegaan.</summary>
    public event Action Changed;
    /// <summary>Windows meldt dat er een apparaat bij of af is.</summary>
    public event Action Plugged;

    /// <param name="model">Null = hier valt niets te regelen (geen Ryujinx gekozen, of Eden).</param>
    /// <param name="free">De launcher is klaar met opstarten en nergens mee bezig.</param>
    /// <param name="pageOpen">Het onderdeel Besturing staat in beeld: daar staat de vraag al.</param>
    /// <param name="showPage">Dat onderdeel openen.</param>
    /// <param name="adding">De speler voegt daar net een controller toe: dan niet ook nog vragen.</param>
    public ControlsWatch(Form owner, Func<ControlsModel> model, Func<bool> free, Func<int, int> scale, Action<string> log, Func<bool> pageOpen, Action showPage,
        Func<bool> adding)
    {
        (_pageOpen, _showPage, _adding) = (pageOpen, showPage, adding);
        (_owner, _model, _free, _scale, _log) = (owner, model, free, scale, log);
        _listener = new Listener(() =>
        {
            _lookAt = Environment.TickCount64 + 1200;   // een controller meldt zich in stukjes
            Plugged?.Invoke();
        });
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
            if (_model() is not { } model || !look && !model.Waiting || ControlsModel.Running(model.Exe) || LookOnly.On && RyujinxProfiles.AnyRunning())
                return;
            Try(() =>
            {
                if (model.ApplyWaiting())
                    Changed?.Invoke();
            });
            if (!look)
                return;
            _lookAt = 0;
            var found = model.Join(await ControllerScan.OnceAsync(model.Exe, model.DataDir));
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
        Try(() =>
        {
            if (model.SeeSensors(found))
                Changed?.Invoke();
        });
        // Zonder het vinkje alleen dezelfde controller blijven volgen, als die nu met kabel of Bluetooth is.
        var auto = model.Settings.AutoController;
        var was = model.Now();
        PadDevice first = null;
        if (!Try(() => first = model.FollowOrder(found, onlySame: !auto)))
            return;
        if (first != null)
        {
            if (first.Type != PadDevice.TypeOf(was?.Id) && !first.OtherConnection(was?.Id))
                ShowNotice(model, first, !model.Waiting);
            Changed?.Invoke();
            return;
        }
        if (_adding() || model.Now() is not { } now)
            return;
        var memory = new ControlsMemory();
        var order = model.Order();
        var own = ControlsModel.Match(order, found).Where(d => d != null).ToList();
        var (step, device) = RyujinxInput.Decide(now, found, own, before, memory.Refused, memory.Asked(found), order.Count > 0, auto);
        if (step == RyujinxInput.Step.Switch)
            Try(() =>
            {
                var saved = model.Switch(device, found);
                ShowNotice(model, device, saved);
                Changed?.Invoke();
            });
        else if (step == RyujinxInput.Step.Ask && ask)
            Ask(model, now, found);
        else if (step == RyujinxInput.Step.Offer && ask)
            Offer(model, device, found);
    }

    /// <summary>Een controller die nog niet in de lijst staat: alleen melden, een keer. Er verandert niets tot de speler klikt.</summary>
    void Offer(ControlsModel model, PadDevice device, List<PadDevice> found)
    {
        Try(() => new ControlsMemory().SetAsked(found));
        _log(L.T($"Besturing: nieuwe controller gevonden ({device.KindName}), nog niet in de lijst.", $"Controls: new controller found ({device.KindName}), not in the list yet."));
        Show(ControlsNotice.New(_owner, _scale, device, () => Try(() => model.Add(device, found))));
    }

    void ShowNotice(ControlsModel model, PadDevice device, bool saved)
    {
        Show(new ControlsNotice(_owner, _scale, model, device, saved, _log));
    }

    void Show(ControlsNotice notice)
    {
        _notice?.Close();
        _notice = notice;
        _notice.FormClosed += (_, _) =>
        {
            _notice = null;
            Changed?.Invoke();   // misschien op « Terug » of « Toevoegen » geklikt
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
        var options = others.Select(x => x.Title).Concat(keyboard == 1 ? [model.KeyboardDevice.Title] : []).Append(stays).ToArray();
        var answer = ControlsQuestion.Show(_owner, _scale, L.T("Waarmee speel je Zelda?", "What do you play Zelda with?"),
            pads.Count == 1
                ? L.T("Er is een controller aangesloten, maar Zelda staat op iets anders. Wil je die gebruiken? Deze vraag komt maar een keer.", "A controller is connected, but Zelda is set to something else. Do you want to use it? This question is asked only once.")
                : L.T("Er is meer dan een controller aangesloten. Kies waarmee je speelt. Deze vraag komt maar een keer; later kies je het met « Instellingen > Besturing ».", "More than one controller is connected. Choose what you play with. This question is asked only once; later use « Settings > Controls »."),
            options);
        if (answer >= 0 && answer < options.Length - 1)
            Try(() => model.Choose(answer < others.Count ? others[answer].Device : model.KeyboardDevice, found));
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
            var found = model.Join(await ControllerScan.OnceAsync(model.Exe, model.DataDir));
            _lookAt = 0;
            Consider(model, found);
            if (openGui || model.Now() is not { } now || (found == null ? now.Entry != null : now.Works(found)))
            {
                if (!openGui && found != null && !found.Any(d => d.Usable))
                    AskMouse(model, found);
                Try(model.RefreshLaterPads);
                if (!openGui && found != null && !found.Any(d => d.Usable) && RyujinxInput.IsKeyboard(model.Now()?.Entry) && !RyujinxInput.HasMouse(model.Now()?.Entry))
                    _log(L.T("Zelda staat op toetsenbord en muis (de muis staat uit). Wil je met een controller spelen, zet die dan aan voor je op Spelen klikt.",
                        "Zelda is set to keyboard and mouse (the mouse is off). To play with a controller, turn it on before you click Play."));
                return true;
            }
            var name = RyujinxInput.DeviceOf(now.Entry)?.Title;
            _log(now.Entry == null
                ? L.T("Let op: in Ryujinx staat voor Player 1 niets aan: geen controller en geen toetsenbord en muis.", "Note: nothing is turned on for Player 1 in Ryujinx: no controller and no keyboard and mouse.")
                : L.T($"Let op: de controller voor Zelda ({ControlsModel.KindOf(now.Entry)}) is niet aangesloten.", $"Note: the controller for Zelda ({ControlsModel.KindOf(now.Entry)}) is not connected."));
            var answer = ControlsQuestion.Show(_owner, _scale,
                now.Entry == null ? L.T("Er is nog geen besturing gekozen", "No controls chosen yet") : MissingTitle,
                now.Entry == null
                    ? L.T("Zelda heeft zo geen besturing en kan afsluiten. Kies eerst een controller, of toetsenbord en muis.", "Zelda has no controls this way and may close. Choose a controller, or keyboard and mouse, first.")
                    : MissingText(name),
                now.Entry == null ? NoneAnswers : MissingAnswers);
            // « Nu met toetsenbord en muis spelen » staat op plek 3; komt er weer een eigen controller, dan doet die vanzelf weer mee.
            if (answer == 3)
            {
                if (Try(() => model.Choose(PadDevice.KeyboardMouse, found)))
                {
                    Changed?.Invoke();
                    return true;
                }
                return false;
            }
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

    /// <summary>Geen controller en Zelda staat op het toetsenbord zonder muis: een keer vragen. Er verandert niets zonder klik.</summary>
    void AskMouse(ControlsModel model, List<PadDevice> found)
    {
        var memory = new ControlsMemory();
        if (model.Now()?.Entry is not { } entry || !RyujinxInput.IsKeyboard(entry) || RyujinxInput.HasMouse(entry) || memory.MouseAsked || memory.KeyboardWithMouse != null)
            return;
        var answer = ControlsQuestion.Show(_owner, _scale, MouseTitle, MouseText, MouseAnswers);
        if (answer < 0)
            return;   // weggeklikt: de volgende keer nog eens
        Try(() =>
        {
            new ControlsMemory().SetMouseAsked();
            if (answer != 0)
                return;
            model.Choose(PadDevice.KeyboardMouse, found);
            Changed?.Invoke();
        });
    }

    internal static string MouseTitle => L.T("Met toetsenbord en muis spelen?", "Play with keyboard and mouse?");
    internal static string MouseText => L.T(
        "Er is geen controller aangesloten. Met de muis draai je de camera: links slaan, rechts de boog. Lopen doe je met WASD, springen met de spatie. Alles staat bij « Instellingen > Besturing », en je kunt het daar aanpassen.\n\nJe toetsen van nu blijven bewaard. Deze vraag komt maar een keer.",
        "No controller is connected. You turn the camera with the mouse: left attacks, right is the bow. Walk with WASD, jump with the space bar. Everything is listed under « Settings > Controls », and you can change it there.\n\nYour current keys are kept. This question appears only once.");
    internal static string[] MouseAnswers => [L.T("Ja, met toetsenbord en muis", "Yes, with keyboard and mouse"), L.T("Nee, mijn toetsen laten zoals ze zijn", "No, keep my keys as they are")];

    internal static string MissingTitle => L.T("Je controller is er niet", "Your controller is missing");
    internal static string MissingText(string name) => L.T(
        $"Zelda staat op: {name}. Die is nu niet aangesloten. Je kunt gewoon spelen en hem later aanzetten: hij doet dan vanzelf mee. Verbind hem wel zoals altijd (kabel of draadloos).\n\nWordt het een andere controller? Zet die nu aan, of kies hem tijdens het spelen in Ryujinx: Options > Settings > Input.",
        $"Zelda is set to: {name}. It is not connected now. You can just play and turn it on later: it then joins in by itself. Do connect it the usual way (cable or wireless).\n\nUsing a different controller? Turn it on now, or choose it while playing in Ryujinx: Options > Settings > Input.");
    internal static string[] MissingAnswers => [L.T("Besturing kiezen", "Choose controls"), L.T("Opnieuw kijken", "Look again"), L.T("Spelen, ik zet hem later aan", "Play, I'll turn it on later"),
        L.T("Nu met toetsenbord en muis spelen", "Play with keyboard and mouse now"), L.T("Niet spelen", "Do not play")];
    static string[] NoneAnswers => [MissingAnswers[0], MissingAnswers[1], L.T("Toch spelen", "Play anyway"), MissingAnswers[3], MissingAnswers[4]];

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
