using System.Diagnostics;
using System.Drawing.Drawing2D;
using System.Globalization;
using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Text;

namespace BotwCoopLauncher;

sealed class PartnerHud : Form
{
    const string Marker = "HUD1 ";
    const string NameMarker = "HUDNAME ";
    const string DialogueMarker = "HUDD ";
    const string DialogueRevealMarker = "HUDR ";
    const int PanelWidth = 205, PanelHeight = 75;
    static string[] Directions => L.En
        ? ["N", "NE", "E", "SE", "S", "SW", "W", "NW"]
        : ["N", "NO", "O", "ZO", "Z", "ZW", "W", "NW"];
    static readonly UTF8Encoding NicknameEncoding = new(false, true);
    // Fenêtres de jeu suivies par ce launcher (fil de l'interface uniquement). En duo local, le
    // panneau de la fenêtre sans focus reste affiché tant que le focus est sur l'autre jeu.
    static readonly HashSet<IntPtr> GameWindows = [];
    readonly Process _game;
    readonly UdpClient _receiver;
    readonly TcpListener _dialogueListener;
    Socket _dialogueSocket;
    readonly byte[] _dialogueBuffer = new byte[2048];
    int _dialogueBytes;
    readonly string _alias;
    readonly int _scale, _x, _y;
    readonly System.Windows.Forms.Timer _timer = new() { Interval = 200 };
    readonly byte[] _buffer = new byte[224];
    readonly DialoguePanel _dialogue = new();
    IntPtr _dialogueOwner;
    long _lastDialogue;
    int _dialogueFrom;
    uint _conversation, _page;
    int _dialogueMode;
    string _line = "";
    int[] _letterStarts = [];
    int _reveal = -1;
    long _pageReceived;
    bool _joined, _dismissed, _joinDown, _leaveDown;
    IntPtr _owner, _tracked;
    long _lastSample;
    HudSample _sample;
    string _nickname = "";
    string _nicknameHex = "";

    readonly record struct HudSample(int Peer, int Life, int Max, int Meters, int Direction, bool Revived);
    sealed record WindowOwner(IntPtr Handle) : IWin32Window;

    public static int Run(int pid, int port, string alias)
    {
        try
        {
            using var receiver = new UdpClient(new IPEndPoint(IPAddress.Loopback, port));
            using var hud = new PartnerHud(pid, receiver, alias);
            using var context = new ApplicationContext();
            hud.FormClosed += (_, _) => context.ExitThread();
            hud._timer.Start();
            Application.Run(context);
            return 0;
        }
        catch (ArgumentException) { return 2; }
        catch (SocketException) { return 2; }
    }

    public PartnerHud(int pid, UdpClient receiver, string alias, Settings settings = null)
    {
        _game = Process.GetProcessById(pid);
        _receiver = receiver;
        var tcp = new TcpListener((IPEndPoint)receiver.Client.LocalEndPoint);
        try { tcp.Start(1); _dialogueListener = tcp; }
        catch (SocketException) { tcp.Stop(); }
        _alias = alias.Trim();
        _scale = Math.Clamp(settings?.PartnerHudScale ?? 100, 70, 150);
        _x = Math.Clamp(settings?.PartnerHudX ?? 52, 0, 100);
        _y = Math.Clamp(settings?.PartnerHudY ?? 80, 0, 100);
        FormBorderStyle = FormBorderStyle.None;
        StartPosition = FormStartPosition.Manual;
        ShowInTaskbar = false;
        Text = L.T("Partnerpaneel BOTW Coop", "BOTW Coop partner panel");
        DoubleBuffered = true;
        BackColor = Color.FromArgb(21, 28, 27);
        Opacity = Math.Clamp(settings?.PartnerHudOpacity ?? 91, 40, 100) / 100.0;
        _timer.Tick += (_, _) => RefreshHud();
    }

    public void Start() => _timer.Start();

    protected override bool ShowWithoutActivation => true;

    protected override CreateParams CreateParams
    {
        get
        {
            var parameters = base.CreateParams;
            const int Transparent = 0x20, ToolWindow = 0x80, NoActivate = 0x08000000;
            parameters.ExStyle |= Transparent | ToolWindow | NoActivate;
            return parameters;
        }
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
        {
            _timer.Dispose();
            _dialogue.Dispose();
            _dialogueSocket?.Dispose();
            _dialogueListener?.Stop();
            _receiver.Dispose();
            _game.Dispose();
        }
        base.Dispose(disposing);
    }

    void RefreshHud()
    {
        if (_game.HasExited)
        {
            GameWindows.Remove(_tracked);
            // Close on an invisible Form may never raise FormClosed until its handle exists.
            _ = Handle;
            Close();
            return;
        }
        var previous = _sample;
        string previousNickname = _nickname;
        ReadDatagrams();
        ReadDialogueStream();
        _game.Refresh();
        IntPtr window = _game.MainWindowHandle;
        if (window != _tracked)
        {
            GameWindows.Remove(_tracked);
            _tracked = window;
            if (window != IntPtr.Zero)
                GameWindows.Add(window);
        }
        IntPtr foreground = GetForegroundWindow();
        bool gameFocused = foreground == window || GameWindows.Contains(foreground);
        if (window == IntPtr.Zero || !gameFocused || IsIconic(window) || !GetClientRect(window, out var client))
        {
            _dialogue.Hide();
            Hide();
            return;
        }
        var origin = new Point();
        if (!ClientToScreen(window, ref origin))
        {
            _dialogue.Hide();
            Hide();
            return;
        }
        // Fit the 16:9 image into the client and leave the right-hand HUD area clear.
        int width = Math.Min(client.Right, client.Bottom * 16 / 9);
        int height = width * 9 / 16;
        if (width < 560)
        {
            _dialogue.Hide();
            Hide();
            return;
        }
        int imageX = origin.X + (client.Right - width) / 2, imageY = origin.Y + (client.Bottom - height) / 2;
        RefreshDialogue(window, foreground == window, imageX, imageY, width, height);
        if (_lastSample == 0 || Environment.TickCount64 - _lastSample > 1500)
        {
            Hide();
            return;
        }
        double scale = width * _scale / 128000.0;
        int panelWidth = (int)(PanelWidth * scale), panelHeight = (int)(PanelHeight * scale);
        var placement = new Rectangle(
            imageX + Math.Min(width * _x / 100, width - panelWidth),
            imageY + Math.Min(height * _y / 100, height - panelHeight),
            panelWidth, panelHeight);
        if (_dialogue.Visible && placement.IntersectsWith(_dialogue.Bounds))
            placement.Y = Math.Max(imageY, _dialogue.Top - panelHeight - 8);
        if (Bounds != placement)
            Bounds = placement;
        if (_owner != window)
        {
            Hide();
            _owner = window;
        }
        if (!Visible)
            Show(new WindowOwner(window));
        else if (_sample != previous || _nickname != previousNickname)
            Invalidate();
    }

    void ReadDatagrams()
    {
        try
        {
            for (int i = 0; i < 16 && _receiver.Available > 0; i++)
            {
                int count = _receiver.Client.Receive(_buffer);
                ReadSample(Encoding.ASCII.GetString(_buffer, 0, count));
            }
        }
        catch (SocketException) { _lastSample = 0; }
    }

    void ReadSample(ReadOnlySpan<char> line)
    {
        if (line.StartsWith(NameMarker, StringComparison.Ordinal))
        {
            ReadNickname(line[NameMarker.Length..]);
            return;
        }
        if (!line.StartsWith(Marker, StringComparison.Ordinal))
            return;
        var payload = line[Marker.Length..];
        if (payload.SequenceEqual("HIDE"))
        {
            _lastSample = 0;
            return;
        }
        Span<Range> fields = stackalloc Range[6];
        Span<int> values = stackalloc int[6];
        if (payload.Split(fields, ' ') != fields.Length)
            return;
        for (int i = 0; i < fields.Length; i++)
            if (!int.TryParse(payload[fields[i]], NumberStyles.Integer, CultureInfo.InvariantCulture, out values[i]))
                return;
        if (values[0] < 0 || values[1] < -1 || values[2] is < -1 or > 1000 || values[3] < -1
            || values[4] is < -1 or > 359 || values[5] is < 0 or > 1)
            return;
        if (_sample.Peer != values[0])
            _nickname = _nicknameHex = "";
        _sample = new(values[0], values[1], values[2], values[3], values[4], values[5] == 1);
        _lastSample = Environment.TickCount64;
    }

    void ReadDialogueStream()
    {
        if (_dialogueListener == null)
            return;
        try
        {
            if (_dialogueSocket == null && _dialogueListener.Pending())
                _dialogueSocket = _dialogueListener.AcceptSocket();
            if (_dialogueSocket == null || !_dialogueSocket.Poll(0, SelectMode.SelectRead))
                return;
            int count = _dialogueSocket.Receive(_dialogueBuffer.AsSpan(_dialogueBytes));
            int end = _dialogueBytes + count;
            int start = 0;
            for (int i = 0; i < end; i++)
            {
                if (_dialogueBuffer[i] != (byte)'\n')
                    continue;
                var line = Encoding.ASCII.GetString(_dialogueBuffer, start, i - start).AsSpan();
                if (line.StartsWith(DialogueMarker, StringComparison.Ordinal))
                    ReadDialogue(line[DialogueMarker.Length..]);
                else if (line.StartsWith(DialogueRevealMarker, StringComparison.Ordinal))
                    ReadDialogueReveal(line[DialogueRevealMarker.Length..]);
                start = i + 1;
            }
            _dialogueBytes = end - start;
            if (count != 0 && _dialogueBytes < _dialogueBuffer.Length)
            {
                if (start != 0)
                    _dialogueBuffer.AsSpan(start, _dialogueBytes).CopyTo(_dialogueBuffer);
                return;
            }
        }
        catch (SocketException) { }
        _dialogueSocket?.Dispose();
        _dialogueSocket = null;
        _dialogueBytes = 0;
    }

    void ReadDialogue(ReadOnlySpan<char> payload)
    {
        if (payload.SequenceEqual("HIDE"))
        {
            _lastDialogue = 0;
            return;
        }
        if (payload.SequenceEqual("RESET"))
        {
            // Le relais peut rendre le meme numero a un autre lancement du jeu.
            // La prochaine replique doit effacer les anciens choix d'invitation.
            _lastDialogue = 0;
            _conversation = 0;
            _dialogueFrom = 0;
            return;
        }
        Span<Range> fields = stackalloc Range[5];
        if (payload.Split(fields, ' ') != fields.Length ||
            !int.TryParse(payload[fields[0]], out int from) || from <= 0 ||
            !uint.TryParse(payload[fields[1]], out uint conversation) || conversation == 0 ||
            !uint.TryParse(payload[fields[2]], out uint page) || page == 0 ||
            !int.TryParse(payload[fields[3]], out int mode) || mode is < 1 or > 2 ||
            payload[fields[4]].Length is < 2 or > 1024)
            return;
        bool sameConversation = from == _dialogueFrom && conversation == _conversation;
        if (sameConversation && page < _page)
            return;
        if (!sameConversation || page != _page)
        {
            try { _line = NicknameEncoding.GetString(Convert.FromHexString(payload[fields[4]])); }
            catch (Exception e) when (e is FormatException or DecoderFallbackException) { return; }
            _letterStarts = StringInfo.ParseCombiningCharacters(_line);
            _reveal = -1;
            _pageReceived = Environment.TickCount64;
        }
        if (!sameConversation)
        {
            _joined = false;
            _dismissed = false;
        }
        _dialogueFrom = from;
        _conversation = conversation;
        _page = page;
        _dialogueMode = mode;
        _lastDialogue = Environment.TickCount64;
    }

    void ReadDialogueReveal(ReadOnlySpan<char> payload)
    {
        Span<Range> fields = stackalloc Range[4];
        if (payload.Split(fields, ' ') == fields.Length &&
            int.TryParse(payload[fields[0]], out int from) && from == _dialogueFrom &&
            uint.TryParse(payload[fields[1]], out uint conversation) && conversation == _conversation &&
            uint.TryParse(payload[fields[2]], out uint page) && page == _page &&
            int.TryParse(payload[fields[3]], out int reveal) && reveal is >= 0 and <= 1000 && reveal >= _reveal)
            _reveal = reveal;
    }

    void RefreshDialogue(IntPtr owner, bool focused, int x, int y, int width, int height)
    {
        bool shortcut = focused && (GetAsyncKeyState(0x11) & 0x8000) != 0; // Ctrl
        bool join = shortcut && (GetAsyncKeyState('J') & 0x8000) != 0;
        bool leave = shortcut && (GetAsyncKeyState('K') & 0x8000) != 0;
        bool active = _lastDialogue != 0 && Environment.TickCount64 - _lastDialogue < 1800;
        if (active && focused)
        {
            if (join && !_joinDown) _joined = true;
            if (leave && !_leaveDown) _dismissed = true;
        }
        _joinDown = join;
        _leaveDown = leave;
        if (!active || _dismissed)
        {
            _dialogue.Hide();
            return;
        }
        // Attend brievement la premiere mesure si HUDD et HUDR arrivent dans deux lectures.
        int letters = _reveal < 0
            ? (Environment.TickCount64 - _pageReceived < 225 ? 0 : _letterStarts.Length)
            : _letterStarts.Length * _reveal / 1000;
        var text = letters == _letterStarts.Length ? _line : _line[.._letterStarts[letters]];
        bool watching = _dialogueMode == 2 || _joined;
        _dialogue.SetLine(watching ? text : L.T($"Speler {_dialogueFrom} praat met een personage", $"Player {_dialogueFrom} is talking to a character"),
            watching ? L.T("Ctrl+K · Stoppen", "Ctrl+K · Stop") : L.T("Ctrl+J · Meeluisteren     Ctrl+K · Weigeren", "Ctrl+J · Listen in     Ctrl+K · Decline"));
        int panelWidth = width * 68 / 100;
        int panelHeight = Math.Min(Math.Max(height * 24 / 100, _dialogue.MeasureHeight(watching ? _line : "", panelWidth)),
            Math.Max(90, height * 45 / 100));
        var bounds = new Rectangle(x + (width - panelWidth) / 2, y + height - panelHeight - 16, panelWidth, panelHeight);
        if (_dialogue.Bounds != bounds)
            _dialogue.Bounds = bounds;
        if (_dialogueOwner != owner)
        {
            _dialogue.Hide();
            _dialogueOwner = owner;
        }
        if (!_dialogue.Visible)
            _dialogue.Show(new WindowOwner(owner));
    }

    sealed class DialoguePanel : Form
    {
        readonly Label _text = new() { Dock = DockStyle.Fill, TextAlign = ContentAlignment.MiddleCenter, UseMnemonic = false,
            ForeColor = Color.FromArgb(249, 242, 219), Padding = new Padding(12, 4, 12, 4) };

        readonly Label _shortcut = new() { Dock = DockStyle.Bottom, Height = 30,
            TextAlign = ContentAlignment.MiddleCenter, UseMnemonic = false, ForeColor = Color.FromArgb(249, 242, 219) };

        public DialoguePanel()
        {
            FormBorderStyle = FormBorderStyle.None;
            ShowInTaskbar = false;
            StartPosition = FormStartPosition.Manual;
            BackColor = Color.FromArgb(21, 28, 27);
            Opacity = 0.94;
            Controls.Add(_text);
            Controls.Add(_shortcut);
        }

        public void SetLine(string line, string shortcut)
        {
            if (_text.Text != line) _text.Text = line;
            if (_shortcut.Text != shortcut) _shortcut.Text = shortcut;
        }

        public int MeasureHeight(string line, int width) =>
            TextRenderer.MeasureText(line, _text.Font, new Size(Math.Max(1, width - _text.Padding.Horizontal), 0),
                TextFormatFlags.WordBreak | TextFormatFlags.NoPrefix).Height + _text.Padding.Vertical + _shortcut.Height;
        protected override bool ShowWithoutActivation => true;
        protected override CreateParams CreateParams
        {
            get
            {
                var parameters = base.CreateParams;
                parameters.ExStyle |= 0x20 | 0x80 | 0x08000000;
                return parameters;
            }
        }
    }

    void ReadNickname(ReadOnlySpan<char> payload)
    {
        int separator = payload.IndexOf(' ');
        if (separator <= 0 || !int.TryParse(payload[..separator], out int peer) || peer <= 0 || peer != _sample.Peer)
            return;
        var hex = payload[(separator + 1)..];
        if (hex.SequenceEqual("-"))
        {
            _nickname = _nicknameHex = "";
            return;
        }
        if (hex.SequenceEqual(_nicknameHex))
            return;
        if (hex.Length is < 2 or > 192)
            return;
        try
        {
            var name = NicknameEncoding.GetString(Convert.FromHexString(hex));
            if (!name.Any(char.IsControl))
            {
                _nickname = name;
                _nicknameHex = hex.ToString();
            }
        }
        catch (Exception e) when (e is FormatException or DecoderFallbackException) { }
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        base.OnPaint(e);
        var g = e.Graphics;
        g.ScaleTransform((float)Width / PanelWidth, (float)Height / PanelHeight);
        g.SmoothingMode = SmoothingMode.AntiAlias;
        g.TextRenderingHint = System.Drawing.Text.TextRenderingHint.AntiAliasGridFit;
        var online = _sample.Peer > 0;
        var accent = online ? Color.FromArgb(116, 218, 210) : Color.FromArgb(171, 170, 157);
        using var accentBrush = new SolidBrush(accent);
        using var mainText = new SolidBrush(Color.FromArgb(249, 242, 219));
        using var mutedText = new SolidBrush(Color.FromArgb(203, 202, 180));
        using var heart = new SolidBrush(Color.FromArgb(246, 145, 133));
        using var border = new Pen(Color.FromArgb(127, 114, 77));
        using var heading = new Font("Segoe UI", 11, FontStyle.Bold, GraphicsUnit.Pixel);
        using var body = new Font("Segoe UI", 15, FontStyle.Bold, GraphicsUnit.Pixel);
        using var detail = new Font("Segoe UI", 11, FontStyle.Regular, GraphicsUnit.Pixel);
        using var ellipsis = new StringFormat { Trimming = StringTrimming.EllipsisCharacter, FormatFlags = StringFormatFlags.NoWrap };

        g.DrawRectangle(border, 0, 0, PanelWidth - 1, PanelHeight - 1);
        g.FillRectangle(accentBrush, 0, 0, 3, PanelHeight);
        g.FillEllipse(accentBrush, 12, 12, 6, 6);
        string name = _alias.Length > 0 ? _alias : _nickname.Length > 0 ? _nickname : online ? L.T($"Speler {_sample.Peer}", $"Player {_sample.Peer}") : "Partner";
        g.DrawString(name, heading, mainText, new RectangleF(24, 7, 112, 16), ellipsis);
        g.DrawString(online ? "Online" : "Offline", detail, accentBrush, 140, 7);
        string meters = _sample.Meters >= 0 ? $"{_sample.Meters} m" : "—";
        string life = _sample.Life >= 0 && _sample.Max > 0
            ? $"{Hearts(_sample.Life)} / {Hearts(_sample.Max)}" : "—";
        g.DrawString("♥", body, heart, 10, 25);
        g.DrawString(life, body, mainText, 31, 25);
        if (_sample.Direction >= 0)
        {
            DrawBearing(g, accentBrush, _sample.Direction);
            meters += " " + Directions[(_sample.Direction + 22) / 45 % 8];
        }
        g.DrawString(meters, body, mainText, 126, 25);
        string status = _sample.Revived ? L.T("Gered", "Revived") : _sample.Life == 0 ? L.T("Neergegaan", "Down") :
            online && _sample.Meters < 0 ? L.T("Positie onbekend", "Position unknown") : "";
        g.DrawString(status, detail, _sample.Revived || _sample.Life == 0 ? heart : mutedText, 12, 52);
    }

    // Harten met kwarten als breuk, zoals 7¾ (en ¼ los als er geen heel hart is).
    static string Hearts(int quarters)
    {
        int whole = quarters / 4, rest = quarters % 4;
        string fraction = rest switch { 1 => "¼", 2 => "½", 3 => "¾", _ => "" };
        return whole == 0 && rest != 0 ? fraction : whole.ToString(CultureInfo.InvariantCulture) + fraction;
    }

    /// <summary>Pijl naar de partner, noorden boven (zoals de minimap van het spel); degrees 0 = noord.</summary>
    static void DrawBearing(Graphics g, Brush color, int degrees)
    {
        var state = g.Save();
        g.TranslateTransform(116, 34);
        g.RotateTransform(degrees);
        g.FillPolygon(color, [new Point(0, -6), new Point(5, 5), new Point(0, 3), new Point(-5, 5)]);
        g.Restore(state);
    }

    [StructLayout(LayoutKind.Sequential)]
    struct Rect { public int Left, Top, Right, Bottom; }

    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern short GetAsyncKeyState(int key);
    [DllImport("user32.dll")] static extern bool IsIconic(IntPtr window);
    [DllImport("user32.dll")] static extern bool GetClientRect(IntPtr window, out Rect rect);
    [DllImport("user32.dll")] static extern bool ClientToScreen(IntPtr window, ref Point point);
}
