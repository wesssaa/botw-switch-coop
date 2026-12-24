using System.Runtime.CompilerServices;

namespace BotwCoopLauncher;

/// <summary>Wat er van het spel te zien is op dit moment (<see cref="GameWindows"/>).</summary>
/// <param name="Exited">Ryujinx is gestopt.</param>
/// <param name="Window">Het hoofdvenster van Ryujinx is er.</param>
/// <param name="Question">Ryujinx vraagt of meldt iets: er is een ander venster bij, of het hoofdvenster wacht op antwoord.</param>
/// <param name="Picture">Het vlak waarin het spel getekend wordt is te zien.</param>
/// <param name="Cpu">Rekentijd van Ryujinx tot nu toe.</param>
readonly record struct GameLook(bool Exited, bool Window, bool Question, bool Picture, TimeSpan Cpu);

/// <summary>
/// Hoe ver is het starten van het spel, en mag het laadvenster (<see cref="LoadingWindow"/>) in beeld? Alleen het denkwerk, zonder
/// vensters, zodat het te testen is. Bij elke twijfel gaat het laadvenster weg: het mag nooit een vraag of fout van Ryujinx
/// bedekken en nooit blijven hangen.
/// </summary>
sealed class LoadingState
{
    public enum Steps { Emulator, Game, Done }

    /// <summary>Show = in beeld; Aside = even weg, Ryujinx vraagt iets; Close = voorgoed weg.</summary>
    public enum Verdict { Show, Aside, Close }

    /// <summary>Langer dan dit staat het laadvenster er nooit. Gemeten: meestal 45 tot 60 s, op zijn traagst 2,5 minuut.</summary>
    public const double MaxSeconds = 300;
    /// <summary>Zo lang geen rekenwerk: Ryujinx wacht ergens op of hangt.</summary>
    public const double IdleSeconds = 10;
    /// <summary>Beeld zonder dat het logboek iets zegt (logboek van Ryujinx uit): na zo lang is het spel gewoon begonnen.</summary>
    public const double PictureSeconds = 15;
    /// <summary>Na een vraag van Ryujinx pas terug als er zo lang niets meer openstaat.</summary>
    const double CalmSeconds = 1;

    static readonly ConditionalWeakTable<System.Diagnostics.Process, LoadingState> States = new();

    /// <summary>De stand van dit spel; Setup geeft de logregels door, het laadvenster kijkt ernaar.</summary>
    public static LoadingState Of(System.Diagnostics.Process game) => States.GetValue(game, _ => new LoadingState());

    readonly object _gate = new();
    bool _loading, _loaded, _shaders, _shadersDone, _plugin, _mod, _window;
    double _pictureSince = -1, _questionAt = double.NegativeInfinity, _idleSince = -1;
    TimeSpan _idleCpu;
    string _note;

    /// <summary>Waarom het laadvenster weg is of even opzij ging (voor het logboek).</summary>
    public string Reason { get; private set; } = "";

    /// <summary>Een regel uit de uitvoer van Ryujinx. Geeft een regel terug die mee in ryujinx.log moet, of null.</summary>
    public string Feed(string line)
    {
        lock (_gate)
        {
            if (line != null && !_mod)
            {
                bool Has(string text) => line.Contains(text, StringComparison.Ordinal);
                if (Has("LoadGuestApplication")) _loading = true;
                else if (Has("Application Loaded:")) _loading = _loaded = true;
                else if (Has("LoadShaders: Loading")) _shaders = true;
                else if (Has("Shader cache loaded")) _shadersDone = true;
                else if (Has("[botw-coop] config: bestand gelezen") || Has("[botw-coop] net:")) _mod = true;
                else if (Has("[botw-coop] plugin geladen") || Has("CreateLayerFromId")) _plugin = true;
            }
            var note = _note;
            _note = null;
            return note;
        }
    }

    /// <summary>Een regel van de launcher zelf voor ryujinx.log; die gaat mee met de volgende regel van Ryujinx.</summary>
    public void Note(string text)
    {
        lock (_gate)
            _note = _note == null ? text : _note + Environment.NewLine + text;
    }

    public Steps Step
    {
        get
        {
            lock (_gate)
                return _mod ? Steps.Done : _loading || _shaders || _plugin ? Steps.Game : Steps.Emulator;
        }
    }

    /// <summary>
    /// Plek op de route (0 tot 1): van waar het nu zeker is tot waar het bij het volgende teken naartoe mag kruipen. Ryujinx zegt
    /// tijdens het laden tot een minuut niets, dus een echt percentage is er niet.
    /// </summary>
    public (float From, float To) Stretch
    {
        get
        {
            lock (_gate)
                return _mod ? (1f, 1f) : _plugin ? (0.90f, 0.98f) : _shadersDone ? (0.74f, 0.90f) : _shaders ? (0.62f, 0.74f)
                    : _loaded ? (0.56f, 0.62f) : _loading ? (0.50f, 0.56f) : _window ? (0.20f, 0.45f) : (0.03f, 0.20f);
        }
    }

    /// <param name="seconds">Tijd sinds het starten.</param>
    public Verdict Decide(GameLook look, double seconds)
    {
        lock (_gate)
        {
            Verdict Say(Verdict verdict, string reason)
            {
                Reason = reason;
                return verdict;
            }
            _window |= look.Window;
            if (look.Exited)
                return Say(Verdict.Close, "Ryujinx is gestopt");
            if (seconds >= MaxSeconds)
                return Say(Verdict.Close, $"vangnet, na {MaxSeconds:0} s");
            if (look.Question)
            {
                _questionAt = seconds;
                _idleSince = _pictureSince = -1;
                return Say(Verdict.Aside, "Ryujinx vraagt of meldt iets");
            }
            if (look.Picture && _plugin)
                return Say(Verdict.Close, "het spel is in beeld");
            if (_mod)
                return Say(Verdict.Close, "het spel draait (de mod is begonnen)");
            _pictureSince = !look.Picture ? -1 : _pictureSince < 0 ? seconds : _pictureSince;
            if (look.Picture && seconds - _pictureSince >= PictureSeconds)
                return Say(Verdict.Close, $"al {PictureSeconds:0} s beeld");
            // Een vijfde van een seconde rekentijd in tien seconden is zo goed als niets; laden kost juist veel.
            if (_idleSince < 0 || look.Cpu - _idleCpu > TimeSpan.FromSeconds(0.2))
                (_idleSince, _idleCpu) = (seconds, look.Cpu);
            else if (seconds - _idleSince >= IdleSeconds)
                return Say(Verdict.Close, $"Ryujinx doet al {IdleSeconds:0} s niets");
            return seconds - _questionAt < CalmSeconds ? Verdict.Aside : Verdict.Show;
        }
    }
}
