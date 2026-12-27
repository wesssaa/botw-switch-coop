using System.ComponentModel;
using System.Runtime.InteropServices;

namespace BotwCoopLauncher;

/// <summary>
/// Wanneer is Esc van ons, en wanneer van Ryujinx? Zolang de muis vast zit, en tot 1,5 s na het losmaken of na de laatste druk, is hij van
/// ons. Daarna doet hij in Ryujinx weer wat hij altijd deed. Zonder Windows erbij, voor de test.
/// </summary>
sealed class EscapeRule
{
    public const int AfterMs = 1500;
    long _until;
    bool _altDown;
    public bool Ours { get; private set; }

    /// <param name="front">Het spelvenster staat vooraan. Zo niet, dan blijven we overal van af.</param>
    /// <param name="held">De muis zit vast in het spel.</param>
    /// <param name="escape">Esc is ingedrukt: vasthouden telt door, anders zou de herhaling alsnog bij Ryujinx komen.</param>
    public bool Step(bool front, bool held, bool escape, long now)
    {
        if (!front)
            return Ours = false;
        if (held || Ours && escape)
            _until = now + AfterMs;
        return Ours = held || Ours && now < _until;
    }

    /// <summary>Alt gaat nu omlaag terwijl de muis van ons is: Ryujinx moet straks niet zijn menubalk openen.</summary>
    public bool KeepMenuShut(bool alt)
    {
        var start = alt && !_altDown && Ours;
        _altDown = alt;
        return start;
    }
}

/// <summary>
/// Esc en Alt maken de muis los zonder dat Ryujinx er iets mee doet. Geen haak op het toetsenbord: Esc is zolang als nodig een sneltoets
/// van de launcher, en Windows geeft hem dan niet aan het spel. De eigen sneltoetsen van Ryujinx blijven zoals ze zijn. Stopt de launcher,
/// dan haalt Windows de sneltoets zelf weg.
/// Tab doet hetzelfde zolang hij in de indeling staat: in Ryujinx zou hij naar de menubalk springen. En de toets van het overzicht.
/// Alt laten we door, voor Alt+Tab en Alt+F4. Ryujinx opent zijn menubalk alleen als er tijdens Alt geen andere toets kwam; daarom
/// drukken we dan even op een toets die op geen enkel toetsenbord zit en niets doet (VK_NONAME).
/// </summary>
sealed class ReleaseKeys : IDisposable
{
    public const int HotkeyMessage = 0x312;
    const int Escape = 0x1B, TabKey = 9, NoName = 0xFC, Shift = 4;
    readonly IntPtr _window;
    readonly Action<string> _log;
    bool _on, _told;
    readonly Dictionary<int, int> _taken = [];   // plek, toets
    readonly HashSet<int> _failed = [];          // al gemeld

    /// <param name="window">Dit venster krijgt <see cref="HotkeyMessage"/>; alleen vanaf zijn eigen draad gebruiken.</param>
    public ReleaseKeys(IntPtr window, Action<string> log) => (_window, _log) = (window, log);

    public void Take(bool on)
    {
        if (on == _on)
            return;
        _on = on;
        if (!on)
        {
            UnregisterHotKey(_window, 1);
            UnregisterHotKey(_window, 2);
            return;
        }
        // Ook met Shift: dat is rennen. Ctrl+Esc en Alt+Esc zijn van Windows zelf.
        if (!RegisterHotKey(_window, 1, 0, Escape) && !_told)
        {
            _told = true;
            var why = new Win32Exception().Message;
            _log?.Invoke(L.T($"Esc is al van een ander programma ({why}). Maak de muis los met Alt, dan vraagt Ryujinx niet of je wilt stoppen.",
                $"Another program already uses Esc ({why}). Release the mouse with Alt, then Ryujinx does not ask if you want to stop."));
        }
        RegisterHotKey(_window, 2, Shift, Escape);
    }

    /// <summary>Tab voor het menu van het spel. Alt+Tab en Win+Tab blijven van Windows.</summary>
    public void TakeTab(bool on) => Hold(TabId, on ? TabKey : 0);
    /// <summary>De toets van het overzicht (KeyMouseHudKey); 0 = geen.</summary>
    public void TakeOverview(int key) => Hold(OverviewId, key);

    /// <summary>Deze toets, ook met Shift, komt niet meer bij Ryujinx. 0 = weer vrij.</summary>
    void Hold(int id, int key)
    {
        if (_taken.GetValueOrDefault(id) == key)
            return;
        foreach (var (at, shift) in new[] { (id, 0u), (id + 1, (uint)Shift) })
        {
            if (_taken.GetValueOrDefault(id) != 0)
                UnregisterHotKey(_window, at);
            if (key != 0)
                if (!RegisterHotKey(_window, at, shift, (uint)key) && shift == 0 && _failed.Add(key))
                {
                    var (name, why) = (key == TabKey ? "Tab" : $"F{key - 0x6F}", new Win32Exception().Message);
                    _log?.Invoke(L.T($"{name} is al van een ander programma ({why}). Ryujinx krijgt die toets dan ook.",
                        $"Another program already uses {name} ({why}). Ryujinx then gets that key too."));
                }
        }
        _taken[id] = key;
    }

    const int TabId = 3, OverviewId = 5;
    /// <summary>Welke toets was dit (wParam van <see cref="HotkeyMessage"/>)?</summary>
    public static bool IsTab(IntPtr id) => id == TabId || id == TabId + 1;
    public static bool IsEscape(IntPtr id) => id < TabId;

    public static void KeepMenuShut()
    {
        var keys = new INPUT[] { new() { Type = 1, Key = NoName }, new() { Type = 1, Key = NoName, Flags = 2 } };
        _ = SendInput(2, keys, Marshal.SizeOf<INPUT>());
    }

    public void Dispose()
    {
        Take(false);
        TakeTab(false);
        TakeOverview(0);
    }

    /// <summary>INPUT met KEYBDINPUT erin, 64-bits.</summary>
    [StructLayout(LayoutKind.Explicit, Size = 40)]
    struct INPUT
    {
        [FieldOffset(0)] public uint Type;
        [FieldOffset(8)] public ushort Key;
        [FieldOffset(12)] public uint Flags;
    }

    [DllImport("user32.dll", SetLastError = true)] static extern bool RegisterHotKey(IntPtr hwnd, int id, uint modifiers, uint key);
    [DllImport("user32.dll")] static extern bool UnregisterHotKey(IntPtr hwnd, int id);
    [DllImport("user32.dll")] static extern uint SendInput(uint count, INPUT[] inputs, int size);
}
