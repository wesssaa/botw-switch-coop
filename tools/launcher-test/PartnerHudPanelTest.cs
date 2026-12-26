using System.Diagnostics;
using System.Drawing;
using System.Runtime.InteropServices;
using System.Windows.Forms;
using BotwCoopLauncher;

// « Je vriend in beeld » (PartnerHudPanel) in zijn uitklapdeel (FoldOut) op een pagina die kan scrollen (ScrollArea).
// Het venster is verborgen (DWM cloak) en krijgt geen focus; de instellingen staan in een eigen lege map.
static class PartnerHudPanelTest
{
    internal sealed class Unseen : Form
    {
        public Unseen()
        {
            FormBorderStyle = FormBorderStyle.None;
            StartPosition = FormStartPosition.Manual;
            ShowInTaskbar = false;
            ClientSize = new Size(803, 332);
            HandleCreated += (_, _) => Theme.Cloak(Handle, true);
        }
        protected override bool ShowWithoutActivation => true;
        protected override CreateParams CreateParams { get { var p = base.CreateParams; p.ExStyle |= 0x08000080; return p; } }
    }

    [DllImport("user32.dll")] static extern IntPtr SendMessage(IntPtr hwnd, int msg, IntPtr w, IntPtr l);

    static void Press(Control c, Keys key) => SendMessage(c.Handle, 0x100 /* WM_KEYDOWN */, (IntPtr)(int)key, IntPtr.Zero);
    static IEnumerable<Control> Inside(Control c) => c.Controls.Cast<Control>().SelectMany(x => Inside(x).Prepend(x));

    static void Pump(int ms)
    {
        for (var clock = Stopwatch.StartNew(); clock.ElapsedMilliseconds < ms; Thread.Sleep(5))
            Application.DoEvents();
    }

    public static void Run(Action<string, bool> check, string dir)
    {
        Console.WriteLine("je vriend in beeld (uitklapdeel)");
        var work = Settings.WorkDirOverride;
        var english = L.En;
        Settings.WorkDirOverride = Path.Combine(dir, "werk");
        Exception error = null;
        var thread = new Thread(() =>
        {
            try { L.Use(L.Dutch); Panel(check); }
            catch (Exception e) { error = e; }
        });
        thread.SetApartmentState(ApartmentState.STA);
        thread.Start();
        thread.Join();
        Settings.WorkDirOverride = work;
        L.Use(english ? L.English : L.Dutch);
        if (error != null)
            Console.WriteLine(error);
        check("uitklapdeel: geen fout", error == null);
    }

    static void Panel(Action<string, bool> check)
    {
        var s = new Settings { DialogueMode = 1, EdenPartnerHud = false, PartnerHudScale = 100, PlayerNickname = "Een" };
        using var form = new Unseen();
        var page = new Panel { Bounds = new Rectangle(0, 0, 803, 332), BackColor = Theme.Surface };
        var button = new FlatButton { Text = "Aanpassen", Bounds = new Rectangle(601, 76, 180, 34) };
        var below = new FlatButton { Text = "Eronder", Bounds = new Rectangle(601, 134, 180, 34) };
        var nickname = new InputBox { Bounds = new Rectangle(0, 340, 100, 30), Text = "Een" };
        page.Controls.Add(button);
        var fold = PartnerHudPanel.Attach(page, button, s, nickname, v => v, _ => { });
        page.Controls.Add(below);
        form.Controls.Add(page);
        form.Controls.Add(nickname);
        form.Show();

        check("begint ingeklapt", !fold.Open && !fold.Visible && button.Unfolded == false && below.Top == 134);
        Press(button, Keys.Enter);
        Pump(FoldOut.DurationMs + 250);
        var area = page.Controls.OfType<ScrollArea>().Single();
        var panel = fold.Controls[0];
        var top = below.Top;
        check("Enter klapt uit, wat eronder staat schuift mee", fold.Open && fold.Height == panel.Height && top == 134 - 60 + fold.Height && button.Text == "Inklappen");
        check("de pagina kan scrollen, de knop blijft in beeld", area.Scrolls && button.Top >= area.Offset);
        area.Offset = 99999;
        check("scrollen tot onderaan", area.Offset == area.ContentHeight - area.Height && below.Bottom <= area.Offset + area.Height);

        var toggles = Inside(panel).OfType<Toggle>().ToList();
        var sliders = Inside(panel).OfType<Slider>().ToList();
        var names = Inside(panel).OfType<InputBox>().ToList();
        var talk = Inside(panel).OfType<DarkCombo>().Single();
        check("alles van het oude venster zit erin", toggles.Count == 5 && sliders.Count == 4 && names.Count == 2);
        check("startpakket alleen voor ontwikkelaars", !toggles[4].Visible);
        check("regels van het venstertje pas als het aan staat", sliders.All(x => !x.Visible) && !names[1].Visible);

        bool before = s.PartnerHudInGame, icon = s.PartnerIcon, ask = s.TpConsent;
        foreach (var toggle in toggles.Take(4))
            Press(toggle, Keys.Enter);
        var disk = Settings.Load();
        check("schakelaars staan meteen in het bestand", disk.PartnerHudInGame == !before && disk.PartnerIcon == !icon && disk.TpConsent == !ask && disk.EdenPartnerHud);
        Pump(FoldOut.DurationMs + 250);
        check("nu wel, en het deel groeit mee", sliders.All(x => x.Visible) && names[1].Visible && fold.Height == panel.Height && below.Top > top);
        talk.SelectedIndex = 2;
        check("gesprekken bewaard", Settings.Load().DialogueMode == 2);

        Press(sliders[0], Keys.Right);
        Press(sliders[0], Keys.PageUp);
        Press(sliders[1], Keys.Home);
        Press(sliders[2], Keys.End);
        Press(sliders[3], Keys.Home);
        names[0].Text = "Twee ";
        names[1].Text = "Maat";
        check("jouw naam ook op het beginscherm", nickname.Text == "Twee ");
        Pump(500);
        disk = Settings.Load();
        check("schuiven en namen bewaard", disk.PartnerHudScale == 111 && disk.PartnerHudX == 0 && disk.PartnerHudY == 100 && disk.PartnerHudOpacity == 40
            && disk.PlayerNickname == "Twee" && disk.PartnerHudName == "Maat");
        nickname.Text = "Drie";
        check("en andersom", names[0].Text == "Drie");

        names[1].Text = "Snel";
        button.Enabled = false;
        check("knop uit: inhoud ook", !panel.Enabled);
        button.Enabled = true;
        fold.Set(false, animate: false);
        Pump(500);
        check("ingeklapt: weg, alles weer op zijn plek, laatste letters bewaard",
            !fold.Visible && fold.Height == 0 && below.Top == 134 - 60 && !area.Scrolls && area.Offset == 0 && Settings.Load().PartnerHudName == "Snel");

        s.DeveloperMode = true;
        fold.Set(true, animate: true);
        fold.Set(false, animate: true);   // halverwege omkeren
        fold.Set(true, animate: true);
        Pump(FoldOut.DurationMs + 250);
        check("omkeren tijdens de beweging komt goed uit", fold.Height == panel.Height && below.Top == 74 + fold.Height);
        check("startpakket zichtbaar voor ontwikkelaars", toggles[4].Visible && !s.StarterKit);
        var esc = Message.Create(sliders[0].Handle, 0x100, (IntPtr)(int)Keys.Escape, IntPtr.Zero);
        sliders[0].PreProcessMessage(ref esc);
        Pump(FoldOut.DurationMs + 250);
        check("Esc klapt in", !fold.Open && !fold.Visible);
        names[1].Text = "Laatst";
        form.Dispose();
        check("venster meteen dicht: toch bewaard", Settings.Load().PartnerHudName == "Laatst");
    }
}
