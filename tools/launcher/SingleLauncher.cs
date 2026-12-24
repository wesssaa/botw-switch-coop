using System.Runtime.InteropServices;
using System.Text;

namespace BotwCoopLauncher;

/// <summary>
/// Eén launcher per werkmap. Een tweede zou zijn oude instellingen over die van de eerste schrijven (ook welk eigen profiel
/// na de co-op terug moet). Wie hem nog eens opent, krijgt het venster dat er al is.
/// </summary>
static class SingleLauncher
{
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern int RegisterWindowMessage(string name);

    [DllImport("user32.dll")]
    static extern bool PostMessage(IntPtr window, int message, IntPtr w, IntPtr l);

    [DllImport("user32.dll")]
    static extern bool AllowSetForegroundWindow(int process);

    /// <summary>Vraag aan alle vensters: is hier een launcher met deze werkmap (<see cref="Key"/>)?</summary>
    public static readonly int ShowMessage = RegisterWindowMessage("BotwCoopLauncher-show");

    static Mutex s_mine;

    /// <summary>Vast getal voor de werkmap (string.GetHashCode verschilt per proces).</summary>
    public static int Key => BitConverter.ToInt32(System.Security.Cryptography.SHA256.HashData(
        Encoding.UTF8.GetBytes(Path.GetFullPath(Settings.WorkDir).ToUpperInvariant())), 0) & 0x7fffffff;

    static EventWaitHandle Answer() => new(false, EventResetMode.AutoReset, $"Local\\BotwCoopLauncher-here-{Key}");

    /// <summary>Het open venster antwoordt: de tweede kan weg.</summary>
    public static void Here()
    {
        using var answer = Answer();
        answer.Set();
    }

    /// <summary>
    /// Waar = deze launcher mag open. Is er een die net sluit (bijwerken), dan wacht hij daarop. Antwoordt er niemand, dan
    /// gaat hij na <paramref name="patience"/> toch open: liever twee dan geen.
    /// </summary>
    public static bool Claim(TimeSpan patience)
    {
        var mutex = new Mutex(false, $"Local\\BotwCoopLauncher-open-{Key}");
        using var answer = Answer();
        var start = Environment.TickCount64;
        while (true)
        {
            try
            {
                // Eerst een seconde rust: na bijwerken opent de nieuwe terwijl de oude nog net dicht moet.
                if (mutex.WaitOne(1000))
                    break;
            }
            catch (AbandonedMutexException)
            {
                break;   // de vorige is afgebroken: het slot is nu van ons
            }
            if (Environment.TickCount64 - start > patience.TotalMilliseconds)
                break;
            AllowSetForegroundWindow(-1);
            PostMessage(0xffff, ShowMessage, Key, 0);
            if (answer.WaitOne(300))
            {
                mutex.Dispose();
                return false;
            }
        }
        s_mine = mutex;   // vasthouden tot het proces stopt
        return true;
    }
}
