using System.Drawing.Drawing2D;
using System.Runtime.InteropServices;

namespace BotwCoopLauncher;

/// <summary>
/// Instellingen > Prestaties : alle instellingen uit Performance.cs onder elkaar. Een klik is meteen bewaard en geldt vanaf de
/// volgende start van Zelda ; Ryujinx mag open blijven.
/// </summary>
sealed class PerformancePage : Panel
{
    readonly Func<int, int> S;
    readonly Func<(string Exe, string DataDir)> _where;
    readonly CheckBox _eden;
    readonly FlatButton _recommend;
    readonly Action<string> _log;
    readonly Legend _legend = new();
    readonly System.Windows.Forms.Timer _timer = new() { Interval = 1000 };
    readonly List<(Performance.Item Item, Switch Control)> _rows = new();
    (string Exe, string DataDir) _shown;
    string _stamp;
    bool _applying;

    /// <param name="page">Het onderdeel Prestaties, met titel en uitleg er al op ; de lijst komt daaronder.</param>
    /// <param name="recommend">Knop « Aanraders kiezen ».</param>
    /// <param name="eden">Vinkje dat alleen bij Eden iets doet.</param>
    public PerformancePage(Panel page, Func<int, int> scale, Func<(string, string)> where, FlatButton recommend, CheckBox eden, Action<string> log)
    {
        S = scale;
        (_where, _recommend, _eden, _log) = (where, recommend, eden, log);
        Name = nameof(PerformancePage);
        BackColor = page.BackColor;
        AutoScroll = true;
        Bounds = new Rectangle(0, S(62), page.Width, page.Height - S(62));
        recommend.Text = L.T("Aanraders kiezen", "Use recommended");
        recommend.Font = Theme.Display(9.5f);
        recommend.SetBounds(page.Width - S(22 + 170), S(2), S(170), S(30));
        recommend.Click += (_, _) => Recommend();
        _legend.BackColor = BackColor;
        _legend.SetBounds(page.Width - S(22 + 200), S(36), S(200), S(20));
        foreach (var text in page.Controls.OfType<Label>())
            text.Width = Math.Min(text.Width, _legend.Left - text.Left);   // anders ligt de uitleg over het stipje
        eden.BackColor = BackColor;
        eden.Font = Theme.Font(10f);
        eden.FlatAppearance.BorderColor = Theme.Border;
        eden.FlatAppearance.CheckedBackColor = Theme.Surface2;
        page.Controls.AddRange(new Control[] { recommend, _legend, this });
        // Wat nog wacht gaat erin zodra Ryujinx dicht is ; op de achtergrond, want een start houdt het slot even vast.
        _timer.Tick += async (_, _) =>
        {
            if (_applying || !Performance.HasPending)
                return;
            _applying = true;
            var exe = _where().Exe;
            try { await Task.Run(() => Performance.ApplyPending(exe, _log)); }
            finally { _applying = false; }
        };
        _timer.Start();
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
        {
            _timer.Dispose();
            if (Performance.HasPending)
                Performance.ApplyPending(_shown.Exe ?? "", null);   // gekozen en meteen gesloten
        }
        base.Dispose(disposing);
    }

    // Pas vullen als het onderdeel in beeld komt : dat houdt het opstarten kort, en Ryujinx kan intussen iets veranderd hebben.
    protected override void OnHandleCreated(EventArgs e)
    {
        base.OnHandleCreated(e);
        Theme.DarkBars(this);
        Fill();
    }

    protected override void OnVisibleChanged(EventArgs e)
    {
        base.OnVisibleChanged(e);
        if (Visible && IsHandleCreated)
            Fill();
    }

    Anim.Move _move;
    int _goal;

    /// <summary>Met het wiel schuift de lijst zacht mee.</summary>
    protected override void OnMouseWheel(MouseEventArgs e)
    {
        if (!Anim.On || !VerticalScroll.Visible)
        {
            base.OnMouseWheel(e);
            return;
        }
        int from = -AutoScrollPosition.Y;
        _goal = Math.Clamp((_move is { Running: true } ? _goal : from) - e.Delta * S(66) / 120, 0, Math.Max(0, DisplayRectangle.Height - ClientSize.Height));
        _move?.Stop();
        _move = Anim.Run(this, Anim.PageMs, at => AutoScrollPosition = new Point(0, from + (int)Math.Round((_goal - from) * Anim.Ease(at))));
        if (e is HandledMouseEventArgs handled)
            handled.Handled = true;
    }

    /// <summary>Zo groot als de pagina. Verandert de breedte of de schaal, dan komt de lijst opnieuw, op dezelfde plek.</summary>
    public void Place(bool scaled)
    {
        var again = scaled || Width != Parent.Width;
        SetBounds(0, S(62), Parent.Width, Parent.Height - S(62));
        if (!again)
            return;
        _stamp = null;   // staat hij niet in beeld, dan vult hij zich als hij aan de beurt is
        if (!IsHandleCreated || !Visible && FindForm()?.Visible == true)
            return;
        var at = -AutoScrollPosition.Y / (double)Math.Max(1, DisplayRectangle.Height);
        Fill();
        AutoScrollPosition = new Point(0, (int)(at * DisplayRectangle.Height));
    }

    void Fill()
    {
        var where = _where();
        bool eden = Eden.IsEdenExe(where.Exe);
        var groups = eden ? null : Performance.Load(where.Exe, where.DataDir);
        var stamp = eden ? "eden" : groups == null ? "-" : string.Join("|", groups.SelectMany(g => g.Items).Select(i => $"{i.Name}:{i.Options.Count}:{i.Current}"));
        if (stamp == _stamp && where == _shown)
            return;   // niets veranderd : lijst en plek laten staan
        (_shown, _stamp) = (where, stamp);
        _move?.Stop();
        SuspendLayout();
        AutoScrollPosition = Point.Empty;
        _rows.Clear();
        foreach (var old in Controls.Cast<Control>().ToList())
        {
            Controls.Remove(old);
            if (old != _eden)
                old.Dispose();   // het vinkje is van MainForm en blijft bestaan
        }
        _recommend.Visible = _legend.Visible = groups != null;
        int left = S(14), width = Width - S(22) - SystemInformation.VerticalScrollBarWidth - left, y = S(6);
        Label Say(string text, Font font, Color color, int w)
        {
            var label = new Label { Text = text, Font = font, ForeColor = color, BackColor = BackColor, UseMnemonic = false, AutoSize = true, MaximumSize = new Size(w, 0), Location = new Point(left, y) };
            Controls.Add(label);
            y += label.PreferredSize.Height;
            return label;
        }
        if (groups == null)
        {
            Say(eden ? L.T("Speel je met Eden? Dan stel je dit in Eden zelf in.", "Playing with Eden? Then you set this in Eden itself.")
                : L.T("De launcher vindt de instellingen van Ryujinx niet. Kies Ryujinx.exe bij Bestanden en open Ryujinx één keer.",
                    "The launcher cannot find Ryujinx's settings. Choose Ryujinx.exe under Files and open Ryujinx once."), Theme.Font(10f), Theme.Muted, width);
            if (eden)
            {
                _eden.Location = new Point(left, y + S(14));
                Controls.Add(_eden);
            }
            ResumeLayout(true);
            return;
        }
        // Breed: elke groep zijn eigen kolom, naast elkaar.
        int columns = width >= S(900) ? 2 : 1, first = left, all = width;
        width = (all - (columns - 1) * S(36)) / columns;
        int switchW = columns > 1 ? S(276) : S(340);
        var ends = Enumerable.Repeat(y, columns).ToArray();
        int column = 0;
        foreach (var group in groups)
        {
            if (columns > 1)
            {
                // In de kolom die het kortst is.
                column = Array.IndexOf(ends, ends.Min());
                left = first + column * (width + S(36));
                y = ends[column];
            }
            Say(group.Title, Theme.Display(12.5f), Theme.Text, width);
            y += S(8);
            foreach (var item in group.Items)
            {
                int top = y;
                Say(item.Name, Theme.Font(10.5f, semibold: true), Theme.Text, width - switchW - S(20));
                Say(item.Note, Theme.Font(9.5f), Theme.Muted, width - switchW - S(20));
                var control = new Switch(item.Options.Select(x => x.Text).ToArray(), item.Current, item.Recommended) { BackColor = BackColor, AccessibleName = item.Name };
                control.SetBounds(left + width - switchW, top + (y - top - S(34)) / 2, switchW, S(34));
                control.Chosen = index => Choose(item, control, index);
                Controls.Add(control);
                _rows.Add((item, control));
                y += S(columns > 1 ? 10 : 14);
            }
            y += S(8);
            ends[column] = y;
        }
        (left, y, width) = (first, ends.Max(), all);
        Say(Performance.PcSummary(), Theme.Font(9.5f), Theme.Muted, width);
        Controls.Add(new Panel { BackColor = BackColor, Bounds = new Rectangle(left, y, 1, S(10)) });   // ruimte onder de laatste regel
        ResumeLayout(true);
    }

    bool Choose(Performance.Item item, Switch control, int index)
    {
        try
        {
            Performance.Choose(_shown.Exe, _shown.DataDir, item, index);
            _stamp = null;
            return true;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            control.Selected = item.Current;
            var text = L.T("Bewaren lukte niet: ", "Saving failed: ") + e.Message;
            _log(text);
            MessageBox.Show(FindForm(), text, L.T("Prestaties", "Performance"), MessageBoxButtons.OK, MessageBoxIcon.Warning);
            return false;
        }
    }

    void Recommend()
    {
        foreach (var (item, control) in _rows)
        {
            if (item.Recommended < 0 || item.Recommended == control.Selected)
                continue;
            control.Selected = item.Recommended;
            if (!Choose(item, control, item.Recommended))
                return;
        }
    }

    /// <summary>Uitleg van het groene stipje, rechts boven.</summary>
    sealed class Legend : Painted
    {
        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            Theme.Smooth(g);
            g.Clear(BackColor);
            float s = Theme.Scale(this), d = 6 * s;
            using var font = Theme.Font(9f);
            var text = L.T("aanrader voor deze pc", "recommended for this PC");
            var size = TextRenderer.MeasureText(text, font);
            float x = Width - size.Width - d - 6 * s;
            using (var dot = new SolidBrush(Theme.Ok))
                g.FillEllipse(dot, x, (Height - d) / 2f, d, d);
            TextRenderer.DrawText(g, text, font, new Point((int)(x + d + 6 * s), (Height - size.Height) / 2), Theme.Muted, TextFormatFlags.NoPadding);
        }
    }

    /// <summary>
    /// Schakelaar met segmenten, getekend zoals « Ik host | Ik join » op het beginscherm : het gekozen segment
    /// donkerblauw met een gletsjerblauwe streep, de aanrader met een groen stipje. Pijltjestoetsen wisselen.
    /// </summary>
    sealed class Switch : Painted
    {
        readonly string[] _options;
        readonly int _recommended;
        int _selected, _hover = -1;
        readonly Glide _at;
        readonly Tint[] _fills;

        public Switch(string[] options, int selected, int recommended)
        {
            _at = new(this, Anim.PageMs);
            _options = options;
            _fills = options.Select(_ => new Tint(this)).ToArray();
            _selected = selected;
            _recommended = recommended;
            Cursor = Cursors.Hand;
            TabStop = true;
            Font = Theme.Display(9.5f, bold: false);
        }

        [System.ComponentModel.DesignerSerializationVisibility(System.ComponentModel.DesignerSerializationVisibility.Hidden)]
        public int Selected
        {
            get => _selected;
            set
            {
                _selected = Math.Clamp(value, 0, _options.Length - 1);
                Invalidate();
            }
        }

        /// <summary>De speler koos iets anders (klik of pijltjestoets).</summary>
        public Action<int> Chosen;

        void Pick(int value)
        {
            int before = _selected;
            Selected = value;
            if (_selected != before)
                Chosen?.Invoke(_selected);
        }

        int At(int x) => Math.Clamp(x * _options.Length / Math.Max(1, Width), 0, _options.Length - 1);

        protected override void OnMouseMove(MouseEventArgs e)
        {
            int h = At(e.X);
            if (h != _hover)
            {
                _hover = h;
                Invalidate();
            }
            base.OnMouseMove(e);
        }

        protected override void OnMouseLeave(EventArgs e) { _hover = -1; Invalidate(); base.OnMouseLeave(e); }

        protected override void OnMouseDown(MouseEventArgs e)
        {
            Focus();
            Pick(At(e.X));
            base.OnMouseDown(e);
        }

        protected override bool IsInputKey(Keys keyData) => keyData is Keys.Left or Keys.Right || base.IsInputKey(keyData);

        protected override void OnKeyDown(KeyEventArgs e)
        {
            if (e.KeyCode == Keys.Left)
                Pick(_selected - 1);
            else if (e.KeyCode == Keys.Right)
                Pick(_selected + 1);
            base.OnKeyDown(e);
        }

        protected override void OnGotFocus(EventArgs e) { Invalidate(); base.OnGotFocus(e); }
        protected override void OnLostFocus(EventArgs e) { Invalidate(); base.OnLostFocus(e); }

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            Theme.Smooth(g);
            g.Clear(Parent?.BackColor ?? Theme.Surface);
            float s = Theme.Scale(this), radius = 7 * s;
            var outer = new RectangleF(0.5f, 0.5f, Width - 1.5f, Height - 1.5f);
            using var frame = Theme.Round(outer, radius);
            using (var fill = new SolidBrush(Theme.Bg))
                g.FillPath(fill, frame);
            var oldClip = g.Clip;
            g.SetClip(frame, CombineMode.Intersect);
            float w = outer.Width / _options.Length, at = _at.To(_selected);
            for (int i = 0; i < _options.Length; i++)
                if (_fills[i].To(i == _hover && i != _selected ? Theme.Surface2 : Theme.Bg) is var under && under.ToArgb() != Theme.Bg.ToArgb())
                {
                    using var b = new SolidBrush(under);
                    g.FillRectangle(b, outer.X + i * w, outer.Y, w, outer.Height);
                }
            // De keuze schuift naar zijn nieuwe plek.
            using (var b = new SolidBrush(Color.FromArgb(0x2B, 0x40, 0x48)))
                g.FillRectangle(b, outer.X + at * w, outer.Y, w, outer.Height);
            using (var mark = new SolidBrush(Theme.Sheikah))
                g.FillRectangle(mark, outer.X + (at + 0.25f) * w, outer.Bottom - 3 * s, w * 0.5f, 2.5f * s);
            for (int i = 0; i < _options.Length; i++)
            {
                var r = new RectangleF(outer.X + i * w, outer.Y, w, outer.Height);
                if (i > 0)
                {
                    using var div = new Pen(Theme.Border, 1f);
                    g.DrawLine(div, r.X, r.Y + 6 * s, r.X, r.Bottom - 6 * s);
                }
                TextRenderer.DrawText(g, _options[i], Font, Rectangle.Round(r), Anim.Mix(Theme.Text, Theme.Muted, Math.Min(1, Math.Abs(i - at))),
                    TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
                if (i == _recommended)
                {
                    float d = 5 * s;
                    using var dot = new SolidBrush(Theme.Ok);
                    g.FillEllipse(dot, r.Right - d - 5 * s, r.Y + 5 * s, d, d);
                }
            }
            g.Clip = oldClip;
            using (var pen = new Pen(Focused && ShowFocusCues ? Theme.Sheikah : Theme.Border, Focused && ShowFocusCues ? 1.5f : 1f))
                g.DrawPath(pen, frame);
        }
    }
}
