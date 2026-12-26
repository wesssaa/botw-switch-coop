using System.Buffers.Binary;

namespace BotwCoopLauncher;

/// <summary>
/// Venster « Profiel voor co-op »: komt vanzelf zolang er geen co-op-profiel gekozen is dat in Ryujinx bestaat. Nieuw profiel
/// maken (aanbevolen) of een bestaand kiezen, met uitleg over wat er met de save gebeurt. Wegklikken mag: het spel start dan
/// niet (RyujinxProfiles.CheckCoopProfile). De uitleg volgt plugin saves.cpp (Seed, Map): de mod kopieert de save van het
/// profiel de eerste keer naar save:/coop en speelt daarna alleen daarin; flags.cpp (g_ResyncRequested) stuurt wat er in die
/// kopie al behaald is naar de ander.
/// </summary>
static class ProfileSetup
{
    public enum Zelda { No, Yes, Unknown }

    /// <summary>Moet het venster komen? Bij Eden kiest de speler het profiel in Eden zelf.</summary>
    public static bool Needed(Settings s, string dataDir) => !Eden.IsEdenExe(s.RyujinxExe)
        && (string.IsNullOrWhiteSpace(s.RyujinxProfile) || RyujinxProfiles.IdOf(dataDir, s.RyujinxProfile) == null);

    /// <summary>Naam om alvast in te vullen: « Zelda co-op », of met een nummer als die al bestaat.</summary>
    public static string FreeName(string dataDir)
    {
        const string name = "Zelda co-op";
        var free = name;
        for (int i = 2; RyujinxProfiles.IdOf(dataDir, free) != null; i++)
            free = $"{name} {i}";
        return free;
    }

    /// <summary>
    /// Heeft dit profiel al een Zelda-save? De mappen in bis\user\save hebben een nummer; welk nummer bij welk profiel en spel
    /// hoort staat in de index van Ryujinx (bis\system\save\8000000000000000, imkvdb.arc). Alleen die index wordt gelezen; van
    /// bis\user wordt alleen gekeken of de map bestaat. Lukt het lezen niet, dan is het antwoord « onbekend ».
    /// </summary>
    public static Zelda HasZeldaSave(string dataDir, string userId)
        => SaveFolders(dataDir, userId) is { } found ? found.Count > 0 ? Zelda.Yes : Zelda.No : Zelda.Unknown;

    /// <summary>De bestaande mappen in bis\user\save met de Zelda-save van dit profiel; null als de index niet te lezen is.</summary>
    public static List<string> SaveFolders(string dataDir, string userId)
    {
        try
        {
            var index = Path.Combine(dataDir, "bis", "system", "save", "8000000000000000");
            var files = new[] { "0", "1" }.Select(x => Path.Combine(index, x, "imkvdb.arc")).Where(File.Exists).ToList();
            if (files.Count == 0 || !UInt128.TryParse(userId, System.Globalization.NumberStyles.HexNumber, null, out var user))
                return null;
            var found = new List<string>();
            foreach (var file in files)
                foreach (var save in Saves(File.ReadAllBytes(file), user))
                    if (save.ToString("x16") is var name && !found.Contains(name) && Directory.Exists(Path.Combine(dataDir, "bis", "user", "save", name)))
                        found.Add(name);
            return found;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidDataException or ArgumentException)
        {
            return null;
        }
    }

    /// <summary>
    /// Nummers van de Zelda-saves van een gebruiker in imkvdb.arc (LibHac KeyValueArchive): "IMKV", 0, aantal; daarna per save
    /// "IMEN", lengte sleutel, lengte waarde. Sleutel (SaveDataAttribute): titel op 0, gebruiker op 8. Waarde: nummer op 0.
    /// </summary>
    static List<ulong> Saves(byte[] data, UInt128 user)
    {
        var found = new List<ulong>();
        var title = Convert.ToUInt64(Setup.TitleId, 16);
        ulong high = (ulong)(user >> 64), low = (ulong)user;
        uint U32(int at) => BinaryPrimitives.ReadUInt32LittleEndian(data.AsSpan(at));
        ulong U64(int at) => BinaryPrimitives.ReadUInt64LittleEndian(data.AsSpan(at));
        if (data.Length < 12 || U32(0) != 0x564B4D49)
            throw new InvalidDataException();
        int at = 12;
        for (uint i = U32(8); i > 0; i--)
        {
            if (data.Length - at < 12 || U32(at) != 0x4E454D49)
                throw new InvalidDataException();
            long key = U32(at + 4), value = U32(at + 8);
            at += 12;
            if (key < 24 || value < 8 || key + value > data.Length - at)
                throw new InvalidDataException();
            ulong a = U64(at + 8), b = U64(at + 16);
            if (U64(at) == title && (a, b) is var u && (u == (high, low) || u == (low, high)))
                found.Add(U64(at + (int)key));
            at += (int)(key + value);
        }
        return found;
    }

    /// <summary>Maakt het profiel in Ryujinx en neemt het over. Geeft een foutmelding, of null als het gelukt is.</summary>
    public static string Create(Settings s, string dataDir, string name)
    {
        try
        {
            RyujinxProfiles.Create(dataDir, name);
            s.RyujinxProfile = name.Trim();
            s.Save();
            return null;
        }
        catch (Exception e)
        {
            return Privacy.Mask(e.Message);
        }
    }

    /// <summary>Neemt een bestaand profiel over na <paramref name="confirm"/>. Fout, « "" » bij een Nee, of null als het gelukt is.</summary>
    public static string Choose(Settings s, string dataDir, string name, Func<string, Zelda, bool> confirm)
    {
        var id = RyujinxProfiles.IdOf(dataDir, name);
        if (id == null)
            return L.T("Dit profiel bestaat niet meer in Ryujinx.", "This profile no longer exists in Ryujinx.");
        if (!confirm(name, HasZeldaSave(dataDir, id)))
            return "";
        try
        {
            s.RyujinxProfile = name;
            s.Save();
            return null;
        }
        catch (Exception e)
        {
            return Privacy.Mask(e.Message);
        }
    }

    // ----- teksten -----

    static string[] Explanation(bool eden) => new[]
    {
        L.T("Wat jullie samen bereiken (schrijnen, Koroks, torens, quests, geld) komt in de Zelda-save van dit profiel. Dat haal je er niet meer uit.",
            "What you achieve together (shrines, Koroks, towers, quests, money) goes into this profile's Zelda save. You cannot take it out again."),
        L.T("Staat er al een Zelda-spel in het profiel? Dan begint de co-op met een kopie daarvan. Wat je daarin al hebt behaald, krijgt je vriend ook.",
            "Is there already a Zelda game in the profile? Then co-op starts from a copy of it. What you already achieved in it is shared with your friend too."),
        eden ? L.T("Kies in Eden dus nooit het profiel met je eigen spel. Maak er een nieuw profiel voor en zet dat aan voordat je op Spelen klikt. De launcher kan dat bij Eden niet controleren.",
                "So in Eden never choose the profile with your own game. Create a new profile for this and select it before you click Play. The launcher cannot check that in Eden.")
            : L.T("Kies dus nooit het profiel met je eigen spel. Je andere profielen past de launcher niet aan.",
                "So never choose the profile with your own game. The launcher does not change your other profiles."),
    };

    // ----- vensters -----

    static Form Window(string text, Size client)
    {
        var dialog = new Form
        {
            Text = text, FormBorderStyle = FormBorderStyle.FixedDialog, StartPosition = FormStartPosition.CenterParent, MinimizeBox = false,
            MaximizeBox = false, ShowInTaskbar = false, BackColor = Theme.Bg, ForeColor = Theme.Text, Font = Theme.Font(10f), ClientSize = client, KeyPreview = true,
        };
        _ = Reveal.Attach(dialog);
        return dialog;
    }

    /// <summary>Tekst die zo hoog wordt als nodig; geeft de onderkant.</summary>
    static int Text(Control parent, string text, Font font, Color color, int x, int y, int width)
    {
        var label = new Label { Text = text, Font = font, ForeColor = color, BackColor = parent.BackColor, AutoSize = true, MaximumSize = new Size(width, 0), Location = new Point(x, y), UseMnemonic = false };
        parent.Controls.Add(label);
        return y + label.PreferredHeight;
    }

    /// <summary>De andere taal, in die taal zelf: zo vindt ook wie deze taal niet leest de knop.</summary>
    public static string OtherLanguageName => L.En ? "Nederlands" : "English";

    /// <summary>
    /// Het keuzevenster. <paramref name="create"/> maakt het profiel en <paramref name="choose"/> neemt een bestaand over (na de
    /// extra vraag); ze geven een foutmelding, « "" » bij een Nee, of null als het gelukt is. Dan sluit het venster met OK.
    /// </summary>
    public static Form Build(Settings s, string dataDir, Func<int, int> S, Func<string, string> create, Func<string, string> choose, bool language = false)
    {
        const int width = 720, margin = 24, pad = 20;
        int inner = width - margin * 2;
        var eden = Eden.IsEdenExe(s.RyujinxExe);
        var dialog = Window(L.T("BOTW Coop - profiel voor co-op", "BOTW Coop - profile for co-op"), new Size(S(width), S(400)));
        int y = Text(dialog, L.T("Een eigen profiel voor co-op", "A separate profile for co-op"), Theme.Display(17f), Theme.Text, S(margin - 2), S(18), S(inner - 120));
        if (language)
        {
            // De eerste keer staat de launcher in het Engels: hier al van taal kunnen wisselen (DialogResult.Retry).
            var other = new FlatButton { Kind = FlatButton.Kinds.Ghost, Text = OtherLanguageName, Name = "taal" };
            other.SetBounds(S(width - margin - 110), S(16), S(110), S(34));
            other.Click += (_, _) => dialog.DialogResult = DialogResult.Retry;
            dialog.Controls.Add(other);
        }
        var gone = !eden && !string.IsNullOrWhiteSpace(s.RyujinxProfile);
        y = Text(dialog, eden
                ? L.T("In Ryujinx en Eden heeft elk profiel zijn eigen saves. Bij Eden kies je het profiel in Eden zelf.", "In Ryujinx and Eden every profile has its own saves. With Eden you choose the profile in Eden itself.")
            : gone
                ? L.T($"Het profiel « {s.RyujinxProfile} » bestaat niet (meer) in Ryujinx. Kies opnieuw.", $"The profile « {s.RyujinxProfile} » does not exist in Ryujinx (any more). Choose again.")
                : L.T("In Ryujinx heeft elk profiel zijn eigen saves. Kies met welk profiel je samen speelt.", "In Ryujinx every profile has its own saves. Choose which profile you use to play together."),
            Theme.Font(10f), Theme.Muted, S(margin), y + S(6), S(inner));

        Card NewCard(int top)
        {
            var card = new Card();
            card.SetBounds(S(margin), top, S(inner), S(100));
            dialog.Controls.Add(card);
            return card;
        }

        var warning = NewCard(y + S(14));
        int cy = Text(warning, L.T("Let op, dit kun je niet terugdraaien", "Careful, this cannot be undone"), Theme.Font(10.5f, semibold: true), Theme.Warn, S(pad), S(14), S(inner - pad * 2));
        foreach (var line in Explanation(eden))
        {
            Text(warning, "•", Theme.Font(10f), Theme.Warn, S(pad), cy + S(6), S(16));
            cy = Text(warning, line, Theme.Font(10f), Theme.Text, S(pad + 16), cy + S(6), S(inner - pad * 2 - 16));
        }
        warning.Height = cy + S(16);
        y = warning.Bottom + S(14);

        var later = new FlatButton { Kind = FlatButton.Kinds.Ghost, Text = L.T("Later", "Later") };
        dialog.Controls.Add(later);
        later.Click += (_, _) => dialog.DialogResult = DialogResult.Cancel;
        dialog.KeyDown += (_, e) =>
        {
            if (e.KeyCode == Keys.Escape)
                dialog.DialogResult = DialogResult.Cancel;
        };
        if (eden)
        {
            var ok = new FlatButton { Kind = FlatButton.Kinds.Primary, Text = L.T("Begrepen", "Got it"), Radius = 10 };
            ok.SetBounds(S(width - margin - 180), y, S(180), S(44));
            ok.Click += (_, _) => dialog.DialogResult = DialogResult.OK;
            later.SetBounds(S(width - margin - 180 - 12 - 110), y, S(110), S(44));
            dialog.Controls.Add(ok);
            dialog.ClientSize = new Size(S(width), y + S(44 + 20));
            return dialog;
        }

        var error = new Label { Name = "fout", Font = Theme.Font(9.5f), ForeColor = Theme.Danger, BackColor = Theme.Bg, UseMnemonic = false };
        void Try(string failed)
        {
            if (failed == null)
                dialog.DialogResult = DialogResult.OK;
            else
                error.Text = failed;
        }

        // Nieuw profiel (aanbevolen).
        const int buttonW = 230;
        var fresh = NewCard(y);
        cy = Text(fresh, L.T("Nieuw profiel maken voor co-op (aanbevolen)", "Create a new profile for co-op (recommended)"), Theme.Font(11f, semibold: true), Theme.Text, S(pad), S(14), S(inner - pad * 2));
        cy = Text(fresh, L.T("Jullie beginnen met een leeg spel. Je eigen spel blijft waar het is.", "You start with an empty game. Your own game stays where it is."), Theme.Font(9.5f), Theme.Muted, S(pad), cy + S(2), S(inner - pad * 2));
        var name = new InputBox { Text = FreeName(dataDir), Placeholder = L.T("Naam van het profiel", "Name of the profile"), Name = "naam" };
        name.Box.MaxLength = 32;
        name.Box.AccessibleName = L.T("Naam van het nieuwe profiel", "Name of the new profile");
        name.SetBounds(S(pad), cy + S(12), S(inner - pad * 2 - buttonW - 12), S(46));
        var make = new FlatButton { Kind = FlatButton.Kinds.Primary, Text = L.T("Nieuw profiel maken", "Create new profile"), Radius = 10, Name = "maken" };
        make.SetBounds(S(inner - pad - buttonW), cy + S(12), S(buttonW), S(46));
        make.Click += (_, _) => Try(create(name.Text));
        name.Box.KeyDown += (_, e) =>
        {
            if (e.KeyCode != Keys.Enter)
                return;
            e.SuppressKeyPress = true;
            Try(create(name.Text));
        };
        fresh.Controls.AddRange(new Control[] { name, make });
        fresh.Height = name.Bottom + S(18);

        // Bestaand profiel.
        var existing = NewCard(fresh.Bottom + S(12));
        cy = Text(existing, L.T("Of een bestaand profiel kiezen", "Or choose an existing profile"), Theme.Font(10.5f, semibold: true), Theme.Text, S(pad), S(12), S(inner - pad * 2));
        var list = new DarkCombo { ItemHeight = S(34), Name = "lijst" };
        list.Items.Add(L.T("Kies een profiel…", "Choose a profile…"));
        foreach (var (id, profile) in RyujinxProfiles.List(dataDir))
            list.Items.Add(new Item(profile, HasZeldaSave(dataDir, id)));
        list.SelectedIndex = 0;
        list.SetBounds(S(pad), cy + S(10), S(inner - pad * 2 - buttonW - 12), S(38));
        var take = new FlatButton { Text = L.T("Dit profiel kiezen", "Choose this profile"), Name = "kiezen", Enabled = false };
        take.SetBounds(S(inner - pad - buttonW), cy + S(10), S(buttonW), S(38));
        list.SelectedIndexChanged += (_, _) => take.Enabled = list.SelectedItem is Item;
        take.Click += (_, _) => Try(choose(((Item)list.SelectedItem).Name));
        existing.Controls.AddRange(new Control[] { list, take });
        existing.Height = list.Bottom + S(16);

        y = existing.Bottom + S(12);
        later.SetBounds(S(width - margin - 110), y, S(110), S(38));
        error.SetBounds(S(margin), y, S(inner - 110 - 12), S(44));
        dialog.Controls.Add(error);
        dialog.ClientSize = new Size(S(width), y + S(44 + 12));
        dialog.Shown += (_, _) => name.Box.Focus();
        return dialog;
    }

    sealed record Item(string Name, Zelda Save)
    {
        public override string ToString() => Save == Zelda.Yes ? L.T($"{Name}  ·  heeft al een Zelda-spel", $"{Name}  ·  already has a Zelda game") : Name;
    }

    /// <summary>De extra vraag bij een bestaand profiel; sterker als er al een Zelda-save in zit. OK = toch kiezen.</summary>
    public static Form BuildConfirm(string profile, Zelda save, Func<int, int> S)
    {
        const int width = 560, margin = 24;
        var dialog = Window(L.T("BOTW Coop - weet je het zeker?", "BOTW Coop - are you sure?"), new Size(S(width), S(200)));
        var (heading, text) = save switch
        {
            Zelda.Yes => (L.T($"In « {profile} » staat al een Zelda-spel", $"« {profile} » already has a Zelda game"),
                L.T("Is dat je eigen spel? Kies dan Nee en maak een nieuw profiel.\n\nMet dit profiel begint de co-op met een kopie van dat spel, en wat je daarin al hebt behaald krijgt je vriend ook. Dat is niet terug te draaien.",
                    "Is that your own game? Then choose No and create a new profile.\n\nWith this profile, co-op starts from a copy of that game, and what you already achieved in it is shared with your friend too. That cannot be undone.")),
            Zelda.Unknown => (L.T($"« {profile} » gebruiken voor co-op?", $"Use « {profile} » for co-op?"),
                L.T("De launcher kan niet zien of er al een Zelda-spel in dit profiel staat. Speel je hier zelf Zelda mee? Kies dan Nee en maak een nieuw profiel: de co-op begint anders met een kopie van dat spel, en je vriend krijgt wat je daarin al hebt behaald.",
                    "The launcher cannot see whether this profile already has a Zelda game. Do you play Zelda with it yourself? Then choose No and create a new profile: otherwise co-op starts from a copy of that game, and your friend gets what you already achieved in it.")),
            _ => (L.T($"« {profile} » gebruiken voor co-op?", $"Use « {profile} » for co-op?"),
                L.T("In dit profiel staat nog geen Zelda-spel. Vanaf nu is Zelda in dit profiel jullie co-op-spel; die voortgang haal je er niet meer uit. Wil je er later zelf Zelda mee spelen, kies dan Nee en maak een nieuw profiel.",
                    "This profile has no Zelda game yet. From now on, Zelda in this profile is your co-op game; you cannot take that progress out again. If you want to play Zelda on it yourself later, choose No and create a new profile.")),
        };
        var strong = save == Zelda.Yes;
        int y = Text(dialog, heading, Theme.Display(14f), strong ? Theme.Danger : Theme.Text, S(margin), S(20), S(width - margin * 2));
        y = Text(dialog, text, Theme.Font(10f), Theme.Text, S(margin), y + S(10), S(width - margin * 2)) + S(22);
        var no = new FlatButton { Kind = FlatButton.Kinds.Primary, Text = L.T("Nee, terug", "No, go back"), Radius = 10 };
        no.SetBounds(S(width - margin - 170), y, S(170), S(44));
        no.Click += (_, _) => dialog.DialogResult = DialogResult.Cancel;
        var yes = new FlatButton { Kind = strong ? FlatButton.Kinds.DangerGhost : FlatButton.Kinds.Secondary, Text = L.T("Ja, dit profiel gebruiken", "Yes, use this profile"), Radius = 10 };
        yes.SetBounds(S(margin), y, S(250), S(44));
        yes.Click += (_, _) => dialog.DialogResult = DialogResult.OK;
        dialog.Controls.AddRange(new Control[] { no, yes });
        dialog.KeyDown += (_, e) =>
        {
            if (e.KeyCode == Keys.Escape)
                dialog.DialogResult = DialogResult.Cancel;
        };
        dialog.Shown += (_, _) => no.Focus();
        dialog.ClientSize = new Size(S(width), y + S(44 + 20));
        return dialog;
    }
}
