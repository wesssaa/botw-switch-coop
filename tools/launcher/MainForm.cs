using System.Diagnostics;
using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>
/// Fenetre du launcher : bandeau (icone du jeu lue dans le .nsp/.xci de l'utilisateur), partie (hote /
/// invite, mot de passe, nom, profil Ryujinx), Jouer / Installer, carrousel de captures du depot ;
/// page « Instellingen » pour les chemins ; journal repliable. Textes en neerlandais.
/// </summary>
public sealed partial class MainForm : Form
{
    readonly Settings _s = Settings.Load();
    readonly string _dataDirOverride;
    readonly string _localZip;
    internal static int? RoomForTest;   // zoveel hoogte is er, in plaats van die van het scherm
    readonly int _cut;   // zoveel is de kop lager dan gewoon
    string _zipVersion;
    Process _relay;
    Process _game;
    bool _busy;                // installeren, bijwerken of starten bezig (zie Busy)
    bool _closeWhenDone;       // sluiten gevraagd tijdens _busy: daarna vanzelf dicht
    bool _updateWanted;        // bij « Spelen » bleek de host een nieuwere mod te hebben en de speler wil bijwerken
    string _partnerNote = "";  // host: de vriend heeft een andere mod (statusregel)
    long _relayLogAt;          // tot hier is relais.log gelezen (modversie van de vriend)
    /// <summary>Net bijgewerkt bij « Spelen »: daarna vanzelf doorgaan (SelfUpdate.PlayArg of PlayGuiArg), of null.</summary>
    [System.ComponentModel.DesignerSerializationVisibility(System.ComponentModel.DesignerSerializationVisibility.Hidden)]
    public string Resume { get; set; }
    string _step;              // waar de launcher mee bezig is, groot in beeld (Step)
    DateTime _onlineChecked;   // laatste keer dat er online gekeken is naar een nieuwere versie
    bool _closeAsking;         // de vraag over dat sluiten staat open
    string _relayKey;          // instellingen waarmee de server gestart is (alleen in het geheugen)
    // Testmaat: nep-tweede-speler op de eigen server (scripts/testmaat.py).
    Process _testmaat;
    Process _testmaatGame;     // het spel dat draaide terwijl de testmaat meedeed; sluit dat, dan gaat de testmaat weg
    string _relayIp;           // adres waarop de eigen server luistert
    string _relayPassword;     // wachtwoord waarmee de eigen server gestart is (alleen in het geheugen)
    bool _testmaatRole;        // rol « Ik host » gekozen: knop tonen

    readonly Hero _hero = new();
    readonly Panel _mainPage = new();
    readonly Panel _settingsPage = new();
    readonly Panel _logPage = new();

    // Partie
    readonly StatusLine _status = new();
    readonly FlatButton _hostBtn = new() { Kind = FlatButton.Kinds.Segment, Text = L.T("Ik host", "I'm hosting") };
    readonly FlatButton _guestBtn = new() { Kind = FlatButton.Kinds.Segment, Text = L.T("Ik join een vriend", "I'm joining a friend") };
    readonly InputBox _relayAddr = new() { Placeholder = L.T("Adres van de host, bv. 26.x.x.x", "Host address, e.g. 26.x.x.x") };
    readonly Label _hostInfo = new() { AutoSize = false, ForeColor = Theme.Muted };
    // Oogje achter "Jouw adres": het eigen IP-adres staat verkort in beeld tot je het even toont.
    readonly EyeToggle _ownEye = new();
    // Kopieert het eigen adres (VPN als dat er is, anders thuisnetwerk) zonder het in beeld te zetten.
    readonly FlatButton _copyAddr = new() { Kind = FlatButton.Kinds.Ghost, Text = L.T("Kopiëren", "Copy") };
    string _addressToCopy;
    int _hostInfoMaxWidth;
    readonly FlatButton _testBtn = new() { Text = L.T("Testen", "Test") };
    readonly FlatButton _testmaatBtn = new() { Text = L.T("Testmaat erbij", "Add test buddy") };
    // Elkaar kunnen raken: alleen de host kiest, dus bij de gast staat er alleen een regel uitleg.
    readonly BigCheck _friendlyFire = new() { Label = L.T("Friendly fire", "Friendly fire") };
    readonly Label _friendlyNote = new() { AutoSize = false, ForeColor = Theme.Muted, TextAlign = ContentAlignment.MiddleLeft };
    bool _relayFriendlyFire;   // waarmee de server nu draait
    readonly InputBox _password = new() { Placeholder = L.T("Optioneel (bij iedereen gelijk)", "Optional (same for everyone)") };
    readonly InputBox _nickname = new() { Placeholder = L.T("Naam die je vriend ziet", "Name your friend sees") };
    readonly DarkCombo _profile = new();
    readonly FlatButton _play = new() { Kind = FlatButton.Kinds.Primary, Text = L.T("Spelen", "Play"), Radius = 10 };
    readonly FlatButton _install = new() { Text = L.T("Installeren / bijwerken", "Install / update"), Radius = 10 };
    readonly FlatButton _openRyujinx = new() { Text = L.T("Ryujinx openen", "Open Ryujinx"), Radius = 10 };
    readonly ThinProgress _bar = new();
    readonly Label _lastLine = new() { AutoSize = false, ForeColor = Theme.Muted, AutoEllipsis = true };
    readonly Carousel _carousel = new() { Empty = L.T("Schermafbeeldingen van de mod\n(geladen van de projectpagina)", "Screenshots of the mod\n(loaded from the project page)") };
    bool _loadingProfiles;
    int _profileIndex = -1;

    // Pied de page
    readonly FlatButton _settingsBtn = new() { Kind = FlatButton.Kinds.Ghost, Text = L.T("⚙  Instellingen", "⚙  Settings") };
    readonly FlatButton _logBtn = new() { Text = L.T("Bekijken", "View") };
    readonly FlatButton _uninstall = new() { Kind = FlatButton.Kinds.DangerGhost, Text = L.T("Verwijderen", "Remove") };
    readonly FlatButton _rollback = new() { Kind = FlatButton.Kinds.DangerGhost, Text = L.T("Vorige versie", "Previous version") };
    readonly FlatButton _packLogs = new() { Text = L.T("Bestand maken", "Make a file") };
    readonly Label _versionLabel = new() { AutoSize = false, ForeColor = Theme.Muted, TextAlign = ContentAlignment.MiddleRight };

    // Parametres
    readonly InputBox _ryujinx = new() { Placeholder = L.T("Pad naar Ryujinx.exe of eden.exe", "Path to Ryujinx.exe or eden.exe") };
    readonly InputBox _base = new() { Placeholder = L.T("Basisspel BOTW (.nsp of .xci)", "BOTW base game (.nsp or .xci)") };
    readonly InputBox _update = new() { Placeholder = "Update 1.9.0 (.nsp)" };
    readonly Tick _fixCfg = new()
    {
        Text = L.T("« Ignore Missing Services » aanzetten in Ryujinx (nodig voor het spel 1.9.0)", "Turn on « Ignore Missing Services » in Ryujinx (needed for game version 1.9.0)"),
    };
    readonly Tick _vpn = new()
    {
        Text = L.T("Via internet spelen met een VPN (Radmin VPN, Tailscale of ZeroTier, op elke pc geïnstalleerd)", "Play over the internet with a VPN (Radmin VPN, Tailscale or ZeroTier, installed on every PC)"),
    };
    readonly BigCheck _durability = new() { Label = L.T("Onbreekbare wapens", "Unbreakable weapons") };
    readonly Tick _immediate = new()
    {
        Text = L.T("Eden: Vulkan Immediate-presentatie tijdens het spel (vloeiender; je eigen instelling komt daarna terug)", "Eden: Vulkan Immediate presentation while playing (smoother; your own setting returns after)"),
    };
    bool _loadingForm;
    readonly FlatButton _partnerHud = new();
    readonly FlatButton _performance = new() { Text = L.T("Prestaties…", "Performance…") };
    readonly FlatButton _backups = new() { Text = L.T("Reservekopie…", "Backup…") };
    bool _restored;   // instellingen net teruggezet: de velden van dit venster zijn oud en mogen niet meer op schijf
    readonly FlatButton _newGame = new() { Text = L.T("Nieuw co-op-spel…", "New co-op game…") };
    readonly FlatButton _shortcut = new() { Text = L.T("Snelkoppeling", "Shortcut") };
    ControlsPanel _controlsPanel;
    int _controlsSection;
    // Ontwikkelaarsmodus: de code verbergt de testopties voor de vriend; geen geheim.
    const string DeveloperCode = "1010";
    readonly FlatButton _devBtn = new() { Kind = FlatButton.Kinds.Ghost };
    readonly FlatButton _back = new() { Kind = FlatButton.Kinds.Primary, Text = L.T("Opslaan", "Save"), Radius = 10 };
    // Taalschakelaar NL/EN (onderaan): bij wisselen wordt het venster opnieuw opgebouwd in de andere taal.
    readonly FlatButton _langNl = new() { Kind = FlatButton.Kinds.Segment, Text = "Nederlands" };
    readonly FlatButton _langEn = new() { Kind = FlatButton.Kinds.Segment, Text = "English" };

    /// <summary>Waar als het venster sloot om in een andere taal terug te komen (Program.cs bouwt het opnieuw).</summary>
    public bool RestartForLanguage { get; private set; }

    readonly TextBox _log = new()
    {
        Multiline = true, ReadOnly = true, ScrollBars = ScrollBars.Vertical, BorderStyle = BorderStyle.None,
        BackColor = Theme.Surface, ForeColor = Color.FromArgb(190, 200, 210), Font = new Font("Consolas", 9f),
    };

    readonly List<Control> _busyButtons = new();
    readonly List<Control> _pickers = new();   // Bladeren en Ophalen bij Bestanden

    /// <summary>Element de la liste des profils Ryujinx.</summary>
    sealed class ProfileItem : DarkCombo.IColoredItem
    {
        public string Label;
        public string Value;   // nom du profil ; "" = nog geen profiel gekozen (het spel start dan niet)
        public bool IsNew;
        public bool IsInfo;    // alleen uitleg (Eden), geen keuze
        public Color? Color => IsNew ? Theme.Accent : null;
        public bool SeparatorAbove => IsNew;
        public override string ToString() => Label;
    }

    /// <summary>Icoon van het programma, al vroeg gelezen (Program.cs): dat duurt 15 ms en hoeft het venster niet op te houden.</summary>
    static Task<Icon> s_icon;
    public static void PrefetchIcon() => s_icon ??= ReadIcon();
    static Task<Icon> ReadIcon() => Task.Run(() => System.Drawing.Icon.ExtractAssociatedIcon(Environment.ProcessPath ?? ""));

    public MainForm(string dataDirOverride, string localZip)
    {
        _dataDirOverride = dataDirOverride;
        _localZip = localZip;
        Theme.Zoom = 1;
        _k = _own = Theme.Scale(this);
        Text = "BOTW Coop";
        BackColor = Theme.Bg;
        // Ronde schakelaars: rolkeuze en taal vormen elk één doorlopend geheel.
        _hostBtn.Join = FlatButton.Joins.Left;
        _guestBtn.Join = FlatButton.Joins.Middle;
        _guestBtn.Join = FlatButton.Joins.Right;
        _langNl.Join = FlatButton.Joins.Left;
        _langEn.Join = FlatButton.Joins.Right;
        // Wachtwoord verborgen, met een oogje om het even te tonen (streamen). Het adres van de host dat je zelf invult, is altijd
        // gewoon leesbaar (wens van de gebruiker, 23-12-2026); in logboek en meldingen blijft het verkort (Privacy).
        _password.Secret = true;
        ForeColor = Theme.Text;
        Font = Theme.Font(10f);
        StartPosition = FormStartPosition.CenterScreen;
        // Past het venster niet op het scherm (1080 regels op 150 %), dan wordt alleen de kop lager: de knoppen onderaan blijven zichtbaar.
        _cut = HeadCut(S(660), RoomForTest ?? Screen.FromPoint(Cursor.Position).WorkingArea.Height - SizeFromClientSize(Size.Empty).Height, S(60));
        StartSize();
        try
        {
            Icon = (Interlocked.Exchange(ref s_icon, null) ?? ReadIcon()).Result;
        }
        catch (Exception)
        {
            // Icone par defaut.
        }

        BuildHero();
        BuildMainPage();
        _settingsPage.BackColor = Theme.Bg;
        Controls.Add(_settingsPage);
        BuildLogPage();
        BuildFooter();
        _busyButtons.AddRange(new Control[]
        {
            _play, _openRyujinx, _install, _uninstall, _rollback, _back, _langNl, _langEn, _hostBtn, _guestBtn, _testBtn,
            _durability, _friendlyFire, _profile, _partnerHud, _newGame, _backups, _performance, _packLogs, _devBtn,
        });

        LoadForm();
        _built = true;
        FitWindow();
        SizeChanged += (_, _) => FitWindow();
        ResizeBegin += (_, _) => _sizing = true;
        ResizeEnd += (_, _) =>
        {
            _sizing = false;
            if (Math.Abs(ZoomFor(ClientSize.Width / _own, ClientSize.Height / _own) - _k / _own) > 0.001f)
                Anim.Over(this, FitWindow);
            else if (_partly)
                PlaceAll(scaled: false);
        };
        Shown += (_, _) => _wasShown = true;
        _fullBtn.Click += (_, _) => FullScreen = !FullScreen;
        _hostBtn.Click += (_, _) => FadeRole(Role.Host, this);
        _guestBtn.Click += (_, _) => FadeRole(Role.Guest, this);
        _testBtn.Click += async (_, _) => await TestConnectionAsync();
        _langNl.Click += (_, _) => SwitchLanguage(L.Dutch);
        _langEn.Click += (_, _) => SwitchLanguage(L.English);
        _packLogs.Click += (_, _) => PackLogs();
        // « Bijwerken » kijkt ook of er online een nieuwere versie is, ook na een eerdere Nee.
        // Zonder modarchief haalt InstallAsync het zelf op: dan niet eerst nog een vraag.
        _install.Click += async (_, _) => { if (_zipVersion == null || !await OfferGitHubUpdate(again: true)) await Busy(InstallAsync); };
        _play.Click += async (_, _) => await Play(openGui: false);
        _openRyujinx.Click += async (_, _) => await Play(openGui: true);
        _uninstall.Click += (_, _) => Uninstall();
        _rollback.Click += async (_, _) => { await Busy(RollbackAsync); RefreshStatus(); };
        _settingsBtn.Click += (_, _) => { var open = _settingsPage.Visible; LeaveSettings(); ShowPage(open ? _mainPage : _settingsPage); };   // van het logboek terug naar de instellingen
        _logBtn.Click += (_, _) => { LeaveSettings(); ShowPage(_logPage); };
        _back.Click += (_, _) => { LeaveSettings(); ShowPage(_mainPage); };
        _profile.SelectedIndexChanged += (_, _) => OnProfileChanged();
        _nickname.Box.TextChanged += (_, _) => UpdateRoute();
        _relayAddr.Box.TextChanged += (_, _) => UpdateRoute();
        _ownEye.RevealedChanged += (_, _) => FadeRole(CurrentRole, _mainPage);
        _copyAddr.Click += (_, _) => CopyOwnAddress();
        // In één keer in beeld zodra het getekend is; adres, icoon en controles komen daarna, elk op een plek die al vrij is.
        var visible = Reveal.Attach(this);
        Shown += async (_, _) => { await visible; Anim.Release(); NeedSettingsPage(); await OnShownAsync(); };
        // Ryujinx net gesloten of een eigen vraag net weg: misschien kan het profiel nu gekozen worden.
        Activated += (_, _) => BeginInvoke(OfferProfile);
        _testmaatBtn.Click += (_, _) => ToggleTestmaat();
        // Jouw naam meteen bewaren, ook zonder op « Spelen » te klikken (gebruiker 21-12-2026: "elke keer als je
        // opnieuw opstart" moest de naam opnieuw).
        _nickname.Box.Leave += (_, _) => SaveNickname();
        // Sluiten: eerst het venster weg (meteen), dan pas de server netjes stoppen; dat wachten (tot enkele seconden,
        // de server bewaart dan het co-op-spel) zag je vroeger als een venster dat niet dicht wilde.
        FormClosing += (_, e) =>
        {
            // Midden in installeren of bijwerken niet zomaar stoppen: dan blijft er een halve mod staan.
            if (e.CloseReason == CloseReason.UserClosing && _busy && !ConfirmCloseWhileBusy())
            {
                e.Cancel = true;
                return;
            }
            // De server hoort bij de launcher: dicht tijdens het spelen verbreekt de verbinding voor allebei.
            if (e.CloseReason == CloseReason.UserClosing && !HostAway.WindowsClosing && _relay != null && !_relay.HasExited
                && HostAway.CloseQuestion(_friendTold ? 0 : _guests, GameRunning()) is { } question
                && Ask.Show(this, question, "BOTW Coop", MessageBoxIcon.Warning, no: true) != DialogResult.Yes)
            {
                e.Cancel = true;
                _closeWhenDone = false;
                return;
            }
            if (_busy)
                Setup.AbortInstall();
            if (RestartForLanguage)
                Anim.Hold(this);   // tot het nieuwe venster er staat
            Hide(); SaveForm(); StopTestmaat(null); StopRelay(); StartProfileRestoreHelper();
        };

        // Pendant la partie, le relais met la sauvegarde coop a jour : on rafraichit son resume.
        var saveTimer = new System.Windows.Forms.Timer { Interval = 10000 };
        saveTimer.Tick += (_, _) => _versionLabel.Text = CoopSaveText();
        saveTimer.Start();
        FormClosed += (_, _) => saveTimer.Dispose();
        // Testmaat: stoppen als de server of het spel stopt, en de knop bijwerken.
        var testmaatTimer = new System.Windows.Forms.Timer { Interval = 1000 };
        testmaatTimer.Tick += (_, _) => { WatchTestmaat(); WatchPartnerMod(); UpdateFriendlyFire(); WatchSecondRyujinx(); WatchHostAway(); };
        testmaatTimer.Start();
        FormClosed += (_, _) => testmaatTimer.Dispose();
        _controls = new ControlsWatch(this, ControlsFor, () => _startupDone && !_busy && !GameRunning() && !Probe.Active, S, Log,
            () => _controlsPanel?.Visible == true, () => { ShowPage(_settingsPage); ShowSection(_controlsSection); }, () => _controlsPanel?.Adding == true);
        FormClosed += (_, _) => _controls.Dispose();

        CleanOldExe();
        LoadGameIconAsync();
        RefreshStatus();
        if (_zipVersion != null)
            Log(L.T($"Modarchief: {Path.GetFileName(_localZip)} (versie {SelfUpdate.Show(_zipVersion)})", $"Mod archive: {Path.GetFileName(_localZip)} (version {SelfUpdate.Show(_zipVersion)})"));
        else
            Log(L.T($"Het bestand {Path.GetFileName(_localZip)} staat nog niet naast de launcher.", $"The file {Path.GetFileName(_localZip)} is not next to the launcher yet."));
        // Premier lancement : les chemins d'abord.
        ShowPage(IsConfigured() ? _mainPage : _settingsPage);
    }

    /// <summary>Hoeveel de kop inlevert als het venster hoger is dan het scherm; nooit meer dan <paramref name="most"/>.</summary>
    internal static int HeadCut(int height, int room, int most) => (int)Math.Clamp((long)height - room, 0, most);

    int S(int v) => (int)Math.Round(v * _k);

    /// <summary>Test (--startup-timing): het venster buiten beeld neemt de focus niet over.</summary>
    protected override bool ShowWithoutActivation => Probe.Active;

    // ---- Construction ----

    void BuildHero()
    {
        _hero.Subtitle = L.T("Breath of the Wild samen met vrienden, thuis op het netwerk of via internet (VPN)",
            "Breath of the Wild together with friends, on your home network or over the internet (VPN)");
        _hero.Badge = SelfUpdate.Show(Setup.LauncherVersion);
        Controls.Add(_hero);
    }

    Label Caption(string text, Control parent, int x = 0, int y = 0, int w = 0)
    {
        var l = new Label
        {
            Text = text, AutoSize = false, ForeColor = Theme.Muted, Font = Theme.Font(9.5f),
            BackColor = parent.BackColor, AutoEllipsis = true,
        };
        l.SetBounds(x, y, w > 0 ? w : S(420), S(20));
        parent.Controls.Add(l);
        return l;
    }

    void BuildMainPage()
    {
        _mainPage.BackColor = Theme.Bg;
        Controls.Add(_mainPage);

        // De plek en maat van alles op deze kaart: PlaceMain.
        var left = _mainCard;
        _mainPage.Controls.Add(left);

        left.Controls.Add(_status);

        _durability.BackColor = left.BackColor;
        left.Controls.Add(_durability);
        _durability.BringToFront();
        _durability.CheckedChanged += (_, _) =>
        {
            if (_loadingForm) return;
            _s.InfiniteDurability = _durability.Checked;
            _s.Save();
            Durability.Apply(_s, _s.RyujinxDataDir(_dataDirOverride), Log);
        };
        new ToolTip().SetToolTip(_durability, L.T("Wapens, bogen en schilden gaan niet kapot. In Ryujinx heet deze mod « Infinite Durability ».", "Weapons, bows and shields do not break. In Ryujinx this mod is called « Infinite Durability »."));
        left.Controls.Add(_testBtn);
        left.Controls.Add(_testmaatBtn);
        new ToolTip().SetToolTip(_testmaatBtn, L.T("Een nep-tweede-speler (de testmaat) doet mee op je eigen server. Alleen als je nog alleen speelt. Klik eerst op « Spelen ». Logboek: testmaat.log",
            "A fake second player (the test buddy) joins your own server. Only while you are still playing alone. Click « Play » first. Log: testmaat.log"));
        _hostInfo.BackColor = left.BackColor;
        _ownEye.BackColor = left.BackColor;
        left.Controls.Add(_ownEye);
        _copyAddr.Font = Theme.Display(9.5f);
        left.Controls.Add(_copyAddr);
        _hostInfo.Font = Theme.Font(9.5f);
        _hostInfo.TextAlign = ContentAlignment.MiddleLeft;
        left.Controls.AddRange(new Control[] { _hostBtn, _guestBtn, _relayAddr, _hostInfo });

        // Elkaar kunnen raken: schakelaar met uitleg ernaast (UpdateFriendlyFire).
        _friendlyFire.BackColor = left.BackColor;
        _friendlyNote.BackColor = left.BackColor;
        _friendlyNote.Font = Theme.Font(9.5f);
        left.Controls.AddRange(new Control[] { _friendlyFire, _friendlyNote });
        new ToolTip { AutoPopDelay = 20000 }.SetToolTip(_friendlyFire, L.T("Friendly fire = elkaar kunnen raken. Uit: zwaard, pijlen, bommen, de motor en je paard doen elkaar niets. Aan: jullie kunnen elkaar raken. Dit is nog vroeg in ontwikkeling: niet elke aanval werkt al.", "Friendly fire = you can hit each other. Off: swords, arrows, bombs, the motorcycle and your horse do nothing to each other. On: you can hit each other. This is still in early development, so not every attack works yet."));
        _friendlyFire.CheckedChanged += (_, _) =>
        {
            UpdateFriendlyFire();
            if (_loadingForm) return;
            _s.FriendlyFire = _friendlyFire.Checked;
            _s.Save();
        };

        // Drie kolommen: wachtwoord, naam, Ryujinx-profiel.
        _passwordCaption = Caption(L.T("Wachtwoord van het spel", "Game password"), left);
        _nameCaption = Caption(L.T("Jouw naam", "Your name"), left);
        _nickname.Box.MaxLength = 24;
        _profileCaption = Caption(L.T("Ryujinx-profiel voor co-op", "Ryujinx profile for co-op"), left);
        left.Controls.AddRange(new Control[] { _password, _nickname, _profile });

        _play.Font = Theme.Display(17f);
        left.Controls.AddRange(new Control[] { _play, _openRyujinx, _install });

        _lastLine.BackColor = left.BackColor;
        _lastLine.Font = Theme.Font(8.5f);
        left.Controls.AddRange(new Control[] { _bar, _lastLine });

        // Het vak « WAT DE MOD DEELT » (plaatjes van de projectpagina) is weggehaald.
    }

    // Instellingen: links de onderdelen, rechts alleen wat daarbij hoort (wens van de gebruiker, 24-12-2026: "best wel onduidelijk").
    readonly List<(FlatButton Tab, Panel Page)> _sections = new();

    void ShowSection(int index)
    {
        if (_sections[index].Page.Visible)
            return;
        Anim.Over(_settingsPage, () => ShowSectionNow(index));
    }

    void ShowSectionNow(int index)
    {
        for (int i = 0; i < _sections.Count; i++)
        {
            _sections[i].Tab.Selected = i == index;
            _sections[i].Tab.Invalidate();
            _sections[i].Page.Visible = i == index;
        }
        OpenHudWhenRoomy();
    }

    /// <summary>
    /// De instellingen worden pas gemaakt als het venster in beeld staat, of eerder als iemand erop klikt: niemand ziet ze bij het
    /// openen, en ze hielden het venster 50 ms op.
    /// </summary>
    void NeedSettingsPage()
    {
        if (_sections.Count > 0 || IsDisposed || Disposing)
            return;
        _settingsPage.SuspendLayout();
        BuildSettingsPage();
        RememberFlex();
        PlaceSettings(scaled: false);
        _settingsPage.ResumeLayout(false);
        _controls.Plugged += _controlsPanel.Plugged;
        _controls.Changed += _controlsPanel.Reload;
        _controlsPanel.Chosen += _controls.CloseNotice;
    }

    void BuildSettingsPage()
    {
        // Gebouwd voor het kleinste venster; PlaceSettings geeft alles daarna de ruimte die er is.
        const int cardH = 352, side = SideW, pageW = SettingsW;
        var card = _settingsCard;
        _settingsPage.Controls.Add(card);

        Panel Section(string name, string intro)
        {
            var index = _sections.Count;
            var tab = new FlatButton { Kind = FlatButton.Kinds.Segment, Text = name, Radius = S(8), AccessibleRole = AccessibleRole.PageTab };
            tab.SetBounds(S(16), S(16 + 46 * index), S(side - 32), S(40));
            tab.Click += (_, _) => ShowSection(index);
            card.Controls.Add(tab);
            var page = new Panel { BackColor = card.BackColor, Visible = false };
            page.SetBounds(S(side), S(10), S(pageW), S(cardH - 20));
            card.Controls.Add(page);
            _sections.Add((tab, page));
            var title = new Label { Text = name, Font = Theme.Display(15f), ForeColor = Theme.Text, BackColor = card.BackColor, AutoSize = false };
            title.SetBounds(S(12), S(4), S(pageW - 260), S(28));
            page.Controls.Add(title);
            var text = new Label { Text = intro, Font = Theme.Font(9.5f), ForeColor = Theme.Muted, BackColor = card.BackColor, AutoSize = false };
            text.SetBounds(S(14), S(34), S(pageW - 40), S(20));
            page.Controls.Add(text);
            return page;
        }

        // Eén regel: wat het is, wat het doet, en rechts de knop.
        void Row(Panel page, int row, string name, string what, params (FlatButton Button, int Width)[] buttons)
        {
            int y = 68 + 58 * row, right = pageW - 22;
            foreach (var (button, width) in buttons.Reverse())
            {
                right -= width;
                button.SetBounds(S(right), S(y + 4), S(width), S(38));
                page.Controls.Add(button);
                right -= 10;
            }
            var title = new Label { Text = name, Font = Theme.Font(10.5f, semibold: true), ForeColor = Theme.Text, BackColor = card.BackColor, AutoSize = false };
            title.SetBounds(S(14), S(y), S(right - 24), S(22));
            page.Controls.Add(title);
            var text = new Label { Text = what, Font = Theme.Font(9.5f), ForeColor = Theme.Muted, BackColor = card.BackColor, AutoSize = false, AutoEllipsis = true };
            text.SetBounds(S(14), S(y + 23), S(right - 24), S(20));
            page.Controls.Add(text);
            _entries.Add(new(page, title, text, buttons.Select(b => ((Control)b.Button, b.Width)).ToArray()));
        }

        void Check(Panel page, int y, CheckBox box)
        {
            box.BackColor = card.BackColor;
            box.Font = Theme.Font(10f);
            box.Location = new Point(S(16), S(y));
            page.Controls.Add(box);
            _entries.Add(new(page, null, null, [(box, 0)]));
        }

        // 1. Waar de bestanden staan.
        var files = Section(L.T("Bestanden", "Files"), L.T("Waar je emulator en je spel staan. Alles blijft op deze pc.", "Where your emulator and your game are. Everything stays on this PC."));
        int top = S(62);
        AddPathRow(files, pageW, L.T("Emulator (Ryujinx of Eden)", "Emulator (Ryujinx or Eden)"), _ryujinx, L.T("Ryujinx of Eden|Ryujinx.exe;Ryujinx.Ava.exe;eden.exe|Programma|*.exe", "Ryujinx or Eden|Ryujinx.exe;Ryujinx.Ava.exe;eden.exe|Program|*.exe"), OnRyujinxPicked, ref top);
        var getRyujinx = new FlatButton { Text = L.T("Ophalen / bijwerken", "Get / update") };
        _ryujinx.Width -= S(170 + 10);
        getRyujinx.SetBounds(_ryujinx.Right + S(10), _ryujinx.Top, S(170), S(38));
        getRyujinx.Click += async (_, _) => await Busy(() => OfferOnlineRyujinx(asked: true));
        files.Controls.Add(getRyujinx);
        _busyButtons.Add(getRyujinx);
        _pickers.Add(getRyujinx);
        AddPathRow(files, pageW, L.T("Zelda: Breath of the Wild (.nsp of .xci)", "Zelda: Breath of the Wild (.nsp or .xci)"), _base, "BOTW (.nsp/.xci)|*.nsp;*.xci", () => { ReadForm(); LoadGameIconAsync(); }, ref top);
        AddPathRow(files, pageW, L.T("Update 1.9.0 van het spel (.nsp)", "Game update 1.9.0 (.nsp)"), _update, "Update (.nsp)|*.nsp", null, ref top);
        // Op een kaart (breed venster) staat ernaast wat het is; anders alleen de naam erboven.
        var captions = files.Controls.OfType<Label>().Skip(2).ToList();
        foreach (var (box, what) in new[] { (_ryujinx, L.T("Hiermee start de launcher het spel.", "The launcher starts the game with this.")),
                     (_base, L.T("Je eigen kopie van het spel.", "Your own copy of the game.")), (_update, L.T("De mod is gemaakt voor deze versie.", "The mod is made for this version.")) })
        {
            var caption = captions.Last(l => l.Top < box.Top);
            var browse = files.Controls.OfType<FlatButton>().Last(b => b.Top == box.Top && b != getRyujinx);
            Label On(string text, Font font, Color color)
            {
                var l = new Label { Text = text, Font = font, ForeColor = color, BackColor = card.BackColor, AutoSize = false, AutoEllipsis = true, Visible = false };
                l.SetBounds(S(14), box.Top, S(480), S(22));
                files.Controls.Add(l);
                _onCards.Add(l);
                return l;
            }
            _offCards.Add(caption);
            _entries.Add(new(files, On(caption.Text, Theme.Font(10.5f, semibold: true), Theme.Text), On(what, Theme.Font(9.5f), Theme.Muted),
                box == _ryujinx ? [(box, 0), (getRyujinx, 170), (browse, 116)] : [(box, 0), (browse, 116)]));
        }
        Check(files, 260, _fixCfg);

        // 2. Controller en toetsen: alles staat meteen open, met de vraag als titel.
        _controlsSection = _sections.Count;
        var pads = Section(L.T("Besturing", "Controls"), "");
        foreach (var old in pads.Controls.Cast<Control>().ToList())
            old.Dispose();
        _controlsPanel = new ControlsPanel(() =>
        {
            if (_settingsPage.Visible && !_busy)
                ReadForm();   // een net gekozen Ryujinx telt meteen
            return ControlsFor();
        }, S, card.BackColor, Log, live: !Probe.Active);
        pads.Controls.Add(_controlsPanel);

        // 3. Samen spelen.
        var together = Section(L.T("Samen spelen", "Playing together"), L.T("Hoe jullie verbinden en wat je van elkaar ziet.", "How you connect and what you see of each other."));
        _partnerHud.Text = L.T("Aanpassen", "Change");
        Row(together, 0, L.T("Je vriend in beeld", "Your friend on screen"), L.T("Naam, harten, kaart en teleporteren.", "Name, hearts, map and teleporting."), (_partnerHud, 180));
        _hudFold = PartnerHudPanel.Attach(together, _partnerHud, _s, _nickname, S, Log);
        _hudFold.Tag = together;
        _hudFold.Opening += () => { _hudOpened = true; EdgesOn(together, _hudFold.Parent); };
        _newGame.Text = L.T("Nieuw beginnen…", "Start over…");
        _newGame.Click += async (_, _) => await NewCoopGame();
        Row(together, 1, L.T("Nieuw co-op-spel", "New co-op game"), L.T("Begin samen opnieuw. Je saves worden niet gewist.", "Start again together. Your saves are not deleted."), (_newGame, 180));
        Check(together, 196, _vpn);

        // 4. Prestaties.
        var speed = Section(L.T("Prestaties", "Performance"), L.T("Geldt vanaf de volgende keer dat je Zelda start.", "Takes effect the next time you start Zelda."));
        _performancePage = new PerformancePage(speed, S, () =>
        {
            var exe = _ryujinx.Text.Trim().Trim('"');
            return (exe, new Settings { RyujinxExe = exe }.RyujinxDataDir(_dataDirOverride));
        }, _performance, _immediate, Log);

        // 5. De rest: wat je zelden nodig hebt.
        var more = Section(L.T("Overig", "Other"), L.T("Dingen die je bijna nooit nodig hebt.", "Things you will hardly ever need."));
        _backups.Text = L.T("Openen…", "Open…");
        _backups.Click += (_, _) => ShowBackups();
        Row(more, 0, L.T("Reservekopie van je instellingen", "Backup of your settings"), L.T("Maak een kopie of zet een oude terug.", "Make a copy or restore an old one."), (_backups, 180));
        _shortcut.Text = L.T("Maken", "Create");
        _shortcut.Click += (_, _) => MakeShortcut();
        Row(more, 1, L.T("Snelkoppeling", "Shortcut"), L.T("Zet de launcher op je bureaublad.", "Put the launcher on your desktop."), (_shortcut, 180));
        Row(more, 2, L.T("Werkt er iets niet?", "Something not working?"), L.T("Bekijk wat er misging, of maak een bestand voor wie je helpt.", "See what went wrong, or make a file for whoever helps you."), (_logBtn, 130), (_packLogs, 160));
        _uninstall.Kind = FlatButton.Kinds.DangerGhost;
        Row(more, 3, L.T("Mod verwijderen", "Remove the mod"), L.T("Haalt de co-op-mod uit je emulator. Je spel en saves blijven.", "Takes the co-op mod out of your emulator. Your game and saves stay."), (_uninstall, 180));
        // Ontwikkelaarsmodus: klein, rechts op de rij van de titel.
        _devBtn.SetBounds(S(pageW - 22 - 200), S(4), S(200), S(30));
        _devBtn.Font = Theme.Display(9.5f);
        _devBtn.Click += (_, _) => ConfigureDeveloperMode();
        UpdateDevButton();
        more.Controls.Add(_devBtn);
        _devBtn.BringToFront();

        _back.SetBounds(S(16), S(cardH - 16 - 42), S(side - 32), S(42));
        card.Controls.Add(_back);
        ShowSection(0);
    }

    /// <summary>
    /// Knop « Nieuw co-op-spel »: zet na een Ja de gedeelde voortgang opzij (Setup.SetAsideCoopGame), zodat de server leeg begint.
    /// Raakt geen saves aan: het nieuwe spel zelf kiezen de spelers allebei in Zelda.
    /// </summary>
    /// <summary>De bewaarde instellingen: nu een kopie maken of een oudere terugzetten. Daarna bouwt het venster zich opnieuw op.</summary>
    void ShowBackups()
    {
        var caption = L.T("BOTW Coop - reservekopie van je instellingen", "BOTW Coop - backup of your settings");
        void Say(string text, MessageBoxIcon icon = MessageBoxIcon.Information)
        {
            Log(text);
            MessageBox.Show(this, Privacy.Mask(text), caption, MessageBoxButtons.OK, icon);
        }
        if (_busy || _restored || RestartForLanguage)
            return;
        try
        {
            var copies = SettingsBackup.List();
            var make = new TaskDialogButton(L.T("Nu een kopie maken", "Make a copy now"));
            var restore = new TaskDialogButton(L.T("Terugzetten", "Restore")) { Enabled = copies.Count > 0 };
            var cancel = Ask.Cancel;
            var page = new TaskDialogPage
            {
                Caption = caption, Heading = L.T("Reservekopie van je instellingen", "Backup of your settings"), AllowCancel = true,
                Text = L.T("De launcher maakt voor elke update vanzelf een kopie van je instellingen in de launcher en in Ryujinx. De laatste vijf blijven bewaard. Je saves zitten er niet in en veranderen niet.",
                        "Before each update the launcher makes a copy of your settings in the launcher and in Ryujinx. The last five are kept. Your saves are not included and do not change.")
                    + (copies.Count == 0 ? L.T("\n\nEr is nog geen kopie.", "\n\nThere is no copy yet.") : L.T("\n\nWelke wil je terugzetten?", "\n\nWhich one do you want to restore?")),
                Buttons = { restore, make, cancel }, DefaultButton = cancel,
            };
            var saves = new TaskDialogButton(L.T("Co-op-save…", "Co-op save…"));
            if (SaveBackup.List(_s, _s.RyujinxDataDir(_dataDirOverride)).Count > 0)
                page.Buttons.Insert(2, saves);
            foreach (var c in copies)
                page.RadioButtons.Add(new TaskDialogRadioButton(c.When.ToString(L.En ? "yyyy-MM-dd HH:mm" : "dd-MM-yyyy HH:mm")
                    + (c.Mod.Length > 0 ? $"  ({SelfUpdate.Show(c.Mod)})" : "")) { Tag = c, Checked = c == copies[0] });
            var answer = TaskDialog.ShowDialog(this, page);
            var dataDir = _s.RyujinxDataDir(_dataDirOverride);
            if (answer == saves)
            {
                ShowSaveBackups(dataDir, Say);
                return;
            }
            if (answer == make)
            {
                ReadForm();
                _s.Save();
                Say(SettingsBackup.Create(_s, dataDir, Log) != null ? L.T("De kopie is gemaakt.", "The copy was made.")
                    : L.T("Er is geen nieuwe kopie gemaakt: de laatste is al hetzelfde, of het lukte niet (zie het logboek).", "No new copy was made: the latest one is already the same, or it failed (see the log)."));
                return;
            }
            if (answer != restore || page.RadioButtons.FirstOrDefault(r => r.Checked)?.Tag is not SettingsBackup.Copy chosen)
                return;
            // Ryujinx schrijft zijn instellingen bij het sluiten terug: dan was het terugzetten voor niets.
            if (GameRunning() || RyujinxProfiles.RyujinxRunning() || (_relay != null && !_relay.HasExited))
            {
                Say(L.T("Het spel, de emulator of de server staat nog open. Sluit die eerst en probeer het dan opnieuw.", "The game, the emulator or the server is still open. Close it first and then try again."), MessageBoxIcon.Warning);
                return;
            }
            SettingsBackup.Restore(chosen, _dataDirOverride, Log);
            _restored = true;
            RestartForLanguage = true;   // het venster opnieuw opbouwen met wat er nu op schijf staat
            BeginInvoke(Close);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidDataException or System.Text.Json.JsonException)
        {
            Say(L.T("Dat lukte niet: ", "That did not work: ") + e.Message, MessageBoxIcon.Warning);
        }
    }

    /// <summary>De Zelda-save van het co-op-profiel terugzetten (SaveBackup).</summary>
    void ShowSaveBackups(string dataDir, Action<string, MessageBoxIcon> say)
    {
        var copies = SaveBackup.List(_s, dataDir);
        var restore = new TaskDialogButton(L.T("Terugzetten", "Restore"));
        var cancel = Ask.Cancel;
        var page = new TaskDialogPage
        {
            Caption = L.T("BOTW Coop - reservekopie van je co-op-save", "BOTW Coop - backup of your co-op save"),
            Heading = L.T($"Zelda-save van « {_s.RyujinxProfile} »", $"Zelda save of « {_s.RyujinxProfile} »"), AllowCancel = true,
            Text = L.T("De launcher maakt een kopie voordat een nieuwe versie van de mod er voor het eerst mee speelt. Terugzetten vervangt alleen de Zelda-save van dit profiel; van de save van nu komt eerst ook een kopie.\n\nWat jullie samen al deelden staat op de server en komt terug als je weer samen speelt.\n\nWelke wil je terugzetten?",
                "The launcher makes a copy before a new version of the mod plays with it for the first time. Restoring only replaces this profile's Zelda save; the current save is copied first.\n\nWhat you already shared is on the server and comes back when you play together again.\n\nWhich one do you want to restore?"),
            Buttons = { restore, cancel }, DefaultButton = cancel,
        };
        foreach (var c in copies)
            page.RadioButtons.Add(new TaskDialogRadioButton(c.When.ToString(L.En ? "yyyy-MM-dd HH:mm" : "dd-MM-yyyy HH:mm")
                + (c.Mod.Length > 0 ? $"  ({SelfUpdate.Show(c.Mod)})" : "")) { Tag = c, Checked = c == copies[0] });
        if (TaskDialog.ShowDialog(this, page) != restore || page.RadioButtons.FirstOrDefault(r => r.Checked)?.Tag is not SaveBackup.Copy chosen)
            return;
        if (GameRunning() || RyujinxProfiles.RyujinxRunning() || (_relay != null && !_relay.HasExited))
        {
            say(L.T("Het spel, de emulator of de server staat nog open. Sluit die eerst en probeer het dan opnieuw.", "The game, the emulator or the server is still open. Close it first and then try again."), MessageBoxIcon.Warning);
            return;
        }
        try
        {
            SaveBackup.Restore(_s, dataDir, chosen, Log);
            say(L.T("De co-op-save is teruggezet.", "The co-op save was restored."), MessageBoxIcon.Information);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidOperationException)
        {
            say(L.T("Dat lukte niet: ", "That did not work: ") + e.Message, MessageBoxIcon.Warning);
        }
    }

    async Task NewCoopGame()
    {
        var caption = L.T("BOTW Coop - nieuw co-op-spel", "BOTW Coop - new co-op game");
        void Say(string text)
        {
            Log(text);
            MessageBox.Show(this, text, caption, MessageBoxButtons.OK, MessageBoxIcon.Information);
        }
        if (CurrentRole == Role.Guest)
        {
            Say(L.T("De host begint een nieuw co-op-spel: de gedeelde voortgang staat op de pc van de host. Vraag je vriend om bij « Instellingen > Samen spelen » op « Nieuw beginnen… » te klikken.\n\nIedereen kiest daarna « Nieuw spel » in Zelda.",
                "The host starts a new co-op game: the shared progress is on their PC. Ask your friend to click « Start over… » under « Settings > Playing together ».\n\nThen everyone chooses « New Game » in Zelda."));
            return;
        }
        bool EmulatorOpen()
        {
            if (!GameRunning() && !RyujinxProfiles.RyujinxRunning() && Process.GetProcessesByName("eden").Length == 0)
                return false;
            Say(L.T("Het spel of de emulator staat nog open. Sla op, sluit hem en klik daarna opnieuw op « Nieuw beginnen… ».",
                "The game or the emulator is still open. Save, close it and then click « Start over… » again."));
            return true;
        }
        if (EmulatorOpen())
            return;
        var save = Setup.ReadCoopSave();
        var old = save.Exists ? L.T($"{save.Progress:N0} gedeelde punten, opgeslagen {save.Saved:dd-MM-yyyy HH:mm}", $"{save.Progress:N0} shared points, saved {save.Saved:yyyy-MM-dd HH:mm}")
            : L.T("nog niets opgeslagen", "nothing saved yet");
        if (Ask.Show(this,
            L.T($"Een nieuw co-op-spel beginnen?\n\nDe gedeelde voortgang van nu ({old}) gaat naar een aparte map. Er wordt niets gewist, en je saves in Ryujinx blijven zoals ze zijn." +
                    (OwnRelayRunning ? " De server stopt eerst even; vraag je vriend om het spel ook te sluiten." : " Ook bij je vriend moet het spel dicht zijn.") +
                    "\n\nBelangrijk: iedereen kiest daarna « Nieuw spel » in Zelda. Laadt een van jullie een oude save, dan vraagt het spel eerst of je die voortgang wilt gebruiken.\n\nWil je je oude save bewaren? Een nieuw spel in hetzelfde profiel kan je oude automatische saves overschrijven. Maak dan eerst een nieuw profiel (keuzelijst op het beginscherm).",
                $"Start a new co-op game?\n\nThe current shared progress ({old}) moves to a separate folder. Nothing is deleted, and your saves in Ryujinx stay as they are." +
                    (OwnRelayRunning ? " The server stops first; ask your friend to close their game." : " Your friend must have closed their game too.") +
                    "\n\nImportant: then everyone chooses « New Game » in Zelda. If one of you loads an old save, the game first asks whether to use that progress.\n\nWant to keep your old save? A new game in the same profile can overwrite your old autosaves. In that case create a new profile first (list on the main screen)."),
            caption, MessageBoxIcon.Question, no: true) != DialogResult.Yes)
            return;
        await Busy(async () =>
        {
            // De vraag kan lang open hebben gestaan.
            if (EmulatorOpen())
                return;
            StopRelay();
            if (Setup.RelayPortInUse())
                throw new InvalidOperationException(L.T("Er draait nog een server van het spel op deze pc, van een andere launcher. Sluit die eerst; er is niets veranderd.",
                    "A game server from another launcher is still running on this PC. Close it first; nothing was changed."));
            _s.StarterKit = false;
            var aside = await Task.Run(Setup.SetAsideCoopGame);
            if (aside != null)
                Log(L.T($"Oude gedeelde voortgang staat in {aside}.", $"Old shared progress is in {aside}."));
            Say(L.T("Klaar: de volgende keer Spelen begint een nieuw co-op-spel. Iedereen kiest dan « Nieuw spel » in Zelda.",
                "Done: the next Play starts a new co-op game. Everyone then chooses « New Game » in Zelda."));
        });
    }

    /// <summary>Snelkoppeling naar deze launcher op het bureaublad van de gebruiker.</summary>
    void MakeShortcut()
    {
        try
        {
            var path = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory), "BOTW Coop.lnk");
            Setup.WriteShortcut(path, Environment.ProcessPath);
            Log(L.T("Snelkoppeling « BOTW Coop » staat op je bureaublad.", "Shortcut « BOTW Coop » is on your desktop."));
            MessageBox.Show(this, L.T("De snelkoppeling « BOTW Coop » staat op je bureaublad.\n\nVerplaats je de map van de launcher, maak hem dan opnieuw.",
                "The shortcut « BOTW Coop » is on your desktop.\n\nIf you move the launcher's folder, create it again."), "BOTW Coop", MessageBoxButtons.OK, MessageBoxIcon.Information);
        }
        catch (Exception e)
        {
            Log(L.T("Snelkoppeling niet gemaakt: ", "Shortcut not created: ") + e.Message);
            MessageBox.Show(this, Privacy.Mask(e.Message), "BOTW Coop", MessageBoxButtons.OK, MessageBoxIcon.Warning);
        }
    }

    void AddPathRow(Control parent, int cardW, string caption, InputBox box, string filter, Action after, ref int y)
    {
        Caption(caption, parent, S(14), y);
        box.SetBounds(S(16), y + S(22), S(cardW - 16 - 22 - 116 - 10), S(38));
        var browse = new FlatButton { Text = L.T("Bladeren…", "Browse…") };
        browse.SetBounds(S(cardW - 22 - 116), y + S(22), S(116), S(38));
        browse.Click += (_, _) =>
        {
            using var dlg = new OpenFileDialog { Filter = filter, CheckFileExists = true };
            if (File.Exists(box.Text))
                dlg.InitialDirectory = Path.GetDirectoryName(box.Text);
            if (dlg.ShowDialog(this) == DialogResult.OK)
            {
                box.Text = dlg.FileName;
                after?.Invoke();
            }
        };
        parent.Controls.Add(box);
        parent.Controls.Add(browse);
        _busyButtons.Add(browse);
        _pickers.Add(browse);
        y += S(64);   // lucht tussen een vak en de naam van het volgende
    }

    void BuildLogPage()
    {
        _logPage.BackColor = Theme.Bg;
        Controls.Add(_logPage);
        var card = _logCard;
        _logPage.Controls.Add(card);
        Caption(L.T("Logboek", "Log"), card, S(22), S(14));
        _log.HandleCreated += (_, _) => Theme.DarkBars(_log);
        card.Controls.Add(_log);
    }

    void BuildFooter()
    {
        _langNl.Selected = !L.En;
        _langEn.Selected = L.En;
        _versionLabel.Font = Theme.Font(9f);
        _versionLabel.BackColor = Theme.Bg;
        _versionLabel.AutoEllipsis = true;
        NameFull();
        Controls.AddRange(new Control[] { _settingsBtn, _fullBtn, _rollback, _langNl, _langEn, _versionLabel });
    }

    /// <summary>
    /// NL/EN-schakelaar: bewaart de keuze en bouwt het venster opnieuw op in die taal. Niet terwijl het spel of de
    /// server draait, want het venster sluiten zou de server stoppen.
    /// </summary>
    void SwitchLanguage(string language)
    {
        // Al aan het sluiten (snel twee keer geklikt) of dezelfde taal: niets doen.
        if (RestartForLanguage || IsDisposed || Disposing || (language == L.English) == L.En)
            return;
        if ((_relay != null && !_relay.HasExited) || GameRunning())
        {
            MessageBox.Show(this,
                L.T("Wissel de taal als het spel dicht is (nu zou de server van het spel stoppen).",
                    "Change the language when the game is closed (doing it now would stop the game server)."),
                "BOTW Coop", MessageBoxButtons.OK, MessageBoxIcon.Information);
            return;
        }
        RestartForLanguage = true;
        _langNl.Enabled = _langEn.Enabled = false;
        ReadForm();
        _s.Language = language;
        _s.Save();
        // Sluiten na de klik, niet midden in de klikafhandeling van de knop zelf.
        BeginInvoke(Close);
    }

    static string OtherLanguage => L.En ? L.Dutch : L.English;

    /// <summary>
    /// Vraag aan wie de launcher voor het eerst opent (die staat dan in het Engels): met een knop voor de andere taal erbij.
    /// Null = van taal gewisseld, het venster komt opnieuw. Zonder <paramref name="action"/> is het alleen een melding.
    /// </summary>
    bool? AskFirstTime(string heading, string text, string action = null)
    {
        var yes = new TaskDialogButton(action ?? "OK");
        var language = new TaskDialogButton(ProfileSetup.OtherLanguageName);
        var page = new TaskDialogPage
        {
            Caption = "BOTW Coop", Heading = heading, Text = Privacy.Mask(text), AllowCancel = true, DefaultButton = yes,
            Icon = action == null ? TaskDialogIcon.Warning : TaskDialogIcon.Information, Buttons = { yes },
        };
        if (action != null)
            page.Buttons.Add(new TaskDialogButton(L.T("Niet nu", "Not now")));
        page.Buttons.Add(language);
        var answer = TaskDialog.ShowDialog(this, page);
        if (answer == language)
        {
            SwitchLanguage(OtherLanguage);
            return null;
        }
        return answer == yes;
    }

    // ---- Etat ----

    bool IsConfigured() => File.Exists(_s.RyujinxExe) && File.Exists(_s.BaseNsp) && File.Exists(_s.UpdateNsp);

    void ShowPage(Panel page)
    {
        if (page == _settingsPage)
            NeedSettingsPage();
        var head = _built && PageTop(page) != PageTop(_page);
        Reveal.Swap(this, new[] { _mainPage, _settingsPage, _logPage }, page, () =>
        {
            _page = page;
            PlaceHero(page);   // op de instellingen is de kop lager als het venster groot is
            _settingsBtn.Text = page == _mainPage ? L.T("⚙  Instellingen", "⚙  Settings") : L.T("←  Terug", "←  Back");
        }, head ? [_settingsBtn, _hero] : [_settingsBtn]);
    }

    Panel _page;   // wat er nu open staat; Visible zegt dat pas als het venster er is

    /// <summary>De regel naast « Elkaar kunnen raken »: voor wie het geldt, en vanaf wanneer als er al een server of spel draait.</summary>
    void UpdateFriendlyFire()
    {
        var guest = CurrentRole == Role.Guest;
        var running = _relay != null && !_relay.HasExited;
        string text;
        if (guest)
            text = L.T("Friendly fire (elkaar raken): dat kiest de host in de eigen launcher, voor iedereen.", "Friendly fire: the host chooses this in their launcher, for everyone.");
        else if (running && _relayFriendlyFire != _friendlyFire.Checked)
            text = (_relayFriendlyFire ? L.T("Nu nog aan. ", "Still on now. ") : L.T("Nu nog uit. ", "Still off now. "))
                + (GameRunning() ? L.T("Je keuze telt als je het spel sluit en weer op Spelen klikt.", "Your choice counts once you close the game and click Play again.")
                    : L.T("Je keuze telt vanaf de volgende keer Spelen.", "Your choice counts from the next Play."));
        else
            text = L.T("Geldt voor iedereen. Alleen de host kan dit kiezen.", "Applies to everyone. Only the host can choose this.");
        // Aan: eerlijk zeggen dat dit nog lang niet af is (niet elke aanval is gemaakt of in het spel getest).
        var early = !guest && _friendlyFire.Checked;
        if (early)
            text = L.T("Nog vroeg in ontwikkeling: niet elke aanval werkt al. ", "Still in early development: not every attack works yet. ") + text;
        if (_friendlyNote.Text == text && _friendlyFire.Visible != guest)
            return;
        Anim.Over(_friendlyNote, () =>
        {
            _friendlyNote.ForeColor = early ? Theme.Warn : Theme.Muted;
            _friendlyFire.Visible = !guest;
            _friendlyNote.Text = text;
            PlaceFriendlyNote(guest);
        });
    }

    enum Role { Host, Guest }

    Role CurrentRole => _guestBtn.Selected ? Role.Guest : Role.Host;

    /// <summary>Andere velden en een andere kop: in een keer, met een zachte overgang.</summary>
    void FadeRole(Role role, Control area) => Anim.Over(area, () => SetRole(role));

    void SetRole(Role role)
    {
        _hostBtn.Selected = role == Role.Host;
        _guestBtn.Selected = role == Role.Guest;
        foreach (var b in new[] { _hostBtn, _guestBtn })
            b.Invalidate();
        _relayAddr.Visible = role == Role.Guest;
        _testBtn.Visible = role == Role.Guest;
        _hostInfo.Visible = role != Role.Guest;
        _ownEye.Visible = role == Role.Host;
        _testmaatRole = role == Role.Host;
        // Bij « Ik join een vriend » staan « Testen » en het adresvak op de plek van de knop: testmaat stoppen, knop weg.
        if (role == Role.Guest && _testmaat != null)
            StopTestmaat(L.T("Testmaat weggehaald: je bent nu gast.", "Test buddy removed: you are now a guest."));
        UpdateTestmaatButton();
        UpdateFriendlyFire();
        UpdateRoute();
        _versionLabel.Text = CoopSaveText();
        // Eigen adressen: opzoeken kost tijd (netwerkkaarten, VPN), dus op de achtergrond (LookupAddresses).
        if (_addresses == null && s_addressPrefetch is { IsCompletedSuccessfully: true } ready)
            _addresses = ready.Result;
        var ip = _addresses?.Lan;
        _addressToCopy = null;
        // Alleen het adres dat de andere speler nodig heeft: via internet het VPN-adres, anders het thuisadres.
        var needed = _s.UseVpn ? _addresses?.Vpn : ip;
        _addressToCopy = needed;
        // Verkort ("a.b.•••.•••") tot het oogje is aangeklikt.
        var shown = _ownEye.Revealed ? needed : Privacy.Mask(needed);
        _hostInfo.Text = _addresses == null
            ? ""   // is er bijna altijd meteen; de regel is er al, er verspringt niets
            : needed != null
            ? L.T($"Jouw adres voor je vrienden:  {shown}", $"Your address for your friends:  {shown}")
            : _s.UseVpn
                ? L.T("Geen VPN gevonden: start Radmin VPN, Tailscale of ZeroTier om via internet te spelen.",
                    "No VPN found: start Radmin VPN, Tailscale or ZeroTier to play over the internet.")
                : L.T("Geen thuisnetwerk gevonden: je vrienden kunnen niet met je verbinden.",
                    "No home network found: your friends cannot connect to you.");
        // Niet Visible teruglezen: dat is false zolang het venster nog niet zichtbaar is.
        var ownControls = role == Role.Host && _addressToCopy != null;
        _ownEye.Visible = ownControls;
        _copyAddr.Visible = ownControls;
        PlaceOwnEye(ownControls);
        _ = LookupAddresses();
    }

    /// <summary>Al vroeg gestart door <see cref="PrefetchAddresses"/> (Program.cs), zodat het venster er niet op wacht.</summary>
    static Task<(string Lan, string Vpn)> s_addressPrefetch;
    (string Lan, string Vpn)? _addresses;
    bool _addressLookup;

    static (string Lan, string Vpn) ReadAddresses() => (Setup.LanAddress(), Setup.VpnAddress());

    /// <summary>Begint met het opzoeken van de eigen adressen, nog voor het venster gebouwd wordt.</summary>
    public static void PrefetchAddresses() => s_addressPrefetch ??= Task.Run(ReadAddresses);

    /// <summary>
    /// Adressen opnieuw opzoeken op de achtergrond (een VPN kan intussen aan- of uitgezet zijn); veranderd, dan de
    /// regel « Jouw adres » bijwerken.
    /// </summary>
    async Task LookupAddresses()
    {
        if (_addressLookup || IsDisposed)
            return;
        // Zonder berichtenlus (de tests) komt het antwoord op een andere draad uit, en die mag niet aan het venster zitten: het bleef daar op vastlopen.
        if (SynchronizationContext.Current == null)
            return;
        _addressLookup = true;
        try
        {
            // Wat Program.cs al had opgezocht, telt één keer; daarna altijd opnieuw kijken.
            var task = Interlocked.Exchange(ref s_addressPrefetch, null) ?? Task.Run(ReadAddresses);
            var found = await task;
            if (IsDisposed || Disposing)
                return;
            if (_addresses == found)
                return;
            _addresses = found;
            FadeRole(CurrentRole, _mainPage);
        }
        catch (Exception)
        {
            // Geen netwerkinformatie: de regel blijft zoals hij is.
        }
        finally
        {
            _addressLookup = false;
        }
    }

    /// <summary>Oogje en « Kopiëren » direct achter "Jouw adres …" (of rechts als de tekst over twee regels loopt).</summary>
    void PlaceOwnEye(bool shown)
    {
        // Het label precies zo breed als de tekst, zodat het nooit over het oogje en de knop ligt.
        var max = _hostInfoMaxWidth;
        // Bij « Ik host » staat rechts de knop « Testmaat erbij »: oogje en « Kopiëren » blijven daar links van.
        if (_testmaatRole && _s.DeveloperMode)
            max -= S(170);
        var width = TextRenderer.MeasureText(_hostInfo.Text, _hostInfo.Font).Width + S(4);
        _hostInfo.Width = !shown || width > max ? max : width;
        _ownEye.Left = _hostInfo.Right + S(4);
        _copyAddr.Left = _ownEye.Right + S(4);
    }

    /// <summary>Eigen adres naar het klembord, zonder het in beeld te zetten (VPN-adres als dat er is).</summary>
    void CopyOwnAddress()
    {
        if (string.IsNullOrEmpty(_addressToCopy))
            return;
        try
        {
            Clipboard.SetText(_addressToCopy);
            _copyAddr.Text = L.T("Gekopieerd", "Copied");
            Log(L.T("Adres gekopieerd: plak het in de chat met je vrienden.", "Address copied: paste it in the chat with your friends."));
            var reset = new System.Windows.Forms.Timer { Interval = 2500 };
            reset.Tick += (_, _) => { reset.Dispose(); if (!IsDisposed) _copyAddr.Text = L.T("Kopiëren", "Copy"); };
            reset.Start();
        }
        catch (Exception e)
        {
            Log(L.T("Kopiëren mislukt: ", "Copy failed: ") + e.Message);
        }
    }

    /// <summary>De route in de kop: jij links (blauw), de ander rechts (oranje), passend bij de gekozen rol.</summary>
    void UpdateRoute()
    {
        var me = _nickname.Text.Trim();
        if (me.Length == 0)
            me = L.T("Jij", "You");
        switch (CurrentRole)
        {
            case Role.Guest:
                // Het adres zelf komt nooit in de kop (ook niet verkort): alleen of het is ingevuld.
                var filled = _relayAddr.Text.Trim().Length > 0;
                _hero.SetRoute(Hero.RouteMode.Guest, me, L.T("verbindt met de host", "connects to the host"),
                    "Host", filled ? L.T("adres ingevuld", "address filled in") : L.T("adres nog invullen", "address still needed"));
                break;
            default:
                _hero.SetRoute(Hero.RouteMode.Host, me, L.T("host het spel", _nickname.Text.Trim().Length == 0 ? "host the game" : "hosts the game"),
                    _guests > 1 ? L.T($"{_guests} vrienden", $"{_guests} friends") : L.T("Je vriend", "Your friend"),
                    _guests > 1 ? L.T("spelen mee", "are playing") : _guests == 1 ? L.T("speelt mee", "is playing") : L.T("verbindt met jou", "connects to you"), _guests);
                break;
        }
    }

    readonly Reveal.Restore _restore = new();

    /// <summary>De launcher is nog een keer geopend: dit venster naar voren halen en antwoorden.</summary>
    protected override void WndProc(ref Message m)
    {
        _restore.Watch(this, ref m);
        if (m.Msg == SingleLauncher.ShowMessage && m.Msg != 0 && m.WParam == SingleLauncher.Key && Visible && !_closeWhenDone && !RestartForLanguage)
        {
            SingleLauncher.Here();
            if (WindowState == FormWindowState.Minimized)
                WindowState = FormWindowState.Normal;
            Activate();
            return;
        }
        base.WndProc(ref m);
        AllowAnySize(ref m);
    }

    void LoadForm()
    {
        _ryujinx.Text = _s.RyujinxExe;
        _base.Text = _s.BaseNsp;
        _update.Text = _s.UpdateNsp;
        _relayAddr.Text = _s.RelayAddress;
        _password.Text = _s.Password;
        _nickname.Text = _s.PlayerNickname;
        _fixCfg.Checked = _s.FixIgnoreMissingServices;
        _vpn.Checked = _s.UseVpn;
        _loadingForm = true;
        _durability.Checked = _s.InfiniteDurability;
        _friendlyFire.Checked = _s.FriendlyFire;
        _loadingForm = false;
        _immediate.Checked = _s.EdenImmediatePresent;
        SetRole(_s.Host ? Role.Host : Role.Guest);
        LoadProfiles();
    }

    void SaveNickname()
    {
        var nick = _nickname.Text.Trim();
        nick = nick.Length > 24 ? nick[..24] : nick;
        if (nick == (_s.PlayerNickname ?? ""))
            return;
        _s.PlayerNickname = nick;
        try { _s.Save(); } catch (IOException) { } catch (UnauthorizedAccessException) { }
    }

    /// <summary>
    /// Bij het sluiten: alles wat is ingevuld bewaren, ook zonder « Opslaan » of « Spelen ». Alleen de velden van het venster
    /// gaan in wat er nu op schijf staat: een tweede launcher of het hulpproces kan de rest intussen veranderd hebben.
    /// </summary>
    void SaveForm()
    {
        if (_restored)
            return;
        var disk = Settings.Load();
        if (_s.LoadFailed || disk.LoadFailed)
            return;
        var before = disk.ToJson();
        ReadForm(disk);
        if (_wasShown)
            disk.WindowPlace = _s.WindowPlace = PlaceText();
        try
        {
            if (disk.ToJson() != before)
                disk.Save();
        }
        catch (IOException) { }
        catch (UnauthorizedAccessException) { }
    }

    /// <summary>Weg van de instellingenpagina (Opslaan, Terug of Logboek): bewaren en het beginscherm bijwerken.</summary>
    void LeaveSettings()
    {
        // Tijdens een installatie niet: die werkt met dezelfde instellingen. Bij het sluiten wordt het alsnog bewaard.
        if (!_settingsPage.Visible || _busy)
            return;
        ReadForm();
        _s.Save();
        RefreshStatus();
        LoadGameIconAsync();
        LoadProfiles();
    }

    void ReadForm() => ReadForm(_s);

    void ReadForm(Settings s)
    {
        s.RyujinxExe = _ryujinx.Text.Trim().Trim('"');
        s.BaseNsp = _base.Text.Trim().Trim('"');
        s.UpdateNsp = _update.Text.Trim().Trim('"');
        s.Host = CurrentRole != Role.Guest;
        s.RelayAddress = _relayAddr.Text.Trim();
        s.Password = _password.Text.Trim();
        var nick = _nickname.Text.Trim();
        s.PlayerNickname = nick.Length > 24 ? nick[..24] : nick;
        s.FixIgnoreMissingServices = _fixCfg.Checked;
        s.UseVpn = _vpn.Checked;
        s.InfiniteDurability = _durability.Checked;
        s.EdenImmediatePresent = _immediate.Checked;
    }

    // ---- Profils Ryujinx ----

    string ProfilesDataDir() => _s.RyujinxDataDir(_dataDirOverride);

    /// <summary>Remplit la liste : « kies een profiel », profils de Ryujinx, profil enregistre absent, nouveau profil.</summary>
    void LoadProfiles(string select = null)
    {
        _loadingProfiles = true;
        try
        {
            _profile.BeginUpdate();
            _profile.Items.Clear();
            if (Eden.IsEdenExe(_s.RyujinxExe))
            {
                // De keuze voor Ryujinx blijft bewaard, maar geldt niet voor Eden.
                _profile.Items.Add(new ProfileItem { Label = L.T("Kies je profiel in Eden zelf", "Choose your profile in Eden itself"), Value = "", IsInfo = true });
                _profile.SelectedIndex = _profileIndex = 0;
                return;
            }
            _profile.Items.Add(new ProfileItem { Label = L.T("Kies een profiel…", "Choose a profile…"), Value = "" });
            var names = RyujinxProfiles.List(ProfilesDataDir()).Select(p => p.Name).ToList();
            foreach (var name in names)
                _profile.Items.Add(new ProfileItem { Label = name, Value = name });
            var wanted = select ?? _s.RyujinxProfile ?? "";
            if (wanted.Length > 0 && !names.Any(n => string.Equals(n.Trim(), wanted.Trim(), StringComparison.OrdinalIgnoreCase)))
                _profile.Items.Add(new ProfileItem { Label = wanted, Value = wanted });
            _profile.Items.Add(new ProfileItem { Label = L.T("＋ Nieuw profiel maken…", "＋ Create new profile…"), IsNew = true });
            int index = 0;
            for (int i = 0; i < _profile.Items.Count; i++)
            {
                var item = (ProfileItem)_profile.Items[i];
                if (!item.IsNew && string.Equals(item.Value.Trim(), wanted.Trim(), StringComparison.OrdinalIgnoreCase))
                {
                    index = i;
                    break;
                }
            }
            _profile.SelectedIndex = index;
            _profileIndex = index;
        }
        finally
        {
            _profile.EndUpdate();
            _loadingProfiles = false;
        }
    }

    bool _startupDone, _profileAsked;

    bool ProfileMissing() => ProfileSetup.Needed(_s, ProfilesDataDir()) && RyujinxProfiles.List(ProfilesDataDir()).Count > 0;

    /// <summary>
    /// Eerste keer (of het gekozen profiel is weg): het venster ProfileSetup komt een keer vanzelf, zodra de vragen van het begin
    /// klaar zijn, Ryujinx dicht is en er profielen te lezen zijn. « Spelen » vraagt het altijd weer (AskProfile).
    /// </summary>
    void OfferProfile()
    {
        if (!_startupDone || _profileAsked || _busy || IsDisposed || _closeWhenDone || !File.Exists(_s.RyujinxExe) || GameRunning()
            || !(Eden.IsEdenExe(_s.RyujinxExe) ? !_s.EdenProfileExplained : ProfileMissing()) || RyujinxProfiles.RyujinxRunning(_s.RyujinxExe))
            return;
        AskProfile();
    }

    /// <summary>Het venster met de uitleg en de keuze (bij Eden alleen de uitleg). Waar als er daarna een geldig profiel is.</summary>
    bool AskProfile()
    {
        _profileAsked = true;
        var dataDir = ProfilesDataDir();
        Form dialog = null;
        using (dialog = ProfileSetup.Build(_s, dataDir, S, name => ProfileSetup.Create(_s, dataDir, name),
            name => ProfileSetup.Choose(_s, dataDir, name, (profile, save) => ConfirmProfile(dialog, profile, save)), language: !_busy))
        {
            var answer = dialog.ShowDialog(this);
            if (answer == DialogResult.Retry)
                SwitchLanguage(OtherLanguage);   // het venster komt opnieuw en vraagt het dan weer
            if (answer != DialogResult.OK)
                return false;
        }
        if (Eden.IsEdenExe(_s.RyujinxExe))
        {
            _s.EdenProfileExplained = true;
            _s.Save();
            return true;
        }
        LoadProfiles();
        Log(L.T($"Co-op-profiel gekozen: {_s.RyujinxProfile}", $"Co-op profile chosen: {_s.RyujinxProfile}"));
        return true;
    }

    bool ConfirmProfile(IWin32Window owner, string profile, ProfileSetup.Zelda save)
    {
        using var question = ProfileSetup.BuildConfirm(profile, save, S);
        return question.ShowDialog(owner) == DialogResult.OK;
    }

    /// <summary>Ander bestaand profiel uit de keuzelijst: dezelfde vraag als in het venster; bij Nee blijft de oude keuze.</summary>
    void ChooseProfile(string name)
    {
        var failed = ProfileSetup.Choose(_s, ProfilesDataDir(), name, (profile, save) => ConfirmProfile(this, profile, save));
        LoadProfiles();
        if (!string.IsNullOrEmpty(failed))
            MessageBox.Show(this, failed, "BOTW Coop", MessageBoxButtons.OK, MessageBoxIcon.Warning);
    }

    void OnProfileChanged()
    {
        if (_loadingProfiles || _profile.SelectedItem is not ProfileItem { IsInfo: false } item)
            return;
        if (!item.IsNew && item.Value.Length > 0 && !string.Equals(item.Value.Trim(), _s.RyujinxProfile?.Trim(), StringComparison.OrdinalIgnoreCase))
        {
            BeginInvoke(() => ChooseProfile(item.Value));
            return;
        }
        if (!item.IsNew)
        {
            _profileIndex = _profile.SelectedIndex;
            _s.RyujinxProfile = item.Value;
            _s.Save();
            return;
        }
        // « Nouveau » : on revient au choix precedent, puis on demande le nom.
        _loadingProfiles = true;
        _profile.SelectedIndex = Math.Max(0, _profileIndex);
        _loadingProfiles = false;
        BeginInvoke(CreateProfile);
    }

    void CreateProfile()
    {
        var name = AskProfileName();
        if (name == null)
            return;
        try
        {
            RyujinxProfiles.Create(ProfilesDataDir(), name);
            _s.RyujinxProfile = name.Trim();
            _s.Save();
            LoadProfiles(name.Trim());
            Log(L.T($"Ryujinx-profiel gemaakt: {name.Trim()}", $"Ryujinx profile created: {name.Trim()}"));
        }
        catch (Exception e)
        {
            MessageBox.Show(this, Privacy.Mask(e.Message), "BOTW Coop", MessageBoxButtons.OK, MessageBoxIcon.Warning);
        }
    }

    /// <summary>Petite fenetre sombre : nom du nouveau profil (32 caracteres au plus). null si annule.</summary>
    string AskProfileName()
    {
        using var dialog = new Form
        {
            Text = L.T("Nieuw Ryujinx-profiel", "New Ryujinx profile"), FormBorderStyle = FormBorderStyle.FixedDialog, StartPosition = FormStartPosition.CenterParent,
            MinimizeBox = false, MaximizeBox = false, ShowInTaskbar = false, BackColor = Theme.Bg, ForeColor = Theme.Text,
            Font = Theme.Font(10f), ClientSize = new Size(S(420), S(170)),
        };
        _ = Reveal.Attach(dialog);
        var label = new Label
        {
            Text = L.T("Naam van het nieuwe profiel (max. 32 tekens)", "Name of the new profile (max. 32 characters)"), AutoSize = false, ForeColor = Theme.Muted,
            Font = Theme.Font(9f, semibold: true), BackColor = Theme.Bg,
        };
        label.SetBounds(S(20), S(16), S(380), S(20));
        var input = new InputBox { Placeholder = L.T("bv. botw met vriend", "e.g. botw with friend") };
        input.Box.MaxLength = 32;
        input.SetBounds(S(18), S(40), S(384), S(38));
        var ok = new FlatButton { Kind = FlatButton.Kinds.Primary, Text = L.T("Maken", "Create") };
        ok.SetBounds(S(420 - 18 - 130), S(110), S(130), S(40));
        var cancel = new FlatButton { Text = L.T("Annuleren", "Cancel") };
        cancel.SetBounds(S(420 - 18 - 130 - 10 - 130), S(110), S(130), S(40));
        string result = null;
        void Accept()
        {
            var n = input.Text.Trim();
            if (n.Length == 0)
            {
                input.Box.Focus();
                return;
            }
            result = n;
            dialog.DialogResult = DialogResult.OK;
        }
        ok.Click += (_, _) => Accept();
        cancel.Click += (_, _) => dialog.DialogResult = DialogResult.Cancel;
        input.Box.KeyDown += (_, e) =>
        {
            if (e.KeyCode == Keys.Enter)
            {
                e.SuppressKeyPress = true;
                Accept();
            }
            else if (e.KeyCode == Keys.Escape)
            {
                e.SuppressKeyPress = true;
                dialog.DialogResult = DialogResult.Cancel;
            }
        };
        dialog.Controls.AddRange(new Control[] { label, input, ok, cancel });
        dialog.Shown += (_, _) => input.Box.Focus();
        return Open(dialog) == DialogResult.OK ? result : null;
    }

    /// <summary>Tekst van de knop rechtsboven op de instellingenpagina.</summary>
    void UpdateDevButton()
    {
        _devBtn.Text = _s.DeveloperMode ? L.T("Ontwikkelaarsmodus: aan", "Developer mode: on") : L.T("Ontwikkelaarscode…", "Developer code…");
        _devBtn.Invalidate();
    }

    /// <summary>
    /// Ontwikkelaarsmodus aan (met de code) of uit. Aan: « Testmaat erbij » en het startpakket worden zichtbaar.
    /// Uit: die opties weer verborgen, een draaiende testmaat wordt gestopt.
    /// </summary>
    void ConfigureDeveloperMode()
    {
        var on = _s.DeveloperMode;
        using var dialog = new Form
        {
            Text = L.T("Ontwikkelaarsmodus", "Developer mode"), FormBorderStyle = FormBorderStyle.FixedDialog, StartPosition = FormStartPosition.CenterParent,
            MinimizeBox = false, MaximizeBox = false, ShowInTaskbar = false, BackColor = Theme.Bg, ForeColor = Theme.Text,
            Font = Theme.Font(10f), ClientSize = new Size(S(420), S(170)),
        };
        _ = Reveal.Attach(dialog);
        var label = new Label
        {
            Text = on
                ? L.T("De ontwikkelaarsmodus staat aan: « Testmaat erbij » en het startpakket (bij « Je vriend in beeld ») zijn zichtbaar.",
                    "Developer mode is on: « Add test buddy » and the starter kit (under « Your friend on screen ») are visible.")
                : L.T("Ontwikkelaarscode", "Developer code"),
            AutoSize = false, ForeColor = Theme.Muted, Font = Theme.Font(9f, semibold: true), BackColor = Theme.Bg,
        };
        label.SetBounds(S(20), S(16), S(380), on ? S(80) : S(20));
        var input = new InputBox { Placeholder = L.T("Code", "Code") };
        input.Box.MaxLength = 16;
        input.SetBounds(S(18), S(40), S(384), S(38));
        input.Visible = !on;
        var error = new Label
        {
            Text = "", AutoSize = false, ForeColor = Theme.Danger, Font = Theme.Font(9f), BackColor = Theme.Bg,
        };
        error.SetBounds(S(20), S(82), S(380), S(20));
        var ok = new FlatButton
        {
            Kind = on ? FlatButton.Kinds.DangerGhost : FlatButton.Kinds.Primary,
            Text = on ? L.T("Ontwikkelaarsmodus uit", "Developer mode off") : L.T("Aanzetten", "Turn on"),
        };
        ok.SetBounds(S(420 - 18 - 200), S(110), S(200), S(40));
        var cancel = new FlatButton { Text = on ? L.T("Sluiten", "Close") : L.T("Annuleren", "Cancel") };
        cancel.SetBounds(S(420 - 18 - 200 - 10 - 130), S(110), S(130), S(40));
        void Accept()
        {
            if (!on && input.Text.Trim() != DeveloperCode)
            {
                error.Text = L.T("Onjuiste code.", "Wrong code.");
                input.Text = "";
                input.Box.Focus();
                return;
            }
            dialog.DialogResult = DialogResult.OK;
        }
        ok.Click += (_, _) => Accept();
        cancel.Click += (_, _) => dialog.DialogResult = DialogResult.Cancel;
        input.Box.KeyDown += (_, e) =>
        {
            if (e.KeyCode == Keys.Enter)
            {
                e.SuppressKeyPress = true;
                Accept();
            }
            else if (e.KeyCode == Keys.Escape)
            {
                e.SuppressKeyPress = true;
                dialog.DialogResult = DialogResult.Cancel;
            }
        };
        dialog.Controls.AddRange(new Control[] { label, input, error, ok, cancel });
        dialog.Shown += (_, _) => { if (!on) input.Box.Focus(); };
        if (Open(dialog) != DialogResult.OK)
            return;
        if (on)
            StopTestmaat(_testmaat == null ? null : L.T("Testmaat weggehaald: ontwikkelaarsmodus uit.", "Test buddy removed: developer mode off."));
        _s.DeveloperMode = !on;
        _s.Save();
        Log(_s.DeveloperMode ? L.T("Ontwikkelaarsmodus aan.", "Developer mode on.") : L.T("Ontwikkelaarsmodus uit.", "Developer mode off."));
        UpdateDevButton();
        // Knop « Testmaat erbij » en de plek van oogje/Kopiëren opnieuw bepalen.
        SetRole(CurrentRole);
    }

    /// <summary>Launcher ferme pendant le jeu : un processus d'aide remet le profil Ryujinx apres la partie.</summary>
    void StartProfileRestoreHelper()
    {
        try
        {
            // Ook als het co-op-spel al dicht is maar er nog een andere Ryujinx open staat.
            if (RestartForLanguage)
                return;   // het nieuwe venster wacht zelf
            var playing = _game is { HasExited: false };
            if ((string.IsNullOrEmpty(_s.ProfileRestoreId) && !RyujinxSession.NeedsRestore(_s)) || (!playing && !RyujinxProfiles.RyujinxRunning())
                || string.IsNullOrEmpty(Environment.ProcessPath))
                return;
            Process.Start(new ProcessStartInfo(Environment.ProcessPath, $"--restore-profile {(playing ? _game.Id : 0)}")
            {
                UseShellExecute = false, CreateNoWindow = true,
            });
        }
        catch (Exception)
        {
            // Le profil sera remis au prochain lancement du launcher.
        }
    }

    /// <summary>Ryujinx choisi : on propose la mise a jour deja selectionnee dans Ryujinx, s'il y en a une.</summary>
    void OnRyujinxPicked()
    {
        ReadForm();
        try
        {
            var upd = Path.Combine(_s.RyujinxDataDir(_dataDirOverride), "games", Setup.TitleId, "updates.json");
            if (string.IsNullOrEmpty(_update.Text) && File.Exists(upd))
            {
                var sel = (string)JsonNode.Parse(File.ReadAllText(upd))?["selected"];
                if (!string.IsNullOrEmpty(sel) && File.Exists(sel))
                    _update.Text = sel;
            }
        }
        catch (Exception)
        {
            // Lecture facultative.
        }
        LoadProfiles();
    }

    void Log(string line)
    {
        if (IsDisposed)
            return;   // venster gesloten (bv. taal gewisseld)
        if (InvokeRequired)
        {
            try { BeginInvoke(() => Log(line)); } catch (InvalidOperationException) { /* venster net gesloten */ }
            return;
        }
        // Geen volledige IP-adressen in beeld: ook het logboek en de statusregel tonen ze verkort.
        line = Privacy.Mask(line);
        _log.AppendText(line + Environment.NewLine);
        var t = line.Trim();
        if (t.Length > 0 && !t.StartsWith("Downloaden: http", StringComparison.Ordinal) && !t.StartsWith("Downloading: http", StringComparison.Ordinal))
            _lastLine.Text = t;
    }

    void Progress(int value)
    {
        if (InvokeRequired)
        {
            try { BeginInvoke(() => Progress(value)); } catch (InvalidOperationException) { /* venster net gesloten */ }
            return;
        }
        _bar.Value = value;
    }

    Setup NewSetup() => new(Log, Progress);

    /// <summary>Laat op de knop « Spelen » en in de statusregel zien wat er nu gebeurt; null = klaar.</summary>
    void Step(string text)
    {
        _step = text;
        _play.Text = text ?? L.T("Spelen", "Play");
        RefreshStatus();
        if (text != null)
            Log(text);
    }

    static string Checking => L.T("Controleren…", "Checking…");
    static string Installing => L.T("Installeren…", "Installing…");
    static string Updating => L.T("Bijwerken…", "Updating…");
    static string Starting => L.T("Spel starten…", "Starting game…");

    void RefreshStatus()
    {
        _zipVersion = _zipForTest ?? Setup.ZipVersion(_localZip);
        var installed = _s.InstalledVersion;
        if (_step != null)
        {
            _status.Dot = Theme.Warn;
            _status.Text = _step;
        }
        else if (_hostGone)
        {
            _status.Dot = Theme.Warn;
            _status.Text = HostAway.ClosedStatus;
        }
        else if (_partnerNote.Length > 0)
        {
            _status.Dot = Theme.Warn;
            _status.Text = _partnerNote;
        }
        else if (string.IsNullOrEmpty(installed))
        {
            _status.Dot = Theme.Muted;
            _status.Text = !IsConfigured() ? L.T("Nog instellen: kies je bestanden bij Instellingen", "Not set up yet: choose your files in Settings")
                : _zipVersion == null ? L.T("De mod ontbreekt nog · de launcher haalt hem op bij « Spelen »",
                    "The mod is still missing · the launcher fetches it when you click « Play »")
                : L.T($"Mod niet geïnstalleerd · versie {SelfUpdate.Show(_zipVersion)} staat klaar", $"Mod not installed · version {SelfUpdate.Show(_zipVersion)} is ready");
        }
        else if (_s.InstallPending && !_busy)
        {
            _status.Dot = Theme.Warn;
            _status.Text = L.T("Installatie niet afgemaakt · klik op « Spelen » om hem af te maken", "Installation not finished · click « Play » to finish it");
        }
        else if (_zipVersion != null && _zipVersion != installed && _s.HoldVersion)
        {
            _status.Dot = Theme.Warn;
            _status.Text = L.T($"Mod {SelfUpdate.Show(installed)} behouden · versie {SelfUpdate.Show(_zipVersion)} via « Installeren / bijwerken »",
                $"Mod {SelfUpdate.Show(installed)} kept · version {SelfUpdate.Show(_zipVersion)} via « Install / update »");
        }
        else if (_zipVersion != null && _zipVersion != installed)
        {
            _status.Dot = Theme.Warn;
            _status.Text = L.T($"Mod {SelfUpdate.Show(installed)} · versie {SelfUpdate.Show(_zipVersion)} uit het archief wordt geïnstalleerd bij « Spelen »",
                $"Mod {SelfUpdate.Show(installed)} · version {SelfUpdate.Show(_zipVersion)} from the archive will be installed when you click « Play »");
        }
        else if (Setup.OtherBuild(_s, _localZip))
        {
            _status.Dot = Theme.Warn;
            _status.Text = L.T($"Nieuwere mod staat klaar ({SelfUpdate.Show(installed)}) · klik op « Spelen » om bij te werken",
                $"A newer mod is ready ({SelfUpdate.Show(installed)}) · click « Play » to update");
        }
        else
        {
            _status.Dot = Theme.Ok;
            _status.Text = L.T($"Mod geïnstalleerd · {SelfUpdate.Show(installed)}", $"Mod installed · {SelfUpdate.Show(installed)}");
        }
        _status.Invalidate();
        _install.Text = L.T("Installeren / bijwerken", "Install / update");
        _rollback.Visible = false;  // « Terug naar vorige versie » weggehaald: beide spelers gebruiken de zip naast de launcher.
        if (_rollback.Visible)
            _rollback.Text = L.T($"Terug naar {SelfUpdate.Show(_s.PreviousVersion)}", $"Back to {SelfUpdate.Show(_s.PreviousVersion)}");
        _versionLabel.Text = CoopSaveText();
    }

    /// <summary>Etat de la sauvegarde de partie coop (tenue par le relais de l'hote), pour le pied de page.</summary>
    string CoopSaveText()
    {
        if (CurrentRole == Role.Guest)
            return L.T("Co-op-spel: staat bij de host", "Co-op game: saved by the host");
        var save = Setup.ReadCoopSave();
        if (!save.Exists)
            return L.T("Co-op-spel: nieuw (opgeslagen bij de eerste voortgang)", "Co-op game: new (saved at the first progress)");
        var when = save.Saved.Date == DateTime.Today
            ? L.T($"vandaag {save.Saved:HH:mm}", $"today {save.Saved:HH:mm}")
            : L.T($"{save.Saved:dd-MM HH:mm}", $"{save.Saved:MM-dd HH:mm}");
        return L.T($"Co-op: {save.Progress:N0} gedeeld · opgeslagen {when}", $"Co-op: {save.Progress:N0} shared · saved {when}");
    }

    /// <summary>De reservekopie van de instellingen bij de start (Program.cs), op de achtergrond.</summary>
    public static Task StartBackup = Task.CompletedTask;

    async Task OnShownAsync()
    {
        if (IsDisposed)
            return;   // meteen weer gesloten
        await StartBackup;   // eerst de reservekopie, dan pas iets veranderen
        // Profiel van een eerdere co-op-sessie nog niet teruggezet (launcher was dicht): nu doen.
        RyujinxProfiles.RestoreIfPending(_s, Log);
        SelfUpdate.CleanLeftovers(_localZip);
        RefreshStatus();
        if (LookOnly.On)
        {
            // Alles wat iets zou starten, ophalen of buiten de kijkmap zou zetten.
            foreach (var b in new[] { _play, _openRyujinx, _install, _uninstall, _newGame, _shortcut, _packLogs, _testBtn, _testmaatBtn })
                b.Enabled = false;
            foreach (var b in _pickers)
                b.Enabled = false;
            _ryujinx.Box.ReadOnly = _base.Box.ReadOnly = _update.Box.ReadOnly = true;
            _play.Text = L.T("Alleen kijken", "Look only");
            Text += L.T(" - alleen kijken", " - look only");
            Log(LookOnly.Text);
            return;
        }
        if (Probe.Active)
            return;   // test (--startup-timing): geen online vragen
        try { _ = OwnIcon.RefreshAfterUpdate(_s, Environment.ProcessPath); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        ShowListNotice();
        _ = RestoreLaterAsync();
        await Task.Run(() => SettingsGuard.End(_s, Log));   // voor de eerste vraag: vanaf hier kiest de speler
        // Nieuwe versie van de mod of de launcher op GitHub? Alleen na Ja binnenhalen.
        if (await OfferGitHubUpdate())
            return;
        // Online kijken of er een nieuwere Ryujinx is (downloaden en wisselen alleen na Ja).
        await OfferOnlineRyujinx();
        await OfferShortcuts();
        _startupDone = true;
        if (Resume != null)
        {
            // Bijgewerkt bij « Spelen »: gewoon verder, met alle controles van een gewone klik.
            Log(L.T("De launcher is bijgewerkt en gaat verder met spelen.", "The launcher was updated and continues."));
            await Play(openGui: Resume == SelfUpdate.PlayGuiArg);
            return;
        }
        OfferProfile();
    }

    /// <summary>Stond er bij het openen al een Ryujinx aan, dan komt wat nog terug moet zodra die dicht is.</summary>
    async Task RestoreLaterAsync()
    {
        var generation = Volatile.Read(ref RyujinxSession.Generation);
        await Task.Run(() => RyujinxProfiles.RestoreWhenClosed(() => _s, Log, () => IsDisposed || generation != Volatile.Read(ref RyujinxSession.Generation)));
        if (!IsDisposed)
            ShowListNotice();
    }

    /// <summary>Een oude launcher had de spellenlijst op alleen Zelda gezet en niet bewaard: één keer uitleggen.</summary>
    void ShowListNotice()
    {
        if (RyujinxSession.TakeListNotice() is { } text)
            MessageBox.Show(this, text, "BOTW Coop", MessageBoxButtons.OK, MessageBoxIcon.Information);
    }

    static Task<RyujinxShortcuts.Plan> FindShortcuts(string exe, Version version, bool portable) =>
        Task.Run(() => RyujinxShortcuts.Find(RyujinxShortcuts.Folders(), exe, version, portable));

    /// <summary>Snelkoppelingen aanpassen na een Ja, en onthouden dat het voor deze Ryujinx gedaan is.</summary>
    async Task ApplyShortcuts(RyujinxShortcuts.Plan plan, string exe)
    {
        await Task.Run(() => RyujinxShortcuts.Apply(plan, exe, RyujinxShortcuts.Desktop, Log));
        _s.RyujinxShortcutsAsked = exe;
        _s.Save();
    }

    /// <summary>
    /// De gekozen Ryujinx is nieuwer dan die van een snelkoppeling (bijvoorbeeld bijgewerkt met een oudere launcher): eenmalig
    /// aanbieden om ze gelijk te maken.
    /// </summary>
    async Task OfferShortcuts()
    {
        var exe = _ryujinx.Text.Trim().Trim('"');
        if (IsDisposed || _busy || !File.Exists(exe) || Eden.IsEdenExe(exe) || string.Equals(_s.RyujinxShortcutsAsked, exe, StringComparison.OrdinalIgnoreCase))
            return;
        var version = RyujinxLocator.VersionOf(exe);
        var plan = await FindShortcuts(exe, version, RyujinxLocator.IsPortable(exe));
        if (plan.Empty || IsDisposed || _busy || exe != _ryujinx.Text.Trim().Trim('"'))
            return;
        if (Ask.Show(this,
            L.T($"De launcher gebruikt Ryujinx {version}:\n{exe}\n\nZal ik zorgen dat je dezelfde Ryujinx krijgt als je hem zelf opent? {plan.Sentence()}\n\nEr wordt geen oude Ryujinx verwijderd. Deze vraag komt maar één keer.",
                $"The launcher uses Ryujinx {version}:\n{exe}\n\nShould I make sure you get the same Ryujinx when you open it yourself? {plan.Sentence()}\n\nNo old Ryujinx is removed. This question is asked only once."),
            "BOTW Coop - Ryujinx", MessageBoxIcon.Question) == DialogResult.Yes)
        {
            await ApplyShortcuts(plan, exe);
            return;
        }
        _s.RyujinxShortcutsAsked = exe;
        _s.Save();
        Log(L.T("Snelkoppelingen van Ryujinx niet aangepast.", "Ryujinx shortcuts not changed."));
    }

    /// <summary>
    /// Staat er op GitHub een nieuwere mod of launcher, dan vraagt de launcher of hij die mag binnenhalen. "Nee" wordt
    /// per release onthouden. Na Ja gaat alles vanzelf: downloaden, controleren, vervangen en opnieuw starten. Lukt dat niet,
    /// dan komt « Opnieuw proberen »; er gaat nooit een website open. Geeft true als de launcher zichzelf vervangt of sluit.
    /// </summary>
    /// <param name="wanted">De speler heeft al « bijwerken » gekozen: niet nog eens vragen en altijd de uitkomst melden.</param>
    /// <param name="again">Ook vragen als deze versie eerder is afgeslagen.</param>
    /// <param name="found">Al gevonden bij « Spelen », binnen <see cref="Busy"/>: niet nog eens kijken, en daarna gaat het spelen verder.</param>
    /// <param name="then">Bij « Spelen »: optie waarmee de nieuwe launcher verder gaat.</param>
    async Task<bool> OfferGitHubUpdate(bool wanted = false, bool again = false, SelfUpdate.Info found = null, string then = null)
    {
        const string caption = "BOTW Coop";
        // Alleen de exe gedownload: zonder modarchief kan er niets. Dan vraagt hij het altijd, ook na een eerdere Nee.
        var missing = _zipVersion == null && string.IsNullOrEmpty(_s.InstalledVersion);
        void Say(string text)
        {
            Log(text);
            if (wanted || missing)
                MessageBox.Show(this, text, caption, MessageBoxButtons.OK, MessageBoxIcon.Information);
        }
        // Zonder mod is er nog niets dat blijft werken: dan zeggen hoe het met de hand kan.
        string After() => _zipVersion == null && string.IsNullOrEmpty(_s.InstalledVersion) ? "\n\n" + ByHandText
            : L.T("\n\nWat je nu hebt, blijft gewoon werken.", "\n\nWhat you have now keeps working.");
        var playing = found != null;
        Task Work(Func<Task> work) => playing ? work() : Busy(work);
        if (_busy && !playing)
            return false;
        if (missing && SelfUpdate.FolderProblem(_localZip) is { } problem)
        {
            Log(problem);
            AskFirstTime(MissingHeading, MissingText + "\n\n" + problem);
            return true;   // hier heeft niets anders zin
        }
        var agreed = wanted;
        while (true)   // tot het gelukt is, of tot « Niet nu »
        {
            // Op de achtergrond: ook het aanmaken van de verbinding houdt het venster dan niet op.
            var local = _zipVersion ?? (missing ? null : _s.InstalledVersion);   // nooit een oudere aanbieden dan er al staat
            var info = found;
            found = null;   // na « Opnieuw proberen » wel opnieuw kijken
            string error = null;
            async Task Check()
            {
                try { info = await Task.Run(() => agreed ? Net.RetryAsync(() => SelfUpdate.LatestAsync(local)) : SelfUpdate.LatestAsync(local)); }
                catch (Exception e) { error = Net.Explain(e); }
                _onlineChecked = DateTime.Now;
            }
            if (info != null)
            {
            }
            else if (agreed || again)
            {
                Log(L.T("Kijken of er een nieuwere versie is…", "Checking for a newer version…"));
                await Work(Check);
                if (_closeWhenDone)
                    return true;   // het venster gaat dicht
            }
            else
            {
                await Check();
            }
            if (IsDisposed)
                return false;
            if (info == null)
            {
                Log(L.T("Kon niet kijken of er een nieuwere versie is. ", "Could not check for a newer version. ") + error);
                if ((agreed || missing) && AskRetry(caption, missing ? MissingHeading : L.T("Bijwerken lukt nu niet", "Cannot update right now"), error + After()))
                    continue;
                return false;
            }
            if (info.Refused)
            {
                Say(SelfUpdate.RefusedText(info));
                return false;
            }
            if (missing && info.TooOld && !info.NewerLauncher)
            {
                Say(SelfUpdate.TooOldText(info, SelfUpdate.MinMod));
                return false;
            }
            if (!info.NewerMod && !info.NewerLauncher)
            {
                if (agreed)
                    Say(L.T($"Er staat geen nieuwere versie online. Vraag de host om het bestand {Setup.LocalModZipName} en zet het naast je launcher.",
                        $"There is no newer version online. Ask the host for the file {Setup.LocalModZipName} and put it next to your launcher."));
                return false;
            }
            if (!agreed && !again && !missing && SelfUpdate.Show(_s.UpdateDeclined) == SelfUpdate.Show(info.Tag))
                return false;
            // Intussen al op « Spelen » of « Installeren » geklikt: niet eronder bijwerken, de volgende start vraagt het weer.
            if (!playing && (_busy || GameRunning() || OwnRelayRunning))
            {
                Say(L.T($"Er is een nieuwe versie: {SelfUpdate.Show(info.Tag)}. Sluit het spel en start de launcher opnieuw om bij te werken.",
                    $"There is a new version: {SelfUpdate.Show(info.Tag)}. Close the game and restart the launcher to update."));
                return false;
            }
            if (!agreed)
            {
                var what = new List<string>();
                if (info.NewerMod)
                    what.Add(L.T($"- mod {SelfUpdate.Show(info.ModVersion)} (jij hebt {SelfUpdate.Show(local) ?? "geen"})", $"- mod {SelfUpdate.Show(info.ModVersion)} (you have {SelfUpdate.Show(local) ?? "none"})"));
                if (info.NewerLauncher)
                    what.Add(L.T($"- launcher {SelfUpdate.Show(info.LauncherVersion)} (jij hebt {SelfUpdate.Show(Setup.LauncherVersion)})", $"- launcher {SelfUpdate.Show(info.LauncherVersion)} (you have {SelfUpdate.Show(Setup.LauncherVersion)})"));
                Log(L.T($"Nieuwe versie: {SelfUpdate.Show(info.Tag)}", $"New version: {SelfUpdate.Show(info.Tag)}"));
                var news = info.Notes.Length == 0 ? "" : L.T("\n\nWat is er nieuw:\n", "\n\nWhat's new:\n") + info.Notes;
                var yes = missing
                    ? AskFirstTime(MissingHeading, MissingText + "\n\n" + L.T("De launcher kan dit nu ophalen van GitHub:", "The launcher can fetch this from GitHub now:") + "\n" + string.Join("\n", what),
                        L.T("Nu ophalen", "Fetch now"))
                    : Ask.Show(this,
                    L.T($"Er is een nieuwe versie van BOTW Coop:\n{string.Join("\n", what)}{news}\n\nNu downloaden en bijwerken?\n(Iedereen moet dezelfde versie hebben.)",
                        $"A new version of BOTW Coop is available:\n{string.Join("\n", what)}{news}\n\nDownload and update now?\n(Everyone needs the same version.)"),
                    L.T("BOTW Coop - nieuwe versie", "BOTW Coop - new version"), MessageBoxIcon.Question) == DialogResult.Yes;
                if (yes == null)
                    return true;   // andere taal: het venster komt opnieuw en vraagt het dan weer
                if (yes == false)
                {
                    _s.UpdateDeclined = info.Tag;
                    _s.Save();
                    Log(L.T($"Versie {SelfUpdate.Show(info.Tag)} niet gedownload. Toch doen? Klik op « Installeren / bijwerken ».",
                        $"Version {SelfUpdate.Show(info.Tag)} not downloaded. Changed your mind? Click « Install / update »."));
                    return false;
                }
                agreed = true;
            }
            if (_s.HoldVersion)
            {
                // Ooit teruggezet naar een oude versie: anders installeert « Spelen » de nieuwe niet.
                _s.HoldVersion = false;
                _s.Save();
            }
            // Via Busy: andere knoppen uit en niet sluiten zolang er bestanden vervangen worden.
            string exe = null;
            await Work(async () =>
            {
                Step(Updating);
                try
                {
                    if (info.NewerMod)
                    {
                        Log(L.T("Modarchief downloaden...", "Downloading mod archive..."));
                        var v = await Task.Run(() => SelfUpdate.UpdateModAsync(info, _localZip, Progress, Log));
                        Log(L.T($"Modarchief bijgewerkt naar {SelfUpdate.Show(v)}; het wordt geïnstalleerd bij « Spelen ».", $"Mod archive updated to {SelfUpdate.Show(v)}; it is installed when you click « Play »."));
                    }
                    if (info.NewerLauncher && !_closeWhenDone)
                    {
                        Log(L.T("Launcher downloaden...", "Downloading launcher..."));
                        exe = await Task.Run(() => SelfUpdate.UpdateLauncherAsync(info, Progress, Log));
                    }
                }
                catch (Exception e)
                {
                    error = Net.Explain(e);
                    Log(L.T("Bijwerken mislukt: ", "Update failed: ") + error);
                }
                finally
                {
                    Progress(0);
                }
            });
            while (_closeAsking)
                await Task.Delay(100);   // eerst het antwoord op de vraag over sluiten
            if (_closeWhenDone || IsDisposed)
                return true;   // het venster gaat dicht
            if (error == null && exe == null)
            {
                if (wanted)
                    Say(L.T("Bijgewerkt. Klik opnieuw op « Spelen ».", "Updated. Click « Play » again."));
                return false;
            }
            if (error == null)
            {
                Log(L.T("Launcher bijgewerkt, hij start opnieuw.", "Launcher updated, restarting."));
                SaveForm();   // de nieuwe leest de instellingen meteen
                try
                {
                    SelfUpdate.Restart(exe, then);
                    if (playing)
                        _closeWhenDone = true;   // Busy sluit het venster
                    else
                        Close();
                    return true;
                }
                catch (Exception e)
                {
                    error = L.T("De nieuwe launcher start niet; de oude is teruggezet. ", "The new launcher does not start; the old one was put back. ") + Net.Explain(e);
                    try { SelfUpdate.RestoreOld(exe); }
                    catch (Exception e2) { error = L.T("De nieuwe launcher start niet. De oude staat ernaast als BotwCoopLauncher.exe.oud. ", "The new launcher does not start. The old one is next to it as BotwCoopLauncher.exe.oud. ") + Net.Explain(e2); }
                    Log(error);
                }
            }
            if (!AskRetry(caption, L.T("Bijwerken is niet gelukt", "The update failed"), error + After()))
                return false;
        }
    }

    /// <summary>
    /// Bij « Spelen », na de controles van het profiel: kort kijken of er online een nieuwere mod of launcher is, en dan dezelfde
    /// vraag als bij het openen. Geen antwoord binnen 3 s, geen internet of Nee: gewoon spelen. Waar = de launcher start opnieuw.
    /// Draait de eigen server nog, dan speelt de vriend misschien nog mee: dan niet bijwerken.
    /// </summary>
    async Task<bool> UpdateBeforePlay(bool openGui)
    {
        if (OwnRelayRunning || Probe.Active || !SelfUpdate.CheckDue(_onlineChecked, DateTime.Now)
            || (string.IsNullOrEmpty(_s.InstalledVersion) && Setup.ZipVersion(_localZip) == null))   // dan haalt InstallAsync de nieuwste al op
            return false;
        _onlineChecked = DateTime.Now;
        var info = await SelfUpdate.QuickLatestAsync(Setup.ZipVersion(_localZip) ?? _s.InstalledVersion, TimeSpan.FromSeconds(3));
        if (_closeWhenDone || IsDisposed)
            return true;
        if (info == null)
        {
            Log(L.T("Kon nu niet kijken of er een nieuwere versie is; het spel start gewoon.", "Could not check for a newer version now; the game just starts."));
            return false;
        }
        return await OfferGitHubUpdate(found: info, then: openGui ? SelfUpdate.PlayGuiArg : SelfUpdate.PlayArg);
    }

    static string MissingHeading => L.T("De mod is nog niet opgehaald", "The mod has not been fetched yet");
    static string MissingText => L.T($"Naast de launcher ontbreekt het bestand {Setup.LocalModZipName}. Daar zit de co-op-mod in; zonder dat bestand kun je niet samen spelen.",
        $"The file {Setup.LocalModZipName} is missing next to the launcher. It contains the co-op mod; without it you cannot play together.");
    static string ByHandText => L.T($"Lukt het niet? Vraag de host om het bestand {Setup.LocalModZipName} en zet het naast de launcher.",
        $"Still not working? Ask the host for the file {Setup.LocalModZipName} and put it next to the launcher.");

    /// <summary>
    /// Installeren of spelen zonder modarchief: zelf ophalen van de nieuwste release. Onwaar = niet gelukt en de speler wil niet
    /// nog eens. Er is dan niets geïnstalleerd of veranderd.
    /// </summary>
    async Task<bool> FetchMissingMod()
    {
        Step(L.T("Mod ophalen…", "Fetching the mod…"));
        Log(MissingText + L.T(" De launcher haalt het nu op.", " The launcher is fetching it now."));
        while (true)
        {
            try
            {
                var v = await Task.Run(() => SelfUpdate.FetchMissingModAsync(_localZip, _s.InstalledVersion, Progress, Log));
                _zipVersion = v;
                Log(L.T($"De mod is opgehaald en gecontroleerd: versie {SelfUpdate.Show(v)}.", $"The mod was fetched and checked: version {SelfUpdate.Show(v)}."));
                return !_closeWhenDone && !IsDisposed;
            }
            catch (Exception e) when (e is not InvalidOperationException)
            {
                var error = Net.Explain(e);
                Log(L.T("De mod is niet opgehaald: ", "The mod was not fetched: ") + error);
                if (_closeWhenDone || IsDisposed || !AskRetry("BOTW Coop", MissingHeading, error + "\n\n" + ByHandText))
                    return false;
            }
            finally
            {
                Progress(0);
            }
        }
    }

    /// <summary>Foutvenster met de knop « Opnieuw proberen ». Waar = opnieuw. Er gaat nooit een website open.</summary>
    bool AskRetry(string caption, string heading, string text)
    {
        var retry = new TaskDialogButton(L.T("Opnieuw proberen", "Try again"));
        var page = new TaskDialogPage
        {
            Caption = caption, Heading = heading, Text = Privacy.Mask(text), Icon = TaskDialogIcon.Warning, AllowCancel = true,
            Buttons = { retry, new TaskDialogButton(L.T("Niet nu", "Not now")) }, DefaultButton = retry,
        };
        return TaskDialog.ShowDialog(this, page) == retry;
    }

    /// <summary>
    /// Is er een nieuwere canary dan de gekozen Ryujinx, of is er nog geen Ryujinx, dan vraagt de launcher of hij die mag
    /// installeren (RyujinxOnline). Zonder Ja verandert er niets. Lukt het niet, dan komt « Opnieuw proberen »; er gaat nooit
    /// een website open.
    /// </summary>
    /// <param name="asked">
    /// Vanuit een knop, binnen <see cref="Busy"/>: ook vragen na een eerdere Nee, en altijd de uitkomst melden. Anders (bij het
    /// openen van de launcher) wordt een Nee per versie onthouden, en is niet kunnen kijken alleen een regel in het logboek.
    /// </param>
    async Task OfferOnlineRyujinx(bool asked = false)
    {
        const string caption = "BOTW Coop - Ryujinx";
        string Chosen() => _ryujinx.Text.Trim().Trim('"');
        bool Stop() => IsDisposed || GameRunning() || (!asked && _busy);
        void Say(string text)
        {
            Log(text);
            if (asked)
                MessageBox.Show(this, text, caption, MessageBoxButtons.OK, MessageBoxIcon.Information);
        }
        var current = Chosen();
        if (Eden.IsEdenExe(current))
        {
            if (asked)
                Say(L.T("Je hebt Eden gekozen. De launcher kan alleen Ryujinx ophalen of bijwerken.", "You chose Eden. The launcher can only get or update Ryujinx."));
            return;
        }
        var missing = !File.Exists(current);
        RyujinxOnline.Release newer;
        while (true)
        {
            string error;
            try
            {
                newer = await Task.Run(() => Net.RetryAsync(() => RyujinxOnline.LatestAsync(current)));
                if (Stop() || current != Chosen())
                    return;
                break;
            }
            catch (Exception e)
            {
                error = Net.Explain(e);
            }
            if (Stop() || current != Chosen())
                return;
            Log(L.T("Kon niet kijken of er een nieuwere Ryujinx is. ", "Could not check for a newer Ryujinx. ") + error);
            if (missing)
            {
                // Misschien staat er al een op deze pc.
                await OfferNewerRyujinx(asked);
                if (IsDisposed || File.Exists(Chosen()))
                    return;
            }
            else if (!asked)
            {
                return;   // de gekozen Ryujinx werkt gewoon
            }
            if (!AskRetry(caption, L.T("Ryujinx ophalen lukt nu niet", "Cannot get Ryujinx right now"), error))
                return;
        }
        if (newer == null)
        {
            if (asked)
                Say(missing ? L.T("Er is voor deze pc geen Ryujinx om te downloaden.", "There is no Ryujinx to download for this PC.")
                    : L.T("Je hebt de nieuwste Ryujinx al.", "You already have the newest Ryujinx."));
            return;
        }
        var version = newer.Version.ToString(newer.Version.Revision > 0 ? 4 : 3);
        var key = "bijwerken|" + version;
        if (!asked && string.Equals(_s.RyujinxOnlineDeclined, key, StringComparison.OrdinalIgnoreCase))
            return;
        var cur = newer.Current.Major + newer.Current.Minor == 0 ? L.T("een onbekende versie", "an unknown version") : newer.Current.ToString();
        Log(missing ? L.T($"Nog geen Ryujinx gekozen; online staat canary {version}.", $"No Ryujinx chosen yet; canary {version} is available online.")
            : L.T($"Online staat een nieuwere Ryujinx: canary {version} (jij hebt {cur}).", $"A newer Ryujinx is available online: canary {version} (you have {cur})."));
        var portable = !missing && RyujinxLocator.IsPortable(current);
        // Staat die versie al op deze pc, dan hoeft er niets gedownload te worden.
        if (!portable && await Task.Run(() => RyujinxLocator.FindNewer(current)) is { } local && local.Version >= newer.Version)
        {
            if (!Stop())
                await OfferNewerRyujinx(asked);
            return;
        }
        if (Stop())
            return;
        var size = $"{newer.Size >> 20} MB";
        var question = missing
            ? L.T($"Je hebt nog geen Ryujinx gekozen. Dat is het programma waarin Zelda draait.\n\nRyujinx canary {version} nu ophalen? De launcher downloadt hem ({size}), laat Windows Defender hem scannen en zet hem klaar.\n\nHeb je Ryujinx al op deze pc? Klik dan op Nee en kies hem bij Instellingen.",
                $"You have not chosen a Ryujinx yet. That is the program Zelda runs in.\n\nGet Ryujinx canary {version} now? The launcher downloads it ({size}), has Windows Defender scan it and sets it up.\n\nAlready have Ryujinx on this PC? Then click No and choose it in Settings.")
            : L.T($"Ryujinx bijwerken naar canary {version}?\n\nJe gebruikt nu {cur}. De launcher downloadt de nieuwe versie ({size}), laat Windows Defender hem scannen en gebruikt hem meteen.",
                $"Update Ryujinx to canary {version}?\n\nYou are using {cur} now. The launcher downloads the new version ({size}), has Windows Defender scan it and uses it right away.")
              + (portable ? L.T(" Alleen het programma wordt vervangen: je map « portable » met saves en profielen blijft zoals hij is, en de oude programmabestanden worden bewaard.",
                    " Only the program is replaced: your « portable » folder with saves and profiles stays as it is, and the old program files are kept.")
                : L.T(" Je oude Ryujinx blijft staan. Je saves, profielen, firmware en sleutels blijven waar ze zijn.",
                    " Your old Ryujinx stays. Your saves, profiles, firmware and keys stay where they are."));
        // Zelf Ryujinx openen moet daarna dezelfde versie geven: in dezelfde vraag.
        var shortcuts = await FindShortcuts("", newer.Version, portable);
        if (Stop())
            return;
        if (!shortcuts.Empty)
            question += "\n\n" + shortcuts.Sentence();
        if (Ask.Show(this, question, caption, MessageBoxIcon.Question, no: true) != DialogResult.Yes)
        {
            _s.RyujinxOnlineDeclined = key;
            _s.Save();
            Log(L.T("Ryujinx niet opgehaald. Toch doen? Klik bij Instellingen op « Ophalen / bijwerken ».",
                "Ryujinx not downloaded. Changed your mind? Click « Get / update » in Settings."));
            return;
        }
        string exe = null;
        bool InstallUnscanned(string other) => Ask.Show(this,
            L.T($"Windows Defender kon de download niet scannen, omdat {other} op deze pc actief is.\n\nHet bestand komt van de officiële server van Ryujinx (git.ryujinx.app) en heeft de juiste grootte. {other} kijkt zelf mee als het bestand wordt uitgepakt, maar de launcher kan niet zien wat die ervan vindt.\n\nToch installeren? Bij Nee verandert er niets.",
                $"Windows Defender could not scan the download, because {other} is active on this PC.\n\nThe file comes from the official Ryujinx server (git.ryujinx.app) and has the right size. {other} watches while the file is unpacked, but the launcher cannot see its verdict.\n\nInstall anyway? With No, nothing changes."),
            caption, MessageBoxIcon.Warning, no: true) == DialogResult.Yes;
        async Task Install()
        {
            while (true)
            {
                while (RyujinxProfiles.RyujinxRunning(current))
                {
                    if (!AskRetry(caption, L.T("Ryujinx staat nog open", "Ryujinx is still open"),
                        L.T("Sla je spel op en sluit Ryujinx. Klik daarna op « Opnieuw proberen ».", "Save your game and close Ryujinx. Then click « Try again ».")))
                        return;
                }
                string error;
                try
                {
                    exe = await Task.Run(() => RyujinxOnline.InstallAsync(newer, current, Progress, Log, other => Invoke(() => InstallUnscanned(other))));
                    if (exe == null)
                        return;   // Nee op de vraag over de virusscanner
                    _ryujinx.Text = exe;
                    _s.RyujinxExe = exe;
                    _s.Save();
                    Log(L.T($"Ryujinx canary {version} wordt nu gebruikt: {exe}", $"Now using Ryujinx canary {version}: {exe}"));
                    OnRyujinxPicked();
                    return;
                }
                catch (Exception e) when (exe == null)
                {
                    error = Net.Explain(e);
                }
                finally
                {
                    Progress(0);
                }
                Log(L.T("Ryujinx ophalen mislukt. ", "Getting Ryujinx failed. ") + error);
                while (_closeAsking)
                    await Task.Delay(100);   // eerst het antwoord op de vraag over sluiten
                if (_closeWhenDone || IsDisposed)
                    return;
                if (!AskRetry(caption, L.T("Ryujinx ophalen is niet gelukt", "Getting Ryujinx failed"),
                    error + (missing ? "" : L.T("\n\nJe huidige Ryujinx werkt nog gewoon.", "\n\nYour current Ryujinx still works."))))
                    return;
            }
        }
        await (asked ? Install() : Busy(Install));
        if (exe == null)
            return;
        await ApplyShortcuts(shortcuts, exe);
        if (_closeWhenDone || IsDisposed)
            return;
        // Dezelfde controle als bij « Spelen »; hier alleen om te vertellen wat er nog moet.
        var dataDir = _s.RyujinxDataDir(_dataDirOverride);
        var text = L.T($"Ryujinx canary {version} staat klaar en wordt meteen gebruikt:\n{exe}", $"Ryujinx canary {version} is ready and used right away:\n{exe}");
        if (!File.Exists(Setup.KeysFile(dataDir)))
        {
            // Nog nooit gebruikt: sleutels en firmware kan alleen de speler zelf erin zetten.
            if (Ask.Show(this, text + L.T("\n\nNog één keer doen: zet je eigen sleutels (prod.keys) en firmware in Ryujinx. Sluit hem daarna en kies hier je co-op-profiel.\n\nRyujinx nu openen?",
                    "\n\nDo this once: add your own keys (prod.keys) and firmware to Ryujinx. Then close it and choose your co-op profile here.\n\nOpen Ryujinx now?"),
                caption, MessageBoxIcon.Information) == DialogResult.Yes)
                Process.Start(new ProcessStartInfo(exe) { UseShellExecute = false, WorkingDirectory = Path.GetDirectoryName(exe) });
            return;
        }
        else
        {
            try
            {
                RyujinxProfiles.CheckCoopProfile(_s, dataDir);
                text += L.T($"\n\nJe co-op-profiel « {_s.RyujinxProfile} » is gevonden.", $"\n\nYour co-op profile « {_s.RyujinxProfile} » was found.");
            }
            catch (InvalidOperationException e)
            {
                text += "\n\n" + e.Message;
            }
        }
        if (!missing && !portable)
            text += L.T("\n\nOpen je Ryujinx zelf, gebruik dan een snelkoppeling. In de oude map zit nog de oude versie; laat die niet bijwerken, dat is niet nodig.",
                "\n\nIf you open Ryujinx yourself, use a shortcut. The old folder still holds the old version; no need to update that one.")
                + L.T($"\n\nTerug naar de oude? Kies bij « Instellingen > Bestanden »:\n{current}", $"\n\nGo back to the old one? Choose this under « Settings > Files »:\n{current}");
        MessageBox.Show(this, text, caption, MessageBoxButtons.OK, MessageBoxIcon.Information);
    }

    /// <summary>Icone du jeu, lue dans le .nsp/.xci de l'utilisateur (une fois, puis gardee en cache).</summary>
    static Task<Bitmap> s_firstIcon = StartSplash.Icon;

    async void LoadGameIconAsync()
    {
        if (_hero.Icon != null || !File.Exists(_s.BaseNsp))
            return;
        var keys = Setup.KeysFile(_s.RyujinxDataDir(_dataDirOverride));
        var nsp = _s.BaseNsp;
        try
        {
            _hero.KeepIconPlace = Setup.CachedGameIcon() != null;
            // Het beginscherm heeft het plaatje al gelezen; anders hier, op de achtergrond.
            var ready = Interlocked.Exchange(ref s_firstIcon, null);
            Image img = ready == null ? null : await ready;
            img ??= await Task.Run(() => Setup.EnsureGameIcon(keys, nsp) is { } path ? LoadImage(path) : null);
            if (IsDisposed)
                return;   // venster intussen gesloten (bv. taal gewisseld)
            if (img == null && _hero.KeepIconPlace)
            {
                _hero.KeepIconPlace = false;   // onleesbaar: geen leeg gat laten
                _hero.Invalidate();
            }
            if (img != null && _hero.Icon == null)
            {
                Anim.Over(_hero, () => _hero.Icon = img);
                try
                {
                    Icon = System.Drawing.Icon.FromHandle(new Bitmap(img, 64, 64).GetHicon());
                }
                catch (Exception)
                {
                    // Icone de l'executable gardee.
                }
            }
        }
        catch (Exception e)
        {
            Log(L.T("Spelicoon niet gelezen: ", "Game icon not read: ") + e.Message);
        }
    }

    /// <summary>Captures du README (deja publiees dans le depot) ; gardees en cache, rien n'est requis.</summary>
    async Task LoadCapturesAsync()
    {
        var items = new (string File, string Caption)[]
        {
            ("2026-11-13_pantin-link_J2-voit-J1-grimper.png", L.T("De andere speler is een bewegende Link", "The other player is a moving Link")),
            ("2026-11-14_equipement_deux-instances_J2-voit-J1-equipe.png", L.T("Met eigen harnas en wapens", "With their own armor and weapons")),
            ("2026-11-15_ennemi-anime-par-J1_vu-par-J2_eb3.png", L.T("Vijanden worden gedeeld", "Enemies are shared")),
            ("2026-11-15_teinture-vue-par-J2_zoom_dy5.png", L.T("Geverfde kleding ook", "Dyed clothes too")),
            ("2026-11-11_phaseC_J1-ramasse-le-champignon.png", L.T("Opgepakt? Dan weg bij de ander", "Picked up? Then gone for the other player too")),
        };
        foreach (var (file, caption) in items)
        {
            var path = await Setup.CachedRepoImageAsync(file, "main");
            if (path == null)
                continue;
            try
            {
                _carousel.Add(CropCapture(LoadImage(path)), caption);
            }
            catch (Exception)
            {
                // Image illisible : ignoree.
            }
        }
    }

    /// <summary>Image chargee sans garder le fichier ouvert.</summary>
    static Image LoadImage(string path)
    {
        using var ms = new MemoryStream(File.ReadAllBytes(path));
        using var img = Image.FromStream(ms);
        return new Bitmap(img);
    }

    /// <summary>Captures de fenetre Ryujinx 960x630 : on retire la barre de titre et la barre d'etat.</summary>
    static Image CropCapture(Image img)
    {
        if (img.Width != 960 || img.Height != 630)
            return img;
        var crop = new Bitmap(944, 532);
        using (var g = Graphics.FromImage(crop))
            g.DrawImage(img, new Rectangle(0, 0, 944, 532), new Rectangle(8, 52, 944, 532), GraphicsUnit.Pixel);
        img.Dispose();
        return crop;
    }

    /// <summary>
    /// Sluiten gevraagd terwijl er iets bezig is. Eerste keer: aanbieden om te sluiten zodra het klaar is. Nog een keer:
    /// aanbieden om af te breken (een afgebroken installatie doet « Spelen » opnieuw, Settings.InstallPending).
    /// Waar = nu sluiten.
    /// </summary>
    bool ConfirmCloseWhileBusy()
    {
        var again = _closeWhenDone;
        _closeAsking = true;
        var yes = Ask.Show(this, again
                ? L.T("De launcher is nog bezig. Toch nu afbreken en sluiten?\n\nEen afgebroken installatie wordt de volgende keer opnieuw gedaan.",
                    "The launcher is still busy. Abort and close now anyway?\n\nAn aborted installation is done again next time.")
                : L.T("De launcher is nog bezig met installeren, bijwerken of starten.\n\nVanzelf sluiten zodra dat klaar is?",
                    "The launcher is still installing, updating or starting.\n\nClose automatically when that is done?"),
            "BOTW Coop", MessageBoxIcon.Warning, no: again) == DialogResult.Yes;
        _closeAsking = false;
        _closeWhenDone = again || yes;
        if (!_busy)
            return _closeWhenDone;   // klaar terwijl de vraag open stond
        if (!again && yes)
            Log(L.T("De launcher sluit zodra dit klaar is.", "The launcher closes when this is done."));
        return again && yes;
    }

    async Task Busy(Func<Task> work)
    {
        if (_busy)
            return;
        if (LookOnly.On)
        {
            Log(LookOnly.Text);
            return;
        }
        _busy = true;
        foreach (var b in _busyButtons)
            b.Enabled = false;
        try
        {
            await work();
        }
        catch (Exception e)
        {
            Log(L.T("FOUT: ", "ERROR: ") + e.Message);
            MessageBox.Show(this, Privacy.Mask(e.Message), "BOTW Coop", MessageBoxButtons.OK, MessageBoxIcon.Error);
        }
        finally
        {
            _busy = false;
            foreach (var b in _busyButtons)
                b.Enabled = true;
            Step(null);
            if (_closeWhenDone && !_closeAsking)
                BeginInvoke(Close);
        }
    }

    /// <summary>Draait het spel dat deze launcher heeft gestart nog?</summary>
    bool GameRunning()
    {
        try { return _game != null && !_game.HasExited; }
        catch (InvalidOperationException) { return false; }
    }

    /// <summary>Niet starten, bijwerken of verwijderen onder een draaiend spel.</summary>
    void RequireGameClosed()
    {
        if (GameRunning())
            throw new InvalidOperationException(L.T("Het spel draait nog. Sluit het eerst en probeer het dan opnieuw.",
                "The game is still running. Close it first, then try again."));
    }

    /// <summary>Installeert de mod. Onwaar = gestopt omdat het modarchief ontbreekt en niet opgehaald is.</summary>
    async Task<bool> InstallAsync()
    {
        RequireGameClosed();
        await OfferRyujinx();
        ReadForm();
        _s.Save();
        RequireConfigured();
        CheckPartyInputs();
        // Nog open van buiten deze launcher (of van voor het sluiten ervan): die houdt de mod vast en schrijft Config.json terug.
        if (!Eden.IsEdenExe(_s.RyujinxExe) && RyujinxProfiles.RyujinxRunning(_s.RyujinxExe))
            throw new InvalidOperationException(RyujinxProfiles.AlreadyOpenMessage);
        if (Setup.ZipVersion(_localZip) == null && !await FetchMissingMod())
            return false;
        Step(string.IsNullOrEmpty(_s.InstalledVersion) ? Installing : Updating);
        // Een server van de oude versie zou anders blijven draaien (en weigert dan de nieuwe mod).
        StopRelay();
        await Task.Run(() => NewSetup().InstallAsync(new Setup.Options
        {
            Settings = _s, DataDirOverride = _dataDirOverride, LocalModZip = _localZip,
        }));
        Log(L.T("Installatie klaar.", "Installation finished."));
        _ = RestoreLaterAsync();   // een net geplaatste mod staat in Ryujinx vanzelf aan: uit tot « Spelen »
        return true;
    }

    void RequireConfigured()
    {
        if (IsConfigured())
            return;
        ShowPage(_settingsPage);
        throw new InvalidOperationException(L.T("Kies eerst bij « Instellingen » de emulator, het basisspel en de update 1.9.0.",
            "First choose the emulator, the base game and update 1.9.0 under « Settings »."));
    }

    /// <summary>
    /// Eden: welk profiel aan staat is niet zeker vast te stellen (de keuze zit in Eden zelf), dus vraagt de launcher het
    /// voor elke start. Bij Ryujinx controleert RyujinxProfiles.CheckCoopProfile het.
    /// </summary>
    bool ConfirmEdenProfile() => Ask.Show(this,
        L.T("Let op: bij Eden kan de launcher je profiel niet controleren.\n\nKijk eerst zelf in Eden of je co-op-profiel aan staat. " +
            "Met een ander profiel speel je op de verkeerde save.\n\nStaat het goede profiel aan? Bij « Nee » start het spel niet.",
            "Warning: with Eden the launcher cannot check your profile.\n\nFirst check in Eden yourself that your co-op profile is active. " +
            "With another profile you play on the wrong save.\n\nIs the right profile active? With « No » the game does not start."),
        L.T("BOTW Coop - profiel in Eden", "BOTW Coop - profile in Eden"), MessageBoxIcon.Warning, no: true) == DialogResult.Yes;

    void CheckPartyInputs()
    {
        if (!_s.Host && string.IsNullOrEmpty(_s.RelayAddress))
            throw new InvalidOperationException(L.T("Vul het adres in van de vriend die host (dat staat in de launcher van je vriend bij « Ik host »).",
                "Enter the address of the friend who hosts (it is shown in your friend's launcher under « I'm hosting »)."));
        if (_s.Password.Length > 63 || _s.Password.Any(c => c <= ' ' || c > '~'))
            throw new InvalidOperationException(L.T("Wachtwoord: hoogstens 63 tekens, zonder spaties of accenten.",
                "Password: at most 63 characters, without spaces or accents."));
    }

    /// <summary>
    /// Jouer : installe d'abord le mod (premiere fois) ou la version de l'archive locale si elle differe
    /// (les deux joueurs doivent avoir la meme), recrit la partie (hote / invite, mot de passe), puis
    /// lance le relais (hote) et l'emulateur.
    /// </summary>
    async Task Play(bool openGui)
    {
        _hostGone = false;
        await Busy(() => PlayAsync(openGui));
        await UpdateIfWanted();
    }

    /// <summary>openGui: Ryujinx zelf openen (met de mod en het co-op-profiel, en al je spellen in de lijst) in plaats van meteen het spel.</summary>
    /// <summary>
    /// Staat er een nieuwere Ryujinx op deze computer, dan vraagt de launcher of je die wilt gebruiken. Hij wisselt
    /// nooit zelf. "Nee" wordt onthouden voor die versie, zodat de vraag niet steeds terugkomt.
    /// </summary>
    /// <param name="again">Ook vragen als deze versie eerder is afgeslagen.</param>
    async Task OfferNewerRyujinx(bool again = false)
    {
        var current = _ryujinx.Text.Trim().Trim('"');
        var newer = await Task.Run(() => RyujinxLocator.FindNewer(current));
        if (newer == null)
            return;
        var (exe, version, cur) = newer.Value;
        var key = exe + "|" + version;
        if (!again && string.Equals(_s.RyujinxDeclined, key, StringComparison.OrdinalIgnoreCase))
            return;
        var now = File.Exists(current)
            ? L.T($"Je gebruikt nu Ryujinx {cur}.", $"You are using Ryujinx {cur} now.")
            : current.Length == 0 ? L.T("Je hebt nog geen Ryujinx gekozen.", "You have not chosen a Ryujinx yet.")
            : L.T("Het gekozen Ryujinx-bestand bestaat niet meer.", "The chosen Ryujinx file no longer exists.");
        var shortcuts = await FindShortcuts(exe, version, false);   // een portable Ryujinx wordt nooit aangeboden
        var extra = shortcuts.Empty || (File.Exists(current) && RyujinxLocator.IsPortable(current)) ? "" : "\n\n" + shortcuts.Sentence();
        var answer = Ask.Show(this,
            L.T($"Op deze computer staat Ryujinx {version}:\n{exe}\n\n{now}\n\nWil je versie {version} gebruiken?",
                $"Ryujinx {version} is on this computer:\n{exe}\n\n{now}\n\nDo you want to use version {version}?") + extra,
            L.T("BOTW Coop - nieuwere Ryujinx", "BOTW Coop - newer Ryujinx"), MessageBoxIcon.Question, no: true);
        if (answer == DialogResult.Yes)
        {
            _ryujinx.Text = exe;
            _s.RyujinxExe = exe;
            Log(L.T($"Ryujinx {version} wordt nu gebruikt: {exe}", $"Now using Ryujinx {version}: {exe}"));
            OnRyujinxPicked();
            if (extra.Length > 0)
                await ApplyShortcuts(shortcuts, exe);
        }
        else
        {
            _s.RyujinxDeclined = key;
            Log(L.T($"Nieuwere Ryujinx {version} niet gekozen; je houdt de huidige.", $"Newer Ryujinx {version} not chosen; you keep the current one."));
        }
        _s.Save();
    }

    /// <summary>Voor « Spelen » en « Installeren »: is er geen Ryujinx (meer), dan meteen aanbieden om hem op te halen.</summary>
    Task OfferRyujinx()
    {
        var exe = _ryujinx.Text.Trim().Trim('"');
        return File.Exists(exe) || Eden.IsEdenExe(exe) ? OfferNewerRyujinx() : OfferOnlineRyujinx(asked: true);
    }

    /// <summary>
    /// Meer dan een speler ingesteld in Ryujinx: waarschuwen en aanbieden om de extra spelers uit te zetten. Bij Nee start het spel
    /// gewoon en komt de vraag pas terug als de spelers veranderen. Alleen vlak voor het starten, als Ryujinx dicht is.
    /// </summary>
    void CheckControllers()
    {
        var dataDir = _s.RyujinxDataDir(_dataDirOverride);
        var extra = RyujinxControllers.Find(dataDir, _s.RyujinxExe);
        if (extra != null)
            OfferOneController(extra);
    }

    ControlsWatch _controls;

    /// <summary>De besturing regelt de launcher alleen bij Ryujinx; Eden heeft er een eigen venster voor.</summary>
    ControlsModel ControlsFor() => ModelForTest != null ? ModelForTest : !File.Exists(_s.RyujinxExe) || Eden.IsEdenExe(_s.RyujinxExe) ? null
        : new ControlsModel(_s.RyujinxExe, _s.RyujinxDataDir(_dataDirOverride), _s, Log);

    void OfferOneController(RyujinxControllers.Extra extra)
    {
        var names = RyujinxControllers.Names(extra.Remove);
        Log(L.T($"Let op: in Ryujinx staan ook aan: {names}. Zelda kan dan om het controllerscherm vragen en afsluiten.",
            $"Note: these are also turned on in Ryujinx: {names}. Zelda may then ask for the controller screen and close."));
        if (_s.ControllersKept == extra.Key)
            return;
        if (Ask.Show(this,
            L.T($"In Ryujinx staan meer spelers aan dan Zelda kan gebruiken: {names}.\n\nZelda vraagt dan soms om het controllerscherm en sluit af (zwart scherm). Je vriend speelt op zijn eigen pc en heeft hier geen controller nodig.\n\n{names} uitzetten? {RyujinxControllers.Names(new[] { extra.Keep })} blijft aan. ",
                $"More players are turned on in Ryujinx than Zelda can use: {names}.\n\nZelda then sometimes asks for the controller screen and closes (black screen). Your friend plays on their own PC and needs no controller here.\n\nTurn off {names}? {RyujinxControllers.Names(new[] { extra.Keep })} stays on. ")
              + (extra.ZeldaOnly ? L.T("Dit geldt alleen voor Zelda.", "This is only for Zelda.")
                : L.T("Dit geldt ook voor je andere spellen; in Ryujinx zet je ze zo weer aan (Options > Settings > Input).", "This also affects your other games; you can turn them on again in Ryujinx (Options > Settings > Input)."))
              + L.T(" Er wordt eerst een kopie van de instellingen gemaakt.\n\nBij Nee start het spel gewoon.", " A copy of the settings is made first.\n\nWith No the game just starts."),
            L.T("BOTW Coop - controllers", "BOTW Coop - controllers"), MessageBoxIcon.Warning) != DialogResult.Yes)
        {
            _s.ControllersKept = extra.Key;
            _s.Save();
            return;
        }
        string backup;
        try
        {
            backup = RyujinxControllers.TurnOff(extra, RyujinxProfiles.RyujinxRunning(_s.RyujinxExe));
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            // Bestand bezet of alleen-lezen: niets veranderd, en daar hoeft het spel niet op te wachten.
            Log(L.T("Spelers niet uitgezet in Ryujinx: ", "Players not turned off in Ryujinx: ") + e.Message);
            return;
        }
        Log(L.T($"Uitgezet in Ryujinx: {names}. Kopie van de oude instellingen: {backup}", $"Turned off in Ryujinx: {names}. Copy of the old settings: {backup}"));
    }

    /// <summary>
    /// Zelda in een andere taal dan de launcher: dan staan er in het spel twee talen door elkaar (28-12-2026). Eén keer vragen, en
    /// alleen na Ja verandert de taal, alleen voor Zelda. Een update verandert dit dus nooit vanzelf.
    /// </summary>
    void OfferGameLanguage()
    {
        var dataDir = _s.RyujinxDataDir(_dataDirOverride);
        if (Performance.OtherLanguage(_s.RyujinxExe, dataDir) is not { } other)
            return;
        var asked = $"{(L.En ? "en" : "nl")}|{other.Now}";
        if (_s.GameLanguageAsked == asked)
            return;
        var yes = Ask.Show(this,
            L.T("De launcher en de mod staan op Nederlands, maar Zelda zelf staat op een andere taal. Dan zie je in het spel twee talen door elkaar.\n\n" +
                "Zal ik Zelda ook op Nederlands zetten? Je andere spellen blijven zoals ze zijn. Later wijzigen kan bij « Instellingen > Prestaties ».",
                "The launcher and the mod are in English, but Zelda itself is in another language. In the game you then see two languages mixed.\n\n" +
                "Shall I set Zelda to English too? Your other games stay as they are. You can change it later under « Settings > Performance »."),
            L.T("BOTW Coop - taal van Zelda", "BOTW Coop - Zelda's language"), MessageBoxIcon.Question) == DialogResult.Yes;
        if (yes)
        {
            Performance.Choose(_s.RyujinxExe, dataDir, other.Item, other.Option);
            Performance.ApplyPending(_s.RyujinxExe, Log);
        }
        _s.GameLanguageAsked = asked;
        _s.Save();
    }

    async Task PlayAsync(bool openGui)
    {
        RequireGameClosed();
        Step(Checking);
        await OfferRyujinx();
        ReadForm();
        _s.Save();
        if (openGui && Eden.IsEdenExe(_s.RyujinxExe))
        {
            MessageBox.Show(this, L.T("« Ryujinx openen » werkt alleen met Ryujinx.", "« Open Ryujinx » only works with Ryujinx."), "BOTW Coop", MessageBoxButtons.OK, MessageBoxIcon.Information);
            return;
        }
        if (!Eden.IsEdenExe(_s.RyujinxExe))
        {
            // Net gesloten: Ryujinx heeft soms nog een paar tellen nodig. Daarna weigeren, nooit zelf sluiten.
            for (int i = 0; i < 8 && RyujinxProfiles.RyujinxRunning(_s.RyujinxExe); i++)
                await Task.Delay(500);
            if (RyujinxProfiles.RyujinxRunning(_s.RyujinxExe))
            {
                Log(L.T("Niet gestart: Ryujinx staat al open.", "Not started: Ryujinx is already open."));
                MessageBox.Show(this, RyujinxProfiles.AlreadyOpenMessage, "BOTW Coop", MessageBoxButtons.OK, MessageBoxIcon.Information);
                return;
            }
        }
        // Eden heeft de update al in zijn eigen geheugen: na het installeren is dat bestand niet meer nodig.
        if (!Eden.IsEdenExe(_s.RyujinxExe) || string.IsNullOrEmpty(_s.InstalledVersion)
            || !File.Exists(_s.RyujinxExe) || !File.Exists(_s.BaseNsp))
            RequireConfigured();
        // Het profiel voor al het andere: niet eerst minuten installeren en dan pas weigeren (StartGame controleert nog eens).
        if (!Eden.IsEdenExe(_s.RyujinxExe))
        {
            if (ProfileMissing() && !AskProfile())
            {
                Log(L.T("Niet gestart: er is nog geen co-op-profiel gekozen.", "Not started: no co-op profile has been chosen yet."));
                return;
            }
            RyujinxProfiles.CheckCoopProfile(_s, _s.RyujinxDataDir(_dataDirOverride));
            if (!await _controls.BeforePlayAsync(openGui))
                return;
            CheckControllers();
            OfferGameLanguage();
        }
        else if ((!_s.EdenProfileExplained && !AskProfile()) || !ConfirmEdenProfile())
        {
            return;
        }
        if (await UpdateBeforePlay(openGui))
            return;
        if (string.IsNullOrEmpty(_s.InstalledVersion))
        {
            if (!await InstallAsync())
                return;
        }
        else
        {
            CheckPartyInputs();
            var options = new Setup.Options { Settings = _s, DataDirOverride = _dataDirOverride, LocalModZip = _localZip };
            if (Setup.NeedsArchive(options) && !await FetchMissingMod())
                return;
            if (Setup.NeedsUpdate(options))
                Step(Updating);
            else if (Setup.NeedsInstall(options))
                Step(Installing);
            var updated = await Task.Run(() => NewSetup().UpdateIfNeededAsync(options));
            if (updated)
            {
                // Le relais en cours vient de l'ancienne version : on le relance.
                StopRelay();
            }
            else
            {
                // Role ou mot de passe changes depuis l'installation : on reecrit la configuration du mod.
                NewSetup().ApplyPartySettings(_s, _dataDirOverride);
            }
        }
        if (_closeWhenDone)
            return;
        Step(Starting);
        // Een server van een vorige keer met een ander wachtwoord, andere rol of ander netwerk opnieuw starten.
        var relayKey = $"{_s.Password}|{_s.UseVpn}|{(_s.UseVpn ? Setup.VpnAddress() : null)}|{Setup.LanAddress()}|{_s.FriendlyFire}";
        if (_relay != null && (!_s.Host || relayKey != _relayKey))
            StopRelay();
        var newRelay = _s.Host && (_relay == null || _relay.HasExited);
        if (newRelay)
        {
            await Setup.RequireRelayPortFreeAsync();
            _relayKey = relayKey;
            _relayLogAt = File.Exists(Setup.RelayLogPath) ? new FileInfo(Setup.RelayLogPath).Length : 0;
            var setup = NewSetup();
            _relay = setup.StartRelay(_s);
            _relayIp = setup.RelayIp;
            _relayPassword = _s.Password;
            Guests(0);
            _relayFriendlyFire = _s.FriendlyFire;
            UpdateTestmaatButton();
            if (!await CheckOwnRelayAsync())
            {
                StopRelay();
                return;
            }
        }
        else if (!_s.Host)
        {
            // Invite : on previent tout de suite si l'hote ne repond pas (le jeu reessaierait en silence).
            var server = await Setup.TestRelayAsync(Setup.RelayFor(_s), _s.InstalledVersion);
            var (ok, message) = server;
            Log((ok ? L.T("Verbinding: ", "Connection: ") : L.T("Verbinding: MISLUKT — ", "Connection: FAILED — ")) + message);
            if (!ok && Ask.Show(this, Privacy.Mask(message) + L.T("\n\nToch het spel starten? (het probeert elke 3 s opnieuw te verbinden)",
                    "\n\nStart the game anyway? (it retries the connection every 3 s)"),
                    "BOTW Coop", MessageBoxIcon.Warning) != DialogResult.Yes)
                return;
            if (ok && !ConfirmHostMod(server))
                return;
        }
        if (_closeWhenDone)
            return;
        try
        {
            if (openGui)
                _game = NewSetup().StartGame(_s, _dataDirOverride, openGui: true);
            else
                _game = NewSetup().StartGame(_s, _dataDirOverride);
        }
        catch (Exception)
        {
            // Spel niet gestart: de server die hiervoor aanging ook weer uit.
            if (newRelay && !GameRunning())
                StopRelay();
            throw;
        }
        _gameIsGui = openGui;
        // « Zelda wordt geladen »: alleen bij Ryujinx, en alleen als het spel zelf meteen start.
        if (!openGui && !Eden.IsEdenExe(_s.RyujinxExe))
            LoadingWindow.Open(_game, Handle, Log);
        _s.StarterKit = false;   // was alleen voor deze start
        WatchProfile(_game);
        Progress(0);
    }

    /// <summary>
    /// Gast, voor het starten: heeft de host een andere mod, dan meteen zeggen wie er moet bijwerken. Waar = toch spelen.
    /// Met een ander protocol weigert de server het spel, dus dan is er geen « toch spelen ».
    /// </summary>
    bool ConfirmHostMod(ServerInfo server)
    {
        var own = PartnerMod.Own();
        var diff = PartnerMod.Compare(_s.InstalledVersion, server, own);
        if (diff == PartnerMod.Diff.Same)
            return true;
        var text = PartnerMod.GuestText(diff, _s.InstalledVersion, server.Mod);
        Log(text);
        var canPlay = own.Protocol == 0 || server.Protocol == own.Protocol;
        if (diff == PartnerMod.Diff.MineOlder)
        {
            var update = Ask.Show(this, text + "\n\n" + (canPlay
                    ? L.T("Ja = nu bijwerken\nNee = toch spelen (er kan iets misgaan)\nAnnuleren = niet starten",
                        "Yes = update now\nNo = play anyway (things may go wrong)\nCancel = do not start")
                    : L.T("Met deze versies kunnen jullie niet verbinden. Nu bijwerken?", "These versions cannot connect. Update now?")),
                "BOTW Coop", MessageBoxIcon.Warning, cancel: canPlay);
            _updateWanted = update == DialogResult.Yes;
            return canPlay && update == DialogResult.No;
        }
        if (canPlay)
            return Ask.Show(this, text + L.T("\n\nToch spelen? Er kan iets misgaan.", "\n\nPlay anyway? Things may go wrong."),
                "BOTW Coop", MessageBoxIcon.Warning, no: true) == DialogResult.Yes;
        MessageBox.Show(this, text + L.T("\n\nMet deze versies kunnen jullie niet verbinden.", "\n\nThese versions cannot connect."),
            "BOTW Coop", MessageBoxButtons.OK, MessageBoxIcon.Warning);
        return false;
    }

    /// <summary>Na « Spelen »: bijwerken als de speler daar in <see cref="ConfirmHostMod"/> voor koos.</summary>
    async Task UpdateIfWanted()
    {
        if (!_updateWanted || IsDisposed)
            return;
        _updateWanted = false;
        await OfferGitHubUpdate(wanted: true);
    }

    /// <summary>Host, elke seconde: noemt de launcher van de vriend een andere modversie, dan staat dat in de statusregel.</summary>
    void WatchPartnerMod()
    {
        if (!OwnRelayRunning)
        {
            Guests(0);
            if (_partnerNote.Length > 0)
            {
                _partnerNote = "";
                RefreshStatus();
            }
            return;
        }
        if (PartnerMod.ReadLog(Setup.RelayLogPath, ref _relayLogAt) is not { } lines)
            return;
        Guests(HostAway.Guests(lines) ?? _guests);
        var guest = PartnerMod.GuestVersion(lines);
        if (guest == null)
            return;
        var diff = PartnerMod.Compare(_s.InstalledVersion, guest);
        var note = PartnerMod.HostText(diff, _s.InstalledVersion, guest);
        // Met meer vrienden zegt een goede versie van de een niets over de ander: de waarschuwing blijft dan staan.
        if (note == _partnerNote || note.Length == 0 && _guests > 1)
            return;
        _partnerNote = note;
        if (note.Length > 0)
            Log(note);
        if (diff == PartnerMod.Diff.MineOlder && _s.UpdateDeclined.Length > 0)
        {
            // Eerder « Nee » gezegd tegen die update: bij de volgende start toch weer vragen.
            _s.UpdateDeclined = "";
            try { _s.Save(); } catch (IOException) { } catch (UnauthorizedAccessException) { }
        }
        RefreshStatus();
    }

    bool _profileDialogOpen;

    /// <summary>Test (--play-test): echte SPELEN- of « Ryujinx openen »-knop, wacht, sluit Ryujinx, schrijft het logboek weg.</summary>
    public async Task RunPlayTestAsync(bool gui, int seconds, string resultFile)
    {
        _onlineChecked = DateTime.Now;   // test: geen vraag over bijwerken
        await Busy(() => PlayAsync(gui));
        var started = _game != null;
        Log($"TEST: na {(gui ? "Ryujinx openen" : "SPELEN")}: Ryujinx gestart = {started}");
        var until = Environment.TickCount64 + seconds * 1000L;
        while (Environment.TickCount64 < until && _game != null && !_game.HasExited)
            await Task.Delay(500);
        if (_game != null && !_game.HasExited)
        {
            _game.Kill(true);
            await Task.Run(() => _game.WaitForExit(10000));
        }
        for (int i = 0; i < 40 && RyujinxProfiles.RyujinxRunning(); i++)
            await Task.Delay(500);
        await Task.Delay(4000);   // terugzetter (2 s wachten + werk)
        Log("TEST: einde");
        File.WriteAllText(resultFile, _log.Text);
        StopRelay();
        Close();
    }

    int _guests;            // vrienden die nu meedoen op onze server (0 tot 3)

    /// <summary>Hoeveel vrienden er nu meedoen: ook in de kop.</summary>
    internal void Guests(int count)
    {
        if (count == _guests)
            return;
        _guests = count;
        Anim.Over(_hero, UpdateRoute);
    }

    bool _friendTold;       // de host weet al dat de vriend niet verder kan (spel net gesloten)
    bool _gameWasRunning, _gameIsGui, _reopening;
    bool _hostGone;         // gast: het spel ging dicht omdat de host weg was; staat in beeld tot de volgende keer Spelen

    /// <summary>Elke seconde: spel gesloten omdat de host weg was (gast), of zelf gesloten terwijl de vriend nog speelt (host).</summary>
    void WatchHostAway()
    {
        var running = GameRunning();
        var justClosed = _gameWasRunning && !running;
        _gameWasRunning = running;
        if (running)
            _friendTold = false;
        if (HostAway.Closed is { } closed)
        {
            HostAway.Closed = null;
            if (closed.Game == _game)
                _ = closed.CloseAsync(_gameIsGui, Log);
            _hostGone = true;
            RefreshStatus();
            Tell(HostAway.ClosedText, null);
        }
        else if (justClosed && _guests > 0 && !_busy && !_reopening && !HostAway.WindowsClosing)
        {
            _friendTold = true;
            Tell(HostAway.GameClosedText(_guests), this);
        }

        void Tell(string text, IWin32Window owner)
        {
            Log(text.Replace("\n\n", " "));
            // Bij de gast kan Ryujinx er nog overheen staan: dan boven alles.
            MessageBox.Show(owner, text, "BOTW Coop", MessageBoxButtons.OK, MessageBoxIcon.Information, MessageBoxDefaultButton.Button1,
                owner == null ? MessageBoxOptions.DefaultDesktopOnly : 0);
        }
    }

    readonly HashSet<int> _secondTold = new();
    int _secondTick;

    /// <summary>Opent de speler tijdens de co-op zijn gewone Ryujinx, dan één keer uitleggen dat die op het co-op-profiel staat.</summary>
    void WatchSecondRyujinx()
    {
        if (++_secondTick % 3 != 0 || _game is not { HasExited: false } || Eden.IsEdenExe(_s.RyujinxExe) || string.IsNullOrEmpty(_s.ProfileRestoreId))
            return;
        var others = RyujinxProfiles.Others(_game.Id);
        if (others.Count(_secondTold.Add) == 0)
            return;
        var text = RyujinxProfiles.SecondOpenMessage(_s.RyujinxProfile);
        Log(text.Replace("\n\n", " "));
        MessageBox.Show(text, L.T("BOTW Coop - tweede Ryujinx", "BOTW Coop - second Ryujinx"), MessageBoxButtons.OK, MessageBoxIcon.Warning,
            MessageBoxDefaultButton.Button1, MessageBoxOptions.DefaultDesktopOnly);
    }

    /// <summary>Melding als in Ryujinx van profiel wordt gewisseld tijdens co-op.</summary>
    void WatchProfile(Process game)
    {
        if (game == null || Eden.IsEdenExe(_s.RyujinxExe))
            return;
        var dataDir = _s.RyujinxDataDir(_dataDirOverride);
        ProfileGuard.Watch(_s, dataDir, game, wrong => BeginInvoke(new Action(async () =>
        {
            if (_profileDialogOpen || game.HasExited)
                return;
            _profileDialogOpen = true;
            Log(L.T($"Let op: in Ryujinx is het profiel « {wrong} » gekozen in plaats van « {_s.RyujinxProfile} ».",
                $"Warning: Ryujinx switched to profile « {wrong} » instead of « {_s.RyujinxProfile} »."));
            var answer = Ask.Show(null,
                L.T($"Je hebt in Ryujinx het profiel « {wrong} » gekozen.\n\n" +
                    $"Voor co-op moet « {_s.RyujinxProfile} » aan staan, anders speel je met de verkeerde saves.\n\n" +
                    "Ja = Ryujinx sluiten en meteen opnieuw openen met het juiste profiel\n" +
                    "        (wat je in een draaiend spel nog niet hebt opgeslagen, gaat verloren).\n" +
                    $"Nee = zelf terugzetten in Ryujinx: Options > Manage User Profiles > « {_s.RyujinxProfile} ».",
                    $"You chose the profile « {wrong} » in Ryujinx.\n\n" +
                    $"For co-op « {_s.RyujinxProfile} » must be active, otherwise you play with the wrong saves.\n\n" +
                    "Yes = close Ryujinx and reopen it right away with the right profile\n" +
                    "        (anything not yet saved in a running game is lost).\n" +
                    $"No = switch back yourself in Ryujinx: Options > Manage User Profiles > « {_s.RyujinxProfile} »."),
                L.T("BOTW Coop - verkeerd profiel", "BOTW Coop - wrong profile"), MessageBoxIcon.Warning, no: true, onTop: true);
            _profileDialogOpen = false;
            if (answer != DialogResult.Yes || game.HasExited)
                return;
            _reopening = true;
            try
            {
                game.CloseMainWindow();
                if (!await Task.Run(() => game.WaitForExit(8000)))
                    game.Kill(true);
                await Task.Run(() => game.WaitForExit(10000));
                for (int i = 0; i < 20 && RyujinxProfiles.RyujinxRunning(); i++)
                    await Task.Delay(500);
                RyujinxProfiles.RestoreIfPending(_s, Log);
                await Busy(() => PlayAsync(openGui: true));
            }
            catch (Exception e)
            {
                Log(L.T("Ryujinx niet opnieuw geopend: ", "Ryujinx not reopened: ") + e.Message);
            }
            finally
            {
                _reopening = false;
            }
        })));
    }

    /// <summary>
    /// Hote : le relais vient d'etre lance ; on verifie qu'il repond sur l'adresse donnee a l'autre joueur.
    /// Depuis ce PC, le pare-feu n'intervient pas : la premiere fois, on explique la demande de Windows.
    /// </summary>
    /// <returns>Onwaar = het spel niet starten: zonder server speel je niet samen en wordt er niets gedeeld.</returns>
    async Task<bool> CheckOwnRelayAsync()
    {
        var address = Setup.RelayFor(_s);
        if (string.IsNullOrEmpty(address))
            address = "127.0.0.1:47800";
        var (ok, message) = await Setup.WaitForRelayAsync(_relay, address);
        Log(ok ? L.T("Server van het spel: gestart en bereikbaar.", "Game server: started and reachable.")
            : L.T("Server van het spel: MISLUKT — ", "Game server: FAILED — ") + message);
        if (!ok)
        {
            MessageBox.Show(this, L.T("De server van het spel antwoordt niet op deze pc. Het spel is niet gestart, want samen spelen kan zo niet.\n\n",
                "The game server does not answer on this PC. The game was not started, because you cannot play together this way.\n\n") + Privacy.Mask(message), "BOTW Coop", MessageBoxButtons.OK, MessageBoxIcon.Warning);
            return false;
        }
        if (!_s.FirewallTipShown)
        {
            _s.FirewallTipShown = true;
            _s.Save();
            MessageBox.Show(this,
                L.T("Als Windows vraagt of « Python » het netwerk mag gebruiken, klik dan op « Toegang toestaan » (privénetwerken): " +
                    "dat is de server van het spel, je vrienden moeten die kunnen bereiken.\n\n" +
                    "Een vriend kan dat controleren met de knop « Testen » in de eigen launcher.",
                    "If Windows asks whether « Python » may use the network, click « Allow access » (private networks): " +
                    "that is the game server, your friends must be able to reach it.\n\n" +
                    "A friend can check this with the « Test » button in their own launcher."),
                "BOTW Coop", MessageBoxButtons.OK, MessageBoxIcon.Information);
        }
        return true;
    }

    /// <summary>Invite : verifie que le serveur de l'hote repond, avant de lancer le jeu.</summary>
    async Task TestConnectionAsync()
    {
        _testBtn.Enabled = false;
        _lastLine.Text = L.T("Verbinding testen…", "Testing connection…");
        var installed = _s.InstalledVersion;
        var server = await Setup.TestRelayAsync(_relayAddr.Text, string.IsNullOrEmpty(installed) ? null : installed);
        var (ok, message) = server;
        if (IsDisposed)
            return;   // venster intussen gesloten (bv. taal gewisseld)
        _testBtn.Enabled = !_busy;
        Log((ok ? L.T("Verbinding: ", "Connection: ") : L.T("Verbinding: MISLUKT — ", "Connection: FAILED — ")) + message);
        _lastLine.Text = Privacy.Mask(message);
        var difference = ok && !string.IsNullOrEmpty(installed)
            ? PartnerMod.GuestText(PartnerMod.Compare(installed, server, PartnerMod.Own()), installed, server.Mod) : "";
        if (difference.Length > 0)
        {
            // Dit venster heeft geen knop om bij te werken: zeg waar die wel zit.
            if (PartnerMod.Compare(installed, server, PartnerMod.Own()) == PartnerMod.Diff.MineOlder)
                difference += L.T(" Klik daarvoor op « Spelen » en kies « Ja ».", " To do that, click « Play » and choose « Yes ».");
            Log(difference);
            MessageBox.Show(this, difference, "BOTW Coop", MessageBoxButtons.OK, MessageBoxIcon.Warning);
        }
        if (!ok)
            MessageBox.Show(this, Privacy.Mask(message), "BOTW Coop", MessageBoxButtons.OK, MessageBoxIcon.Warning);
    }

    /// <summary>Archive des journaux sur le Bureau, montree dans l'Explorateur, a envoyer en cas de probleme.</summary>
    void PackLogs()
    {
        try
        {
            ReadForm();
            var path = Setup.PackLogs(_s);
            Log(L.T($"Logboeken verzameld: {path}", $"Logs collected: {path}"));
            Process.Start(new ProcessStartInfo("explorer.exe", $"/select,\"{path}\"") { UseShellExecute = true });
        }
        catch (Exception e)
        {
            Log(L.T("FOUT: ", "ERROR: ") + e.Message);
            MessageBox.Show(this, Privacy.Mask(e.Message), "BOTW Coop", MessageBoxButtons.OK, MessageBoxIcon.Error);
        }
    }

    void Uninstall()
    {
        if (GameRunning())
        {
            MessageBox.Show(this, L.T("Het spel draait nog. Sluit het eerst.", "The game is still running. Close it first."), "BOTW Coop", MessageBoxButtons.OK, MessageBoxIcon.Information);
            return;
        }
        ReadForm();
        if (!Eden.IsEdenExe(_s.RyujinxExe) && RyujinxProfiles.RyujinxRunning(_s.RyujinxExe))
        {
            MessageBox.Show(this, RyujinxProfiles.AlreadyOpenMessage, "BOTW Coop", MessageBoxButtons.OK, MessageBoxIcon.Information);
            return;
        }
        var target = Setup.ModTarget(_s.RyujinxDataDir(_dataDirOverride));
        if (Ask.Show(this, L.T($"De map van de mod definitief verwijderen?\n\n{target}\n\nJe normale opslagbestanden worden niet aangeraakt.",
                    $"Permanently delete the mod folder?\n\n{target}\n\nYour normal save files are not touched."),
                "BOTW Coop", MessageBoxIcon.Question) != DialogResult.Yes)
            return;
        try
        {
            NewSetup().Uninstall(_s, _dataDirOverride);
        }
        catch (Exception e)
        {
            Log(L.T("FOUT: ", "ERROR: ") + e.Message);
        }
        RefreshStatus();
    }

    async Task RollbackAsync()
    {
        ReadForm();
        if (!Setup.CanRollback(_s))
            throw new InvalidOperationException(L.T("Er is geen vorige versie bewaard op deze pc.", "No previous version is kept on this PC."));
        if (Ask.Show(this, L.T($"Terug naar versie {SelfUpdate.Show(_s.PreviousVersion)} van de mod (huidige: {SelfUpdate.Show(_s.InstalledVersion)})?\n\n"
                + "Je opslag wordt niet aangeraakt. Iedereen moet dezelfde versie gebruiken.\n"
                + "Automatisch bijwerken gaat weer aan met de knop « Installeren / bijwerken ».",
                $"Go back to version {SelfUpdate.Show(_s.PreviousVersion)} of the mod (current: {SelfUpdate.Show(_s.InstalledVersion)})?\n\n"
                + "Your saves are not touched. Everyone must use the same version.\n"
                + "Automatic updates come back on with the « Install / update » button."),
                "BOTW Coop", MessageBoxIcon.Question) != DialogResult.Yes)
            return;
        var message = await Task.Run(() => NewSetup().RollbackAsync(new Setup.Options
        {
            Settings = _s, DataDirOverride = _dataDirOverride,
        }));
        Log(message);
    }

    bool TestmaatRunning => _testmaat != null && !_testmaat.HasExited;

    bool OwnRelayRunning => _relay != null && !_relay.HasExited && !string.IsNullOrEmpty(_relayIp);

    /// <summary>Knop « Testmaat erbij » / « Testmaat weg »: tekst en zichtbaarheid.</summary>
    void UpdateTestmaatButton()
    {
        var running = TestmaatRunning;
        // Draait de testmaat nog, dan blijft de knop staan (ook bij « Met z'n tweeën op deze pc »), zodat je hem kunt weghalen.
        // Nooit bij « Ik join een vriend »: daar liggen « Testen » en het adresvak op dezelfde plek.
        // Alleen in ontwikkelaarsmodus (bij uitzetten wordt een draaiende testmaat eerst gestopt).
        _testmaatBtn.Visible = _s.DeveloperMode && (_testmaatRole || running) && !_guestBtn.Selected;
        var text = running ? L.T("Testmaat weg", "Remove test buddy") : L.T("Testmaat erbij", "Add test buddy");
        if (_testmaatBtn.Text != text)
        {
            _testmaatBtn.Text = text;
            _testmaatBtn.Invalidate();
        }
    }

    void ToggleTestmaat()
    {
        if (TestmaatRunning)
        {
            StopTestmaat(L.T("Testmaat weggehaald.", "Test buddy removed."));
            return;
        }
        if (!_s.DeveloperMode)
            return;
        if (!OwnRelayRunning)
        {
            MessageBox.Show(this,
                L.T("De testmaat kan alleen meedoen als jij host en je server draait.\n\nKies « Ik host » en klik eerst op « Spelen ». Daarna kun je de testmaat erbij halen.",
                    "The test buddy can only join when you are hosting and your server is running.\n\nChoose « I'm hosting » and click « Play » first. Then you can add the test buddy."),
                "BOTW Coop", MessageBoxButtons.OK, MessageBoxIcon.Information);
            return;
        }
        try
        {
            _testmaat = Setup.StartTestmaat(_relayIp, _relayPassword);
            _testmaatGame = null;
            Log(L.T($"Testmaat doet mee op je eigen server ({_relayIp}:{Setup.RelayPort}). Logboek: {Setup.TestmaatLogPath}",
                $"Test buddy joins your own server ({_relayIp}:{Setup.RelayPort}). Log: {Setup.TestmaatLogPath}"));
        }
        catch (Exception e)
        {
            _testmaat = null;
            Log(L.T("Testmaat niet gestart: ", "Test buddy not started: ") + e.Message);
            MessageBox.Show(this, Privacy.Mask(e.Message), "BOTW Coop", MessageBoxButtons.OK, MessageBoxIcon.Warning);
        }
        UpdateTestmaatButton();
    }

    /// <summary>Elke seconde: testmaat weg als de server of het spel stopt, of als het script zelf stopte.</summary>
    void WatchTestmaat()
    {
        if (_testmaat != null)
        {
            if (_testmaat.HasExited)
            {
                // Het script stopte zelf (verbinding weg, relay weigert, al een echte partner). Eerst de
                // uitvoer laten uitlopen (WaitForExit zonder tijd wacht op stdout/stderr), dan de reden uit het log.
                try { _testmaat.WaitForExit(); } catch (InvalidOperationException) { /* al afgehandeld */ }
                var reason = Setup.LastTestmaatStop();
                StopTestmaat(reason != null
                    ? L.T($"Testmaat gestopt: {reason}", $"Test buddy stopped: {reason}")
                    : L.T("Testmaat gestopt (zie testmaat.log).", "Test buddy stopped (see testmaat.log)."));
            }
            else if (!OwnRelayRunning)
            {
                StopTestmaat(L.T("Testmaat weggehaald: de server is gestopt.", "Test buddy removed: the server stopped."));
            }
            else
            {
                // Het spel dat draait terwijl de testmaat meedoet; gaat dat dicht, dan gaat de testmaat ook weg.
                if (_game != null && !_game.HasExited)
                    _testmaatGame = _game;
                if (_testmaatGame != null && _testmaatGame.HasExited)
                    StopTestmaat(L.T("Testmaat weggehaald: het spel is gesloten.", "Test buddy removed: the game was closed."));
            }
        }
        UpdateTestmaatButton();
    }

    /// <summary>Testmaat stoppen; message (mag null zijn) komt in het logboek.</summary>
    void StopTestmaat(string message)
    {
        using var testmaat = _testmaat;
        _testmaat = null;
        _testmaatGame = null;
        if (testmaat == null)
            return;
        Setup.StopTestmaat(testmaat);
        if (message != null)
            Log(message);
        if (!IsDisposed)
            UpdateTestmaatButton();
    }

    void StopRelay()
    {
        // De testmaat hoort bij deze server: eerst weg.
        StopTestmaat(_testmaat == null ? null : L.T("Testmaat weggehaald: de server stopt.", "Test buddy removed: the server is stopping."));
        using var relay = _relay;
        _relay = null;
        _partnerNote = "";
        if (relay == null)
            return;
        try
        {
            if (!Setup.StopRelay(relay))
                Log(L.T("De server is gestopt zonder het opslaan van het co-op-spel te bevestigen.",
                    "The server stopped without confirming that the co-op game was saved."));
        }
        catch (Exception e)
        {
            Log(L.T("Server stoppen: ", "Stopping server: ") + e.Message);
        }
    }

    static void CleanOldExe()
    {
        try
        {
            var old = Environment.ProcessPath + ".old";
            if (File.Exists(old))
                File.Delete(old);
        }
        catch (Exception)
        {
            // L'ancienne version tourne encore : on reessaiera au prochain lancement.
        }
    }

    /// <summary>Test (--lang-test): klikt meteen twee keer op de andere taal, zoals een snelle dubbelklik.</summary>
    public void DoubleClickOtherLanguageForTest()
    {
        var other = L.En ? L.Dutch : L.English;
        SwitchLanguage(other);
        SwitchLanguage(other);
    }

    /// <summary>Test (--startup-timing): naar een andere pagina, zoals met de knoppen onderaan.</summary>
    /// <summary>De uitleg nadat het spel dichtging omdat de host weg was, zoals die in beeld blijft staan.</summary>
    public void HostGoneForTest(bool gone) { _hostGone = gone; RefreshStatus(); }
    public void ShowSectionForTest(int section) { ShowPage(_settingsPage); ShowSection(section); }
    [System.ComponentModel.DesignerSerializationVisibility(System.ComponentModel.DesignerSerializationVisibility.Hidden)]
    internal ControlsModel ModelForTest { get; set; }
    internal ControlsPanel ControlsForTest { get { NeedSettingsPage(); return _controlsPanel; } }
    public int SectionsForTest { get { NeedSettingsPage(); return _sections.Count; } }

    /// <summary>Test (--render-test): wie een klein venster in plaats van de speler krijgt (alleen bekijken, niet openen).</summary>
    public Action<Form> DialogForTest;
    DialogResult Open(Form dialog)
    {
        if (DialogForTest == null)
            return dialog.ShowDialog(this);
        DialogForTest(dialog);
        return DialogResult.Cancel;
    }

    public void ShowDialogsForTest(bool developer)
    {
        _s.DeveloperMode = developer;
        if (developer)
            ConfigureDeveloperMode();
        else
            ShowCodeAndName();
        void ShowCodeAndName() { ConfigureDeveloperMode(); AskProfileName(); }
        SetRole(CurrentRole);
        UpdateDevButton();
    }

    /// <summary>Host of gast, met een verzonnen adres (nooit het echte van deze pc).</summary>
    public void ShowRoleForTest(bool host, string typed, string own, bool vpn = false)
    {
        _addressLookup = true;   // niet het echte adres opzoeken
        _s.UseVpn = vpn;
        _addresses = (own, own);
        _relayAddr.Text = typed;
        SetRole(host ? Role.Host : Role.Guest);
    }

    /// <summary>De regel bovenaan, zoals bij deze instellingen.</summary>
    string _zipForTest;
    public void ShowStatusForTest(Action<Settings> change, string zip)
    {
        change(_s);
        _zipForTest = zip;
        RefreshStatus();
    }
    public void FriendlyFireForTest(bool on) => _friendlyFire.Checked = on;
    public void LogForTest(string line) => Log(line);

    public void ShowPageForTest(string page) => ShowPage(page == "settings" ? _settingsPage : page == "log" ? _logPage : _mainPage);

    /// <summary>Test (--render-test): de keuzelijst van het profiel, opengeklapt, als PNG (zonder iets te tonen).</summary>
    public void RenderProfileDropDownForTest(string path)
    {
        // Het veld in de open stand, de lijst eronder in dezelfde kaart (zoals het zwevende paneel hem toont).
        var area = _profile.Parent;
        var list = _profile.CreateListForTest(open: true);
        list.Location = new Point(_profile.Left, _profile.Bottom + S(4));
        area.Controls.Add(list);
        list.BringToFront();
        Probe.CreateHidden(area);
        using var full = new Bitmap(area.Width, Math.Max(area.Height, list.Bottom + S(24)));
        using (var g = Graphics.FromImage(full))
            g.Clear(area.BackColor);
        area.DrawToBitmap(full, new Rectangle(Point.Empty, area.Size));
        // Wat buiten de kaart valt (de lijst kan eronder uitsteken): los tekenen.
        using (var lb = new Bitmap(list.Width, list.Height))
        {
            list.DrawToBitmap(lb, new Rectangle(Point.Empty, list.Size));
            using var g = Graphics.FromImage(full);
            g.DrawImage(lb, list.Location);
        }
        var crop = new Rectangle(_profile.Left - S(16), _profile.Top - S(30), _profile.Width + S(32), list.Bottom - _profile.Top + S(30) + S(20));
        crop.Intersect(new Rectangle(Point.Empty, full.Size));
        using var bmp = full.Clone(crop, full.PixelFormat);
        bmp.Save(path, System.Drawing.Imaging.ImageFormat.Png);
        area.Controls.Remove(list);
        list.Dispose();
        _profile.CreateListForTest(open: false);
    }

    /// <summary>Essai : rend la fenetre dans un PNG apres le chargement (option --screenshot).</summary>
    public async Task SaveScreenshotAsync(string path, int delayMs, string page)
    {
        await Task.Delay(delayMs);
        if (IsDisposed)
            return;   // venster intussen gesloten (taal gewisseld): het nieuwe venster maakt de opname
        if (page == "settings")
            ShowPage(_settingsPage);
        else if (page == "log")
            ShowPage(_logPage);
        await Task.Delay(300);
        if (IsDisposed)
            return;
        using var bmp = new Bitmap(Width, Height);
        DrawToBitmap(bmp, new Rectangle(Point.Empty, Size));
        Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(path))!);
        bmp.Save(path, System.Drawing.Imaging.ImageFormat.Png);
        Close();
    }
}
