using System.Diagnostics;

namespace BotwCoopLauncher;

/// <summary>
/// Testhulp zonder venster op het scherm (verborgen opties, doen niets in normaal gebruik):
///  --startup-timing &lt;bestand&gt; : tijden vanaf de start van het proces (venster buiten beeld, geen online vragen),
///    daarna meteen sluiten ; --render-test &lt;map&gt; [--work-dir &lt;map&gt;] [--lang nl|en] : PNG's van het hoofdvenster, de
///    open keuzelijst en de vensters Samenspel en Besturing, getekend met DrawToBitmap zonder iets te tonen.
/// </summary>
static class Probe
{
    public static string TimingFile;
    static readonly List<string> Lines = new();

    public static bool Active => TimingFile != null;

    static double SinceProcessStart()
    {
        using var p = Process.GetCurrentProcess();
        return (DateTime.Now - p.StartTime).TotalMilliseconds;
    }

    public static void Mark(string what)
    {
        if (TimingFile == null)
            return;
        Lines.Add($"{what}\t{SinceProcessStart():F0}");
        File.WriteAllLines(TimingFile, Lines);
    }

    /// <summary>Venster buiten beeld, zonder taakbalk; na Shown en het eerste rustmoment weer sluiten.</summary>
    public static void Attach(Form form)
    {
        form.StartPosition = FormStartPosition.Manual;
        form.Location = new Point(-32000, -32000);
        form.ShowInTaskbar = false;
        form.Opacity = 0;
        form.HandleCreated += (_, _) => Mark("handle-created");
        form.Shown += (_, _) =>
        {
            Mark("shown");
            form.BeginInvoke(() =>
            {
                Mark("idle-after-shown");
                Mark("close-requested");
                form.Close();
            });
        };
        form.FormClosed += (_, _) => Mark("form-closed");
    }

    public static int Render(string dir, string[] args)
    {
        for (int i = 0; i < args.Length - 1; i++)
        {
            if (args[i] == "--work-dir")
                Settings.WorkDirOverride = Path.GetFullPath(args[i + 1]);
            else if (args[i] == "--lang")
                L.Use(args[i + 1] == "en" ? L.English : L.Dutch);
        }
        if (!args.Contains("--lang"))
            L.Use(Settings.Load().Language);
        Directory.CreateDirectory(dir);
        ApplicationConfiguration.Initialize();
        var suffix = L.En ? "-en" : "";

        float k = 1f;
        using (var form = new MainForm(null, Path.Combine(AppContext.BaseDirectory, Setup.LocalModZipName)))
        {
            form.StartPosition = FormStartPosition.Manual;
            form.Location = new Point(-32000, -32000);
            form.ShowInTaskbar = false;
            CreateHidden(form);
            k = form.DeviceDpi / 96f;
            Save(form, Path.Combine(dir, $"main{suffix}.png"));
            foreach (var guest in new[] { true, false })
                form.RenderCoopOptionsForTest(guest, dialog =>
                {
                    dialog.StartPosition = FormStartPosition.Manual;
                    dialog.Location = new Point(-32000, -32000);
                    Save(dialog, Path.Combine(dir, $"samenspel{(guest ? "-gast" : "")}{suffix}.png"));
                });
            form.RenderProfileDropDownForTest(Path.Combine(dir, $"dropdown{suffix}.png"));
        }
        using (var guide = ControlsGuide.Build(v => (int)Math.Round(v * k)))
        {
            guide.StartPosition = FormStartPosition.Manual;
            guide.Location = new Point(-32000, -32000);
            guide.ShowInTaskbar = false;
            Save(guide, Path.Combine(dir, $"controls{suffix}.png"));
        }
        return 0;
    }

    /// <summary>Alle vensters aanmaken zonder iets te tonen (CreateControl slaat onzichtbare kinderen anders over).</summary>
    public static void CreateHidden(Control c)
    {
        var create = typeof(Control).GetMethod("CreateControl", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance,
            null, new[] { typeof(bool) }, null);
        if (create != null)
            create.Invoke(c, new object[] { true });
        else
            c.CreateControl();
        foreach (Control child in c.Controls)
            CreateHidden(child);
    }

    static void Save(Control c, string path)
    {
        CreateHidden(c);
        using var bmp = new Bitmap(c is Form f ? f.ClientSize.Width : c.Width, c is Form g ? g.ClientSize.Height : c.Height);
        // Alleen het clientgebied (zonder titelbalk van het systeem).
        using (var full = new Bitmap(c.Width, c.Height))
        {
            c.DrawToBitmap(full, new Rectangle(Point.Empty, c.Size));
            if (c is Form form)
            {
                var origin = form.PointToScreen(Point.Empty);
                int dx = origin.X - form.Left, dy = origin.Y - form.Top;
                using var gr = Graphics.FromImage(bmp);
                gr.DrawImage(full, new Rectangle(0, 0, bmp.Width, bmp.Height), new Rectangle(dx, dy, bmp.Width, bmp.Height), GraphicsUnit.Pixel);
            }
            else
            {
                using var gr = Graphics.FromImage(bmp);
                gr.DrawImage(full, 0, 0);
            }
        }
        bmp.Save(path, System.Drawing.Imaging.ImageFormat.Png);
    }
}
