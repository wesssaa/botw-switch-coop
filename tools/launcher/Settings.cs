using System.Text.Json;

namespace BotwCoopLauncher;

/// <summary>Reglages du launcher, gardes dans %LOCALAPPDATA%\BotwCoop\launcher.json.</summary>
public sealed class Settings
{
    /// <summary>Executable de l'emulateur : Ryujinx.exe ou eden.exe (nom garde pour les reglages existants).</summary>
    public string RyujinxExe { get; set; } = "";
    /// <summary>Nieuwere Ryujinx die de speler heeft afgeslagen ("pad|versie"): daar wordt niet opnieuw naar gevraagd.</summary>
    public string RyujinxDeclined { get; set; } = "";
    /// <summary>Online gevonden nieuwere Ryujinx die de speler heeft afgeslagen ("bijwerken|versie"): niet opnieuw vragen.</summary>
    public string RyujinxOnlineDeclined { get; set; } = "";
    /// <summary>Ryujinx.exe waarvoor de snelkoppelingen al zijn aangepast of afgeslagen: niet opnieuw vragen.</summary>
    public string RyujinxShortcutsAsked { get; set; } = "";
    /// <summary>Extra spelers in Ryujinx die van de speler mogen blijven (RyujinxControllers.Extra.Key): niet opnieuw vragen.</summary>
    public string ControllersKept { get; set; } = "";
    /// <summary>GitHub-release die de speler heeft afgeslagen (etiket): pas weer vragen bij een volgende release.</summary>
    public string UpdateDeclined { get; set; } = "";
    /// <summary>
    /// Ontwikkelaarsmodus (aan na de ontwikkelaarscode in Instellingen): toont de testopties (« Testmaat erbij », het
    /// startpakket). Standaard uit, zodat de vriend ze niet ziet.
    /// </summary>
    public bool DeveloperMode { get; set; }
    public string BaseNsp { get; set; } = "";
    public string UpdateNsp { get; set; } = "";
    public bool Host { get; set; } = true;
    public string RelayAddress { get; set; } = "";
    public string Password { get; set; } = "";
    public bool FixIgnoreMissingServices { get; set; } = true;
    /// <summary>Deux joueurs sur ce PC : deux fenetres Ryujinx, le joueur 1 heberge (Host vaut alors vrai).</summary>
    public bool LocalDuo { get; set; }
    /// <summary>Premiere preparation du joueur 2 : partir d'une copie des sauvegardes du joueur 1.</summary>
    public bool Player2CopiesSave { get; set; } = true;
    /// <summary>
    /// Jouer par internet avec un VPN prive (Radmin VPN, Tailscale, ZeroTier) installe par les deux joueurs : le relais
    /// de l'hote ecoute aussi sur l'adresse du VPN. Desactive par defaut (choix de l'utilisateur).
    /// </summary>
    public bool UseVpn { get; set; }
    /// <summary>Conseil sur la demande du pare-feu Windows deja montre a l'hote.</summary>
    public bool FirewallTipShown { get; set; }
    /// <summary>Version du mod installee (etiquette de la release GitHub).</summary>
    public string InstalledVersion { get; set; } = "";
    /// <summary>
    /// Waar zolang een installatie bezig is (Setup.InstallAsync). Staat het bij een start nog aan, dan is die installatie
    /// afgebroken (fout, venster of pc uitgezet) en doet « Spelen » haar helemaal opnieuw.
    /// </summary>
    public bool InstallPending { get; set; }
    /// <summary>Gegevensmap van de emulator waar <see cref="InstalledVersion"/> in staat (leeg = van voor deze instelling).</summary>
    public string InstalledDataDir { get; set; } = "";
    /// <summary>Version installee avant la derniere mise a jour, et son archive (retour en arriere).</summary>
    public string PreviousVersion { get; set; } = "";
    public string PreviousModZip { get; set; } = "";
    /// <summary>Archive de la version installee (gardee pour un retour en arriere ulterieur).</summary>
    public string InstalledModZip { get; set; } = "";
    /// <summary>
    /// Vrai apres un retour en arriere : la mise a jour automatique attend une demande explicite, sinon elle
    /// reinstallerait aussitot la version ecartee.
    /// </summary>
    public bool HoldVersion { get; set; }
    /// <summary>
    /// Eden : presentation Vulkan « Immediate » pendant la partie coop (13 -> 30 images/s mesures). Desactivee par
    /// defaut ; le reglage personnel est garde puis remis a la fermeture du jeu (Eden.cs).
    /// </summary>
    public bool EdenImmediatePresent { get; set; }
    /// <summary>
    /// Partnerpaneel (Windows-venster boven het spel), voor Ryujinx en Eden. Standaard uit voor nieuwe instellingen:
    /// dezelfde informatie staat nu in het spel zelf (PartnerHudInGame). Een bestaande keuze in launcher.json blijft.
    /// </summary>
    public bool EdenPartnerHud { get; set; }
    /// <summary>Infinite Durability-mod (wapens gaan nooit kapot) aan in Ryujinx. Standaard aan.</summary>
    public bool InfiniteDurability { get; set; } = true;
    public string PartnerHudName { get; set; } = "";
    public string PartnerHudSecondName { get; set; } = "";
    public string PlayerNickname { get; set; } = "";
    public string SecondPlayerNickname { get; set; } = "";
    public int PartnerHudScale { get; set; } = 100;
    public int PartnerHudX { get; set; } = 52;
    public int PartnerHudY { get; set; } = 80;
    public int PartnerHudOpacity { get; set; } = 91;
    /// <summary>
    /// Conversations de PNJ (ligne dialogue= de botw-coop.txt) : 0 individuelles, 1 invitation, 2 partagees.
    /// Premiere etape du module : en 1 et 2, le partenaire voit a quel PNJ l'autre parle.
    /// </summary>
    public int DialogueMode { get; set; } = 2;
    /// <summary>
    /// Elkaar kunnen raken. Alleen de host kiest: de server krijgt --friendly-fire 0|1 en geeft de keuze aan allebei door
    /// (RULE FF, plugin pvp.hpp). De oude instelling Pvp (stond standaard aan) telt niet meer.
    /// </summary>
    public bool FriendlyFire { get; set; }
    /// Teleporteren naar de ander alleen met toestemming (tpa) (ligne tp_consent=, plugin tpa.hpp).
    public bool TpConsent { get; set; } = true;
    /// Partner in het spel zelf tonen: naam en online/offline onderaan het pauzemenu, afstand en richting onder de
    /// klok bij de minimap, levensbalk met harten boven zijn Link (ligne partner_hud_ingame=, plugin partner_ui.hpp).
    public bool PartnerHudInGame { get; set; } = true;

    /// <summary>
    /// Startpakket (ligne starter_kit= de botw-coop.txt, plugin gear.cpp) : eenmalig per save wapens, runen,
    /// kampioenkrachten, motor, 30 harten en 3 staminawielen. Geldt alleen voor de eerstvolgende start en wordt niet bewaard:
    /// anders kreeg ook een nieuw spel het vanzelf (22-12-2026).
    /// </summary>
    [System.Text.Json.Serialization.JsonIgnore]
    public bool StarterKit { get; set; }
    /// <summary>Taal van de launcher: "nl" of "en". De eerste keer Engels (Load); een bestand zonder dit veld is Nederlands, zoals het was.</summary>
    public string Language { get; set; } = L.Dutch;
    /// <summary>Ryujinx-profiel dat bij co-op gekozen wordt ("" = nog niet gekozen: het venster ProfileSetup vraagt het).</summary>
    public string RyujinxProfile { get; set; } = "";
    /// <summary>De uitleg over profielen is bij Eden gelezen (daar kiest de speler het profiel in Eden zelf).</summary>
    public bool EdenProfileExplained { get; set; }
    /// <summary>Exe waarvoor Windows al gevraagd is het icoon opnieuw te lezen (versie en tijd van het bestand).</summary>
    public string IconRefreshedFor { get; set; } = "";
    /// <summary>Profiel van voor de co-op, terug te zetten na het spelen (leeg = niets te doen).</summary>
    public string ProfileRestoreId { get; set; } = "";
    public string ProfileRestoreDataDir { get; set; } = "";
    /// <summary>Empreinte des fichiers du jeu et de la version des scripts ayant servi a la generation.</summary>
    public string GeneratedKey { get; set; } = "";

    /// <summary>Dossier de travail ; --work-dir le remplace (essais).</summary>
    public static string WorkDirOverride;

    public static string WorkDir => WorkDirOverride ??
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "BotwCoop");

    static string FilePath => Path.Combine(WorkDir, "launcher.json");

    /// <summary>Waar als launcher.json er wel is maar niet te lezen was: dan bij het sluiten niet ongevraagd overschrijven.</summary>
    [System.Text.Json.Serialization.JsonIgnore]
    public bool LoadFailed { get; private set; }

    public static Settings Load()
    {
        for (var attempt = 0; ; attempt++)
        {
            try
            {
                if (File.Exists(FilePath))
                    return JsonSerializer.Deserialize(File.ReadAllText(FilePath), SettingsJson.Default.Settings) ?? new Settings();
                return new Settings { Language = L.English };   // de launcher voor het eerst open
            }
            catch (IOException) when (attempt < 5)
            {
                Thread.Sleep(100);   // even bezet (virusscanner, andere launcher)
            }
            catch (Exception)
            {
                // Fichier abime : on repart des valeurs par defaut (kopie bewaren).
                try { File.Copy(FilePath, FilePath + ".kapot", true); } catch (Exception) { }
                return new Settings { LoadFailed = true };
            }
        }
    }

    static readonly object SaveGate = new();

    public string ToJson() => JsonSerializer.Serialize(this, SettingsJson.Indented.Settings);

    /// <summary>Atomisch opslaan (tijdelijk bestand + vervangen), zodat een gelijktijdige schrijver het bestand niet kan beschadigen.</summary>
    public void Save()
    {
        lock (SaveGate)
        {
            Directory.CreateDirectory(WorkDir);
            var tmp = FilePath + "." + Environment.ProcessId + ".tmp";
            File.WriteAllText(tmp, ToJson());
            File.Move(tmp, FilePath, true);
            LoadFailed = false;
        }
    }

    /// <summary>
    /// Dossier de donnees de Ryujinx : "portable" a cote de l'executable s'il existe (mode portable
    /// de Ryujinx), sinon %APPDATA%\Ryujinx (installation standard).
    /// </summary>
    public string RyujinxDataDir(string overrideDir = null)
    {
        if (!string.IsNullOrEmpty(overrideDir))
            return overrideDir;
        // Eden (son executable est choisi dans le meme champ) : voir Eden.cs.
        if (Eden.IsEdenExe(RyujinxExe))
            return Eden.DataDir(RyujinxExe);
        if (!string.IsNullOrEmpty(RyujinxExe))
        {
            var portable = Path.Combine(Path.GetDirectoryName(RyujinxExe) ?? "", "portable");
            if (Directory.Exists(portable))
                return portable;
        }
        return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "Ryujinx");
    }
}

/// <summary>
/// Vooraf gegenereerde JSON-code voor launcher.json (geen reflectie bij het opstarten: scheelt merkbaar bij elke start).
/// Zelfde uitvoer als JsonSerializer met WriteIndented.
/// </summary>
[System.Text.Json.Serialization.JsonSerializable(typeof(Settings))]
sealed partial class SettingsJson : System.Text.Json.Serialization.JsonSerializerContext
{
    public static readonly SettingsJson Indented = new(new JsonSerializerOptions { WriteIndented = true });
}
