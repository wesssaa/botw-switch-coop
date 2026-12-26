using System.Globalization;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;

namespace BotwCoopLauncher;

/// <summary>
/// Het hoofdvenster groter maken, maximaliseren en volledig scherm (F11). Meer ruimte gaat eerst naar bredere en hogere pagina's
/// (alles schikt mee); is er dan nog over, dan wordt de hele launcher groter (<see cref="Theme.Zoom"/>), zodat het nooit een klein
/// blok in een groot leeg vlak is. Kleinste maat = zoals het altijd was. Maat en plek blijven bewaard.
/// </summary>
public sealed partial class MainForm
{
    const int BaseW = 1060, BaseH = 660, HeadH = 232, FootH = 56;
    /// <summary>Vanaf deze maat (in maten van 100 %) wordt alles groter in plaats van ruimer: letters, knoppen en tussenruimte.</summary>
    internal const int ZoomW = 1240, ZoomH = 740;

    readonly float _own;    // de schaal van Windows
    float _k;               // die maal de vergroting
    bool _built, _placing, _sizing, _wasShown;
    bool _partly;           // tijdens het slepen is alleen geplaatst wat in beeld is
    int _w = BaseW, _h = BaseH;   // binnenmaat van het venster in maten van 100 %

    readonly FlatButton _fullBtn = new() { Kind = FlatButton.Kinds.Ghost };

    [DllImport("user32.dll")] static extern IntPtr SendMessage(IntPtr hwnd, int msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] static extern bool SetWindowPos(IntPtr hwnd, IntPtr after, int x, int y, int w, int h, uint flags);
    [DllImport("user32.dll")] static extern bool RedrawWindow(IntPtr hwnd, IntPtr rect, IntPtr region, uint flags);

    /// <summary>Hoeveel groter alles wordt bij deze binnenmaat (in maten van 100 %): in stappen, zodat letters scherp blijven.</summary>
    internal static float ZoomFor(float w, float h) => Math.Clamp(MathF.Floor(Math.Min(w / ZoomW, h / ZoomH) * 20 + 0.001f) / 20, 1, 4);

    /// <summary>Het venster heeft een andere maat: alles in een keer goed zetten en dan pas tekenen.</summary>
    void FitWindow()
    {
        if (!_built || _placing || WindowState == FormWindowState.Minimized || ClientSize.Width < 10 || ClientSize.Height < 10)
            return;
        float w = ClientSize.Width / _own, h = ClientSize.Height / _own, zoom = ZoomFor(w, h), now = _k / _own;
        // Tijdens het slepen aan de rand blijft alles even groot zolang het past; aan het eind springt het in een keer goed.
        if (_sizing && w / now >= BaseW - 1 && h / now >= BaseH - _cut / _own - 1)
            zoom = now;
        _placing = true;
        var quiet = IsHandleCreated && Visible;
        if (quiet)
            SendMessage(Handle, 0xB /* WM_SETREDRAW */, 0, 0);
        try
        {
            var scaled = Math.Abs(zoom - now) > 0.001f;
            if (scaled)
                Rescale(zoom);
            (_w, _h) = ((int)(ClientSize.Width / _k + 0.02f), (int)(ClientSize.Height / _k + 0.02f));
            PlaceAll(scaled);
        }
        finally
        {
            _placing = false;
            if (quiet)
            {
                SendMessage(Handle, 0xB, 1, 0);
                RedrawWindow(Handle, IntPtr.Zero, IntPtr.Zero, 0x1 | 0x4 | 0x80 | 0x100 /* alles opnieuw, nu, ook wat erin staat */);
            }
        }
    }

    // ---- de schaal ----

    readonly ConditionalWeakTable<Control, StrongBox<RectangleF>> _exact = new();

    void Rescale(float zoom)
    {
        float ratio = _own * zoom / _k;
        var all = new List<Control>();
        void Collect(Control c)
        {
            foreach (Control child in c.Controls)
            {
                all.Add(child);
                Collect(child);
            }
        }
        Collect(this);
        // Alleen wie een eigen lettertype heeft; de rest erft het.
        var fonts = all.Where(c => !ReferenceEquals(c.Font, c.Parent.Font)).Prepend(this).Select(c => (Control: c, c.Font)).ToList();
        var old = _k / _own * Theme.TestZoom;
        Theme.Zoom = zoom;
        _k = _own * zoom;
        foreach (var (control, font) in fonts)
            control.Font = new Font(font.FontFamily, MathF.Round(font.Size / old, 2) * zoom * Theme.TestZoom, font.Style, font.Unit);
        foreach (var c in all)
        {
            // De precieze maat onthouden: anders kruipt alles bij elke keer vergroten een beeldpunt op.
            var exact = _exact.GetOrCreateValue(c);
            var (r, now) = (exact.Value, c.Bounds);
            static float Keep(float known, int real) => (int)MathF.Round(known) == real ? known : real;
            r = new RectangleF(Keep(r.X, now.X), Keep(r.Y, now.Y), Keep(r.Width, now.Width), Keep(r.Height, now.Height));
            exact.Value = r = new RectangleF(r.X * ratio, r.Y * ratio, r.Width * ratio, r.Height * ratio);
            c.SetBounds((int)MathF.Round(r.X), (int)MathF.Round(r.Y), (int)MathF.Round(r.Width), (int)MathF.Round(r.Height));
        }
    }

    // ---- alles op zijn plek ----

    int PageTop(Panel page)
    {
        int cut = (int)(_cut / _own + 0.5f), more = Math.Max(0, _h - (BaseH - cut));
        // Is er meer ruimte, dan krijgt de kop eerst terug wat hij op een laag scherm inleverde. Op het beginscherm groeit hij mee;
        // de instellingen en het logboek hebben zelf meer aan de ruimte.
        var head = HeadH - cut + Math.Min(cut, more);
        if (page == _mainPage)
            return head + Math.Max(0, more - cut) / 10;
        // Breed venster bij de instellingen en het logboek: een lagere kop, de ruimte is voor de pagina zelf.
        return Math.Min(head, Math.Max(HeadH - 82, head - Math.Clamp((_w - 1100) / 2, 0, 82)));
    }

    void PlaceAll(bool scaled)
    {
        foreach (var page in new[] { _mainPage, _settingsPage, _logPage })
        {
            var top = PageTop(page);
            page.SetBounds(0, S(top), ClientSize.Width, S(_h - FootH) - S(top));
        }
        PlaceHero(_page ?? _mainPage);
        // Tijdens het slepen alleen wat je ziet, anders hapert het; bij het loslaten gaat alles goed.
        var seen = _sizing && !scaled ? _page ?? _mainPage : null;
        _partly = seen != null;
        if (seen == null || seen == _mainPage)
            PlaceMain();
        if (seen == null || seen == _settingsPage)
            PlaceSettings(scaled, seen != null);
        if (seen == null || seen == _logPage)
            PlaceLog();
        PlaceFooter();
    }

    void PlaceHero(Panel page) => _hero.SetBounds(0, 0, ClientSize.Width, S(PageTop(page)));

    readonly Card _mainCard = new();
    Label _passwordCaption, _nameCaption, _profileCaption;

    /// <summary>De kaart van het beginscherm: de rijen worden breder, en extra hoogte komt tussen de rijen en in de grote knoppen.</summary>
    void PlaceMain()
    {
        int cardW = _w - 48, inner = cardW - 44, cardH = _h - FootH - PageTop(_mainPage) - 20, more = Math.Max(0, cardH - 352);
        int bigger = Math.Min(36, more / 5);
        float gap = (more - bigger) / 6f;
        int Y(int y, float gaps) => S((int)(y + gap * gaps));
        _mainCard.SetBounds(S(24), S(8), S(cardW), S(cardH));
        _status.SetBounds(S(22), Y(12, 0.5f), S(inner), S(28));
        // Rolkeuze: twee aaneengesloten segmenten, links uitgelijnd; rechts ernaast het vinkje voor wapens.
        var size = _durability.Measure();
        int role = Y(48, 1), roleTotal = S(inner) - size.Width - S(24), roleW = roleTotal / 2;
        _durability.SetBounds(S(22 + inner) - size.Width, role + (S(42) - size.Height) / 2, size.Width, size.Height);
        _hostBtn.SetBounds(S(22), role, roleW, S(42));
        _guestBtn.SetBounds(S(22) + roleW, role, roleTotal - roleW, S(42));
        var address = Y(102, 2);
        _relayAddr.SetBounds(S(22), address, S(inner - 122), S(38));
        _testBtn.SetBounds(S(22 + inner - 114), address, S(114), S(38));
        // « Testmaat erbij » (alleen bij « Ik host »): rechts op de rij van het eigen adres.
        _testmaatBtn.SetBounds(S(22 + inner - 160), address, S(160), S(38));
        _hostInfoMaxWidth = S(inner - 2 - 150);
        _hostInfo.SetBounds(S(24), address - S(4), _hostInfoMaxWidth, S(46));
        _ownEye.SetBounds(S(22 + inner - 38), address + S(3), S(38), S(32));
        _copyAddr.SetBounds(0, address + S(4), S(96), S(30));
        PlaceOwnEye(CurrentRole == Role.Host && _addressToCopy != null);
        _friendlyFire.Bounds = new Rectangle(new Point(S(22), Y(149, 2.7f)), _friendlyFire.Measure());
        PlaceFriendlyNote(CurrentRole == Role.Guest);
        // Drie kolommen: wachtwoord, naam, Ryujinx-profiel.
        const int between = 12;
        int col = (inner - 2 * between) / 3, x1 = 22, x2 = x1 + col + between, x3 = x2 + col + between, last = inner + 22 - x3, names = Y(190, 3.9f), fields = Y(211, 3.9f);
        _passwordCaption.SetBounds(S(x1 + 2), names, S(col), S(20));
        _password.SetBounds(S(x1), fields, S(col), S(38));
        _nameCaption.SetBounds(S(x2 + 2), names, S(col), S(20));
        _nickname.SetBounds(S(x2), fields, S(col), S(38));
        _profileCaption.SetBounds(S(x3 + 2), names, S(last), S(20));
        _profile.ItemHeight = S(34);
        _profile.DropDownWidth = S(260);
        _profile.SetBounds(S(x3), fields, S(last), S(38));
        int sideW = (inner - 24) * 3 / 10, playW = inner - 24 - 2 * sideW, play = Y(262, 5);
        _play.SetBounds(S(22), play, S(playW), S(56 + bigger));
        _openRyujinx.SetBounds(S(22 + playW + 12), play, S(sideW), S(56 + bigger));
        _install.SetBounds(S(22 + playW + 12 + sideW + 12), play, S(inner - playW - sideW - 24), S(56 + bigger));
        _bar.SetBounds(S(22), play + S(64 + bigger), S(inner), S(4));
        _lastLine.SetBounds(S(22), play + S(70 + bigger), S(inner), S(18));
    }

    /// <summary>De regel naast « Elkaar kunnen raken »; bij de gast staat hij alleen.</summary>
    void PlaceFriendlyNote(bool guest)
    {
        var x = guest ? S(24) : _friendlyFire.Right + S(14);
        _friendlyNote.SetBounds(x, _friendlyFire.Top, S(_w - 48 - 22) - x, S(36));
    }

    // Instellingen: wat aan de rechterkant vastzit en wat breder wordt, met de maat van het kleinste venster.
    const int SideW = 208, SettingsW = BaseW - 48 - SideW - 1;
    readonly List<(Control Control, bool Right, float X, float Width)> _flex = new();
    // Vanaf deze breedte van een pagina staan de regels als kaarten over de hele pagina (PlaceCards).
    const int RoomyFrom = 960;
    /// <summary>Een instelling: wat het is, wat het doet en wat ernaast of eronder staat (met de breedte; 0 = de rest van de regel).</summary>
    sealed record Entry(Panel Page, Label Title, Label Text, (Control Control, int Width)[] Fields)
    {
        /// <summary>De kaart op de pagina, in maten van 100 %.</summary>
        public RectangleF Edge;
    }
    readonly List<Entry> _entries = new();
    readonly List<(Control Control, RectangleF Base)> _normal = new();
    /// <summary>Alleen op de kaarten, of juist alleen in het gewone venster.</summary>
    readonly List<Control> _onCards = new(), _offCards = new();
    FoldOut _hudFold;
    bool _cards, _hudOpened;
    float _placedAt;

    readonly HashSet<Control> _edged = new();

    /// <summary>De randen van de kaarten, op de pagina zelf getekend (of op het deel dat scrolt): de regels staan er gewoon op.</summary>
    void DrawEdges(Panel page, Control host, Graphics g)
    {
        if (!_cards)
            return;
        Theme.Smooth(g);
        using var pen = new Pen(Theme.Border);
        foreach (var e in _entries.Where(e => e.Page == page))
        {
            using var path = Theme.Round(new RectangleF(e.Edge.X * _k + 0.5f, e.Edge.Y * _k - (host == page ? 0 : S(60)) + 0.5f, e.Edge.Width * _k - 1.5f, e.Edge.Height * _k - 1.5f), S(10));
            g.DrawPath(pen, path);
        }
    }
    readonly Card _settingsCard = new();
    PerformancePage _performancePage;

    void RememberFlex()
    {
        foreach (var (_, page) in _sections)
            foreach (Control c in page.Controls)
                if (c is not (ControlsPanel or PerformancePage or FoldOut or ScrollArea) && !_onCards.Contains(c))
                {
                    var right = c.Left > page.Width / 2;
                    if (right || c is Label or InputBox)
                        _flex.Add((c, right, c.Left / _k, c.Width / _k));
                }
        foreach (var entry in _entries)
        {
            foreach (var c in entry.Fields.Select(f => f.Control).Append(entry.Title).Append(entry.Text))
                if (c != null)
                    _normal.Add((c, new RectangleF(c.Left / _k, c.Top / _k, c.Width / _k, c.Height / _k)));
        }
        foreach (var c in _offCards)
            _normal.Add((c, new RectangleF(c.Left / _k, c.Top / _k, c.Width / _k, c.Height / _k)));
    }

    /// <summary>Een plek op een pagina, ook als die scrolt (ScrollArea) of er iets boven is uitgeklapt.</summary>
    void PutAt(Panel page, Control c, float x, float y, float w, float h, bool underFold = false)
    {
        int top = (int)Math.Round(y * _k);
        if (c.Parent != page)
            top -= S(60);
        if (underFold)
            top += _hudFold.Height;
        c.SetBounds((int)Math.Round(x * _k), top, (int)Math.Round(w * _k), (int)Math.Round(h * _k), c is Tick ? BoundsSpecified.Location : BoundsSpecified.All);
    }

    /// <summary>Alle regels op hun plek: gewoon onder elkaar, of in een breed venster als kaarten die de pagina vullen.</summary>
    void PlaceEntries(int pageW, int pageH, bool onlySeen)
    {
        var cards = pageW >= RoomyFrom;
        if (!cards && !_cards)
            return;
        if (cards != _cards)
        {
            _cards = cards;
            onlySeen = false;
            foreach (var c in _onCards)
                c.Visible = cards;
            foreach (var c in _offCards)
                c.Visible = !cards;
            foreach (var (c, b) in cards ? [] : _normal)
            {
                var page = _sections.First(s => s.Page == c.Parent || s.Page.Contains(c)).Page;
                // Wat breder wordt of rechts vastzit heeft dat net al gekregen (_flex).
                var at = _flex.FirstOrDefault(f => f.Control == c);
                PutAt(page, c, at.Right ? c.Left / _k : b.X, b.Y, at.Control != null && !at.Right ? c.Width / _k : b.Width, b.Height, underFold: _hudFold.Height > 0 && page == _hudFold.Tag && b.Y > 110);
            }
            if (!cards)
                _hudFold.Top = _partnerHud.Bottom + S(10);
        }
        foreach (var page in _sections.Select(s => s.Page).Where(p => !onlySeen || p.Visible))
        {
            var mine = _entries.Where(e => e.Page == page).ToList();
            if (mine.Count == 0)
                continue;
            if (cards)
                PlaceCards(page, mine, pageW - 14 - 22, pageH);
            EdgesOn(page, (mine[0].Title ?? mine[0].Fields[0].Control).Parent);
        }
    }

    void EdgesOn(Panel page, Control host)
    {
        if (_edged.Add(host))
            host.Paint += (_, e) => DrawEdges(page, host, e.Graphics);
        host.Invalidate();
    }

    void PlaceCards(Panel page, List<Entry> entries, int width, int pageH)
    {
        const int x0 = 14, gap = 12, pad = 18, first = 62;
        // Een kaart over de hele breedte: links wat het is en wat het doet, rechts het veld en de knoppen.
        void Wide(Entry e, float y, float h)
        {
            e.Edge = new(x0, y, width, h);
            if (e.Title == null)
            {
                var c = e.Fields[0].Control;
                PutAt(page, c, x0 + pad, y + (h - c.Height / _k) / 2, 0, 0);
                return;
            }
            float right = x0 + width - pad, mid = y + (h - 38) / 2;
            var field = e.Fields.Any(f => f.Width == 0);
            float text = field ? Math.Min(300, width * 0.3f) : width - 2 * pad - e.Fields.Sum(f => f.Width + 10) - 10;
            foreach (var (c, w) in e.Fields.Reverse())
            {
                var wide = w > 0 ? w : right - (x0 + pad + text + 20);
                PutAt(page, c, right - wide, mid, wide, 38);
                right -= wide + 10;
            }
            float lines = TextRenderer.MeasureText(e.Text.Text, e.Text.Font).Width > text * _k ? 38 : 20, top = y + (h - 24 - lines) / 2;
            PutAt(page, e.Title, x0 + pad, top, text, 22);
            PutAt(page, e.Text, x0 + pad, top + 24, text, lines);
        }
        if (entries.Any(e => e.Fields.Contains((_partnerHud, 180))))
        {
            // Je vriend in beeld staat onderaan: dat klapt uit over de rest van de pagina.
            float y = first;
            foreach (var e in entries.OrderBy(e => e.Fields.Contains((_partnerHud, 180))))
            {
                var h = e.Title == null ? 50 : 74;
                Wide(e, y, h);
                y += h + gap;
            }
            _hudFold.Top = _partnerHud.Bottom + S(18 + 8);
            return;
        }
        float room = pageH - first - 10;
        if (page == _sections[0].Page)
        {
            const int low = 54;
            var rows = entries.Count(e => e.Title != null);
            float h = Math.Clamp((room - low - rows * gap) / rows, 74, 140), y = first;
            foreach (var e in entries)
            {
                Wide(e, y, e.Title == null ? low : h);
                y += h + gap;
            }
            return;
        }
        // Twee naast elkaar, met de knoppen onder de uitleg.
        float cardW = (width - gap) / 2f, cardH = Math.Clamp((room - gap) / 2, 130, 190);
        for (int i = 0; i < entries.Count; i++)
        {
            var e = entries[i];
            float x = x0 + i % 2 * (cardW + gap), y = first + i / 2 * (cardH + gap), at = x + pad;
            e.Edge = new(x, y, cardW, cardH);
            PutAt(page, e.Title, x + pad, y + 16, cardW - 2 * pad, 22);
            PutAt(page, e.Text, x + pad, y + 42, cardW - 2 * pad, 38);
            foreach (var (c, full) in e.Fields)
            {
                // Zonder rand (Verwijderen): de tekst zelf begint dan links, net als de rest.
                var bare = c is FlatButton { Kind: FlatButton.Kinds.DangerGhost };
                var w = bare ? 120 : full;
                PutAt(page, c, bare ? at - 16 : at, y + cardH - pad - 38, w, 38);
                at += w + 10;
            }
        }
    }

    /// <summary>In een groot venster staat « Je vriend in beeld » meteen open: er is plek voor. Een keer per venster, en niet als je het zelf al open had.</summary>
    void OpenHudWhenRoomy()
    {
        if (!_cards || _hudOpened || _hudFold.Open || !_partnerHud.Enabled || !_sections.Any(s => s.Page == _hudFold.Tag && s.Tab.Selected))
            return;
        _hudFold.Set(true, animate: false);
        if (_hudFold.Parent.Parent is ScrollArea area)
            area.Offset = 0;
    }

    void PlaceSettings(bool scaled, bool onlySeen = false)
    {
        if (_flex.Count == 0)
            return;   // nog niet gemaakt (NeedSettingsPage)
        int cardW = _w - 48, cardH = _h - FootH - PageTop(_settingsPage) - 20, pageW = cardW - SideW - 1, more = pageW - SettingsW;
        _settingsCard.SetBounds(S(24), S(8), S(cardW), S(cardH));
        _back.Top = S(cardH - 16 - 42);
        foreach (var (control, right, x, width) in _flex)
        {
            if (right)
                control.Left = (int)Math.Round((x + more) * _k);
            else
                control.Width = (int)Math.Round((width + more) * _k);
        }
        PlaceEntries(pageW, cardH - 20, onlySeen);
        var ratio = _placedAt > 0 ? _k / _placedAt : 1;
        _placedAt = _k;
        foreach (var (tab, page) in _sections)
        {
            tab.Radius = S(8);
            if (onlySeen && !page.Visible)
                continue;
            page.SetBounds(S(SideW), S(10), S(pageW), S(cardH - 20));
            if (page.Controls.OfType<ControlsPanel>().Any())
                continue;
            var area = page.Controls.OfType<ScrollArea>().FirstOrDefault();
            var at = area?.Offset ?? 0;
            foreach (var fold in ((Control)area?.Inside ?? page).Controls.OfType<FoldOut>())
            {
                if (scaled)
                    fold.Controls.OfType<PartnerHudPanel>().FirstOrDefault()?.Rescale();
                fold.Fit(S(pageW - 22) - S(14));
            }
            area?.Fit(new Rectangle(0, S(60), page.Width, page.Height - S(60)));
            if (area != null)
                area.Offset = (int)(at * ratio);   // dezelfde regel blijft bovenaan staan
        }
        if (!onlySeen)
            OpenHudWhenRoomy();
        if (!onlySeen || _performancePage.Visible)
            _performancePage.Place(scaled);
        if (!onlySeen || _controlsPanel.Visible)
            _controlsPanel.Place(_controlsPanel.Parent.ClientSize, scaled);
    }

    readonly Card _logCard = new();

    void PlaceLog()
    {
        int cardW = _w - 48, cardH = _h - FootH - PageTop(_logPage) - 20;
        _logCard.SetBounds(S(24), S(8), S(cardW), S(cardH));
        _log.SetBounds(S(22), S(40), S(cardW - 44), S(cardH - 56));
    }

    void PlaceFooter()
    {
        var y = S(_h - 48);
        _settingsBtn.SetBounds(S(20), y, S(150), S(34));
        _fullBtn.SetBounds(S(178), y, S(210), S(34));
        _rollback.SetBounds(S(_w - 404), y, S(150), S(34));
        // Taalschakelaar op de plek van « Vorige versie » (die knop is altijd verborgen).
        _langNl.SetBounds(S(_w - 404), y, S(100), S(34));
        _langEn.SetBounds(S(_w - 304), y, S(76), S(34));
        _versionLabel.SetBounds(S(_w - 218), y - S(3), S(198), S(40));   // hoog genoeg voor twee regels, ook vergroot
    }

    // ---- volledig scherm ----

    bool _full;
    (Rectangle Bounds, bool Max) _beforeFull;

    /// <summary>Het hele scherm, zonder randen en over de taakbalk heen. F11 of de knop onderaan; nog een keer en het is weer zoals het was.</summary>
    [System.ComponentModel.DesignerSerializationVisibility(System.ComponentModel.DesignerSerializationVisibility.Hidden)]
    public bool FullScreen
    {
        get => _full;
        set
        {
            if (value == _full)
                return;
            _full = value;
            Anim.Over(_fullBtn, NameFull);
            _placing = true;   // tussenstanden niet tekenen
            try
            {
                if (value)
                {
                    var screen = Screen.FromControl(this).Bounds;
                    var max = WindowState == FormWindowState.Maximized;
                    _beforeFull = (max ? RestoreBounds : Bounds, max);
                    if (max)
                        WindowState = FormWindowState.Normal;
                    FormBorderStyle = FormBorderStyle.None;
                    Bounds = screen;
                }
                else
                {
                    FormBorderStyle = FormBorderStyle.Sizable;
                    Bounds = _beforeFull.Bounds;
                    if (_beforeFull.Max)
                        WindowState = FormWindowState.Maximized;
                }
            }
            finally
            {
                _placing = false;
            }
            FitWindow();
        }
    }

    void NameFull() => _fullBtn.Text = _full ? L.T("Venster (F11)", "Window (F11)") : L.T("Volledig scherm (F11)", "Full screen (F11)");

    protected override bool ProcessCmdKey(ref Message m, Keys keys)
    {
        if (keys != Keys.F11)
            return base.ProcessCmdKey(ref m, keys);
        FullScreen = !FullScreen;
        return true;
    }

    // ---- maat en plek onthouden ----

    /// <summary>Waar het venster staat: « x,y,breedte,hoogte,max », de plek in beeldpunten en de binnenmaat in maten van 100 %.</summary>
    internal string PlaceText()
    {
        var (r, max) = _full ? _beforeFull : WindowState == FormWindowState.Normal ? (Bounds, false) : (RestoreBounds, WindowState == FormWindowState.Maximized);
        var frame = SizeFromClientSize(Size.Empty);
        if (_full)
            frame = _frame;
        return string.Create(CultureInfo.InvariantCulture, $"{r.X},{r.Y},{(r.Width - frame.Width) / _own:0.#},{(r.Height - frame.Height) / _own:0.#},{(max ? 1 : 0)}");
    }

    Size _frame;   // de randen van het gewone venster

    /// <summary>
    /// De plek van de vorige keer, of null als die er niet is of niet meer op een scherm valt (scherm losgekoppeld): dan gewoon in het
    /// midden. Nooit groter dan het scherm en nooit kleiner dan <paramref name="least"/>.
    /// </summary>
    internal static (Rectangle Bounds, bool Max)? PlaceFrom(string text, float scale, Size frame, Size least, IEnumerable<Rectangle> screens)
    {
        var part = (text ?? "").Split(',');
        var n = new float[5];
        if (part.Length != 5)
            return null;
        for (int i = 0; i < 5; i++)
            if (!float.TryParse(part[i], NumberStyles.Float, CultureInfo.InvariantCulture, out n[i]) || !(Math.Abs(n[i]) < 100000))
                return null;
        var r = new Rectangle((int)n[0], (int)n[1], (int)Math.Round(n[2] * scale) + frame.Width, (int)Math.Round(n[3] * scale) + frame.Height);
        r.Size = new Size(Math.Max(least.Width, r.Width), Math.Max(least.Height, r.Height));
        // De titelbalk moet te pakken zijn.
        bool Seen(Rectangle area)
        {
            var bar = Rectangle.Intersect(area, new Rectangle(r.X, r.Y, r.Width, 40));
            return bar.Width >= 120 && bar.Height >= 20;
        }
        var on = screens.Where(Seen).OrderByDescending(a => { var x = Rectangle.Intersect(a, r); return (long)x.Width * x.Height; }).ToList();
        if (on.Count == 0)
            return null;
        r.Width = Math.Max(least.Width, Math.Min(r.Width, on[0].Width));
        r.Height = Math.Max(least.Height, Math.Min(r.Height, on[0].Height));
        return (r, n[4] == 1);
    }

    /// <summary>Net voor het tonen: de vensterrand, de kleinste maat en de plek van de vorige keer.</summary>
    void StartSize()
    {
        FormBorderStyle = FormBorderStyle.Sizable;
        MaximizeBox = true;
        ClientSize = new Size(S(BaseW), S(BaseH) - _cut);
        MinimumSize = Size;
        _frame = SizeFromClientSize(Size.Empty);
        if (PlaceFrom(_s.WindowPlace, _own, _frame, MinimumSize, Screen.AllScreens.Select(s => s.WorkingArea)) is not { } place || RoomForTest != null)
            return;
        StartPosition = FormStartPosition.Manual;
        Bounds = place.Bounds;
        if (place.Max)
            WindowState = FormWindowState.Maximized;
    }

    // Voor de tests en de beelden.
    bool _anySize;
    internal void SizeForTest(int width, int height)
    {
        (_anySize, MinimumSize) = (true, Size.Empty);
        ClientSize = new Size(width, height);
        // Ook WinForms zelf houdt de maat onder die van het scherm: daarom nog een keer rechtstreeks.
        var size = SizeFromClientSize(new Size(width, height));
        SetWindowPos(Handle, 0, 0, 0, size.Width, size.Height, 0x2 | 0x4 | 0x10 /* zelfde plek en volgorde, niet naar voren */);
        FitWindow();
    }
    /// <summary>Windows houdt een venster anders op de maat van het scherm; beelden mogen groter zijn.</summary>
    void AllowAnySize(ref Message m)
    {
        if (!_anySize || m.Msg != 0x24 /* WM_GETMINMAXINFO */)
            return;
        Marshal.WriteInt32(m.LParam, 32, 10000);
        Marshal.WriteInt32(m.LParam, 36, 10000);
    }
    internal float ZoomForTest => _k / _own;
    internal Rectangle MainCardForTest => _mainCard.Bounds;
    /// <summary>Per pagina met kaarten: hoeveel van de hoogte gevuld is, en wat niet op zijn eigen kaart past.</summary>
    internal IEnumerable<(string Page, float Filled, List<string> Wrong)> CardsForTest()
    {
        if (!_cards)
            yield break;
        foreach (var (tab, page) in _sections)
        {
            var mine = _entries.Where(e => e.Page == page).ToList();
            if (mine.Count == 0)
                continue;
            var wrong = new List<string>();
            foreach (var e in mine)
            {
                var edge = RectangleF.Inflate(new RectangleF(e.Edge.X * _k, e.Edge.Y * _k, e.Edge.Width * _k, e.Edge.Height * _k), 1, 1);
                var inside = e.Fields.Select(f => f.Control).Append(e.Title).Append(e.Text).Where(c => c != null)
                    .Select(c => (Control: c, Area: new Rectangle(c.Left, c.Top + (c.Parent == page ? 0 : S(60)), c.Width, c.Height))).ToList();
                wrong.AddRange(inside.Where(x => !edge.Contains(x.Area)).Select(x => $"{x.Control.GetType().Name} « {x.Control.Text} » buiten zijn kaart"));
                for (int i = 0; i < inside.Count; i++)
                    for (int j = 0; j < i; j++)
                        if (inside[i].Area.IntersectsWith(inside[j].Area))
                            wrong.Add($"« {inside[i].Control.Text} » over « {inside[j].Control.Text} »");
                wrong.AddRange(mine.Where(o => o != e && o.Edge.IntersectsWith(e.Edge)).Select(o => "kaarten over elkaar"));
                if (edge.Right > page.Width)
                    wrong.Add("kaart buiten de pagina");
            }
            yield return (tab.Text, mine.Max(e => e.Edge.Bottom) * _k / page.Height, wrong);
        }
    }
}
