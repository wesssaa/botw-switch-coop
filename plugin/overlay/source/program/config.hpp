#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

/*
 * Reglages lus au demarrage dans un fichier texte fourni par le dossier romfs du mod :
 *   <mods>\contents\01007ef00011e000\botw-coop\romfs\botw-coop.txt
 * (vu par le jeu comme content:/botw-coop.txt)
 *
 * Une ligne par reglage, "cle=valeur". Reglage reconnu :
 *   relay=a.b.c.d:47800     adresse IPv4 et port du relais
 *   enemy_anim=0|1|2             animations des ennemis (voir g_EnemyAnim)
 *   dialogue=0|1|2               conversations de PNJ : individuelles, invitation, partagees (2 par defaut)
 *   cutscene_range=<metres>    afstand waarop een filmpje samen speelt (50 par defaut)
 *   partner_range=<metres>       distance de creation du Link du partenaire (500 par defaut)
 *   other_pops=<0..2>            poppen voor de derde en vierde speler (2 par defaut)
 *   share_groups=1,2,5,6,8       groupes de drapeaux partages (liste blanche, voir plus bas) ;
 *                                4 = coffres (jamais partages : un coffre chacun, 2026-12-22), 6 = Koroks,
 *                                7 = receptacles de coeur (inactif : un chacun)
 *   revive_delay=120             secondes entre deux sauvetages par le partenaire
 *   meal_share=1                 partage les repas (coupe par defaut)
 *   role=guest                   deze speler doet mee bij een ander : zonder host niet spelen (host_wait.hpp)
 *   partner_hud_ingame=0         de partner niet in het spel tonen (pauzemenu, minimap, levensbalk ; standaard 1)
 *   partner_icon=0               de pijl / het bolletje van de partner niet op de kaart en de minimap (standaard 1 ; map_marker.cpp)
 *   partner_pins=0               de kaartspelden van de partner niet tonen (standaard 1 ; map_share.hpp)
 *   password=texte               mot de passe de la session, le meme que relay.py --password
 *                                (63 caracteres au plus, sans espace)
 * Sans fichier : 127.0.0.1:47800.
 *
 * Samen-functies (vijanden, vuur, bomen, vlotten, runes, filmpjes, redden...) staan altijd aan en hebben geen regel meer.
 *
 * Liste blanche des drapeaux : content:/botw-coop/sync-flags.bin, generee a l'installation
 * depuis la RomFS de l'utilisateur (tools/build_sync_flags.py). Groupes : 1 progression
 * (sanctuaires, tours, Creatures, Koroks), 2 objets de carte (ramasses, coffres, ennemis tues),
 * 3 portes logiques LinkTag (non actif par defaut). Sans ce fichier, aucun drapeau n'est partage.
 */
namespace coop::config {

    /* Partage de la position des ennemis (NOTES 5.25) : non essaye en combat reel, d'ou l'interrupteur. */
    inline constexpr bool g_EnemyPos = true;
    /* Vijand die alleen boos is op de partner : zijn kopie hier raakt en beschiet onze Link niet (enemy_life.cpp). */
    inline constexpr bool g_PartnerEnemySafe = true;
    /* NOTES 6.23 : position des objets mobiles des sanctuaires et Creatures divines (DgnObj_/FldObj_ a corps dynamique),
       par le meme partage que les ennemis. */
    inline constexpr bool g_PuzzlePos = true;
    /* NOTES 6.24 : departs de feu partages (projectiles de feu -> champ de feu chez l'autre). */
    inline constexpr bool g_FireSync = true;
    /* Zelfgelegde kampvuren gedeeld (campfire.hpp). Nog niet in het spel gezien. */
    inline constexpr bool g_PlacedFireSync = true;
    /* NOTES 6.25 : piliers de glace de Cryonis partages. */
    inline constexpr bool g_IceSync = true;
    inline constexpr bool g_RuneShare = true;
    /* NOTES 6.27 : interrupteurs au sol partages. */
    inline constexpr bool g_SwitchSync = true;
    /* NOTES 6.28 : objets de carte detruits partages. */
    inline constexpr bool g_VanishSync = true;
    /* Omgehakte bomen gedeeld (trees.hpp). */
    inline constexpr bool g_TreeSync = true;
    /* De boom van de ander valt hier om, met stam en stronk. */
    inline constexpr bool g_TreeFall = true;
    /* Gemaaid gras, kleine bomen en brandend gras gedeeld (grass.hpp). Nog niet in het spel gezien. */
    inline constexpr bool g_GrassSync = true;
    /* Vlotten gedeeld (enemy_life.cpp, UpdateRaft). Het bijsturen van een vlot met zeil is nog niet in het spel gezien. */
    inline constexpr bool g_RaftSync = true;
    /* NOTES 6.29 : torches d'enigme allumees partagees. */
    inline constexpr bool g_TorchSync = true;
    /* NOTES 6.31 : labyrinthes gyroscopiques partages. */
    inline constexpr bool g_GyroSync = true;
    /* NOTES 6.35 : interrupteurs a IA On/Off partages, cristaux, cibles, minuteries. */
    inline constexpr bool g_SwitchAiSync = true;
    /* Kaartvijand die alleen bij de partner bestaat : kopie bij ons (enemy_presence.hpp). */
    inline constexpr bool g_EnemyCopies = true;
    /* Wilde dieren van de kaart op dezelfde plek (animal_rules.hpp). */
    inline constexpr bool g_AnimalPos = true;
    /* Honden en gewone kippen ook (animal_rules::IsPet). Vraagt ook g_AnimalPos. */
    inline constexpr bool g_Pets = true;
    /* Wilde paarden op dezelfde plek, en weg zodra de partner erop rijdt (wild_horses.hpp). Vraagt ook g_AnimalPos. */
    inline constexpr bool g_WildHorses = true;
    /* Aantal, soort, manen en vacht van paarden bij iedereen gelijk (horse_roll.hpp). */
    inline constexpr bool g_HorseLooks = true;
    /* Eigen paard ook te zien voor onze speler er deze keer op zat, en een tweede los paard (Epona, of het vorige) : bericht HPR2 (horse.hpp). */
    inline constexpr bool g_LooseHorses = true;
    /* Vogels, vissen, insecten en los rondgestrooide bosdieren : zelfde dieren, en bij allebei weg (critters.hpp). */
    inline constexpr bool g_Critters = true;

    /*
     * Animations des ennemis (message EAS, NOTES 5.56) : 0 = rien ; 1 = celui qui fait foi annonce
     * chaque animation demarree par son ennemi, l'autre la rejoue sur sa copie ; 2 = idem, et l'autre
     * empeche sa propre IA de lancer des animations sur cette copie. Valeur par defaut : COOP_ENEMY_ANIM.
     */
#ifndef COOP_ENEMY_ANIM
#define COOP_ENEMY_ANIM 2
#endif
    inline unsigned g_EnemyAnim = COOP_ENEMY_ANIM;

    /* Cinematiques partagees (cutscene.cpp, NOTES 5.58) : rejouees chez le partenaire a moins de
       g_CutsceneRangeM metres (choix, pas une mesure), sinon un bandeau. */
    inline constexpr bool g_Cutscene = true;

    /* Conversations de PNJ (dialogue.cpp) : 0 individuelles (rien n'est annonce), 1 invitation, 2 partagees.
       Premiere etape (1 et 2) : le partenaire voit dans le bandeau a quel PNJ l'autre parle ; aucun evenement
       natif n'est rejoue chez lui. dialogue=<0|1|2> dans botw-coop.txt, ecrit par le lanceur. */
    inline unsigned g_Dialogue = 2;

    /* Inclinaison des Creatures divines partagee (beast_rotate.cpp, NOTES 5.84). */
    inline constexpr bool g_BeastRotate = true;
    /* Synchronisation indexee de la Bete. Option de test disponible dans le module de production. */
#ifdef COOP_TEST_RUTA
    inline bool g_BeastEyes = true;
#else
    inline bool g_BeastEyes = false;
#endif
    /* Rejeu natif entre groupes. Cette option ne s'applique qu'aux rencontres indexees. */
#ifdef COOP_TEST_BEAST_INTERCYCLE
    inline bool g_BeastIntercycle = true;
#else
    inline bool g_BeastIntercycle = false;
#endif

    /* Distance maximale a laquelle le Link du partenaire est cree (remote_actor.cpp, NOTES 5.61). 22-12-2026 : verdubbeld van
       250 naar 500 m op verzoek van de gebruiker ; hij verdwijnt pas 10 % verder weer (parked.hpp, KeepFactor). */
#ifndef COOP_PARTNER_RANGE
#define COOP_PARTNER_RANGE 500
#endif
    inline int g_PartnerRangeM = COOP_PARTNER_RANGE;
    /* Poppen naast die van de maat (pops.hpp), voor de derde en vierde speler. other_pops=0 : dan alleen zijn stempel en naam. */
    inline int g_OtherPops = 2;
    /* Link du partenaire retire pendant un evenement du jeu local (dialogue, cinematique, coffre) et
       quand les deux Link se chevauchent, puis recree (remote_actor.cpp). partner_hide=0 le garde. */
    inline bool g_PartnerHide = true;
    inline int g_CutsceneRangeM = 50;
#ifdef COOP_REMOTE_PAD
    inline bool g_CutsceneAgain = false;  /* proef : ook een filmpje spelen dat hier al gezien is */
#endif
    /* Partenaire trop loin pour une cinematique : il rejoint le joueur (teleportation ou voyage) puis la voit. */
    inline constexpr bool g_CutsceneTeleport = true;
    /* Creatures divines : bandeau quand le partenaire y entre ; maintien du stick gauche = y entrer aussi
       (warp.cpp). */
    inline constexpr bool g_BeastInvite = true;

    /* Recompenses pour les deux (embleme du triomphe, competence du Prodige) quand la progression
       du partenaire arrive. */
    inline constexpr bool g_ShareRewards = true;

    /* Sauvetage par le partenaire (revive.cpp, NOTES 5.37) : a la mort, si ni fee ni Grace de Mipha
       ne sauvent Link et que le partenaire est connecte et vivant, ou qu'il soit, Link repart avec 3 cœurs. Le sauveur
       attend ensuite 120 s (compte par le relais ; g_ReviveDelayS seulement avec un relais plus ancien). */
    inline constexpr bool g_Revive = true;

    /* Repas partages (status.cpp, NOTES 5.39) : un repas mange par l'un soigne aussi l'autre. Standaard uit (meal_share=1 zet het aan). */
    inline bool g_Meal = false;
    /* extra_messages=1 : ook meldingen over wat de partner doet (liet vallen, pakte op, praat met, filmpje) in beeld.
       Standaard uit : dan alleen in het logboek (notify::TagExtra). */
    inline bool g_ExtraMessages = false;
    /* gestures=0 : geen handgebaar bij geven, begroeten en foto's (gesture.hpp). */
    inline bool g_Gestures = true;
    /* warp_look=0 : teleport zonder oplossen en lichtdraden (warp_look.hpp). */
    inline bool g_WarpLook = true;
    /* Partenaire montre sur la carte par un tampon (map_marker.hpp). */
    inline constexpr bool g_Map = true;
    /* partner_icon=0 : die stempel niet tonen, alleen op dit scherm. De ander ziet Link gewoon. */
    inline std::atomic<bool> g_PartnerIcon { true };
    /* minimap_edge= : afstand (m) waarop de partner als punt aan de rand van de minimap blijft staan. */
    inline int g_MinimapEdgeM = 152; /* alleen als de zoom van de minimap niet te lezen is (game::ReadMinimapView) */
    /* starter_kit=1 : startpakket eenmalig per save (gear.cpp). Standaard uit. */
    inline bool g_StarterKit = false;
    /* minigames=1 : samen minigames spelen (minigame.hpp). Standaard uit : geen knop, geen vraag, en een vraag van een ander telt niet. */
    inline bool g_Minigames = false;
    /* Tampons et punaises de la carte partages (map_share.hpp). */
    inline constexpr bool g_MapShare = true;
    /* partner_pins=0 : de spelden van de partner niet op de kaart, de minimap en in de wereld. De eigen spelden gaan gewoon naar
       hem toe. Mag tijdens het spelen veranderen (map_share.cpp, ApplyPinChoice). */
    inline std::atomic<bool> g_PartnerPins { true };
    /* share_armor=0 : kleding die de een krijgt, niet ook aan de ander geven (item_share.hpp). Standaard aan. */
    inline bool g_ShareArmor = true;
    /* Unieke sleutelvoorwerpen voor allebei (item_share_rules.hpp). */
    inline constexpr bool g_ShareKeyItems = true;
    /* tp_consent=0 : linker stick lang ingedrukt teleporteert meteen, zonder de ander te vragen (tpa.hpp). Standaard 1. */
    inline bool g_TpConsent = true;
    /* Partner op 250 tot 1100 m -> een sprong recht naar hem toe, met Link vastgehouden tot de grond geladen is
       (warp.cpp). Nog niet gemeten in het spel. */
    inline constexpr bool g_FarJump = true;
    /* role=guest (launcher) : ook wachten als de server nog nooit antwoordde. Zonder deze regel pas nadat de relay HOST stuurde. */
    inline bool g_RoleGuest = false;

    /* partner_hud_ingame=0 : de partner niet in het spel zelf tonen (pauzemenu, minimap, levensbalk boven zijn Link ;
       partner_ui.hpp). Standaard aan. Geschreven door de netwerkdraad bij het lezen, gelezen door de schermen. */
    inline std::atomic<bool> g_PartnerHudInGame { true };
    /* lang=en : meldingen in het spel in het Engels (de launcher staat op EN). Standaard Nederlands. */
    inline bool g_English = false;

    /* Tekst in de taal van de launcher : Tr("Nederlands", "English"). */
    inline const char* Tr(const char* nl, const char* en) { return g_English ? en : nl; }

    /* Waarden uit botw-coop/combat-stats.txt (tools/build_combat_stats.py), opgezocht op CRC32 van de naam.
       Wapen : aanvalskracht en soort ('s' zwaard, 'l' groot zwaard, 'p' speer, 'b' boog) ; 0 als onbekend.
       Kleding : verdediging en de CRC32 van de basisversie (niet verbeterd) ; -1 als onbekend. Elke thread. */
    int WeaponPower(std::uint32_t nameHash, char& kind);
    int ArmorDefence(std::uint32_t nameHash, std::uint32_t& baseHash);
    int CombatStatCount();
    /* Panneau de bureau optionnel : port UDP sur la boucle locale Windows (0 : désactivé). */
    inline std::atomic<std::uint16_t> g_DesktopHudPort { 0 };
    /* Toetsenbord en muis (mouse_input.hpp) : TCP-poort van de launcher op deze pc, 0 = geen muis. */
    inline std::atomic<std::uint16_t> g_MousePort { 0 };
    inline std::atomic<std::uint16_t> g_IconPort { 0 };   /* knopplaatjes (key_icons.hpp) */
#ifdef COOP_TEST_KIT
    /* Proef met de gedeelde opdrachten van Ryujinx (net_probe.cpp, Turn) : socket_turns=0 zet het wachten op elkaar uit, socket_stress=1 leest zonder pauze. */
    inline std::atomic<bool> g_SocketTurns { true }, g_SocketStress { false };
#endif
    inline int g_ReviveDelayS = 120;

    /* Groupes de drapeaux actifs (bit n = groupe n). Par defaut 1 et 2. */
    inline std::uint32_t g_ShareGroups = (1u << 1) | (1u << 2) | (1u << 5) | (1u << 6) | (1u << 8) | (1u << 10); /* 5 : queststappen ; 6 : Koroks ; 8 : enigmes des Creatures divines ; 10 : komt vanzelf terug */

    /* Nombre d'entrees de la liste blanche lues (0 : fichier absent ou invalide). */
    inline int g_SyncFlagCount = 0;

    /* Groupe d'un drapeau dans la liste blanche (0 : absent). Recherche par dichotomie. */
    int SyncFlagGroup(std::uint32_t hash);
    /* De vlaggen van een groep ; geeft het aantal in de lijst (kan meer zijn dan max). */
    int SyncFlagsOfGroup(int group, std::uint32_t* out, int max);

    /* Drapeau a partager : present dans la liste blanche et dans un groupe actif. */
    inline bool SyncFlagEnabled(std::uint32_t hash) {
        const int g = SyncFlagGroup(hash);
        return g > 0 && g < 32 && (g_ShareGroups & (1u << g)) != 0;
    }

    /*
     * Pieces d'armure (content:/botw-coop/gear-map.bin, tools/build_puppet.py) : acteur CoopGear_*
     * a poser sur le partenaire pour la piece dont le nom a ce CRC32 ; nullptr si inconnue.
     */
    inline std::atomic<int> g_GearCount { 0 };
    const char* GearActorFor(std::uint32_t pieceHash);
    /* gear-map CGM2 (build_puppet.py --kleding-volgt) : de stukken hebben geen eigen reeksen en volgen de botten van het lijf. */
    inline std::atomic<bool> g_GearFollows { false };
    /* Armes, boucliers, arcs, carquois, fourreaux : acteur CoopWeapon_* (content:/botw-coop/weapon-map.bin). */
    inline std::atomic<int> g_WeaponCount { 0 };
    const char* WeaponActorFor(std::uint32_t weaponHash);
    /* Nom en clair d'un objet, en UTF-8 (content:/botw-coop/item-names.bin, tools/build_item_names.py) ;
       nullptr si inconnu. CRC32 du nom d'acteur. */
    inline std::atomic<int> g_ItemNameCount { 0 };
    const char* ItemNameFor(std::uint32_t actorHash);

    /* Points de voyage du jeu (sanctuaires, tours), lus dans content:/botw-coop/travel-points.txt. */
    struct TravelPoint {
        float m_Pos[3];
        char  m_Map[24];       /* ex. "MainField/A-1" */
        char  m_StartPos[32];  /* ex. "StartPos_CDungeon118" */
    };
    constexpr int MaxTravelPoints = 160;
    inline std::atomic<int> g_TravelPointCount { 0 };
    const TravelPoint* GetTravelPoint(int index);

    /* Vraie cinematique (liste botw-coop/cutscenes.txt, tools/build_cutscenes.py) : seules celles-ci sont
       partagees ; Game Over, coffre, chargement, aides... restent a chacun (NOTES 5.61). */
    bool IsSharedCutscene(const char* event);

    /* Link du partenaire (content:/Actor/Pack/CoopPlayer.sbactorpack) : -1 pas encore regarde, 0 absent, 1 present. */
    inline std::atomic<int> g_PuppetInstalled { -1 };

    inline std::uint8_t  g_HostIp[4] = { 127, 0, 0, 1 };
    inline std::uint16_t g_HostPort  = 47800;

    /* Mot de passe de la session (protocole v4) : jamais envoye en clair ; vide = aucun. */
    constexpr std::size_t MaxPassword = 63;
    inline char g_Password[MaxPassword + 1] = {};
    constexpr std::size_t MaxNicknameHex = 192;
    inline char g_NicknameHex[MaxNicknameHex + 1] = {};
    bool IsNicknameHex(const char* text);

    /* A appeler une fois, hors du fil principal du jeu (acces fichier bloquant). */
    void Load();

}
