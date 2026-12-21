using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;

namespace BotwCoopLauncher;

// Consolevenster van de launcher voor de uitvoer van Ryujinx. De launcher leest die uitvoer om ryujinx.log te schrijven
// (voor "Logboeken om te sturen"); daardoor bleef het eigen consolevenster van Ryujinx leeg. Nu krijgt Ryujinx geen eigen
// venster en toont de launcher elke regel hier: de gewone Ryujinx-regels plus die van de mod.
static class GameConsole
{
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool AllocConsole();
    [DllImport("kernel32.dll")] static extern bool FreeConsole();
    [DllImport("kernel32.dll")] static extern IntPtr GetConsoleWindow();
    [DllImport("kernel32.dll")] static extern bool SetConsoleTitle(string title);
    [DllImport("kernel32.dll")] static extern bool SetConsoleOutputCP(uint cp);
    [DllImport("user32.dll")] static extern IntPtr GetSystemMenu(IntPtr hWnd, bool revert);
    [DllImport("user32.dll")] static extern bool DeleteMenu(IntPtr menu, uint position, uint flags);

    static readonly object Gate = new();
    static TextWriter _out;
    static int _users;
    static bool _allocated;

    // Opent het venster (een keer, ook als twee spellen tegelijk lopen). Faalt stil: zonder console speelt het spel gewoon.
    public static void Open(string title)
    {
        lock (Gate)
        {
            _users++;
            if (_out != null)
                return;
            try
            {
                // Al een console (launcher vanaf de opdrachtregel): die gebruiken en later niet loskoppelen.
                if (GetConsoleWindow() == IntPtr.Zero)
                {
                    if (!AllocConsole())
                        return;
                    _allocated = true;
                    SetConsoleOutputCP(65001);
                    SetConsoleTitle(title);
                    // Sluiten met het kruisje zou ook de launcher afsluiten (Windows stopt het hele proces):
                    // de knop verdwijnt, het venster gaat vanzelf dicht als het spel stopt.
                    var window = GetConsoleWindow();
                    if (window != IntPtr.Zero)
                        DeleteMenu(GetSystemMenu(window, false), 0xF060 /* SC_CLOSE */, 0 /* MF_BYCOMMAND */);
                }
                // Na AllocConsole wijst de standaarduitvoer van een venster-app naar de nieuwe console.
                _out = new StreamWriter(Console.OpenStandardOutput(), new UTF8Encoding(false)) { AutoFlush = true };
            }
            catch
            {
                _out = null;
            }
        }
    }

    public static void WriteLine(string line)
    {
        lock (Gate)
        {
            // Geen volledige IP-adressen in beeld (streamen); ryujinx.log zelf blijft volledig.
            try { _out?.WriteLine(Privacy.Mask(line)); }
            catch { _out = null; }
        }
    }

    public static void Close()
    {
        lock (Gate)
        {
            if (--_users > 0)
                return;
            _users = 0;
            if (_out == null)
                return;
            try { _out.Dispose(); } catch { }
            _out = null;
            if (_allocated)
                FreeConsole();
            _allocated = false;
        }
    }
}
