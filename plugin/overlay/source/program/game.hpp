#pragma once

#include <cstddef>
#include <cstdint>

#include "sky_rules.hpp"

/*
 * Acces aux donnees du jeu. Tout ce qui depend d'une adresse propre a une
 * version de BOTW passe par ici, et n'est actif que si le build ID du module
 * main correspond a une version dont les adresses ont ete verifiees.
 */
namespace coop::game {

    /* Lit le build ID de main, le journalise, et decide si la version est connue. */
    void Init();

    /*
     * A appeler au debut de chaque image (fil du jeu) : renouvelle periodiquement le
     * cache des plages memoire lisibles utilise par les lectures protegees.
     */
    void OnFrameStart();

    /* Meting van OnFrameStart in dit beeld, voor de regel "perf (piek)" : op 22-12-2026 stond het spel in een co-op
       sessie soms 50 tot 240 ms stil in dit deel, zonder dat het logboek zei waarin. Alleen de speldraad. */
    struct FrameStartCost {
        std::uint32_t m_WalkUs = 0;   /* de acteurlijst van het spel doorlopen */
        std::uint32_t m_Queries = 0;  /* vragen aan het systeem of geheugen leesbaar is */
        int m_Actors = 0;
        bool m_Flushed = false;       /* leescache in dit beeld geleegd */
    };
    const FrameStartCost& LastFrameStartCost();

    /* true si [addr, addr+size) est mappe en lecture (avec cache, voir game.cpp). */
    bool CanReadMemory(std::uintptr_t addr, std::size_t size);
    /* Hetzelfde, en welk leesbaar gebied (start tot end) eromheen ligt : voor een lus over veel adressen vlak bij elkaar. Alleen
       binnen die lus te gebruiken. */
    bool ReadableRange(std::uintptr_t addr, std::size_t size, std::uintptr_t& start, std::uintptr_t& end);

    /* Nombre de lectures refusees parce que l'adresse n'etait pas mappee en lecture. */
    std::uint64_t RefusedReads();

    /* Nombre total d'appels a svcQueryMemory faits par les lectures protegees (mesure). */
    std::uint64_t MemoryQueries();

    /* true si le build ID correspond a une version dont on connait les adresses. */
    bool IsSupported();

    struct PlayerState {
        std::uintptr_t m_PlayerInfo = 0;  /* uking::act::PlayerInfo* (0 si pas encore cree) */
        std::uintptr_t m_PlayerActor = 0; /* PlayerInfo::mPlayerActor (0 hors jeu) */
        float m_Pos[3] = { 0, 0, 0 };     /* PlayerInfo::mPlayerPos */
    };

    /* false si la version n'est pas supportee ou si PlayerInfo n'existe pas encore. */
    bool ReadPlayer(PlayerState& out);

    /*
     * « Monde pret » : le joueur est en jeu et son acteur est actif dans la liste des
     * acteurs depuis ~1 s. Faux a l'ecran-titre et pendant tout chargement (y compris
     * apres un Game Over). Calcule par le fil du jeu, lisible de tout fil.
     */
    bool IsWorldReady();
    /* Is er een Link ? Niet op het titelscherm, en niet tijdens het laden. Elke draad. */
    bool HasPlayer();

    /* Waarom het spel stilstaat, een bit per reden (main+0x1e1611c) ; 0 als het loopt. 1 en 2 : menuschermen ;
       9 : de grond om Link is nog niet geladen (main+0xc43cbc vraagt dat aan main+0x10b7a40). Speldraad. */
    constexpr std::uint32_t PauseMenu = (1u << 1) | (1u << 2);
    constexpr std::uint32_t PauseGroundLoading = 1u << 9;
    constexpr std::uint32_t PauseHostWait = 1u << 0; /* reden 0 : het spel gebruikt hem zelf niet, wij wel (host_wait.cpp) */
    std::uint32_t PauseReasons();
    /* Het spel stilzetten (reden 0) of weer laten lopen, langs zijn eigen weg : vijanden, tijd en Link staan stil zoals in het
       menu. false : nu niet (laadscherm), later opnieuw vragen. Het spel voert het in zijn volgende beeld uit. */
    bool RequestPause(bool on);

    /* Automatische opslag langs de weg van het spel zelf (SaveSystem) : zijn eigen controles (verboden plek, filmpje, geen
       hartjes, optie uit), zijn eigen keuze van het opslagpunt. false : het spel mag nu niet. Speldraad. */
    /* soon : ook als het spel na het laden nog wacht met automatisch opslaan (AutoSaveInterval). Alleen voor een minigame. */
    bool RequestAutoSave(bool soon = false);
    bool IsSaveBlocked();   /* het spel staat opslaan hier of nu niet toe (verhaal, gebied, camera) */
    /* Wat het opslaan nu doet. m_Active : een verzoek loopt (ook het schermafdrukje) ; m_Writing : er gaan bestanden naar schijf. */
    struct SaveActivity { bool m_Active, m_Writing; };
    SaveActivity ReadSaveActivity();
    /* Staat de kopie waaruit het spel opslaat nog vast van de vorige opslag ? Dan zou elke latere opslag oude inhoud
       schrijven. Hoort altijd false te zijn zodra m_Active false is. Alleen lezen, voor het logboek. */
    bool SaveSnapshotStuck();
    /* Het spel laadt punt `slot`, met laadscherm, zoals Laden in het menu. Doet niets als er al een kaartwissel loopt : kijk aan
       saves::ReadEvents of het gelezen wordt. Speldraad. */
    bool RequestLoad(int slot);
    /*
     * Maximum harten (kwarten) en stamina (1000 : een wiel). m_Hearts en m_Stamina : de vlaggen, die gaan de save in. m_Used* : de
     * kopie waar het spel mee speelt (daar zet een minigame geleende waarden) ; na het laden vult het spel die uit de vlaggen.
     */
    struct Maxima {
        int m_Hearts = 0, m_Stamina = 0, m_UsedHearts = 0, m_UsedStamina = 0;
        constexpr bool Settled() const { return m_Hearts == m_UsedHearts && m_Stamina == m_UsedStamina; }
    };
    bool ReadPlayerMaxima(Maxima& out);
    /* Laat het spel de wereld rond `pos` laden in plaats van rond de camera. Elk beeld herhalen : na 8 beelden zonder
       herhaling volgt de lader vanzelf weer de camera. Speldraad ; false als het nu niet kan. */
    bool SteerWorldLoader(const float pos[3]);
    /* De gewone bodem (terreintegels) rond `pos` is geladen en staat in de natuurkunde. Speldraad. */
    bool IsTerrainReady(const float pos[3]);

    /* Scene chargee (MainField ou type/nom), lisible de tout fil. False et chaine
       vide si le monde n'est pas pret ou si la scene n'est pas encore stable. */
    bool ReadStageKey(char (&out)[64]);

    struct LoadedStage {
        char m_Key[64] = {};
        std::uint64_t m_Revision = 0; /* 0 hors jeu, change aussi au rechargement de la meme carte */
    };
    LoadedStage ReadLoadedStage();

    /* Matrice du joueur et scene, publiees ensemble le meme tour du fil du jeu. */
    /* atMs : klok van het beeld waarin deze stand gold. */
    bool ReadStagePose(float (&mtx)[12], LoadedStage& stage, std::uint32_t* atMs = nullptr);

    /* ---- Monde : heure, jours, meteo ---- */

    struct WorldState {
        std::uintptr_t m_WorldMgr = 0;   /* ksys::world::Manager* */
        std::uintptr_t m_TimeMgr = 0;    /* ksys::world::TimeMgr* (mMgrs[0]) */
        int   m_NumMgrs = 0;             /* taille de Manager::mMgrs, pour controle */
        float m_Time = 0;                /* TimeMgr::mTime : 0..360, 15 par heure */
        float m_TimeStep = 0;            /* TimeMgr::mTimeStep : avance par image */
        float m_BloodMoonTimer = 0;      /* TimeMgr::mBloodMoonTimer */
        int   m_NumberOfDays = 0;        /* TimeMgr::mNumberOfDays */
        int   m_Weather = -1;            /* WeatherMgr::mWeather (octet) */
        int   m_Climate = -1;            /* Manager+0x780 : climat courant (-1 si illisible) */
    };

    /* false si la version n'est pas supportee ou si le gestionnaire du monde n'existe pas. */
    bool ReadWorld(WorldState& out);

    /* Kijkrichting van de camera over de grond (x, z ; lengte 1). false : niet leesbaar. Speldraad. */
    bool ReadCameraHeading(float& x, float& z);

    /*
     * Demande au jeu de regler l'heure : ecrit TimeMgr::mNewTime, que le jeu
     * applique lui-meme a l'image suivante (worldTimeMgr.cpp, calc). 0 <= time < 360.
     */
    bool RequestWorldTime(float time);

    /* Weertabel van het spel (sky_sync.hpp). */
    struct SkyState {
        coop::sky_rules::Table m_Table;       /* voor dag m_Table.m_Day */
        int  m_WeekDay = -1;                  /* dag % 7 waarvoor het spel de tabel het laatst opschoof */
        bool m_OpenWorld = false;             /* buiten : geen schrijn of ander binnengebied */
    };
    bool ReadSky(const WorldState& world, SkyState& out);
    /* Zet de tabel en laat het spel hem in zijn vlaggen (climateWeather, 2 en 3) bewaren. */
    void WriteSky(const WorldState& world, const coop::sky_rules::Table& table);
    /* Regen bij zonneschijn aan of uit ; het spel past het alleen toe in klimaten die het kennen. */
    void SetSunShower(const WorldState& world, bool on);
    /* Vocht in de lucht (mist in sneeuw en woestijn) op nul, elk beeld herhalen. Geeft wat het was, -1 : niet gevonden. */
    float ClearHaze(const WorldState& world);

    /* Demande de meteo en cours dans ksys::world::Manager (mWeatherType, mWeatherTypeTimer, mWeatherSetForDemo). */
    bool ReadWeatherRequest(int& type, int& timer, int& forDemo);
    /* Demande une meteo (0 Bluesky ... 8 BlueskyRain), a renouveler : le jeu l'oublie en 4 images. */
    bool RequestWeather(int type);
    /* Laat ons verzoek meteen vallen. */
    void DropWeatherRequest();

    /*
     * OUTIL DE TEST UNIQUEMENT : force TimeMgr::mPlayedDemo103Or997 a vrai en
     * memoire, pour que l'heure s'ecoule avant la sortie du sanctuaire de depart
     * (sinon le jeu la remet a 5 h 15 a chaque image). Ne touche pas aux flags de
     * sauvegarde. Jamais dans un build destine a jouer.
     */
    bool DebugUnfreezeTime();

    /* ---- Acteurs ---- */

    /*
     * Poignee de creation d'acteur : meme disposition que ksys::act::BaseProcHandle
     * (decomp 1.5.0, actBaseProcHandle.h) : pointeur vers l'unite + drapeau d'echec.
     * Doit rester en memoire statique tant que l'acteur existe.
     */
    struct ActorHandle {
        std::uintptr_t m_Unit   = 0;
        bool           m_Failed = false;
    };
    static_assert(sizeof(ActorHandle) == 0x10);

    /*
     * Demande au jeu de creer un acteur (asynchrone), a la position donnee.
     * A appeler depuis le fil principal du jeu. false si refuse ou non supporte.
     */
    /* first : voor alles wat het spel zelf om Link heen bijlaadt. Het spel heeft drie rijen (main+0x1405bc4 : de hoogste eerst). De wereld en wij
       staan in rij 1, en daar kiest hij (main+0x15367ec) altijd het dichtste kaartobject ; iets zonder kaartobject, zoals van ons, komt pas als er
       niets anders meer wacht. Rijdt Link hard, dan is dat nooit (26-12-2026 : 45 s niets, en hij viel door de baan). Rij 2 gaat voor, op volgorde
       van vragen ; het spel gebruikt hem zelf op 50 plekken. Alleen voor wat er echt op tijd moet zijn. */
    bool RequestCreateActor(const char* name, const float pos[3], ActorHandle& handle, bool first = false);

    /* Wapens die een vijand bij het maken meekreeg : EquipItem1..4 en ArrowName. "None" = niets opgegeven. */
    struct EnemyGear {
        static constexpr int Items = 5, Arrow = 4, Length = 24;
        bool m_Known = false; /* gelezen of gemeld ; onwaar = weten we niet */
        char m_Items[Items][Length] = { "None", "None", "None", "None", "None" };
    };
    /* Alleen voor een Enemy_* die al draait (GetActorState 1). false : nog niet te lezen. Spelthread. */
    bool ReadEnemyGear(std::uintptr_t actor, EnemyGear& out);
    /* Zelfde aanvraag, met die wapens erbij. */
    bool RequestCreateEnemy(const char* name, const float pos[3], const EnemyGear& gear, ActorHandle& handle);

    /*
     * Meme demande, sans poignee. Avec une poignee, le jeu laisse l'acteur endormi
     * apres son initialisation (decomp actBaseProc.cpp, finalizeInit_ : sleep si
     * mProcUnit, sinon wakeUp) ; sans poignee il est reveille, donc anime et dessine.
     * L'acteur se retrouve ensuite avec FindActor().
     */
    bool RequestCreateActorAwake(const char* name, const float pos[3]);

    /*
     * Cherche dans la liste d'ActorCreator un acteur de ce nom a moins de `radius`
     * metres de `pos`, different de `exclude`. 0 si aucun.
     */
    std::uintptr_t FindActor(const char* name, const float pos[3], float radius, std::uintptr_t exclude = 0);
    /* Acteur le plus proche de pos dont le nom commence par prefix (outils d'essai), 0 si aucun. */
    std::uintptr_t FindActorByPrefix(const char* prefix, const float pos[3], float radius);

    /* Un acteur de la liste d'ActorCreator, tel que vu par ForEachListedActor. */
    struct ActorInfo {
        std::uintptr_t m_Actor;
        std::uint32_t  m_HashId;   /* Actor::mHashId : identifiant d'objet de carte, 0 si cree en jeu */
        const char*    m_Name;     /* BaseProc::mName */
        float          m_Pos[3];
    };

    /* Parcourt la liste d'ActorCreator (fil du jeu). Le rappel renvoie true pour arreter. */
    void ForEachListedActor(bool (*fn)(const ActorInfo& info, void* user), void* user);

    /*
     * Hetzelfde, maar alleen voor de namen die wanted doorlaat. Dat antwoord wordt per acteur onthouden (actor_table.hpp), dus de
     * rest kost bijna niets : gebruik dit voor alles wat vaak terugkomt. wanted kijkt alleen naar de naam en geeft altijd
     * hetzelfde antwoord ; hij mag ruimer zijn dan wat fn zoekt, nooit krapper.
     */
    void ForEachNamedActor(bool (*wanted)(const char* name), bool (*fn)(const ActorInfo& info, void* user), void* user);
    bool IsEnemyName(const char* name); /* begint met Enemy_ */

    /*
     * Indice (dans la table des drapeaux booleens du jeu) du drapeau de reapparition de l'objet de carte
     * de l'acteur, celui que le jeu met a 1 quand l'ennemi est vaincu ou l'objet pris : c'est le vrai
     * drapeau, quel que soit le nom actuel de l'acteur (rang monte). Negatif : pas d'objet de carte (-1),
     * objet incoherent (-2, mHashId different), pas de drapeau (-3). Fil du jeu.
     */
    int GetActorRevivalFlagIndex(std::uintptr_t actor);

    /*
     * Demande au jeu de detruire un acteur (BaseProc::deleteLater, raison 0).
     * false si la version n'est pas supportee ou si le jeu refuse (deja en destruction).
     */
    bool DeleteActor(std::uintptr_t actor);

    /*
     * Een kaartacteur opnieuw laten maken, precies zoals het spel dat doet bij weglopen en terugkomen : deleteLater en daarna
     * bit 0x200 van zijn kaartobject (main+0x10964cc en main+0x1522fe0). Met dat bit zet unlinkProc (main+0x10a72b8) het
     * kaartobject helemaal terug, dus het spel maakt de acteur weer en die leest zijn vlag opnieuw. Zonder dat bit (gewone
     * DeleteActor) blijft hij weg tot de zone opnieuw geladen wordt. false : geen kaartobject of het spel weigert. Speldraad.
     */
    bool ReloadMapActor(std::uintptr_t actor);

    /*
     * Een slapende kaartacteur (toestand 0 : het spel tekent alleen zijn vervanger, bomen tot vlak bij de speler) wakker laten
     * worden, hoe ver hij ook staat. Bit 7 van +0x524 slaat in het spel zelf alleen de afstandsregel over (main+0x15322f8) ; de
     * rest van canWakeUp_ (main+0x1532b00 : natuurkunde, gekoppelde objecten) blijft gelden. Een paar beelden later is hij
     * toestand 1. false : slaapt niet, of geen kaartobject. Speldraad.
     */
    bool WakeMapActor(std::uintptr_t actor);

    /*
     * Een kaartacteur tot zo'n 250 m houden en tekenen. Zonder dit ruimt het spel een verre, net gewekte boom na ~1,5 s weer op
     * (main+0x15275a8 : met bit 7 van +0x524 geldt de kleine afstand +0x428), nog voor zijn stronk er is. Speldraad.
     */
    void KeepMapActor(std::uintptr_t actor);

    /*
     * Een verre acteur blijven berekenen. Het LOD-beheer pauzeert wie te ver weg of buiten beeld is (main+0x10bd8f0) ; een boom
     * kijkt dan niet meer of hij om moet (main+0x151fe54 slaat alles over). Zelf haalt het spel een vallende boom ook uit de
     * pauze (main+0x950db4), maar pas als de val begonnen is. Geldt zolang de acteur bestaat. false : geen LOD-stand. Speldraad.
     */
    bool KeepCalculating(std::uintptr_t actor, bool* mayPause = nullptr); /* mayPause : wordt waar als pauzeren eerst mocht */
    /* Terugdraaien : het LOD-beheer mag hem weer pauzeren. Alleen als dat eerst ook mocht. */
    void AllowPause(std::uintptr_t actor);

    /*
     * DeleteActor, en ook de vervanger weg die het spel voor een slapend kaartobject tekent, met zijn botsing : zo doet het spel
     * het zelf als een boom zonder wakkere acteur omgaat (main+0x1492760). Speldraad.
     */
    bool RemoveMapActor(std::uintptr_t actor);

    /* true si ce pointeur figure encore dans la liste d'ActorCreator (acteur vivant). */
    bool IsActorListed(std::uintptr_t actor);

    /* Nombre d'acteurs de la liste d'ActorCreator (mesure). */
    int ListedActorCount();
    /* Onwaar : de lijst van dit beeld brak af op een onleesbare acteur. "Staat er niet in" zegt dan niets. */
    bool ActorListComplete();

    /* BaseProc::mState (0 Init, 1 Calc, 2 Sleep, 3 Delete), -1 si inconnu. */
    int GetActorState(std::uintptr_t actor);
    /* BaseProc::mId, een volgnummer per acteur ; 0 = onbekend. */
    std::uint32_t GetActorId(std::uintptr_t actor);
    /* Volgnummer van het paard waar het spel de speler het laatst op zag, ook als het dat net uit de save terugzette ; 0 = geen. */
    std::uint32_t LastRiddenHorseId();
    /* Nog steeds dezelfde acteur : na het opruimen kan er op dit adres een ander staan. Fil du jeu. */
    inline bool IsSameActor(std::uintptr_t actor, std::uint32_t id) {
        return IsActorListed(actor) && GetActorId(actor) == id;
    }

    /* Acteur associe a la poignee une fois sa creation terminee, sinon 0. */
    std::uintptr_t GetReadyActor(const ActorHandle& handle);

    /* Etat de l'unite de creation (ksys::act::BaseProcUnit::Status), -1 si pas d'unite. */
    int GetHandleStatus(const ActorHandle& handle);

    /*
     * Acteur cree avec une poignee et pret (etat 2) : le jeu le detache de la poignee et le
     * reveille (BaseProcHandle::releaseAndWakeProc). Renvoie l'acteur, 0 si pas pret. Ensuite la
     * poignee est vide (m_Unit = 0) et l'acteur vit comme un acteur cree sans poignee. Fil du jeu.
     */
    std::uintptr_t ReleaseAndWakeActor(ActorHandle& handle);

    /* Prépare la matrice native du pilier avant que son IA démarre. Fil du jeu. */
    std::uintptr_t ReleaseAndWakeIceBlock(ActorHandle& handle, const float mtx[12]);

    /* Annule une creation ou retire son acteur encore associe a la poignee. Fil du jeu. */
    void CancelActorRequest(ActorHandle& handle);

    /* Lecture / ecriture de la translation de la matrice d'un acteur (Actor::mMtx). */
    void GetActorPos(std::uintptr_t actor, float out[3]);
    void SetActorPos(std::uintptr_t actor, const float pos[3]);

    /* Matrice complete (sead::Matrix34f : 3 lignes de 4 floats, rotation + translation). */
    void GetActorMtx(std::uintptr_t actor, float out[12]);

    /* Staat er grond, een muur, een rots of een boom tussen deze twee punten ? Dezelfde straal die de AI van Link zelf gebruikt. Speldraad. */
    bool WallBetween(const float from[3], const float to[3]);
    void SetActorMtx(std::uintptr_t actor, const float mtx[12]);

    /*
     * Place le corps physique principal de l'acteur (teleportation par le moteur
     * physique du jeu). 0 si fait, negatif si l'acteur n'a pas de corps exploitable
     * (-1 pas de corps, -2 pas d'accesseur, -3/-4/-5 controle de coherence echoue).
     */
    int SetActorBodyTransform(std::uintptr_t actor, const float mtx[12]);
    /* Snelheid van het hoofdlichaam (m/s) en geen draaisnelheid : zo duwt een voorwerp dat we elk beeld verplaatsen gewoon
       tegen wat het raakt. false zonder bruikbaar lichaam. */
    bool SetActorBodyVelocity(std::uintptr_t actor, const float velocity[3]);
    /* Premier corps dynamique de l'acteur autre que le principal (ex. le bouton d'un interrupteur), 0 sinon (NOTES 6.27). */
    std::uintptr_t FindActorDynamicBody(std::uintptr_t actor);
    /* Corps physiques de l'acteur avec leur nom Havok (ex. WeakPoint00 de la Bete du Fleau ; nom vide s'il ne se lit
       pas). fn(corps, nom, user) ; arret si fn renvoie true. Renvoie le nombre de corps vus. Fil du jeu. */
    int ForEachActorBody(std::uintptr_t actor, bool (*fn)(std::uintptr_t body, const char* name, void* user), void* user);
    /* Mot de drapeaux d'un ksys::phys::RigidBody (mFlags, +0x68 d'apres physRigidBody.h), -1 s'il ne se lit pas. */
    std::int64_t GetBodyFlags(std::uintptr_t body);
    /* Etat du SwitchStep dans l'IA du jeu : 1 enfonce, 0 relache, -1 si l'IA n'est pas disponible. */
    int GetSwitchStepPressed(std::uintptr_t actor);
    /* Matrice monde d'un corps / placement d'un corps (MotionAccessor). false si le corps n'est pas valide. Fil du jeu. */
    bool GetBodyTransform(std::uintptr_t body, float out[12]);
    /* Position monde d'un corps par le chemin du jeu (RigidBody::getPosition). Fil du jeu. */
    bool GetBodyPosition(std::uintptr_t body, float out[3]);
    bool SetBodyTransform(std::uintptr_t body, const float mtx[12]);
    /* Type de mouvement du corps principal : 0 Dynamic, 1 Fixed, 2 Keyframed, 3 Unknown ; -1 sans corps (NOTES 6.23). */
    int GetActorMotionType(std::uintptr_t actor);
    struct BodyState {
        int m_Motion = -1;     /* als GetActorMotionType */
        bool m_Awake = false;  /* Havok rekent er nu aan */
        bool m_Fixed = false;  /* vastgezet door Stasis (of een andere pauze) */
    };
    BodyState ReadActorBody(std::uintptr_t actor);
    /* Wakker maken zoals de eigen Magnesis bij loslaten, alleen als het lichaam dynamisch is : een voorwerp dat stilhing
       slaapt, en valt anders niet. false als er niets te wekken was. Speldraad. */
    bool WakeActorBody(std::uintptr_t actor);
    /* Het einde van Stasis voor de natuurkunde : alle lichamen van de acteur weer los (en wakker). Speldraad. */
    bool ReleaseActorBodies(std::uintptr_t actor);
    /* Fait exploser une bombe de la tablette (RemoteBomb::changeToExplodeChild, main 1.9.0). 0 si fait. Fil du jeu. */
    int ExplodeRemoteBomb(std::uintptr_t actor);
    /* Demande l'explosion comme la tablette (octet de detonation de l'IA, NOTES 6.22) : le jeu allume la forme chimique,
       la bombe explose avec sa sphere. 0 si fait. Fil du jeu. */
    int DetonateRemoteBomb(std::uintptr_t actor);
    /* Torche d'enigme (IA SwitchTorch, NOTES 6.29) : 1 allumee, 0 eteinte, <0 inconnu (pas l'IA attendue). Fil du jeu.
       *childIdx (si non nul) recoit l'index de l'action courante de l'IA SwitchTorch (outil d'essai). */
    int GetSwitchTorchLit(std::uintptr_t actor, int* childIdx = nullptr);
    /* Interrupteur a IA On/Off (cristal SwitchHit, cible, minuterie... NOTES 6.35) : 1 actif, 0 inactif, <0 inconnu.
       *outAi recoit l'IA qui porte les actions On et Off, *onIdx / *offIdx leurs index d'enfant. Fil du jeu. */
    int GetOnOffSwitch(std::uintptr_t actor, std::uintptr_t* outAi, int* onIdx, int* offIdx);
    /* Passe cette IA a son enfant idx (action On ou Off verifiee), comme le jeu (Ai::changeChild). Fil du jeu. */
    bool SetOnOffSwitch(std::uintptr_t ai, int idx);
    /* Tijdschakelaar (SwitchTimeLimited) : staat er hier iets op (1), niets (0), of is het er geen (-1) ? Hold zet hem aan en
       zijn tijd op nul. Fil du jeu. */
    int ReadTimedSwitchInput(std::uintptr_t actor, std::uintptr_t ai);
    bool HoldTimedSwitch(std::uintptr_t actor, std::uintptr_t ai, int onIdx);
    /* Allumage ou extinction de la forme chimique d'une torche d'enigme, sur le fil du jeu. */
    bool SetSwitchTorchFire(std::uintptr_t actor, bool lit);
    std::uintptr_t GetActorChemical(std::uintptr_t actor); /* chemische vorm, 0 : geen */
    /* Dooft hout en houdt het onbrandbaar tot AllowBurn. false : geen vorm. Alleen actieve acteurs. Fil du jeu. */
    bool DampWood(std::uintptr_t actor);
    bool AllowBurn(std::uintptr_t actor);
    /* Een BombArrow_A : 1 ontploft, 2 te nat om te ontploffen, 0 kan nog ontploffen, <0 onleesbaar (arrow_rules::BombLook).
       Alleen voor een acteur die nog leeft. Fil du jeu. */
    int GetBombArrowLook(std::uintptr_t actor);
    /* Voor het log : toestand nu * 100 + gevraagde toestand * 10 + onbrandbaar (2 = brandt), <0 geen vorm of onleesbaar. */
    int GetFireDetail(std::uintptr_t actor);
    /* Brandt de chemische vorm van deze acteur (houtvuur, vuurstandaard) : 1 ja, 0 nee, <0 geen vorm of onleesbaar.
       Alleen voor een actieve acteur (GetActorState 1). Fil du jeu. */
    int GetActorBurning(std::uintptr_t actor);
    /* Zelfde, met de kleur : 0 uit, 1 brandt, 2 brandt met blauw vuur, <0 geen vorm of onleesbaar. */
    int GetActorFire(std::uintptr_t actor);
    /* Steekt een voorwerp van hout aan dat Link vasthoudt, met de functie waarmee het spel een brandend wapen zelf weer
       aansteekt. Blauw vuur maakt gewoon vuur blauw, andersom niet (zoals main+0x10f0dc4). 1 : gevraagd, 0 : dit vat geen
       vlam of brandt al zo, <0 onleesbaar. Alleen actieve acteurs. Fil du jeu. */
    int IgniteWood(std::uintptr_t actor, bool blue);
    /* Staat Link op een vlot ? Bit 1 van Player+0xc99, de waarde die het spel zelf voor "isOnRaft" gebruikt
       (main+0xcc25e8). 1 ja, 0 nee, <0 onleesbaar. Fil du jeu. */
    int IsPlayerOnRaft(std::uintptr_t player);
    /* Labyrinthe gyroscopique (acteur DungeonRotateTagGyro, NOTES 6.31) : action DungeonRotateGyro de l'acteur, 0 si
       introuvable ; *active = l'action est l'enfant courant (le joueur local tient le terminal). Fil du jeu. */
    std::uintptr_t FindGyroAction(std::uintptr_t actor, bool* active);
    /* Rotation courante du plateau (9 floats, lignes, action+0x74). */
    bool GetGyroRotation(std::uintptr_t action, float out[9]);
    /* Impose une rotation au plateau comme le fait DungeonRotateGyro::calc_ (setExtraTransform du groupe physique de
       l'acteur), et la range dans l'action. false si refuse. Fil du jeu. */
    bool ApplyGyroRotation(std::uintptr_t actor, std::uintptr_t action, const float rot[9]);
#ifdef COOP_TEST_REMOVE_EQUIPPED
    void DebugRemoveEquippedWeapon();
#endif
    /* Bommen (acteurs RemoteBomb*) die niet door een treffer van buiten mogen ontploffen ; de rune van de eigenaar en
       DetonateRemoteBomb werken nog wel. Vervangt de vorige lijst, 0 = leeg. Spelthread, elk beeld. */
    constexpr int ShieldedBombs = 8;
    void SetShieldedBombs(const std::uintptr_t (&actors)[ShieldedBombs]);
    /* Aantal beelden waarin een treffer op de bom van plaats i is tegengehouden (voor het logboek). */
    std::uint32_t ShieldedBombHits(int i);
    /* Vrai si la bombe de la tablette a commence son explosion (acteur+0x518, bit 0x20). */
    bool IsRemoteBombExploding(std::uintptr_t actor);
    /* Mot entier a acteur+0x518 (0xffffffff si illisible) : journal d'essai de la reutilisation des bombes. */
    std::uint32_t RemoteBombFlags(std::uintptr_t actor);

    /* Place un acteur a controleur de personnage (PNJ). 0 si fait, negatif sinon. */
    /* Renvoie le nombre de corps physiques du controleur deplaces (0 = aucun trouve). */
    /* Ecrit TimeMgr::mBloodMoonTimer (+0xc8). Seul, sans effet quand le jeu est en pause
       (essai k8) ; a utiliser avec l'ecriture du drapeau WM_BloodyMoonTimer. Fil du jeu. */
    bool SetBloodMoonTimerField(float value);

    /* Wat het spel zelf over de bloedmaan bijhoudt (moon_sync.cpp). Spelthread. */
    struct MoonState {
        int  m_RedEnd = 0;           /* TimeMgr+0x144 : over zoveel beelden zet het spel de rode dag uit, 0 = niet */
        bool m_ResetOnUnload = false; /* TimeMgr+0x151 : wissen bij het volgende laadscherm */
    };
    bool ReadMoonState(const WorldState& world, MoonState& out);
    bool SetMoonResetOnUnload(bool on);
    /* Is het spel de vlaggen van de bloedmaan nu aan het wissen (een stuk of duizend per beeld) ? */
    bool IsMoonWiping();
    /* Vraag het spel dat te doen, langs zijn eigen weg. */
    bool RequestMoonWipe();

    /* Correction native d'un ennemi suivi. 2 = appel effectue, 0 = ragdoll actif,
       -2 = pas de controleur, autre valeur negative = donnees invalides. Fil du jeu. */
    int SetEnemyCharacterTransform(std::uintptr_t actor, const float mtx[12]);
    int SetActorCharacterPos(std::uintptr_t actor, const float mtx[12], bool log);

    /* Diagnostic : journalise ou la position courante de l'acteur est stockee (acteur et objets pointes). */
    void LogPositionSites(std::uintptr_t actor);

    /* Diagnostic : journalise l'objet Actor::mAttention de l'acteur et les codes d'action qu'il reference. */
    void LogAttention(std::uintptr_t actor);

    /*
     * Coupe les interactions proposees par un acteur (invite « Parler », verrouillage...).
     * Renvoie le nombre d'entrees retirees (0 si deja fait), negatif si l'acteur n'a pas
     * d'objet d'attention ou si sa forme n'est pas celle attendue (rien n'est ecrit).
     */
    int DisableActorAttention(std::uintptr_t actor);

    /* Vie du joueur local en quarts de cœur (et maximum), lifePtr : ou elle est rangee. Fil du jeu. */
    bool GetPlayerLife(int& life, int& maxLife, std::uintptr_t& lifePtr);

    /* Valeur de getLife (case 87) d'un acteur ; pour une arme, sa durabilite. Fil du jeu. */
    bool GetActorLifeValue(std::uintptr_t actor, int& value);
    /* Ecrit cette meme valeur (meme pointeur rendu par getLife). value > 0. Fil du jeu. */
    bool SetActorLifeValue(std::uintptr_t actor, int value);

    /* Laat een boom uit de kaart omvallen door de routine van het spel zelf (zie game.cpp), met stam en stronk. Spelthread,
       alleen voor een actieve acteur. 1 = gevraagd, 0 = viel al, < 0 = kan niet. checkOnly : alleen kijken, niets wijzigen. */
    int FellTree(std::uintptr_t actor, bool checkOnly = false);

    /* Bonus d'une arme (WeaponModifierInfo du jeu) : bits WeaponModifier, valeur. flags = 0 : aucun. */
    struct WeaponBonus {
        std::uint32_t m_Flags = 0;
        std::int32_t  m_Value = 0;
    };

    /* Bonus van een los wapen in de wereld, uit het acteur zelf : wat het spel bij het oppakken aan de tas geeft. Onwaar : geen
       bonus of geen wapen. Fil du jeu. */
    bool GetWeaponActorBonus(std::uintptr_t actor, WeaponBonus& bonus);

    /* Ajoute un objet a l'inventaire du joueur (itemGet ; pour une arme, value = durabilite, bonus
       facultatif). before / after : nombre d'entrees de la liste d'objets avant et apres. Fil du jeu. */
    bool AddInventoryItem(const char* name, int value, int& before, int& after, const WeaponBonus* bonus = nullptr);

    /* Hartcontainers (kwarten) en staminamaximum (1000 = een wiel) direct zetten zoals een Godinnenbeeld doet, en
       leven en stamina vullen. Fil du jeu ; false als PlayerInfo of Link er (nog) niet is. */
    bool SetPlayerVitals(int maxHeartQuarters, float staminaMax);
    /*
     * Minigames : voor iedereen gelijke hartjes en stamina, alleen in het geheugen (PlayerInfo +0xa0, +0xa4 en +0xa8 ; 1.9.0, de
     * functies bij main+0xcc70e4 schrijven die kopie en daarnaast de vlag, wij alleen de kopie). De vlaggen MaxHartValue en StaminaMax
     * blijven dus staan. Toch alleen gebruiken als minigame_guard op Ready staat : bij een Godinnenbeeld telt het spel vanaf de kopie.
     * Drop : de kopieen weer uit de vlaggen, zoals het spel na het laden doet. Speldraad ; false : Link is er niet.
     */
    struct Vitals { int m_Hearts = 0; float m_StaminaMax = 0.0f, m_Stamina = 0.0f; };
    bool ReadVitals(Vitals& out);
    bool SetTemporaryVitals(int maxHeartQuarters, float staminaMax);
    bool DropTemporaryVitals();
#ifdef COOP_REMOTE_PAD
    void TestDie();
    void TestVitals(bool extra);     /* proef : niet vol leven, of juist gele hartjes en gele stamina erbij */
#endif
    bool SetMaxHearts(int quarters); /* alleen de harten, zoals na een hartcontainer ; false als Link er niet is */

    /* Un objet de l'inventaire (PouchItem du jeu). Type : 0 epee, 1 arc, 2 fleche, 3 bouclier,
       4-6 armure, 7 materiau, 8 plat, 9 objet cle. */
    /* Gekookt gerecht of elixer (Item_Cook_*) : wat het spel per stuk bewaart (PouchItem +0x80..0x90 en +0xa0). */
    struct CookData {
        std::int32_t m_Hearts = 0;    /* kwarten */
        std::int32_t m_Seconds = 0;   /* duur van het effect */
        std::int32_t m_Price = 0;
        std::int32_t m_Effect = -1;   /* -1 : geen */
        std::int32_t m_Level = 0;

        bool operator==(const CookData&) const = default;
    };
    constexpr int CookIngredients = 5;

    struct PouchEntry {
        char          m_Name[48] = {};
        int           m_Type = -1;
        int           m_Value = 0;   /* durabilite pour une arme, nombre pour une pile */
        bool          m_Equipped = false;
        WeaponBonus   m_Bonus;
        bool          m_InInventory = true;  /* onwaar : in het open menu opgemaakt of weggelegd, het spel ruimt het nog op */
        CookData      m_Cook;                /* alleen zinvol als IsCooked */
        std::uintptr_t m_Item = 0;           /* PouchItem van het spel ; alleen om te vergelijken of meteen te lezen */
    };

    bool IsCooked(int type, const char* name);
    /* Een PouchItem van het spel lezen (zoals ReadPouch). */
    bool ReadPouchItem(std::uintptr_t item, PouchEntry& out);
    /* Namen van de ingredienten van een gerecht ; leeg als er geen is. */
    void ReadIngredients(std::uintptr_t item, char (&out)[CookIngredients][48]);

    enum class TakeResult { Taken, Missing, Held };
    /* Zoals het menu van het spel een voorwerp gebruikt of weglegt (main+0xd97b84, main+0xd9784c) : aantal verlagen, op 0
       alleen "niet meer in de tas" zetten. Het voorwerp zelf blijft bestaan, want een open menu wijst er nog naar ; het spel
       ruimt het op bij het sluiten. cleanup : geen menu open, meteen opruimen. Held : Link heeft het nu in zijn handen.
       Uitgeruste voorwerpen gaan nooit weg, behalve een deel van de pijlen. Fil du jeu. */
    TakeResult TakePouchItem(const PouchEntry& want, int count, bool cleanup);
    /* De stapel met deze naam in de tas ; onwaar : die is er niet (of de tas is niet te lezen). Fil du jeu. */
    bool FindPouchStack(const char* name, PouchEntry& out);
#ifdef COOP_TEST_KIT
    /* Proef : deze pijl in de tas uitrusten, zoals het snelmenu ; Link legt hem bij de volgende keer spannen op de boog. Fil du jeu. */
    bool EquipArrow(const char* name);
#endif
    /* Een boog, soort pijlen of schild uit de tas omdoen, zoals het snelmenu dat doet (PouchEntry::m_Item). Speldraad, zonder open menu. */
    bool EquipPouchItem(std::uintptr_t item);
    /* Daarna elk beeld, tot het waar geeft : EquipPouchItem vraagt het spel alleen om de boog of het schild te maken, en Link pakt hem pas als
       hem dat gezegd wordt. Het spel doet dat zelf bij het sluiten van een menu. Speldraad. */
    bool FinishEquip();
    /* De gekozen rune van de tablet : 0 ronde bom, 1 vierkante, 2 Magnesis, 3 Stasis, 4 Cryonis, 5 camera, 6 motor, 7 amiibo ; -1 geen. Op -1
       opent het spel het runemenu nooit, ook niet als alle runen er zijn. -2 : niet te lezen. Speldraad. */
    int SelectedRune();
    /* Kies de eerste rune die deze speler heeft (geen amiibo), zoals het snelmenu dat doet. Geeft hem terug, -1 : hij heeft er geen. Speldraad. */
    int SelectFirstRune();
    /* Het spel zelf zou dit nu niet kunnen oppakken (vak vol, stapel boven 999). */
    bool CannotGetItem(const char* name, int count);
    /* Tijdelijke tas (Proef van het Zwaard, Eventide) : het spel gooit die straks weg. */
    bool IsPouchTemporary();
    bool AddCookedItem(const char* name, const CookData& cook, const char (&ingredients)[CookIngredients][48], int& before, int& after);
    /* Waarde (kleur bij kleding) van het laatst toegevoegde voorwerp, als het deze naam heeft. */
    void SetLastAddedValue(const char* name, int value);

    /* Lit l'inventaire (au plus max objets, filtre facultatif par types : bit 1 << type).
       Renvoie le nombre d'objets lus, -1 si l'inventaire est illisible. Fil du jeu. */
    int ReadPouch(PouchEntry* out, int max, std::uint32_t typeMask = 0xffffffffu);

    /* Recopie l'inventaire dans les drapeaux de sauvegarde (PauseMenuDataMgr::saveToGameData), comme le jeu
       apres chaque ajout. A appeler apres avoir modifie un objet de l'inventaire. Fil du jeu. */
    bool SavePouchToGameData();

    /* Retire un exemplaire de l'objet `name` de l'inventaire (PauseMenuDataMgr::removeItem : un de moins pour
       une pile, sinon l'objet). target != 0 (arme) : c'est cet objet-la qui part ; false s'il est equipe ou
       introuvable. before / after : nombre d'entrees de la liste. Fil du jeu. */
    bool RemoveInventoryItem(const char* name, std::uintptr_t target, int& before, int& after, std::uintptr_t* removed = nullptr);

    /* Adresses des armes, arcs et boucliers de l'inventaire portant ce nom (au plus max), -1 si illisible. Fil du jeu. */
    int ListPouchWeapons(const char* name, std::uintptr_t* out, int max);

    /* Une arme, un arc ou un bouclier non equipe de ce nom, de cette durabilite et de ce bonus ; 0 si aucun. Fil du jeu. */
    std::uintptr_t FindPouchWeapon(const char* name, int value, const WeaponBonus& bonus, bool equipped = false);

    /* La seule arme de ce nom absente de `before` (relevee avant un ramassage), 0 si aucune ou plusieurs. */
    std::uintptr_t FindNewPouchWeapon(const char* name, const std::uintptr_t* before, int beforeN);

    /* La seule arme de ce nom absente de `before` (relevee avant un ramassage) recoit cette durabilite
       (value > 0) et ce bonus (si bits != 0). oldValue : sa durabilite avant. false si aucune ou plusieurs. */
    bool PatchPouchWeapon(const char* name, const std::uintptr_t* before, int beforeN, int value, const WeaponBonus& bonus,
                          int& oldValue);

    /* Voyage du jeu (changement de lieu avec chargement) : carte "MainField/A-1", point "StartPos_CDungeon118".
       Le jeu peut l'ignorer pendant les ~20 s qui suivent un chargement. Fil du jeu. */
    bool ChangeStage(const char* map, const char* startPos);

    /* Etat de l'ecran de carte. Peut rester actif quand la simulation a repris. */
    bool IsMapScreenActive();

    /* Een scherm van het spel dat nu opengaat of open is (niet : dat nog op "gaat dicht" staat). Plek in de lijst main+0x1d4e3e8. */
    bool IsScreenOpen(int index);

    /* Kaart echt open : het scherm staat aan en het spel staat stil voor een menu. Na een reis kan het scherm op
       "gaat dicht" blijven staan terwijl de speler gewoon speelt. */
    bool IsMapScreenOpen();

    /* Actualise une tour (1 a 15) dans le gestionnaire de carte apres sa mise a jour GameData. */
    void RevealMapTower(int number);

    /* ---- Carte : tampons (marqueurs poses sur la carte) ---- */

    struct MapStamp {
        std::uintptr_t m_Object = 0;
        int            m_Icon = -1;
        float          m_Pos[3] = {};
        std::uint32_t  m_Flags = 0;   /* 0x10 actif, 0x8 pose, 0x200 visible */
    };

    /* Nombre de tampons du gestionnaire de carte (reserve du jeu), -1 si illisible. Fil du jeu. */
    int MapStampCount();
    /* Tampon n.index de la reserve ; false si illisible. */
    bool ReadMapStamp(int index, MapStamp& out);
    /* Pose un tampon (fonction du jeu qui prend un tampon libre de la reserve). Fil du jeu. */
    bool AddMapStamp(int icon, const float pos[3]);
    /* Deplace / retire (desactive) un tampon de la reserve. Fil du jeu. */
    bool SetMapStampPos(std::uintptr_t stamp, const float pos[3]);
    bool SetMapStampActive(std::uintptr_t stamp, bool active);
    /* Ander icoon voor een tampon (veld +0x1c). Fil du jeu. */
    bool SetMapStampIcon(std::uintptr_t stamp, int icon);

    /* Stand van de minimap zoals het spel hem dit beeld tekent (AppMap). Een stempel is alleen te zien tot
       m_Radius / (m_Scale * m_Base * m_Pane) meter van Link : zelfde som als main+0xdfde4c. */
    struct MinimapView {
        bool  m_Large = false;   /* de grote kaart staat open */
        float m_Scale = 0.0f;    /* zoom nu ; in- en uitzoomen gaat vloeiend */
        float m_Target = 0.0f;   /* zoom waar hij heen gaat (0,28 gewoon ; 0,1 ruim) */
        float m_Base = 0.0f;     /* eenheden van de kaart per meter */
        float m_Radius = 0.0f;   /* straal op het scherm, in eenheden (1280 breed) */
        float m_Pane = 0.0f;     /* schaal van het kaartpaneel */
    };
    bool ReadMinimapView(MinimapView& out);

    /* ---- Carte : les 5 punaises (une par couleur : 0 rouge, 1 bleue, 2 jaune, 3 verte, 4 violette ; icones 37 a 41).
       Tableau du gestionnaire (nombre +0x658, tableau +0x660), objets de vtable main+0x1cdd438 (NOTES 5.43 bis). ---- */
    constexpr int MapPinIconBase = 37;
    int MapPinCount();
    bool ReadMapPin(int index, MapStamp& out);
    /* Pose (ou deplace) la punaise de cette couleur, comme le jeu (main+0xd8abd8) sans l'effet visuel. Fil du jeu. */
    bool PlaceMapPin(int index, const float pos[3]);
    bool RemoveMapPin(int index);

    /* Nom d'un acteur (BaseProc::mName), ou "" si le pointeur de chaine est invalide. */
    const char* GetActorName(std::uintptr_t actor);

    /* Acteur achter een koppeling van het spel (BaseProcLink), 0 als er geen is. Alleen om te vergelijken. */
    std::uintptr_t ReadLinkedActor(std::uintptr_t link);

#ifdef COOP_TEST_HIT_TRACE
    /* Meting : hoeveel klappen verwerkt deze acteur nu (hoogstens 8), waarmee en van wie (leeg : niet te vinden) ? */
    struct HitSource {
        char m_Name[48] = {}, m_OwnerName[48] = {};
        std::uintptr_t m_Actor = 0, m_Owner = 0;
    };
    int CountHits(std::uintptr_t actor);
    void ReadHitSource(std::uintptr_t actor, int index, HitSource& out);
#endif

    /*
     * Demarre une sequence d'animation (nom de l'ASList de l'acteur) sur un creneau (0 par defaut), banque 0.
     * Le jeu ne dit pas si elle a demarre : false seulement si l'appel n'a pas pu etre fait.
     * Fil du jeu.
     */
    bool PlayActorSequence(std::uintptr_t actor, const char* name, int slot = 0);

    /*
     * Bot van het model van een acteur (BOTW 1.9.0, gelezen in ModelBindInfo::calc, main+0x1097300) : actor+0x4e0 = modellen,
     * +0x38 aantal, +0x40 lijst (-> ModelUnit*), +0x58 wereldmatrix ; ModelUnit vtable +0x38 zoekt een bot op naam (SafeString,
     * -1 = niet gevonden), +0x70 geeft zijn wereldmatrix.
     */
    struct Bone {
        std::uintptr_t m_Models = 0, m_Unit = 0;
        int m_Index = -1;
        const char* m_Name = nullptr;
    };
    /* Stand van de bot in het referentiekader van de acteur. Zoekt opnieuw als het model wisselde. Spelthread. */
    bool ReadBone(std::uintptr_t actor, const char* name, Bone& bone, float rel[12]);

    /* De modellen van een acteur, 0 als ze er nog niet zijn. */
    std::uintptr_t ModelsOf(std::uintptr_t actor);
    /* Toont of verbergt op het lijf wat dit kledingstuk bedekt (blote benen, romp, riemen, haar) ; piece 0 : alles. Beide van ModelsOf. */
    void ShowSkin(std::uintptr_t body, std::uintptr_t piece, bool visible);

    /* Verbergt alleen het model, zoals een bom van het spel bij zijn ontploffing (main+0x654f1c). Elk beeld herhalen. Spelthread. */
    void HideModel(std::uintptr_t actor);

    /*
     * Diagnostic : cherche dans l'objet acteur du joueur ou se trouvent sa position
     * et son nom, et journalise les decalages trouves. Sert a verifier sur la
     * version courante les decalages tires de la decompilation 1.5.0.
     */
    void LogPlayerActorLayout();

    /*
     * Outil d'analyse : journalise le nom et la position des acteurs situes a
     * moins de `radius` metres du joueur (liste d'ActorCreator). A appeler depuis
     * le fil du jeu. Sert a cartographier les objets interactifs sans voir l'image.
     */
    void LogNearbyActors(float radius, float farRadius = 0.0f);

    /* Outil de test : place le Bokoblin de carte le plus proche au-dessus du joueur (essai chute, NOTES 5.11). */
    int DropNearestEnemy(float height, float ahead);
    /* Liste de sequences d'animation de l'acteur (ksys::as::ASList*, Actor+0x560, NOTES 5.27), 0 si illisible. */
    std::uintptr_t GetActorASList(std::uintptr_t actor);
    /* Outil de test : position du Bokoblin de carte le plus proche du joueur (false s'il n'y en a pas). */
    bool NearestBokoblinPos(float out[3]);
    /*
     * Points de vie d'un ennemi actif (Actor::getLife / getMaxLife, cases 87 et 30 de la
     * vtable, mesurees a l'essai kw). lifePtr : ou ecrire. false si ce n'est pas un ennemi
     * actif ou si une valeur n'est pas plausible. Fil du jeu.
     */
    bool GetEnemyLife(std::uintptr_t actor, int& life, int& maxLife, std::uintptr_t& lifePtr);
    /* Outil de test : journalise les points de vie des ennemis a moins de `radius` metres. */
    void LogEnemyLife(float radius);
    void DropHoldOnFrame();

    /* ---- Gebeurtenissen ---- */

    /*
     * Vraagt het spel een gebeurtenis te starten (flowchart + startpunt, zonder acteur), zoals
     * TimeMgr::callBloodMoonDemo : evt::Metadata(flow, entry, "") en evt::Manager::callEvent(mgr, &meta, 0, 0)
     * (zelfde adressen als cutscene.cpp, NOTES 5.58). De aanvraag wordt later uitgevoerd : of de gebeurtenis echt
     * loopt, zie coop::cutscene::IsEventActive. true = aanvaard. Fil du jeu, BOTW 1.9.0.
     */
    bool CallEvent(const char* flow, const char* entry);

    /* Bestaat dit bestand in de RomFS van het spel en de mod (bv. "content:/Event/CoopRune.sbeventpack") ? */
    bool ContentFileExists(const char* path);

}
