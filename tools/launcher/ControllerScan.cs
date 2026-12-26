using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>Soorten, voor de naam en de standaardknoppen.</summary>
enum PadKind { Keyboard, Xbox, PlayStation, SwitchPro, JoyCons, JoyConLeft, JoyConRight, Other }

/// <summary>Een toetsenbord of controller. Id is precies de "id" die Ryujinx in input_config zet ("0" = toetsenbord).</summary>
sealed record PadDevice(string Id, string Name, PadKind Kind)
{
    public static PadDevice Keyboard => new("0", "", PadKind.Keyboard);

    /// <summary>Hetzelfde toetsenbord, met de muis voor de camera (<see cref="KeyMouse"/>).</summary>
    public static PadDevice KeyboardMouse => new(KeyMouse.Id, "", PadKind.Keyboard);
    public bool HasMouse => Id == KeyMouse.Id;

    /// <summary>
    /// Een gewone controller, voor wie er nog geen heeft: zo kun je de indeling alvast bekijken en aanpassen. Die geldt daarna voor
    /// de eerste keer dat er een onbekende controller bij komt (<see cref="ControlsMemory.EntryFor"/>). Hier speel je nooit mee.
    /// </summary>
    public static PadDevice Plain => new(PlainId, "", PadKind.Other);
    public const string PlainId = "gewoon";
    public bool IsPlain => Id == PlainId;

    public bool IsKeyboard => Kind == PadKind.Keyboard;

    /// <summary>Zit er een bewegingssensor in? Null = niet bekend (niet aangesloten, of niet te openen).</summary>
    public bool? Motion { get; init; }

    /// <summary>Het adres of serienummer als dit een Bluetooth-adres is. Alleen om te zien of twee aansluitingen een controller zijn: nooit bewaren of tonen.</summary>
    public string Address { get; init; }

    /// <summary>Een losse Joy-Con heeft te weinig knoppen voor Zelda.</summary>
    public bool Usable => Kind is not (PadKind.JoyConLeft or PadKind.JoyConRight);

    /// <summary>De id zonder het volgnummer: gelijk voor twee dezelfde controllers.</summary>
    public string Type => TypeOf(Id);

    public static string TypeOf(string id) => id?.IndexOf('-') is int dash and > 0 && !id.Contains('_') ? id[(dash + 1)..] : id;

    /// <summary>
    /// Merk en model: gelijk voor dezelfde controller met een kabel en met Bluetooth (de id verschilt dan), en voor SDL2 en SDL3.
    /// Is het model niet bekend, dan de soort uit de id.
    /// </summary>
    public string Model => ModelOf(Id);

    public static string ModelOf(string id)
    {
        if (TypeOf(id) is not { Length: 36 } t || t[9..13] == "0000" || t[14..18] != "0000")
            return TypeOf(id);
        var product = t[19..23];
        // Xbox geeft Bluetooth een eigen nummer: Series (0b12, 0b13), One S (02ea, 02e0, 02fd, 0b20) en Elite 2 (0b00, 0b05, 0b22).
        if (t[9..13] == "045e")
            product = product switch { "130b" => "120b", "e002" or "fd02" or "200b" => "ea02", "050b" or "220b" => "000b", _ => product };
        return t[9..13] + "-" + product;
    }

    /// <summary>Hoe hij is aangesloten: staat vooraan in de GUID van SDL (3 = USB, 5 = Bluetooth). Leeg = onbekend.</summary>
    public string Connection => ConnectionOf(Id);

    // XInput (een x achteraan) meldt altijd USB, ook draadloos: dan weten we het niet.
    public static string ConnectionOf(string id) => TypeOf(id) is { Length: 36 } t && t[32..34] != "78" ? t[4..8] switch { "0003" => "USB", "0005" => "Bluetooth", _ => "" } : "";

    /// <summary>Dezelfde controller, nu met kabel in plaats van Bluetooth of andersom?</summary>
    public bool OtherConnection(string id) => id != Id && Model == ModelOf(id) && Connection.Length > 0 && ConnectionOf(id).Length > 0 && Connection != ConnectionOf(id);

    /// <summary>
    /// Een controller die even dubbel gemeld wordt, met kabel en met Bluetooth: een keer, de kabel gaat voor. Verschillen de adressen,
    /// dan zijn het er echt twee. Dat geldt ook als de speler er al meer van dit model in zijn lijst heeft (<paramref name="own"/>).
    /// </summary>
    public static List<PadDevice> Merge(IReadOnlyList<PadDevice> found, IReadOnlyList<PadDevice> own)
    {
        var left = found.ToList();
        foreach (var model in found.GroupBy(d => d.Model).Where(g => g.Count() > 1).ToList())
        {
            var cables = model.Where(d => d.Connection == "USB").ToList();
            foreach (var air in model.Where(d => d.Connection == "Bluetooth"))
            {
                var same = cables.FirstOrDefault(c => c.Address != null && c.Address == air.Address);
                if (same == null && left.Count(d => d.Model == model.Key) > Math.Max(1, own.Count(d => d.Model == model.Key)))
                    same = cables.FirstOrDefault(c => c.Address == null || air.Address == null);
                if (same == null)
                    continue;
                cables.Remove(same);
                left.Remove(air);
            }
        }
        return left;
    }

    /// <summary>Soort in woorden. Ook voor het logboek: daar komt nooit de eigen naam of de id van een apparaat in.</summary>
    public string KindName => Kind switch
    {
        // Ook met de muis uit heet de keuze zo; dat hij uit staat zegt de pagina erbij.
        PadKind.Keyboard => L.T("Toetsenbord en muis", "Keyboard and mouse"),
        PadKind.Xbox => L.T("Xbox-controller", "Xbox controller"),
        PadKind.PlayStation => L.T("PlayStation-controller", "PlayStation controller"),
        PadKind.SwitchPro => "Switch Pro Controller",
        PadKind.JoyCons => L.T("Joy-Cons (links en rechts)", "Joy-Cons (left and right)"),
        PadKind.JoyConLeft => L.T("Linker Joy-Con", "Left Joy-Con"),
        PadKind.JoyConRight => L.T("Rechter Joy-Con", "Right Joy-Con"),
        _ => "Controller",
    };

    /// <summary>De naam van het model als SDL die netjes geeft, anders de soort.</summary>
    public string Title
    {
        get
        {
            if (Kind is PadKind.Keyboard or PadKind.JoyCons or PadKind.JoyConLeft or PadKind.JoyConRight or PadKind.SwitchPro)
                return KindName;
            var name = (Name ?? "").Trim();
            if (name.Contains("DualSense", StringComparison.OrdinalIgnoreCase) || name.StartsWith("PS5", StringComparison.OrdinalIgnoreCase))
                return L.T("PlayStation 5-controller", "PlayStation 5 controller");
            if (name.StartsWith("PS4", StringComparison.OrdinalIgnoreCase) || name.Contains("DualShock 4", StringComparison.OrdinalIgnoreCase))
                return L.T("PlayStation 4-controller", "PlayStation 4 controller");
            // "XInput Controller #1", "HID-compliant game controller" en zo zeggen niemand iets.
            if (name.Length == 0 || name.StartsWith("XInput", StringComparison.OrdinalIgnoreCase) || name.Contains("HID", StringComparison.Ordinal)
                || Kind != PadKind.Other && !name.Contains("Xbox", StringComparison.OrdinalIgnoreCase))
                return KindName;
            return name.Length > 40 ? name[..40].TrimEnd() + "…" : name;
        }
    }

    /// <summary>De namen voor een lijst; dezelfde controllers krijgen een nummer.</summary>
    public static List<string> Titles(IReadOnlyList<PadDevice> all) => all.Select((d, i) =>
    {
        var title = d.Title;
        return all.Count(x => x.Title == title) == 1 ? title : $"{title} ({all.Take(i + 1).Count(x => x.Title == title)})";
    }).ToList();
}

/// <summary>Wat er nu op een controller is ingedrukt, met de knopnamen van Ryujinx. « JoyLeft » en « JoyRight » = die stick is uitgeduwd.</summary>
sealed record PadState(string Id, IReadOnlyList<string> Down, float LeftX, float LeftY, float RightX, float RightY);

/// <summary>
/// Wat bij het openen al ingedrukt lijkt, telt pas mee als het een keer is losgelaten: een trekker of knop die in rust al iets
/// meldt, mag niet voor een druk doorgaan.
/// </summary>
sealed class RestFilter
{
    public const int WatchMs = 300;   // de eerste melding van een controller komt soms iets later
    readonly HashSet<string> _stuck = new();
    long _start = -1;

    public PadState Clean(PadState state, long now)
    {
        if (_start < 0)
            _start = now;
        if (now - _start < WatchMs)
            _stuck.UnionWith(state.Down);
        _stuck.IntersectWith(state.Down);
        return _stuck.Count == 0 ? state : state with { Down = state.Down.Where(x => !_stuck.Contains(x)).ToList() };
    }
}

/// <summary>
/// Welke controllers er zijn. Een eigen kort proces (deze exe met --controllers) laadt de SDL-dll uit de map van de gekozen
/// Ryujinx: dan zijn de id's precies die van Ryujinx, en een kapotte driver kan de launcher niet laten vastlopen of afsluiten.
/// </summary>
sealed class ControllerScan : IDisposable
{
    public const string Option = "--controllers";

    /// <summary>De lijst is veranderd (ook de eerste keer). Null = dit lukt niet op deze pc.</summary>
    public event Action<List<PadDevice>> Devices;
    public event Action<PadState> Pressed;

    readonly Process _process;
    readonly SynchronizationContext _ui = SynchronizationContext.Current;
    volatile bool _disposed;

    static ProcessStartInfo Info(string mode, string exe, string dataDir)
    {
        var info = new ProcessStartInfo(Environment.ProcessPath)
        {
            UseShellExecute = false, CreateNoWindow = true, RedirectStandardInput = true, RedirectStandardOutput = true,
            StandardOutputEncoding = Encoding.UTF8,
        };
        foreach (var a in new[] { Option, mode, Path.GetDirectoryName(exe) ?? "", dataDir, RyujinxLocator.VersionOf(exe)?.ToString() ?? "" })
            info.ArgumentList.Add(a);
        return info;
    }

    /// <summary>Kan het hier? Zonder SDL-dll naast Ryujinx zijn er geen controllers te vinden.</summary>
    public static bool Possible(string exe) => File.Exists(exe) && Sdl.Find(Path.GetDirectoryName(exe)) != null;

    /// <summary>Een keer kijken. Null = niet gelukt (geen dll, driver loopt vast, …).</summary>
    public static Task<List<PadDevice>> OnceAsync(string exe, string dataDir) => Task.Run(() => Once(exe, dataDir));

    static async Task<List<PadDevice>> Once(string exe, string dataDir)
    {
        if (!Possible(exe))
            return null;
        try
        {
            using var p = Process.Start(Info("once", exe, dataDir));
            using var limit = new CancellationTokenSource(TimeSpan.FromSeconds(15));
            try
            {
                while (await p.StandardOutput.ReadLineAsync(limit.Token) is { } line)
                    if (ParseDevices(line) is { } found)
                        return found;
            }
            finally
            {
                Stop(p);
            }
        }
        catch (Exception e) when (e is OperationCanceledException or IOException or System.ComponentModel.Win32Exception or InvalidOperationException) { }
        return null;
    }

    /// <summary>Blijven kijken zolang het onderdeel Besturing in beeld is; meldingen komen op de draad van de aanroeper.</summary>
    public ControllerScan(string exe, string dataDir)
    {
        _process = Process.Start(Info("live", exe, dataDir));
        _ = Task.Run(Read);
    }

    void Read()
    {
        try
        {
            while (_process.StandardOutput.ReadLine() is { } line && !_disposed)
            {
                if (ParseDevices(line) is { } found)
                    Post(() => Devices?.Invoke(found));
                else if (ParseState(line) is { } state)
                    Post(() => Pressed?.Invoke(state));
            }
        }
        catch (Exception e) when (e is IOException or ObjectDisposedException or InvalidOperationException) { }
        if (!_disposed)
            Post(() => Devices?.Invoke(null));   // gestopt terwijl we nog kijken
    }

    void Post(Action what) => _ui.Post(_ => { if (!_disposed) what(); }, null);

    public void Dispose()
    {
        if (_disposed)
            return;
        _disposed = true;
        _ = Task.Run(() =>
        {
            Stop(_process);
            _process.Dispose();
        });
    }

    /// <summary>Netjes laten stoppen (SDL laat de controllers los); doet hij dat niet, dan hard.</summary>
    static void Stop(Process p)
    {
        try { p.StandardInput.Close(); } catch (Exception e) when (e is IOException or InvalidOperationException) { }
        try
        {
            if (!p.WaitForExit(1500))
                p.Kill();
        }
        catch (Exception e) when (e is InvalidOperationException or System.ComponentModel.Win32Exception) { }
    }

    // ---- regels tussen de twee processen ----

    static JsonObject Parse(string line)
    {
        try { return JsonNode.Parse(line) as JsonObject; }
        catch (JsonException) { return null; }
    }

    internal static List<PadDevice> ParseDevices(string line)
    {
        if (Parse(line)?["devices"] is not JsonArray all)
            return null;
        return all.OfType<JsonObject>().Select(d => new PadDevice((string)d["id"], (string)d["name"], Enum.Parse<PadKind>((string)d["kind"]))
        {
            Motion = d["motion"] is JsonValue v && v.TryGetValue(out bool motion) ? motion : null,
            Address = (string)d["address"],
        }).ToList();
    }

    internal static string Format(IEnumerable<PadDevice> all) => new JsonObject
    {
        ["devices"] = new JsonArray(all.Select(d => (JsonNode)new JsonObject { ["id"] = d.Id, ["name"] = d.Name, ["kind"] = d.Kind.ToString(), ["motion"] = d.Motion, ["address"] = d.Address }).ToArray()),
    }.ToJsonString();

    internal static PadState ParseState(string line)
    {
        if (Parse(line) is not { } o || o["down"] is not JsonArray down || o["axes"] is not JsonArray { Count: 4 } axes)
            return null;
        return new PadState((string)o["id"], down.Select(x => (string)x).ToList(), (float)axes[0], (float)axes[1], (float)axes[2], (float)axes[3]);
    }

    internal static string Format(PadState s) => new JsonObject
    {
        ["id"] = s.Id,
        ["down"] = new JsonArray(s.Down.Select(x => (JsonNode)x).ToArray()),
        ["axes"] = new JsonArray(s.LeftX, s.LeftY, s.RightX, s.RightY),
    }.ToJsonString();

    // ---- het hulpproces ----

    /// <summary>--controllers once|live &lt;map van Ryujinx&gt; &lt;gegevensmap&gt; &lt;versie of leeg&gt;. Stopt zodra de launcher de invoer sluit (of weg is).</summary>
    public static int Helper(string[] args)
    {
        if (args.Length != 5)
            return 2;
        using var output = new StreamWriter(Console.OpenStandardOutput(), new UTF8Encoding(false)) { AutoFlush = true };
        var stop = false;
        new Thread(() =>
        {
            try
            {
                using var input = Console.OpenStandardInput();
                while (input.ReadByte() >= 0) { }
            }
            catch (IOException) { }
            Volatile.Write(ref stop, true);
            Thread.Sleep(1000);
            Process.GetCurrentProcess().Kill();   // de driver hangt
        }) { IsBackground = true }.Start();
        try
        {
            Version.TryParse(args[4], out var version);
            using var sdl = Sdl.Open(args[2], args[3], version);
            if (sdl == null)
                return 1;
            if (args[1] == "once")
            {
                sdl.Settle(() => Volatile.Read(ref stop));
                sdl.OpenAll();   // pas dan is te zien of er een bewegingssensor in zit
                output.WriteLine(Format(sdl.List()));
                return 0;
            }
            Live(sdl, output, () => Volatile.Read(ref stop));
            return 0;
        }
        catch (IOException)
        {
            return 0;   // de launcher is weg
        }
    }

    static void Live(Sdl sdl, StreamWriter output, Func<bool> stop)
    {
        string Begin()
        {
            sdl.Settle(stop);
            sdl.OpenAll();   // eerst openen: de lijst zegt ook of er een bewegingssensor in zit
            var list = Format(sdl.List());
            output.WriteLine(list);
            return list;
        }
        var last = Begin();
        var states = new Dictionary<string, string>();
        var rest = new Dictionary<string, RestFilter>();
        while (!stop())
        {
            Thread.Sleep(15);
            sdl.Pump();
            var now = Format(sdl.List());
            if (now != last)
            {
                // Bij dezelfde controllers hangt het nummer af van de volgorde. Opnieuw beginnen geeft de volgorde die Ryujinx straks ook ziet.
                sdl.Restart();
                last = Begin();
                states.Clear();
                rest.Clear();
                continue;
            }
            foreach (var raw in sdl.States())
            {
                if (!rest.TryGetValue(raw.Id, out var filter))
                    rest[raw.Id] = filter = new RestFilter();
                var state = filter.Clean(raw, Environment.TickCount64);
                var line = Format(state);
                if (states.TryGetValue(state.Id, out var before) && before == line)
                    continue;
                states[state.Id] = line;
                output.WriteLine(line);
            }
        }
    }
}

/// <summary>
/// SDL2.dll (Ryujinx t/m 1.3.3) of SDL3.dll (Canary vanaf 1.3.206), geladen uit de map van Ryujinx en gestart met dezelfde
/// instellingen. Nagebouwd uit Ryujinx: SDL2/SDL3Driver, SDL2/SDL3GamepadDriver, SDL2/SDL3Gamepad en SDL2/SDL3JoyCon.
/// </summary>
sealed class Sdl : IDisposable
{
    const uint InitJoystick = 0x200, InitGamepad = 0x2000, InitEvents = 0x4000;
    const string JoyConLeft = "Nintendo Switch Joy-Con (L)", JoyConRight = "Nintendo Switch Joy-Con (R)";

    [StructLayout(LayoutKind.Sequential)]
    internal struct RawGuid { public ulong A, B; }

    // Dezelfde vormen voor SDL2 en SDL3; bool is een int in SDL2 en een byte in SDL3 (daarom overal het laagste byte).
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] internal delegate int IntFn();
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate void VoidFn();
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate int InitFn(uint flags);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate void RangeFn(uint first, uint last);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate int HintFn([MarshalAs(UnmanagedType.LPUTF8Str)] string name, [MarshalAs(UnmanagedType.LPUTF8Str)] string value);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate int FileFn([MarshalAs(UnmanagedType.LPUTF8Str)] string file);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate nint RwFn([MarshalAs(UnmanagedType.LPUTF8Str)] string file, [MarshalAs(UnmanagedType.LPUTF8Str)] string mode);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate int MappingsFn(nint rw, int close);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate nint ListFn(out int count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate void PointerFn(nint p);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate RawGuid GuidFn(int id);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate nint IdPointerFn(int id);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate int IdIntFn(int id);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate nint PadPointerFn(nint pad);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate int PadIntFn(nint pad, int which);

    readonly nint _lib;
    readonly bool _three;
    readonly string _dataDir;
    readonly Version _version;
    readonly VoidFn _pump, _update, _quit;
    readonly RangeFn _flush;
    readonly IntFn _count;
    readonly ListFn _list;
    readonly PointerFn _free, _close;
    readonly GuidFn _guid;
    readonly IdPointerFn _name, _open;
    readonly IdIntFn _is, _type;
    readonly PadIntFn _button, _axis, _label, _sensor;
    readonly PadPointerFn _serial;

    /// <summary>Een gevonden controller, in de volgorde van SDL. Id = zoals Ryujinx hem noemt.</summary>
    sealed record Found(int Instance, string Id, string Name, int Type);
    readonly Dictionary<int, (nint Pad, Dictionary<string, int> Face, bool Motion, string Address)> _opened = new();

    /// <summary>Het pad van de dll, SDL3 eerst (een map met allebei is een bijgewerkte Ryujinx).</summary>
    public static string Find(string folder) =>
        new[] { "SDL3.dll", "SDL2.dll" }.Select(x => Path.Combine(folder ?? "", x)).FirstOrDefault(File.Exists);

    /// <summary>Null = geen dll, of hij wil niet starten.</summary>
    public static Sdl Open(string folder, string dataDir, Version version)
    {
        if (Find(folder) is not { } dll || !NativeLibrary.TryLoad(Path.GetFullPath(dll), out var lib))
            return null;
        try
        {
            var sdl = new Sdl(lib, Path.GetFileName(dll) == "SDL3.dll", dataDir, version);
            return sdl.Start() ? sdl : null;
        }
        catch (EntryPointNotFoundException)
        {
            return null;
        }
    }

    Sdl(nint lib, bool three, string dataDir, Version version)
    {
        // Onbekende versie (een eigen bouwsel): doen als de nieuwste met deze dll.
        (_lib, _three, _dataDir, _version) = (lib, three, dataDir, version ?? (three ? new Version(99, 0) : new Version(1, 3, 3)));
        _pump = Get<VoidFn>("SDL_PumpEvents");
        _flush = Get<RangeFn>("SDL_FlushEvents");
        _quit = Get<VoidFn>("SDL_Quit");
        _free = Get<PointerFn>("SDL_free");
        // Niet in elke SDL2: dan maar zonder.
        if (NativeLibrary.TryGetExport(lib, three ? "SDL_GetGamepadSerial" : "SDL_GameControllerGetSerial", out var serial))
            _serial = Marshal.GetDelegateForFunctionPointer<PadPointerFn>(serial);
        if (three)
        {
            _update = Get<VoidFn>("SDL_UpdateGamepads");
            _list = Get<ListFn>("SDL_GetJoysticks");
            _guid = Get<GuidFn>("SDL_GetJoystickGUIDForID");
            _name = Get<IdPointerFn>("SDL_GetGamepadNameForID");
            _is = Get<IdIntFn>("SDL_IsGamepad");
            _type = Get<IdIntFn>("SDL_GetGamepadTypeForID");
            _open = Get<IdPointerFn>("SDL_OpenGamepad");
            _close = Get<PointerFn>("SDL_CloseGamepad");
            _button = Get<PadIntFn>("SDL_GetGamepadButton");
            _axis = Get<PadIntFn>("SDL_GetGamepadAxis");
            _label = Get<PadIntFn>("SDL_GetGamepadButtonLabel");
            _sensor = Get<PadIntFn>("SDL_GamepadHasSensor");
        }
        else
        {
            _update = Get<VoidFn>("SDL_GameControllerUpdate");
            _count = Get<IntFn>("SDL_NumJoysticks");
            _guid = Get<GuidFn>("SDL_JoystickGetDeviceGUID");
            _name = Get<IdPointerFn>("SDL_GameControllerNameForIndex");
            _is = Get<IdIntFn>("SDL_IsGameController");
            _type = Get<IdIntFn>("SDL_GameControllerTypeForIndex");
            _open = Get<IdPointerFn>("SDL_GameControllerOpen");
            _close = Get<PointerFn>("SDL_GameControllerClose");
            _button = Get<PadIntFn>("SDL_GameControllerGetButton");
            _axis = Get<PadIntFn>("SDL_GameControllerGetAxis");
            _sensor = Get<PadIntFn>("SDL_GameControllerHasSensor");
        }
    }

    /// <summary>Alleen een Bluetooth-adres (PlayStation en Nintendo geven dat ook via de kabel). Andere nummers zeggen niets over gelijk zijn.</summary>
    internal static string AddressOf(string serial)
    {
        var text = string.Concat((serial ?? "").Where(char.IsAsciiLetterOrDigit)).ToLowerInvariant();
        return text.Length == 12 && text.All(char.IsAsciiHexDigit) && text.Distinct().Count() > 1 ? text : null;
    }

    internal T Get<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(_lib, name));

    static bool Yes(int value) => (value & 0xFF) != 0;

    /// <summary>Zelfde instellingen als Ryujinx. Zonder beeld en geluid: die doen voor controllers niets.</summary>
    bool Start()
    {
        var hint = Get<HintFn>("SDL_SetHint");
        if (_three)
            hint("SDL_JOYSTICK_ENHANCED_REPORTS", "1");
        else
        {
            hint("SDL_JOYSTICK_HIDAPI_PS4_RUMBLE", "1");
            hint("SDL_JOYSTICK_HIDAPI_PS5_RUMBLE", "1");
        }
        hint("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1");
        hint("SDL_JOYSTICK_HIDAPI_SWITCH_HOME_LED", "0");
        hint("SDL_JOYSTICK_HIDAPI_JOY_CONS", "1");
        if (JoyConPairs)
            hint("SDL_JOYSTICK_HIDAPI_COMBINE_JOY_CONS", "0");
        Get<VoidFn>("SDL_SetMainReady")();
        var started = Get<InitFn>("SDL_Init")(InitEvents | InitJoystick | InitGamepad);
        if (_three ? !Yes(started) : started != 0)
            return false;
        // De lijst met controllers die Ryujinx zelf ook inleest.
        var file = Path.Combine(_dataDir, _three ? "gamecontrollerdb.txt" : "SDL_GameControllerDB.txt");
        if (File.Exists(file))
        {
            if (_three)
                Get<FileFn>("SDL_AddGamepadMappingsFromFile")(file);
            else if (Get<RwFn>("SDL_RWFromFile")(file, "rb") is var rw and not 0)
                Get<MappingsFn>("SDL_GameControllerAddMappingsFromRW")(rw, 1);
        }
        return true;
    }

    public void Restart()
    {
        CloseAll();
        _quit();
        Start();
    }

    public void Dispose()
    {
        CloseAll();
        _quit();
        // De dll blijft geladen: het proces stopt toch, en achtergronddraden van SDL kunnen er nog in zitten.
    }

    public void Pump()
    {
        _pump();
        _flush(0, 0xFFFF);   // de meldingen zelf zijn niet nodig: anders loopt de rij vol
        _update();
    }

    // ---- wie er zijn ----

    /// <summary>Vanaf 1.3.30 (ook 1.3.1 tot en met 1.3.3): geen CRC in de id, en twee losse Joy-Cons zijn samen een controller.</summary>
    bool Canary(int build) => _version.Major > 1 || _version is { Major: 1, Minor: > 3 } || _version is { Major: 1, Minor: 3 } && _version.Build >= build;
    bool JoyConPairs => Canary(30) || _version is { Major: 1, Minor: 3, Build: >= 1 and < 10 };

    /// <summary>De GUID zoals Ryujinx hem schrijft. Canary 1.3.206 tot en met 1.3.219 draaiden de eerste drie delen niet om.</summary>
    string GuidText(RawGuid raw)
    {
        var bytes = new byte[16];
        BitConverter.TryWriteBytes(bytes, raw.A);
        BitConverter.TryWriteBytes(bytes.AsSpan(8), raw.B);
        var straight = _three && Canary(206) && !Canary(220);
        var text = new Guid(bytes, straight).ToString();
        return JoyConPairs ? "0000" + text[4..] : text;
    }

    List<Found> Raw()
    {
        var ids = new List<int>();
        if (_three)
        {
            var p = _list(out var count);
            for (int i = 0; p != 0 && i < count; i++)
                ids.Add(Marshal.ReadInt32(p, i * 4));
            if (p != 0)
                _free(p);
        }
        else
            ids.AddRange(Enumerable.Range(0, Math.Max(0, _count())));
        var found = new List<Found>();
        foreach (var id in ids)
        {
            if (!Yes(_is(id)))
                continue;
            var guid = _guid(id);
            if (guid is { A: 0, B: 0 })
                continue;
            var text = GuidText(guid);
            int index = 0;
            while (found.Any(f => f.Id == $"{index}-{text}"))
                index++;
            found.Add(new Found(id, $"{index}-{text}", Marshal.PtrToStringUTF8(_name(id)) ?? "", _type(id)));
        }
        return found;
    }

    /// <summary>De apparaten zoals Ryujinx ze ziet: gewone controllers en paren Joy-Cons, daarna losse Joy-Cons.</summary>
    List<(PadDevice Device, Found[] Parts)> Current()
    {
        var gamepads = new List<(PadDevice, Found[])>();
        var loose = new List<Found>();
        foreach (var f in Raw())
        {
            if (!JoyConPairs || f.Name is not (JoyConLeft or JoyConRight))
            {
                gamepads.Add((new PadDevice(f.Id, f.Name, KindOf(f)), [f]));
                continue;
            }
            var other = loose.FirstOrDefault(x => x.Name != f.Name);
            if (other == null)
            {
                loose.Add(f);
                continue;
            }
            loose.Remove(other);
            var (left, right) = f.Name == JoyConLeft ? (f, other) : (other, f);
            var id = _three && Canary(252) ? $"{left.Id}_{right.Id}" : "JoyConPair";
            if (gamepads.All(g => g.Item1.Id != id))
                gamepads.Add((new PadDevice(id, "Nintendo Switch Dual Joy-Con (L/R)", PadKind.JoyCons), [left, right]));
        }
        gamepads.AddRange(loose.Select(f => (new PadDevice(f.Id, f.Name, KindOf(f)), new[] { f })));
        return gamepads;
    }

    public List<PadDevice> List() => Current().Select(x => x.Device with { Motion = Motion(x.Parts), Address = x.Parts is [var one] && _opened.TryGetValue(one.Instance, out var open) ? open.Address : null }).ToList();

    bool? Motion(Found[] parts)
    {
        var open = parts.Where(p => _opened.ContainsKey(p.Instance)).Select(p => _opened[p.Instance].Motion).ToList();
        return open.Count == 0 ? null : open.Contains(true);
    }

    PadKind KindOf(Found f)
    {
        if (f.Name == JoyConLeft)
            return PadKind.JoyConLeft;
        if (f.Name == JoyConRight)
            return PadKind.JoyConRight;
        // SDL_GamepadType en SDL_GameControllerType hebben elk hun eigen nummers.
        return (_three, f.Type) switch
        {
            (true, 2 or 3) or (false, 1 or 2) => PadKind.Xbox,
            (true, 4 or 5 or 6) or (false, 3 or 4 or 7) => PadKind.PlayStation,
            (true, 7) or (false, 5) => PadKind.SwitchPro,
            (true, 8) or (false, 11) => PadKind.JoyConLeft,
            (true, 9) or (false, 12) => PadKind.JoyConRight,
            (true, 10) or (false, 13) => PadKind.JoyCons,
            _ => PadKind.Other,
        };
    }

    /// <summary>Wachten tot de lijst een halve seconde gelijk blijft (sommige drivers melden een controller iets later), hoogstens 2,5 s.</summary>
    public List<PadDevice> Settle(Func<bool> stop)
    {
        var start = Environment.TickCount64;
        var changed = start;
        var last = "";
        while (true)
        {
            Pump();
            var now = List();
            var text = string.Join("|", now.Select(x => x.Id));
            if (text != last)
                (last, changed) = (text, Environment.TickCount64);
            if (stop() || Environment.TickCount64 - changed >= 500 || Environment.TickCount64 - start >= 2500)
                return now;
            Thread.Sleep(25);
        }
    }

    // ---- wat er is ingedrukt ----

    public void OpenAll()
    {
        foreach (var f in Current().SelectMany(x => x.Parts))
            if (!_opened.ContainsKey(f.Instance) && _open(f.Instance) is var pad and not 0)
                _opened[f.Instance] = (pad, FaceButtons(pad), Yes(_sensor(pad, 1)) && Yes(_sensor(pad, 2)),   // versnelling en draaien, zoals Ryujinx
                    AddressOf(_serial == null ? null : Marshal.PtrToStringUTF8(_serial(pad))));
    }

    void CloseAll()
    {
        foreach (var (pad, _, _, _) in _opened.Values)
            _close(pad);
        _opened.Clear();
    }

    /// <summary>
    /// A, B, X en Y gaan over de letter op de knop (Cross = A enz.), behalve in Canary 1.3.206 tot en met 1.3.220: daar over de plek.
    /// SDL2 regelt de letters zelf.
    /// </summary>
    Dictionary<string, int> FaceButtons(nint pad)
    {
        if (!_three)
            return new() { ["A"] = 0, ["B"] = 1, ["X"] = 2, ["Y"] = 3 };
        var place = new Dictionary<string, int> { ["A"] = 1, ["B"] = 0, ["X"] = 3, ["Y"] = 2 };
        if (!Canary(221))
            return place;
        var letters = new Dictionary<string, int>();
        for (int i = 0; i < 4; i++)
        {
            var name = (_label(pad, i) & 0xFF) switch { 1 or 5 => "A", 2 or 6 => "B", 3 or 7 => "X", 4 or 8 => "Y", _ => null };
            if (name != null)
                letters[name] = i;
        }
        return letters.Count == 4 ? letters : place;
    }

    static readonly (string Name, int Button)[] s_buttons =
    [
        ("Minus", 4), ("Guide", 5), ("Plus", 6), ("LeftStick", 7), ("RightStick", 8), ("LeftShoulder", 9), ("RightShoulder", 10),
        ("DpadUp", 11), ("DpadDown", 12), ("DpadLeft", 13), ("DpadRight", 14), ("Misc1", 15), ("Paddle1", 16), ("Paddle2", 17),
        ("Paddle3", 18), ("Paddle4", 19), ("Touchpad", 20),
    ];
    // Een losse helft wordt rechtop gehouden; SDL meldt hem liggend. Tabellen uit SDL3JoyCon.cs en SDL2JoyCon.cs.
    static readonly (string Name, int Three, int Two)[] s_left =
    [
        ("LeftStick", 7, 7), ("DpadUp", 2, 3), ("DpadDown", 1, 0), ("DpadLeft", 0, 1), ("DpadRight", 3, 2), ("Minus", 6, 6),
        ("LeftShoulder", 17, 17), ("LeftTrigger", 19, 19), ("SingleRightTrigger0", 10, 10), ("SingleLeftTrigger0", 9, 9),
    ];
    static readonly (string Name, int Three, int Two)[] s_right =
    [
        ("RightStick", 7, 7), ("A", 0, 1), ("B", 2, 3), ("X", 1, 0), ("Y", 3, 2), ("Plus", 6, 6),
        ("RightShoulder", 16, 16), ("RightTrigger", 18, 18), ("SingleRightTrigger1", 10, 10), ("SingleLeftTrigger1", 9, 9),
    ];

    float Axis(nint pad, int axis) => Math.Clamp((short)_axis(pad, axis) / 32767f, -1, 1);

    public IEnumerable<PadState> States()
    {
        foreach (var (device, parts) in Current())
        {
            var down = new List<string>();
            float lx = 0, ly = 0, rx = 0, ry = 0;
            foreach (var part in parts)
            {
                if (!_opened.TryGetValue(part.Instance, out var open))
                    continue;
                var pad = open.Pad;
                if (JoyConPairs && part.Name is JoyConLeft or JoyConRight)
                {
                    var isLeft = part.Name == JoyConLeft;
                    down.AddRange((isLeft ? s_left : s_right).Where(b => Yes(_button(pad, _three ? b.Three : b.Two))).Select(b => b.Name));
                    // Een kwartslag gedraaid, zoals SDL3JoyCon.GetStick.
                    if (isLeft)
                        (lx, ly) = (-Axis(pad, 1), Axis(pad, 0));
                    else
                        (rx, ry) = (Axis(pad, 1), -Axis(pad, 0));
                    continue;
                }
                down.AddRange(open.Face.Where(b => Yes(_button(pad, b.Value))).Select(b => b.Key));
                down.AddRange(s_buttons.Where(b => Yes(_button(pad, b.Button))).Select(b => b.Name));
                if (Axis(pad, 4) > 0.5f)
                    down.Add("LeftTrigger");
                if (Axis(pad, 5) > 0.5f)
                    down.Add("RightTrigger");
                (lx, ly, rx, ry) = (Axis(pad, 0), Axis(pad, 1), Axis(pad, 2), Axis(pad, 3));
            }
            if (lx * lx + ly * ly > 0.5f)
                down.Add("JoyLeft");
            if (rx * rx + ry * ry > 0.5f)
                down.Add("JoyRight");
            static float Step(float v) => MathF.Round(v * 50) / 50;   // niet voor elke trilling een regel
            yield return new PadState(device.Id, down, Step(lx), Step(ly), Step(rx), Step(ry));
        }
    }
}
