using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace BotwCoopLauncher;

/// <summary>Een apparaat in de koppelstand. Number geldt alleen binnen dit zoeken; het adres blijft in het hulpproces.</summary>
sealed record NearbyDevice(int Number, string Name);

/// <summary>
/// Bluetooth-controllers in de buurt zoeken en koppelen, ook Bluetooth LE (Stadia, nieuwere Xbox). Net als <see cref="ControllerScan"/>
/// in een eigen kort proces (deze exe met --bluetooth): een fout in een driver raakt de launcher niet. Er wordt nooit uit zichzelf
/// gekoppeld, alleen na een klik.
/// </summary>
sealed class BluetoothScan : IDisposable
{
    public const string Option = "--bluetooth";
    public enum Radio { Unknown, On, Off, None, Failed }

    public event Action Changed;
    /// <summary>Het koppelen is klaar; waar = gelukt.</summary>
    public event Action<bool> Paired;

    public Radio State { get; private set; }
    public List<NearbyDevice> Nearby { get; private set; } = [];

    readonly Process _process;
    readonly SynchronizationContext _ui = SynchronizationContext.Current;
    volatile bool _disposed;

    /// <param name="start">Onwaar = alleen voor tests: regels komen via <see cref="Line"/>.</param>
    public BluetoothScan(bool start = true)
    {
        if (!start)
            return;
        var info = new ProcessStartInfo(Environment.ProcessPath)
        {
            UseShellExecute = false, CreateNoWindow = true, RedirectStandardInput = true, RedirectStandardOutput = true, StandardOutputEncoding = Encoding.UTF8,
        };
        info.ArgumentList.Add(Option);
        try { _process = Process.Start(info); }
        catch (Exception e) when (e is System.ComponentModel.Win32Exception or InvalidOperationException) { }
        if (_process == null)
            State = Radio.Failed;
        else
            _ = Task.Run(Read);
    }

    void Read()
    {
        try
        {
            while (_process.StandardOutput.ReadLine() is { } line && !_disposed)
                Post(() => Line(line));
        }
        catch (Exception e) when (e is IOException or ObjectDisposedException or InvalidOperationException) { }
        Post(() => Line("""{"radio":"Failed"}"""));   // gestopt terwijl we nog kijken
    }

    void Post(Action what) => _ui.Post(_ => { if (!_disposed) what(); }, null);

    internal void Line(string line)
    {
        JsonObject o;
        try { o = JsonNode.Parse(line) as JsonObject; }
        catch (JsonException) { return; }
        if (Enum.TryParse<Radio>((string)o?["radio"], out var state))
        {
            State = state;
            if (state != Radio.On)
                Nearby = [];
            if (state == Radio.Failed)
                Paired?.Invoke(false);
        }
        else if (o?["nearby"] is JsonArray all)
            Nearby = all.OfType<JsonObject>().Select(x => new NearbyDevice((int)x["number"], (string)x["name"])).ToList();
        else if (o?["paired"] is JsonValue paired)
            Paired?.Invoke((bool)paired);
        Changed?.Invoke();
    }

    public void Pair(NearbyDevice device)
    {
        try
        {
            _process?.StandardInput.WriteLine(device.Number);
            _process?.StandardInput.Flush();
        }
        catch (Exception e) when (e is IOException or InvalidOperationException or ObjectDisposedException) { Paired?.Invoke(false); }
    }

    public void Dispose()
    {
        if (_disposed)
            return;
        _disposed = true;
        if (_process == null)
            return;
        _ = Task.Run(() =>
        {
            try { _process.StandardInput.Close(); } catch (Exception e) when (e is IOException or InvalidOperationException) { }
            try
            {
                if (!_process.WaitForExit(1500))
                    _process.Kill();
            }
            catch (Exception e) when (e is InvalidOperationException or System.ComponentModel.Win32Exception) { }
            _process.Dispose();
        });
    }

    /// <summary>Lijkt dit op een controller? In de buurt staan ook telefoons, tv's en koptelefoons, soms van de buren.</summary>
    internal static bool LooksLikeController(string name) => Regex.IsMatch(name ?? "",
        @"controller|game ?pad|joy-?con|joystick|xbox|dualsense|dualshock|stadia|8bitdo|gamesir|gulikit|\bpro con\b", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);

    // ---- het hulpproces ----

    /// <summary>--bluetooth : meldt per regel JSON of Bluetooth aan staat en wat er in de buurt is; een regel met een nummer = koppelen. Stopt als de invoer sluit.</summary>
    public static int Helper()
    {
        // De hoofddraad van de launcher is er een voor vensters (STA); zonder venster komen de meldingen van Windows daar niet zeker aan.
        var code = 1;
        var worker = new Thread(() => code = Work());
        worker.SetApartmentState(ApartmentState.MTA);
        worker.Start();
        worker.Join();
        return code;
    }

    static int Work()
    {
        using var output = new StreamWriter(Console.OpenStandardOutput(), new UTF8Encoding(false)) { AutoFlush = true };
        var asked = new System.Collections.Concurrent.ConcurrentQueue<int>();
        var stop = false;
        new Thread(() =>
        {
            try
            {
                using var input = new StreamReader(Console.OpenStandardInput());
                while (input.ReadLine() is { } line)
                    if (int.TryParse(line, out var number))
                        asked.Enqueue(number);
            }
            catch (IOException) { }
            Volatile.Write(ref stop, true);
            Thread.Sleep(1000);
            Process.GetCurrentProcess().Kill();   // Windows houdt een aanroep vast
        }) { IsBackground = true }.Start();
        try
        {
            var windows = new WinBluetooth();
            string radio = null, nearby = null;
            for (long next = 0; !Volatile.Read(ref stop); Thread.Sleep(100))
            {
                if (Environment.TickCount64 >= next)
                {
                    next = Environment.TickCount64 + 2000;
                    var state = windows.State();
                    if (state == Radio.On)
                        windows.Search();
                    else if (state != Radio.Unknown)
                        windows.StopSearch();   // gaat Bluetooth weer aan, dan opnieuw
                    if (radio != state.ToString())
                        output.WriteLine(new JsonObject { ["radio"] = radio = state.ToString() }.ToJsonString());
                }
                var list = new JsonObject
                {
                    ["seen"] = windows.Seen,   // ook wat geen controller is, alleen het aantal: voor de test
                    ["nearby"] = new JsonArray(windows.Nearby().Where(d => LooksLikeController(d.Name)).Select(d => (JsonNode)new JsonObject { ["number"] = d.Number, ["name"] = d.Name }).ToArray()),
                }.ToJsonString();
                if (nearby != list)
                    output.WriteLine(nearby = list);
                if (asked.TryDequeue(out var number))
                    output.WriteLine(new JsonObject { ["paired"] = windows.Pair(number, () => Volatile.Read(ref stop)) }.ToJsonString());
            }
            return 0;
        }
        catch (IOException)
        {
            return 0;   // de launcher is weg
        }
        catch (Exception e) when (e is COMException or DllNotFoundException or EntryPointNotFoundException or UnauthorizedAccessException or InvalidCastException or NotImplementedException)
        {
            return 1;   // dit Windows kan het niet: de launcher biedt dan het venster van Windows aan
        }
    }
}

/// <summary>
/// De Bluetooth-onderdelen van Windows zelf (WinRT: DeviceWatcher, custom pairing, Radio), rechtstreeks aangeroepen. Het gewone
/// pakket van Microsoft hiervoor maakt de exe ongeveer 25 MB groter. De nummers zijn de plekken in de tabel van elke interface, in de
/// volgorde van C:\Windows\System32\WinMetadata (6 = de eerste eigen methode).
/// </summary>
sealed unsafe class WinBluetooth
{
    [DllImport("combase.dll")] static extern int RoInitialize(int type);
    [DllImport("combase.dll", CharSet = CharSet.Unicode)] static extern int WindowsCreateString(string text, int length, out nint handle);
    [DllImport("combase.dll")] static extern int WindowsDeleteString(nint handle);
    [DllImport("combase.dll")] static extern char* WindowsGetStringRawBuffer(nint handle, out int length);
    [DllImport("combase.dll")] static extern int RoGetActivationFactory(nint name, in Guid iid, out nint factory);

    static readonly Guid s_enumeration = new("493b4f34-a84f-45fd-9167-15d1cb1bd1f9"), s_classic = new("c29e8e2f-4e14-4477-aa1b-b8b47e5b7ece"),
        s_le = new("5f12c06b-3bac-43e8-ad16-563271bd41c2"), s_radios = new("5fb6a12e-67cb-46ae-aae9-65919f86eff4"), s_info2 = new("f156a638-7997-48d9-a10c-269d46533f48"),
        s_pairing2 = new("f68612fd-0aee-4328-85cc-1c742bb1790d"), s_asyncInfo = new("00000036-0000-0000-c000-000000000046"),
        s_unknown = new("00000000-0000-0000-c000-000000000046"), s_agile = new("94ea2b94-e9cc-49e0-c0ff-ee64ca8f5b90");

    // De soorten meldingen (TypedEventHandler met deze afzender en inhoud); Windows vraagt ernaar bij het aanmelden.
    static readonly Guid[] s_handlers = [new("906f1254-79ad-54fc-93c4-cdb99b437899"), new("03c5a07b-990c-5d09-b0b8-5734eaa38222"), new("fa65231f-4178-5de1-b2cc-03e22d7702b4")];

    sealed class Item { public int Number; public nint Info; public string Name; }
    static readonly Dictionary<string, Item> s_items = new();   // sleutel = id van Windows; alles hieronder achter lock(s_items)
    static int s_last;
    readonly List<nint> _watchers = [];

    public WinBluetooth() => Marshal.ThrowExceptionForHR(RoInitialize(1) is var hr && hr == unchecked((int)0x80010106) ? 0 : hr);

    // ---- aanroepen ----

    static void* Slot(nint self, int slot) => (*(void***)self)[slot];
    static void Check(int hr) => Marshal.ThrowExceptionForHR(hr);

    static nint Pointer(nint self, int slot)
    {
        nint result;
        Check(((delegate* unmanaged[Stdcall]<nint, nint*, int>)Slot(self, slot))(self, &result));
        return result;
    }

    static int Number(nint self, int slot)
    {
        int result;
        Check(((delegate* unmanaged[Stdcall]<nint, int*, int>)Slot(self, slot))(self, &result));
        return result;
    }

    static void Call(nint self, int slot) => Check(((delegate* unmanaged[Stdcall]<nint, int>)Slot(self, slot))(self));

    static string Text(nint self, int slot)
    {
        var handle = Pointer(self, slot);
        try { return new string(WindowsGetStringRawBuffer(handle, out var length), 0, length); }
        finally { _ = WindowsDeleteString(handle); }
    }

    static nint As(nint self, in Guid iid)
    {
        Check(Marshal.QueryInterface(self, in iid, out var result));
        return result;
    }

    static nint Factory(string name, in Guid iid)
    {
        Check(WindowsCreateString(name, name.Length, out var handle));
        try
        {
            Check(RoGetActivationFactory(handle, in iid, out var factory));
            return factory;
        }
        finally { _ = WindowsDeleteString(handle); }
    }

    /// <summary>Wacht op een IAsyncOperation en geeft het antwoord; 0 = gestopt of te lang.</summary>
    static nint Wait(nint operation, int seconds, Func<bool> stop)
    {
        var info = As(operation, s_asyncInfo);
        try
        {
            for (var end = Environment.TickCount64 + seconds * 1000L; Number(info, 7) == 0; Thread.Sleep(50))
                if (Environment.TickCount64 > end || stop())
                {
                    Call(info, 9);   // Cancel
                    return 0;
                }
            return Number(info, 7) == 1 ? Pointer(operation, 8) : 0;
        }
        finally
        {
            Marshal.Release(info);
            Marshal.Release(operation);
        }
    }

    // ---- staat Bluetooth aan ----

    public BluetoothScan.Radio State()
    {
        var statics = Factory("Windows.Devices.Radios.Radio", s_radios);
        nint list = 0;
        try
        {
            list = Wait(Pointer(statics, 6), 10, () => false);
            if (list == 0)
                return BluetoothScan.Radio.Unknown;
            var result = BluetoothScan.Radio.None;
            for (int i = 0, count = Number(list, 7); i < count; i++)
            {
                nint radio;
                Check(((delegate* unmanaged[Stdcall]<nint, uint, nint*, int>)Slot(list, 6))(list, (uint)i, &radio));
                if (Number(radio, 11) == 3)
                    result = Number(radio, 9) == 1 ? BluetoothScan.Radio.On : result == BluetoothScan.Radio.On ? result : BluetoothScan.Radio.Off;
                Marshal.Release(radio);
            }
            return result;
        }
        finally
        {
            if (list != 0)
                Marshal.Release(list);
            Marshal.Release(statics);
        }
    }

    // ---- zoeken ----

    enum Event { Added, Updated, Removed, Pairing }

    /// <summary>Begint met zoeken naar apparaten die nog niet gekoppeld zijn, gewoon en LE. Loopt door tot het proces stopt.</summary>
    public void Search()
    {
        if (_watchers.Count > 0)
            return;
        var enumeration = Factory("Windows.Devices.Enumeration.DeviceInformation", s_enumeration);
        foreach (var (name, iid) in new[] { ("Windows.Devices.Bluetooth.BluetoothDevice", s_classic), ("Windows.Devices.Bluetooth.BluetoothLEDevice", s_le) })
        {
            var statics = Factory(name, iid);
            nint filter, watcher;
            Check(((delegate* unmanaged[Stdcall]<nint, byte, nint*, int>)Slot(statics, 6))(statics, 0, &filter));   // GetDeviceSelectorFromPairingState(false)
            Check(((delegate* unmanaged[Stdcall]<nint, nint, nint, int, nint*, int>)Slot(enumeration, 9))(enumeration, filter, 0, 5, &watcher));   // 5 = AssociationEndpoint
            _ = WindowsDeleteString(filter);
            Marshal.Release(statics);
            Listen(watcher, 6, Event.Added);
            Listen(watcher, 8, Event.Updated);
            Listen(watcher, 10, Event.Removed);
            Call(watcher, 17);   // Start
            _watchers.Add(watcher);
        }
        Marshal.Release(enumeration);
    }

    public void StopSearch()
    {
        foreach (var watcher in _watchers)
        {
            _ = ((delegate* unmanaged[Stdcall]<nint, int>)Slot(watcher, 18))(watcher);   // Stop; was hij al gestopt, dan is dat ook goed
            Marshal.Release(watcher);
        }
        _watchers.Clear();
        lock (s_items)
        {
            foreach (var item in s_items.Values)
                Marshal.Release(item.Info);
            s_items.Clear();
        }
    }

    public int Seen { get { lock (s_items) return s_items.Count; } }

    public List<NearbyDevice> Nearby()
    {
        lock (s_items)
            return s_items.Values.Where(x => !string.IsNullOrWhiteSpace(x.Name)).OrderBy(x => x.Number).Select(x => new NearbyDevice(x.Number, x.Name.Trim())).ToList();
    }

    // ---- koppelen ----

    /// <summary>Koppelt zoals het venster van Windows, zonder pincode: controllers hebben die niet.</summary>
    public bool Pair(int number, Func<bool> stop)
    {
        nint info;
        lock (s_items)
        {
            if (s_items.Values.FirstOrDefault(x => x.Number == number) is not { } item)
                return false;
            Marshal.AddRef(info = item.Info);
        }
        var held = new List<nint> { info };
        nint Keep(nint p) { held.Add(p); return p; }
        try
        {
            var pairing = Keep(Pointer(Keep(As(info, s_info2)), 7));
            var custom = Keep(Pointer(Keep(As(pairing, s_pairing2)), 7));
            var token = Listen(custom, 9, Event.Pairing);
            nint operation;
            Check(((delegate* unmanaged[Stdcall]<nint, int, nint*, int>)Slot(custom, 6))(custom, 1, &operation));   // 1 = ConfirmOnly
            var result = Wait(operation, 45, stop);
            _ = ((delegate* unmanaged[Stdcall]<nint, long, int>)Slot(custom, 10))(custom, token);
            return result != 0 && Number(Keep(result), 6) is 0 or 3;   // Paired of AlreadyPaired
        }
        catch (Exception e) when (e is COMException or InvalidCastException or UnauthorizedAccessException or NotImplementedException or ArgumentException)
        {
            return false;
        }
        finally
        {
            held.ForEach(p => Marshal.Release(p));
        }
    }

    // ---- meldingen van Windows ----

    /// <summary>Een COM-object met alleen Invoke. Leeft tot het proces stopt: het zijn er een paar.</summary>
    static long Listen(nint source, int slot, Event kind)
    {
        var handler = (nint*)NativeMemory.Alloc(6, (nuint)sizeof(nint));
        handler[0] = (nint)(handler + 2);
        handler[1] = (nint)kind;
        handler[2] = (nint)(delegate* unmanaged[Stdcall]<nint, Guid*, nint*, int>)&QueryInterface;
        handler[3] = handler[4] = (nint)(delegate* unmanaged[Stdcall]<nint, uint>)&Count;
        handler[5] = (nint)(delegate* unmanaged[Stdcall]<nint, nint, nint, int>)&Invoke;
        long token;
        Check(((delegate* unmanaged[Stdcall]<nint, nint, long*, int>)Slot(source, slot))(source, (nint)handler, &token));
        return token;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(System.Runtime.CompilerServices.CallConvStdcall)])]
    static int QueryInterface(nint self, Guid* iid, nint* result)
    {
        var known = *iid == s_unknown || *iid == s_agile || Array.IndexOf(s_handlers, *iid) >= 0;
        *result = known ? self : 0;
        return known ? 0 : unchecked((int)0x80004002);
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(System.Runtime.CompilerServices.CallConvStdcall)])]
    static uint Count(nint self) => 1;

    [UnmanagedCallersOnly(CallConvs = [typeof(System.Runtime.CompilerServices.CallConvStdcall)])]
    static int Invoke(nint self, nint sender, nint args)
    {
        try
        {
            var kind = (Event)((nint*)self)[1];
            if (kind == Event.Pairing)
            {
                if (Number(args, 7) == 1)   // alleen bevestigen: de speler heeft net geklikt
                    Call(args, 9);
                return 0;
            }
            var id = Text(args, 6);
            lock (s_items)
            {
                s_items.TryGetValue(id, out var item);
                switch (kind)
                {
                    case Event.Added when item == null:
                        Marshal.AddRef(args);
                        s_items[id] = new Item { Number = ++s_last, Info = args, Name = Text(args, 7) };
                        break;
                    case Event.Updated when item != null:   // de naam komt vaak pas later
                        Check(((delegate* unmanaged[Stdcall]<nint, nint, int>)Slot(item.Info, 12))(item.Info, args));
                        item.Name = Text(item.Info, 7);
                        break;
                    case Event.Removed when item != null:
                        s_items.Remove(id);
                        Marshal.Release(item.Info);
                        break;
                }
            }
        }
        catch (Exception) { }   // een fout mag nooit terug de code van Windows in
        return 0;
    }
}
