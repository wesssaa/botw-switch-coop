using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;
using BotwCoopLauncher;

// Het hoofdvenster in het echt: groter, gemaximaliseerd, volledig scherm, in de taakbalk en weer terug. Draait op een eigen
// Windows-bureaublad dat nooit in beeld komt: niemand ziet het en het pakt geen toetsen af van wat er op het scherm staat.
static class WindowTest
{
    public const string Option = "--echt-venster";

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct StartupInfo
    {
        public int Size; public string Reserved, Desktop, Title; public int X, Y, W, H, CharsX, CharsY, Fill, Flags; public short Show, More; public IntPtr Extra, In, Out, Err;
    }
    [StructLayout(LayoutKind.Sequential)] struct ProcessInfo { public IntPtr Process, Thread; public int Id, ThreadId; }
    [DllImport("user32.dll", EntryPoint = "CreateDesktopW", CharSet = CharSet.Unicode, SetLastError = true)] static extern IntPtr CreateDesktop(string name, IntPtr device, IntPtr mode, int flags, uint access, IntPtr security);
    [DllImport("user32.dll")] static extern bool CloseDesktop(IntPtr desktop);
    [DllImport("kernel32.dll", EntryPoint = "CreateProcessW", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool CreateProcess(string app, StringBuilder line, IntPtr a, IntPtr b, bool inherit, int flags, IntPtr env, string dir, ref StartupInfo start, out ProcessInfo made);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr handle);
    [DllImport("user32.dll")] static extern IntPtr SendMessage(IntPtr hwnd, int msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] static extern bool PostMessage(IntPtr hwnd, int msg, IntPtr w, IntPtr l);

    public static void Run(Action<string, bool> check, string dir)
    {
        Directory.CreateDirectory(dir);
        var name = "botwcoop-test-" + Guid.NewGuid().ToString("N")[..8];
        var desktop = CreateDesktop(name, IntPtr.Zero, IntPtr.Zero, 0, 0x10000000 /* GENERIC_ALL */, IntPtr.Zero);
        if (desktop == IntPtr.Zero)
        {
            check("echt venster: eigen bureaublad gemaakt", false);
            return;
        }
        try
        {
            var self = Environment.ProcessPath!;
            var line = new StringBuilder($"\"{self}\"");
            if (Path.GetFileNameWithoutExtension(self).Equals("dotnet", StringComparison.OrdinalIgnoreCase))
                line.Append($" \"{typeof(WindowTest).Assembly.Location}\"");
            line.Append($" {Option} \"{dir}\"");
            var start = new StartupInfo { Desktop = @"winsta0\" + name };
            start.Size = Marshal.SizeOf<StartupInfo>();
            if (!CreateProcess(null, line, IntPtr.Zero, IntPtr.Zero, false, 0x08000000 /* geen console */, IntPtr.Zero, null, ref start, out var made))
            {
                check("echt venster: gestart", false);
                return;
            }
            using (var process = Process.GetProcessById(made.Id))
            {
                var done = process.WaitForExit(60000);
                if (!done)
                    process.Kill();
                check("echt venster: klaar binnen een minuut", done);
            }
            CloseHandle(made.Process);
            CloseHandle(made.Thread);
            var file = Path.Combine(dir, "uitslag.txt");
            foreach (var said in File.Exists(file) ? File.ReadAllLines(file) : [])
                if (said.StartsWith("--"))
                    Console.WriteLine("  --   " + said[2..]);
                else
                    check("echt venster: " + said[2..], said[0] == '+');
        }
        finally
        {
            CloseDesktop(desktop);
        }
    }

    /// <summary>Het proces op het eigen bureaublad.</summary>
    public static int Play(string dir)
    {
        var said = new List<string>();
        void Check(string what, bool ok) => said.Add((ok ? "+ " : "- ") + what);
        try
        {
            Directory.CreateDirectory(Path.Combine(dir, "data", "system"));
            Settings.WorkDirOverride = Path.Combine(dir, "werk");
            Probe.TimingFile = Path.Combine(dir, "tijden.txt");   // geen vragen, niets online en geen controllers zoeken
            MainForm.StartBackup = Task.CompletedTask;
            PointerTest.Hidden(Check);
            KeyMouseHudTest.Hidden(Check);
            Rectangle normal = default;
            Form(dir, async form =>
            {
                var screen = Screen.FromControl(form);
                Check("eerste keer: de kleinste maat, te vergroten en te maximaliseren", form.Size == form.MinimumSize && form.MaximizeBox && form.FormBorderStyle == FormBorderStyle.Sizable && form.ZoomForTest == 1);
                form.ShowSectionForTest(1);
                await Task.Delay(300);
                normal = new Rectangle(screen.WorkingArea.X + 20, screen.WorkingArea.Y + 20, form.MinimumSize.Width + 90, form.MinimumSize.Height + 50);
                form.Bounds = normal;
                Check("groter: de inhoud vult het venster", Fits(form));
                form.Size = new Size(200, 200);
                Check("kleiner dan de kleinste maat kan niet", form.Size == form.MinimumSize);
                form.Bounds = normal;

                var clock = Stopwatch.StartNew();
                form.WindowState = FormWindowState.Maximized;
                said.Add($"--maximaliseren met Besturing open: {clock.ElapsedMilliseconds} ms, {form.ClientSize.Width}x{form.ClientSize.Height}, vergroting {form.ZoomForTest:0.##}");
                Check("gemaximaliseerd: de inhoud vult het scherm", Fits(form) && form.Width >= screen.WorkingArea.Width);
                await Task.Delay(300);
                PostMessage(form.Handle, 0x100, (IntPtr)0x7A /* F11 */, IntPtr.Zero);
                await Task.Delay(400);
                Check("F11: volledig scherm, zonder randen", form.FullScreen && form.Bounds == screen.Bounds && form.FormBorderStyle == FormBorderStyle.None && form.ClientSize == screen.Bounds.Size && Fits(form));
                Check("F11: onthouden wordt het gewone venster, gemaximaliseerd", Back(form) is { Max: true } full && full.Bounds == normal);
                PostMessage(form.Handle, 0x100, (IntPtr)0x7A, IntPtr.Zero);
                await Task.Delay(400);
                Check("nog een keer F11: weer gemaximaliseerd", !form.FullScreen && form.WindowState == FormWindowState.Maximized && Fits(form));
                form.WindowState = FormWindowState.Minimized;
                await Task.Delay(200);
                form.WindowState = FormWindowState.Maximized;
                await Task.Delay(200);
                Check("uit de taakbalk: weer gemaximaliseerd", form.WindowState == FormWindowState.Maximized && Fits(form));
                form.WindowState = FormWindowState.Normal;
                Check("vorig formaat: precies terug", form.Bounds == normal && Fits(form));
                form.FullScreen = true;
                form.FullScreen = false;
                Check("volledig scherm vanuit het gewone venster en terug", form.Bounds == normal && form.WindowState == FormWindowState.Normal && Fits(form));

                // Slepen aan de rand: elke stap meteen passend.
                SendMessage(form.Handle, 0x231, IntPtr.Zero, IntPtr.Zero);
                clock.Restart();
                var fits = true;
                const int steps = 20;
                for (int i = 1; i <= steps; i++)
                {
                    form.Size = new Size(normal.Width + i * 6, normal.Height + i * 3);
                    fits &= Fits(form);
                }
                said.Add($"--slepen met Besturing open: gemiddeld {clock.ElapsedMilliseconds / steps} ms per stap");
                SendMessage(form.Handle, 0x232, IntPtr.Zero, IntPtr.Zero);
                Check("slepen: past bij elke stap", fits);
                Check("na het slepen: ook de pagina's die niet in beeld waren passen", Math.Abs(form.ClientSize.Width - form.MainCardForTest.Width - 48 * form.DeviceDpi / 96 * form.ZoomForTest) < 3);
                form.Bounds = normal;
                form.WindowState = FormWindowState.Maximized;
                await Task.Delay(200);
            });
            Form(dir, async form =>
            {
                Check("volgende keer open: weer gemaximaliseerd, met het vorige formaat erachter", form.WindowState == FormWindowState.Maximized && form.RestoreBounds == normal && Fits(form));
                form.WindowState = FormWindowState.Normal;
                await Task.Delay(100);
            });
            Form(dir, async form =>
            {
                Check("volgende keer open: zelfde maat en plek", form.Bounds == normal && form.WindowState == FormWindowState.Normal);
                await Task.Yield();
            });
        }
        catch (Exception e)
        {
            Check("onverwachte fout: " + e.ToString().ReplaceLineEndings(" "), false);
        }
        File.WriteAllLines(Path.Combine(dir, "uitslag.txt"), said);
        return 0;
    }

    static (Rectangle Bounds, bool Max)? Back(MainForm form)
    {
        using var plain = new Form { FormBorderStyle = FormBorderStyle.Sizable };
        var frame = plain.Size - plain.ClientSize;
        using var g = Graphics.FromHwnd(IntPtr.Zero);
        return MainForm.PlaceFrom(form.PlaceText(), g.DpiX / 96, frame, form.MinimumSize, Screen.AllScreens.Select(s => s.WorkingArea));
    }

    /// <summary>Alles staat binnen het venster en de knoppen onderaan staan echt onderaan.</summary>
    static bool Fits(MainForm form)
    {
        var parts = form.Controls.Cast<Control>().Where(c => c.Visible).ToList();
        return parts.All(c => form.ClientRectangle.Contains(c.Bounds)) && parts.Max(c => c.Bottom) > form.ClientSize.Height - 40 * form.DeviceDpi / 96 * form.ZoomForTest && parts.Max(c => c.Right) == form.ClientSize.Width;
    }

    static void Form(string dir, Func<MainForm, Task> play)
    {
        var form = new MainForm(Path.Combine(dir, "data"), Path.Combine(dir, "botw-coop-mod-nl.zip"));
        Exception wrong = null;
        form.Shown += async (_, _) =>
        {
            try
            {
                await Task.Delay(300);
                await play(form);
            }
            catch (Exception e) { wrong = e; }
            form.Close();
        };
        Application.Run(form);
        if (wrong != null)
            throw wrong;
    }
}
