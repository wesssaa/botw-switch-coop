using System.Drawing;
using System.Windows.Forms;

namespace BotwCoopLauncher;

/// <summary>
/// Proeffuncties: nieuwe onderdelen van de mod die nog niet in het spel getest zijn, elk met een vinkje. Elke keuze
/// wordt een regel sleutel=0|1 in botw-coop.txt (plugin config.cpp); een oudere mod slaat een onbekende regel over.
/// Iets erbij: alleen een regel in <see cref="All"/>.
/// </summary>
static class Experiments
{
    public sealed record Item(string Key, bool Default, string NameNl, string NameEn, string NoteNl, string NoteEn);

    public static readonly Item[] All =
    {
        new("tree_fall", true, "Omvallende bomen", "Falling trees",
            "Hakt je vriend een boom om, dan zie je hem omvallen, met stam en stronk. Uit: de boom verdwijnt gewoon.",
            "When your friend cuts down a tree, you see it fall, with trunk and stump. Off: the tree just disappears."),
        new("fires_placed", true, "Zelfgemaakt kampvuur", "Campfires you make",
            "Legt je vriend brandhout neer en steekt hij het aan, dan ligt en brandt dat kampvuur ook bij jou.",
            "When your friend puts down firewood and lights it, that campfire is there and burning for you too."),
        new("raft", true, "Vlot", "Raft",
            "Vaart je vriend op een vlot, dan vaart datzelfde vlot ook bij jou mee.",
            "When your friend sails a raft, the same raft moves along in your game too."),
        new("night_enemies", false, "Nachtvijanden en Yiga", "Night enemies and Yiga",
            "Skeletten die 's nachts opduiken en Yiga zijn er voor jullie allebei. Dit is het minst zeker, dus standaard uit.",
            "Skeletons that appear at night and Yiga are there for both of you. This is the least certain one, so off by default."),
        new("far_jump", true, "Ver teleporteren", "Long-distance teleport",
            "Is je vriend meer dan 250 meter weg, dan teleporteer je in één keer naar hem toe.",
            "When your friend is more than 250 metres away, you teleport to them in one go."),
        new("partner_enemy_safe", true, "Vijand alleen boos op je vriend", "Enemy only angry at your friend",
            "Is een vijand alleen boos op je vriend, dan raakt hij jou niet.",
            "When an enemy is only angry at your friend, it can't hurt you."),
        new("rune_share", true, "Magnesis en Stasis samen", "Shared Magnesis and Stasis",
            "Tilt je vriend iets op met Magnesis of zet hij iets stil met Stasis, dan zie je dat ook bij jou.",
            "When your friend lifts something with Magnesis or freezes something with Stasis, you see it in your game too."),
    };

    /// <summary>De keuze van de gebruiker, of de standaard zolang hij dit vinkje nooit heeft omgezet.</summary>
    public static bool IsOn(Settings s, Item item) =>
        s.Experiments != null && s.Experiments.TryGetValue(item.Key, out var on) ? on : item.Default;

    /// <summary>Alleen een omgezet vinkje bewaren: de rest volgt de standaard, ook als die in een latere versie verandert.</summary>
    public static void Set(Settings s, Item item, bool on)
    {
        if (on != IsOn(s, item))
            (s.Experiments ??= new())[item.Key] = on;
    }

    /// <summary>Voor elk onderdeel een regel, ook als het uit staat: =0 moet er echt staan.</summary>
    public static IEnumerable<string> Lines(Settings s) => All.Select(x => $"{x.Key}={(IsOn(s, x) ? 1 : 0)}");

    /// <summary>Een regel van een proeffunctie in botw-coop.txt (om de oude te vervangen).</summary>
    public static bool IsLine(string line) => All.Any(x => line.StartsWith(x.Key + "=", StringComparison.Ordinal));

    // ----- venster -----

    public static void Show(IWin32Window owner, Settings s, Func<int, int> S)
    {
        using var dialog = Build(s, S);
        if (dialog.ShowDialog(owner) == DialogResult.OK)
            s.Save();
    }

    /// <summary>Het venster; Opslaan zet de keuzes in <paramref name="s"/> en sluit met OK.</summary>
    public static Form Build(Settings s, Func<int, int> S)
    {
        const int width = 860, margin = 24, pad = 20;
        var dialog = new Form
        {
            Text = L.T("Proeffuncties", "Experimental features"), FormBorderStyle = FormBorderStyle.FixedDialog,
            StartPosition = FormStartPosition.CenterParent, MinimizeBox = false, MaximizeBox = false,
            ShowInTaskbar = false, BackColor = Theme.Bg, ForeColor = Theme.Text, Font = Theme.Font(10f),
        };
        dialog.HandleCreated += (_, _) => Theme.DarkTitleBar(dialog.Handle);

        var title = new Label
        {
            Text = L.T("Proeffuncties (nieuw, nog niet in het spel getest)", "Experimental features (new, not yet tested in the game)"),
            Font = Theme.Display(16f), ForeColor = Theme.Text, BackColor = Theme.Bg, AutoSize = true,
        };
        title.Location = new Point(S(margin - 2), S(18));
        var sub = new Label
        {
            Text = L.T("Gaat er iets mis in het spel, zet het onderdeel dan hier uit. Zet de vinkjes bij jullie allebei hetzelfde. Een wijziging geldt vanaf de volgende keer dat je op Spelen klikt.",
                "If something goes wrong in the game, turn that feature off here. Use the same choices on both PCs. A change takes effect the next time you click Play."),
            Font = Theme.Font(9.5f), ForeColor = Theme.Muted, BackColor = Theme.Bg, AutoSize = true, MaximumSize = new Size(S(width - margin * 2), 0),
        };
        sub.Location = new Point(S(margin), S(54));
        dialog.Controls.AddRange(new Control[] { title, sub });

        var card = new Card();
        dialog.Controls.Add(card);
        var boxes = All.Select(x => new BigCheck
        {
            Label = L.T(x.NameNl, x.NameEn), AccessibleName = L.T(x.NameNl, x.NameEn), Checked = IsOn(s, x), Font = Theme.Font(10f, semibold: true),
        }).ToArray();
        card.Controls.AddRange(boxes);
        int boxWidth = boxes.Max(b => b.Measure().Width), noteX = S(pad) + boxWidth + S(16), y = S(pad);
        for (int i = 0; i < All.Length; i++)
        {
            var note = new Label
            {
                Text = L.T(All[i].NoteNl, All[i].NoteEn), Font = Theme.Font(9.5f), ForeColor = Theme.Muted, BackColor = Theme.Surface,
                AutoSize = true, MaximumSize = new Size(S(width - margin * 2 - pad) - noteX, 0),
            };
            card.Controls.Add(note);
            int row = Math.Max(S(36), note.PreferredSize.Height);
            boxes[i].SetBounds(S(pad), y + (row - S(36)) / 2, boxWidth, S(36));
            note.Location = new Point(noteX, y + (row - note.PreferredSize.Height) / 2);
            y += row + S(14);
        }
        int top = sub.Top + sub.PreferredSize.Height + S(16);
        card.SetBounds(S(margin), top, S(width - margin * 2), y - S(14) + S(pad));

        int footer = card.Bottom + S(20);
        var save = new FlatButton { Kind = FlatButton.Kinds.Primary, Text = L.T("Opslaan", "Save"), Radius = 10 };
        save.SetBounds(S(width - margin - 180), footer, S(180), S(42));
        save.Click += (_, _) =>
        {
            for (int i = 0; i < All.Length; i++)
                Set(s, All[i], boxes[i].Checked);
            dialog.DialogResult = DialogResult.OK;
        };
        var cancel = new FlatButton { Kind = FlatButton.Kinds.Ghost, Text = L.T("Annuleren", "Cancel") };
        cancel.SetBounds(S(width - margin - 180 - 12 - 140), footer, S(140), S(42));
        cancel.Click += (_, _) => dialog.DialogResult = DialogResult.Cancel;
        dialog.Controls.AddRange(new Control[] { cancel, save });
        dialog.ClientSize = new Size(S(width), footer + S(42) + S(22));
        dialog.KeyPreview = true;
        dialog.KeyDown += (_, e) =>
        {
            if (e.KeyCode == Keys.Escape)
                dialog.DialogResult = DialogResult.Cancel;
        };
        return dialog;
    }
}
