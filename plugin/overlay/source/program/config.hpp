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
 *   enemy_pos=0                  coupe le partage de la position des ennemis (actif par defaut)
 *   puzzle_pos=0                 coupe le partage de la position des objets d'enigme (actif par defaut)
 *   fire=0                       coupe le partage des departs de feu (actif par defaut)
 *   ice=0                        coupe le partage des piliers de glace de Cryonis (actif par defaut)
 *   switch=0                     coupe le partage des interrupteurs au sol (actif par defaut)
 *   vanish=0                     coupe le partage des objets detruits (actif par defaut)
 *   trees=0                      omgehakte bomen niet delen (standaard aan)
 *   raft=0|1                     vlotten delen (standaard uit, in de testbouw aan)
 *   rune_share=0                Magnesis en Stasis van de partner niet meedoen (rune_share.hpp ; standaard wel)
 *   partner_enemy_safe=0         een vijand die alleen boos is op de partner mag onze Link hier toch raken (standaard niet)
 *   enemy_anim=0|1|2             animations des ennemis (voir g_EnemyAnim)
 *   enemy_copies=0               geen kopie van een kaartvijand die alleen bij de partner bestaat (standaard wel)
 *   night_enemies=1              skeletten en Yiga zonder kaartnummer delen (standaard uit, nog niet getest)
 *   cutscene=0                   coupe les cinematiques partagees ; cutscene_range=<metres> (50 par defaut)
 *   dialogue=0|1|2               conversations de PNJ : individuelles, invitation, partagees (2 par defaut)
 *   beast_rotate=0               coupe le partage de l'inclinaison des Creatures divines
 *   partner_range=<metres>       distance de creation du Link du partenaire (500 par defaut)
 *   cutscene_tp=0                le partenaire trop loin ne rejoint pas le joueur pour une cinematique
 *   rewards=0                    pas d'embleme ni de competence donnes a la reception de la progression
 *   share_groups=1,2,5,6,8       groupes de drapeaux partages (liste blanche, voir plus bas) ;
 *                                4 = coffres (jamais partages : un coffre chacun, 2026-12-22), 6 = Koroks,
 *                                7 = receptacles de coeur (inactif : un chacun)
 *   revive=0                     coupe le sauvetage par le partenaire (actif par defaut)
 *   revive_delay=120             secondes entre deux sauvetages par le partenaire
 *   far_jump=0                   geen sprong naar een partner op 250 tot 1100 m, alleen reizen (warp.cpp ; standaard 1)
 *   meal_share=1                 partage les repas (coupe par defaut)
 *   partner_hud_ingame=0         de partner niet in het spel tonen (pauzemenu, minimap, levensbalk ; standaard 1)
 *   password=texte               mot de passe de la session, le meme que relay.py --password
 *                                (63 caracteres au plus, sans espace)
 * Sans fichier : 127.0.0.1:47800.
 *
 * Liste blanche des drapeaux : content:/botw-coop/sync-flags.bin, generee a l'installation
 * depuis la RomFS de l'utilisateur (tools/build_sync_flags.py). Groupes : 1 progression
 * (sanctuaires, tours, Creatures, Koroks), 2 objets de carte (ramasses, coffres, ennemis tues),
 * 3 portes logiques LinkTag (non actif par defaut). Sans ce fichier, aucun drapeau n'est partage.
 */
namespace coop::config {

    /* Partage de la position des ennemis (NOTES 5.25) : non essaye en combat reel, d'ou l'interrupteur. */
    inline bool g_EnemyPos = true;
    /* Vijand die alleen boos is op de partner : zijn kopie hier raakt en beschiet onze Link niet (enemy_life.cpp). */
    inline bool g_PartnerEnemySafe = true;
    /* NOTES 6.23 : position des objets mobiles des sanctuaires et Creatures divines (DgnObj_/FldObj_ a corps dynamique),
       par le meme partage que les ennemis (puzzle_pos=0 pour le couper). */
    inline bool g_PuzzlePos = true;
    /* NOTES 6.24 : departs de feu partages (projectiles de feu -> champ de feu chez l'autre ; fire=0 pour le couper). */
    inline bool g_FireSync = true;
    /* Zelfgelegde kampvuren gedeeld (campfire.hpp ; fires_placed=1 zet het aan). Nog niet in het spel gezien : uit. */
    inline bool g_PlacedFireSync = false;
    /* NOTES 6.25 : piliers de glace de Cryonis partages (ice=0 pour le couper). */
    inline bool g_IceSync = true;
    inline bool g_RuneShare = true;
    /* NOTES 6.27 : interrupteurs au sol partages (switch=0 pour le couper). */
    inline bool g_SwitchSync = true;
    /* NOTES 6.28 : objets de carte detruits partages (vanish=0 pour le couper). */
    inline bool g_VanishSync = true;
    /* Omgehakte bomen gedeeld (trees.hpp ; trees=0 zet het uit). */
    inline bool g_TreeSync = true;
    /* De boom van de ander valt hier om, met stam en stronk ; tree_fall=0 : hij verdwijnt gewoon. */
    inline bool g_TreeFall = true;
    /* Vlotten gedeeld (enemy_life.cpp, UpdateRaft). Het bijsturen van een vlot met zeil is nog niet in het spel gezien :
       alleen in de testbouw standaard aan, anders raft=1. */
#ifdef COOP_TEST_KIT
    inline bool g_RaftSync = true;
#else
    inline bool g_RaftSync = false;
#endif
    /* NOTES 6.29 : torches d'enigme allumees partagees (torch=0 pour le couper). */
    inline bool g_TorchSync = true;
    /* NOTES 6.31 : labyrinthes gyroscopiques partages (gyro=0 pour le couper). */
    inline bool g_GyroSync = true;
    /* NOTES 6.35 : interrupteurs a IA On/Off partages, cristaux, cibles, minuteries (switch_ai=0 pour le couper). */
    inline bool g_SwitchAiSync = true;
    /* Vijanden zonder kaartnummer gedeeld (night_enemies.hpp). Uit tot de proef in het spel goed is. */
    inline bool g_NightEnemies = false;
    /* Kaartvijand die alleen bij de partner bestaat : kopie bij ons (enemy_presence.hpp). */
    inline bool g_EnemyCopies = true;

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
    inline bool g_Cutscene = true;

    /* Conversations de PNJ (dialogue.cpp) : 0 individuelles (rien n'est annonce), 1 invitation, 2 partagees.
       Premiere etape (1 et 2) : le partenaire voit dans le bandeau a quel PNJ l'autre parle ; aucun evenement
       natif n'est rejoue chez lui. dialogue=<0|1|2> dans botw-coop.txt, ecrit par le lanceur. */
    inline unsigned g_Dialogue = 2;

    /* Inclinaison des Creatures divines partagee (beast_rotate.cpp, NOTES 5.84). beast_rotate=0 la coupe. */
    inline bool g_BeastRotate = true;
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
    /* Link du partenaire retire pendant un evenement du jeu local (dialogue, cinematique, coffre) et
       quand les deux Link se chevauchent, puis recree (remote_actor.cpp). partner_hide=0 le garde. */
    inline bool g_PartnerHide = true;
    inline int g_CutsceneRangeM = 50;
    /* Partenaire trop loin pour une cinematique : il rejoint le joueur (teleportation ou voyage) puis la voit. */
    inline bool g_CutsceneTeleport = true;
    /* Creatures divines : bandeau quand le partenaire y entre ; maintien du stick gauche = y entrer aussi
       (warp.cpp). beast_invite=0 coupe le bandeau (le maintien du stick reste possible). */
    inline bool g_BeastInvite = true;

    /* Recompenses pour les deux (embleme du triomphe, competence du Prodige) quand la progression
       du partenaire arrive ; rewards=0 les coupe. */
    inline bool g_ShareRewards = true;

    /* Sauvetage par le partenaire (revive.cpp, NOTES 5.37) : a la mort, si ni fee ni Grace de Mipha
       ne sauvent Link et que le partenaire est connecte et vivant, ou qu'il soit, Link repart avec 3 cœurs. Le sauveur
       attend ensuite 120 s (compte par le relais ; g_ReviveDelayS seulement avec un relais plus ancien). */
    inline bool g_Revive = true;

    /* Repas partages (status.cpp, NOTES 5.39) : un repas mange par l'un soigne aussi l'autre. Standaard uit (meal_share=1 zet het aan). */
    inline bool g_Meal = false;
    /* extra_messages=1 : ook meldingen over wat de partner doet (liet vallen, pakte op, praat met, filmpje) in beeld.
       Standaard uit : dan alleen in het logboek (notify::TagExtra). */
    inline bool g_ExtraMessages = false;
    /* Partenaire montre sur la carte par un tampon (map_marker.hpp). */
    inline bool g_Map = true;
    /* minimap_edge= : afstand (m) waarop de partner als punt aan de rand van de minimap blijft staan. */
    inline int g_MinimapEdgeM = 152; /* punt op de rand van de minimap (gemeten 21-12-2026 : midden 5 px binnen de rand ; vanaf ~158 m tekent het spel de stempel niet meer) */
    /* starter_kit=1 : startpakket eenmalig per save (gear.cpp). Standaard uit. */
    inline bool g_StarterKit = false;
    /* share_map=0 : ne pas partager tampons et punaises de la carte (map_share.hpp). */
    inline bool g_MapShare = true;
    /* share_armor=0 : kleding die de een krijgt, niet ook aan de ander geven (item_share.hpp). Standaard aan. */
    inline bool g_ShareArmor = true;
    /* Unieke sleutelvoorwerpen voor allebei (item_share_rules.hpp). */
    inline bool g_ShareKeyItems = true;
    /* tp_consent=0 : linker stick lang ingedrukt teleporteert meteen, zonder de ander te vragen (tpa.hpp). Standaard 1. */
    inline bool g_TpConsent = true;
    /* Partner op 250 tot 1100 m -> een sprong recht naar hem toe, met Link vastgehouden tot de grond geladen is
       (warp.cpp). Nog niet gemeten in het spel ; far_jump=0 zet hem uit. */
    inline bool g_FarJump = true;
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
    inline int g_ReviveDelayS = 120;

    /* Groupes de drapeaux actifs (bit n = groupe n). Par defaut 1 et 2. */
    inline std::uint32_t g_ShareGroups = (1u << 1) | (1u << 2) | (1u << 5) | (1u << 6) | (1u << 8) | (1u << 10); /* 5 : queststappen ; 6 : Koroks ; 8 : enigmes des Creatures divines ; 10 : komt vanzelf terug */

    /* Nombre d'entrees de la liste blanche lues (0 : fichier absent ou invalide). */
    inline int g_SyncFlagCount = 0;

    /* Groupe d'un drapeau dans la liste blanche (0 : absent). Recherche par dichotomie. */
    int SyncFlagGroup(std::uint32_t hash);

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
