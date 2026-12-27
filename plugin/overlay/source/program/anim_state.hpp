#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

/*
 * Etat d'animation du joueur local, envoye avec sa position (message MTX, 13e valeur),
 * pour que le pantin de l'autre joueur montre escalade, nage, vol plane, chute, surf.
 *
 * Methode (d'apres botw-coop, docs/reverse-engineering.md « Player animation sequences ») :
 * un crochet sur ASList::startAnimationMaybe (main+0x149f24c) voit chaque sequence demarree ;
 * on garde celles du creneau 0 de la liste du joueur (acteur du joueur + 0x560). Noms des
 * sequences : ASList « Player » de GameROMPlayer (TitleBG.pack de la RomFS 1.9.0).
 */
namespace coop::anim_state {

    enum Category : std::uint8_t {
        Ground = 0,   /* au sol : le spectateur choisit attente / marche / course d'apres la vitesse */
        Climb,
        ClimbWait,
        Swim,
        SwimWait,
        SwimDash,
        Glide,
        Fall,
        Surf,
        Guard,        /* schild omhoog (ZL) ; een ouder module ziet >= zijn Count en toont dan Ground */
        /* 21-12-2026 (speltest : "als iemand een wheelie doet moet de ander dat ook zien") : rijden en sluipen. Een
           ouder module ziet deze als Ground. Horse, Bike en Sneak : de pop kiest zijn reeks op de snelheid. */
        Horse,
        Bike,         /* Master Cycle Zero */
        Wheelie,
        Sneak,
        Slide,        /* glijden op de buik/het schild van een helling (Player_Slide) */
        /*
         * nl.7.11 : alleen voor de pop (Shown), Local() geeft hiervoor nog steeds de gewone stand. Altijd achteraan
         * toevoegen : een ouder module ziet ze als Ground. Carry t/m Scope zijn houdingen van het bovenlijf ; de benen
         * kiest de ontvanger op de snelheid (StanceSequence).
         */
        SurfAir,      /* op het schild, los van de grond */
        LadderUp,
        LadderDown,
        LadderWait,
        Push,
        Cold,
        Hot,
        Tired,        /* uitgeput (geen uithoudingsvermogen meer) */
        Frozen,
        SneakAim,     /* gehurkt met de boog gespannen */
        Carry,        /* steen, ton, kist... boven het hoofd */
        CarryBomb,    /* runebom in de handen */
        CarryItem,    /* voorwerpen uit de tas in de handen */
        Aim,          /* boog gespannen, ook in de lucht */
        RuneReady,    /* Sheikah Slate vooruit : Stasis, Cryonis, bom laten ontploffen */
        RuneMagnesis, /* Sheikah Slate vooruit : Magnesis */
        Scope,        /* Sheikah Slate als verrekijker of camera */
        /* nl.7.11, tweede ronde ("alle animaties die bij de ander gebeuren moet ik ook zien"). */
        Lock,         /* ZL of vijand dichtbij : blijft zijn doel aankijken, benen ook achteruit en opzij */
        Charging,     /* zware slag opladen */
        Spin,         /* tweehandig wapen : blijft ronddraaien */
        ThrowAim,     /* wapen gooien : arm naar achteren */
        Whistle,      /* fluiten, ook tijdens rennen (whistle sprint) */
        CarryBarrel,
        CarryPot,     /* pot, of een Kokko */
        Talk,
        Hurt,         /* bijna geen harten meer */
        Unsteady,     /* wankelt op een rand */
        SelfCam,      /* zelfportret */
        PadLook,      /* kijkt op de Sheikah Slate */
        PadPicture,
        PadSet,       /* Slate op een toren of schrijn gelegd */
        Waterfall,    /* waterval op (Zora-harnas) */
        SandSeal,     /* achter een zandrob */
        SneakWhistle, /* gehurkt fluiten */
        /* V1.1 */
        MoveUnsteady, /* wankelt terwijl hij over een smalle rand loopt */
        TreeTop,      /* zit op een spitse boomtop */
        ZoraRide,     /* op de rug van de Zora (Vah Ruta) */
        SitFire,      /* zit bij een kampvuur (filmpje Demo007_1) */
        Cooking,      /* staat bij een kookpan (filmpje Demo001_0) */
        Count,
    };

    /* Pose le crochet (au demarrage du plugin). */
    void Install();

    /* Fil du jeu, a chaque image : met a jour la liste de sequences du joueur local. */
    void OnFrame();

    /* Etat courant du joueur local. */
    std::uint8_t Local();
    /* Wat de pop bij de partner moet tonen : Local(), of een van de standen vanaf SurfAir. */
    std::uint8_t Shown();

    /* De reeks van de pop bij een stand staat in puppet_pose.hpp (Choose). */
    /* De Sheikah Slate is te zien in de hand (houding van de partner of van ons). */
    constexpr bool HoldsSlate(std::uint8_t category) { return (category >= RuneReady && category <= Scope) || (category >= SelfCam && category <= PadPicture); }

    /*
     * Wat de speler in de hand heeft. Reist als ACT <HoldCode + waarde> : een oudere module kent die codes niet en doet dan
     * niets. Rijdend en in de lucht zegt het wat het bovenlijf doet, want de stand zelf blijft dan rijden of vallen.
     */
    enum Hold : std::uint8_t { HoldNone, HoldSword, HoldLsword, HoldSpear, HoldBow, HoldRideAim, HoldRideWhistle, HoldAirAim,
        /* V1.1 : zware slag opladen in het zadel, motor in een slip, schuin glijdend of met gas, boog op het schild, van een helling
           rollen (de stand blijft dan vallen). V1.2 : in het zadel klaar om zijn wapen te gooien. De codes zijn nu op. */
        HoldRideCharge, HoldRideDrift, HoldRideSlide, HoldRideBoost, HoldSurfAim, HoldRoll, HoldRideThrow, HoldCount };
    constexpr std::uint8_t HoldCode = 240;
    static_assert(HoldCode + HoldCount <= 255);
    std::uint8_t LocalHold();
    /* Link is los van de grond, ook tijdens een sprong (Local() zegt dan nog Ground). Speldraad, elk beeld. */
    inline std::atomic<bool> g_LocalAir { false };
    /* Soort van het uitgeruste wapen (pvp.cpp leest de tas) : HoldSword, HoldLsword, HoldSpear of HoldNone. */
    inline std::atomic<std::uint8_t> g_LocalMelee { HoldNone };
    /* Alles hieronder wat Remote heet, bestaat ook per pop van een derde en vierde speler : pop_copy.hpp. */
    inline std::atomic<std::uint8_t> g_RemoteHold { HoldNone };
    inline std::atomic<std::uint8_t> g_RemoteMelee { HoldNone }; /* laatste wapen in zijn hand */
    inline std::atomic<std::uint8_t> g_RemoteHeld { HoldNone };  /* laatste wapen of boog in zijn hand */
    inline void SetRemoteHold(std::uint8_t hold) {
        g_RemoteHold.store(hold, std::memory_order_relaxed);
        if (hold >= HoldSword && hold <= HoldSpear)
            g_RemoteMelee.store(hold, std::memory_order_relaxed);
        if (hold >= HoldSword && hold <= HoldBow)
            g_RemoteHeld.store(hold, std::memory_order_relaxed);
    }
    inline void ResetRemoteHold() {
        g_RemoteHold.store(HoldNone, std::memory_order_relaxed);
        g_RemoteMelee.store(HoldNone, std::memory_order_relaxed);
        g_RemoteHeld.store(HoldNone, std::memory_order_relaxed);
    }

    /* Etat annonce par le joueur distant (fil reseau -> fil du jeu). */
    inline std::atomic<std::uint8_t> g_Remote { Ground };

    /*
     * Actions ponctuelles du joueur (attaques, tir, saut, parade ; NOTES 5.59) : code 1..N, message
     * ACT <code>. Le pantin joue la sequence correspondante (ASList de CoopPlayer) pendant holdMs.
     */
    const char* ActionSequence(std::uint8_t code, int& holdMs);
    /* Extra gegevens van een actie : hoe de ontvanger hem toont. */
    enum class ActionKind : std::uint8_t {
        Whole,     /* hele lijf */
        Standing,  /* hele lijf, stopt als hij wegloopt */
        Soft,      /* als Standing, en begint niet als hij al loopt */
        Upper,     /* bovenlijf : <reeks>, <reeks>Walk of <reeks>Run */
        UpperMelee, UpperHeld, /* idem met het soort wapen ertussen (_S, _L, _P ; ook _B) */
        RideCut,   /* slag te paard of op de motor */
        ByState,   /* geen eigen reeks : de stand laat het zien */
        Effect,    /* geen reeks : effect van het spel op zijn lijf, om de anderhalve seconde herhaald (puppet_look.cpp) */
    };
    ActionKind KindOfAction(std::uint8_t code);

    /* Schild omhoog bij de lokale speler (sleuf 3 speelt FaceShieldGuard). Fil du jeu. */
    inline std::atomic<bool> g_LocalGuard { false };
    /* Schild uitgerust (pvp.cpp leest de tas) : zonder schild geen Guard en geen opgevangen klap. */
    inline std::atomic<bool> g_LocalShield { true };
    /* ZL losgelaten : schild omlaag (input_inject.cpp). */
    void ReleaseGuard();
    /* Actiecode : de partner ving een klap op met zijn schild (pantin : GuardHit). */
    constexpr std::uint8_t ActBowCharge = 8, ActBowShoot = 9;
    constexpr std::uint8_t ActJump = 10, ActDamageMid = 13, ActGuardHit = 17;
    constexpr std::uint8_t ActStep = 31; /* zijsprong : richting kiest de ontvanger */
    constexpr std::uint8_t ActThrow = 37, ActPutDown = 38; /* steen of bom : kiest de ontvanger (wat hij het laatst droeg) */
    constexpr std::uint8_t ActEat = 74, ActBikeJump = 118;
    /*
     * Op- en afstappen (nl.7.12) : de kant staat niet in de reeksnaam. De zender leest hem uit de heup van Link zelf
     * (puppet_pose.hpp, RideOnCode en RideOffCode) en meldt dan pas dat hij rijdt of niet meer rijdt.
     */
    constexpr std::uint8_t ActRideOnL = 124, ActRideOnR = 125, ActRideOnLF = 126, ActRideOnRF = 127, ActRideOnF = 128, ActRideOnB = 129,
        ActRideOnU = 130, ActBikeOnL = 131, ActBikeOnR = 132, ActBikeOnB = 133, ActBikeOnU = 134;
    constexpr std::uint8_t ActRideOffL = 135, ActRideOffR = 136, ActRideOffB = 137, ActBikeOffL = 138, ActBikeOffR = 139;
    constexpr std::uint8_t ActRideJump = 140, ActRideReady = 141, ActRideDead = 145, ActBrake = 152, ActTurn = 153, ActStepLand = 154;
    /* Vuur, stroom, nat en adem in de kou op Link zelf : volgorde als champion_fx::Watched. */
    constexpr std::uint8_t ActFxFirst = 187;
    /* V1.2 : slaan in het zadel (rechts en links), eraf springen met een slag, wapen pakken, wegbergen en gooien. */
    constexpr std::uint8_t ActRideCut = 28, ActRideCutJump = 29, ActToss = 58, ActEquipOn = 75, ActEquipOff = 76, ActCutLand = 93, ActRideCutLeft = 191;
    /* Hoe hoog de slag in het zadel is die er direct achteraan komt (puppet_pose.hpp, CutWay ; zes codes). Een aparte code, dus een oudere
       module toont gewoon de rechte slag. Recht wordt niet gemeld. */
    constexpr std::uint8_t ActRideAim = 192, ActRideAimLast = 197;
    /* Teleport van de mod : Link lost op, en is er weer (warp_look.hpp). Geen reeksen ; een oudere module kent ze niet. */
    constexpr std::uint8_t ActWarpOut = 198, ActWarpIn = 199;
    /* Codes zonder rij in de tabel, die de pop zelf afhandelt (remote_actor.cpp, PlayAction). 200..239 is de schokgolf (shock.hpp). */
    constexpr bool IsExtraAction(unsigned code) { return code >= ActRideAim && code <= ActWarpIn; }
    /* Flits van het opladen (puppet_look.cpp). Boven de codes van een byte, want die zijn op ; een oudere module kent hem niet. */
    constexpr unsigned ActChargeFlash = 256;
    constexpr std::uint8_t ActLand = 98, ActShock = 69, ActUnfreeze = 68, ActClimbSlip = 161, ActStair = 168;
    constexpr std::uint8_t ActClimbJump = 47, ActHitUpper = 159, ActHitSneak = 160; /* lichte klap : alleen het bovenlijf, of gehurkt */
    constexpr std::uint8_t ActWallDash = 165, ActGlideOn = 166, ActReload = 169, ActRush = 21, ActRoll = 32; /* paraglider open, nieuwe pijl op de boog */

    /*
     * De laatste acties op volgorde (nl.7.11) : een korte boogtrek met schot of twee slagen vlak na elkaar vallen vaak tussen
     * twee netwerkstappen. Actie nummer n (vanaf 0) staat op n % ActionRing ; de tellers hieronder zeggen hoeveel er waren.
     */
    constexpr std::uint32_t ActionRing = 16;
    inline std::atomic<std::uint8_t> g_LocalRing[ActionRing] {};
    inline std::atomic<std::uint8_t> g_RemoteRing[ActionRing] {};
    /* Derniere action locale et compteur (fil du jeu -> fil reseau). */
    inline std::atomic<std::uint8_t> g_LocalAction { 0 };
    inline std::atomic<std::uint32_t> g_LocalActions { 0 };
    /* Effecten op Link (bit i = champion_fx::Watched[i]) die nog gemeld moeten worden. Niet in de rij hierboven : dat zijn echte
       acties, en die zeggen elders dat hij net sloeg of schoot (enemy_life.cpp, weapons.cpp, arrows.cpp). */
    inline std::atomic<std::uint8_t> g_LocalEffects { 0 };
    /* Derniere action du joueur distant et compteur (fil reseau -> fil du jeu). */
    inline std::atomic<std::uint8_t> g_RemoteAction { 0 };
    inline std::atomic<std::uint32_t> g_RemoteActions { 0 };

    /* Elke actie gaat hierlangs, nooit rechtstreeks in de tellers. De partner heeft een enkele schrijver (de netwerkdraad). */
    void NoteLocalAction(std::uint8_t code);
    inline void NoteRemoteAction(std::uint8_t code) {
        const auto n = g_RemoteActions.load(std::memory_order_relaxed);
        g_RemoteRing[n % ActionRing].store(code, std::memory_order_relaxed);
        g_RemoteAction.store(code, std::memory_order_relaxed);
        g_RemoteActions.store(n + 1, std::memory_order_release);
    }
    /* Eerste actie die nog gelezen kan worden : hoogstens max acties terug. */
    constexpr std::uint32_t FirstUnread(std::uint32_t seen, std::uint32_t count, std::uint32_t max) {
        return count - seen > max ? count - max : seen;
    }

    /*
     * Meetregel (V1.1) : elke reeks van Link die de pop niet kan tonen komt een keer in het log, "animatie zonder pop: <naam>".
     * NextMissing geeft die namen een voor een aan de netwerkdraad (ANIM, na CAP ANIM 1), dan staan ook die van de partner erin.
     */
    bool NextMissing(char (&out)[48]);
    void NotePartnerMissing(const char* name);
    /* Meldt een reeks aan de partner zonder dat Link hem speelt (gesture.cpp). */
    void NoteLocalSequence(const char* name);
    /*
     * Gebaar (gesture.cpp) : tot dit tijdstip (clock::NowMs) laat de hook geen "Wait" toe in sleuf 0 en 1 van onze Link. Het vermoeden
     * is dat zijn wachttoestand die reeks steeds terugzet (proef 23-12-2026 : een beeld na het gebaar speelde "Wait" weer). Elke andere reeks
     * gaat gewoon door en heft dit meteen op.
     */
    inline std::atomic<std::uint64_t> g_KeepIdleOutUntil { 0 };
    inline std::atomic<std::uint32_t> g_IdleKeptOut { 0 };
    /* Reeks die nu loopt in deze sleuf (bank 0) van deze acteur ; leeg als dat niet te lezen is. Fil du jeu. */
    const char* RunningOn(std::uintptr_t actor, int slot = 0);

    /*
     * Outil de developpement (telemetrie de combat) : derniere sequence du creneau 0 d'une liste
     * surveillee, par exemple celle de Ganon pour reperer son laser (Attack_Eye_*) et sa chute.
     * Lecture seule : la sequence est toujours jouee. Watch(0) arrete la surveillance.
     */
    void Watch(std::uintptr_t list);
    /* Copie la derniere sequence vue et son numero (0 : aucune depuis Watch). Tout fil.
       startFrame (facultatif) recoit la valeur de Frames() au debut de cette sequence. */
    std::uint32_t Watched(char* out, std::size_t cap, std::uint32_t* startFrame = nullptr);
    /* Nombre d'images du jeu vues par OnFrame (horloge des essais chronometres en images). */
    std::uint32_t Frames();
    /* Points faibles allumes de la liste surveillee (Bete du Fleau) : bit n = WeakPointNN, bit 31 = WeakPointLast.
       events (facultatif) recoit le nombre de sequences On/Off vues. Remis a 0 quand la liste surveillee change. */
    std::uint32_t WeakMask(std::uint32_t* events = nullptr);
    struct BeastEyeMasks {
        std::uint32_t m_Active = 0;
        /* Masques prives dont DamageNN retire un bit. 0xffffffff = lecture indisponible. */
        std::uint32_t m_AfterDamageA = 0xffffffffu;
        std::uint32_t m_AfterDamageB = 0xffffffffu;
        std::uint32_t m_Replayed = 0;
    };
    /* Releve natif recent de cet acteur dans la visite courante. Bit 17 = WeakPointLast. */
    bool ReadBeastWeakPoints(std::uintptr_t actor, BeastEyeMasks& masks);
    constexpr unsigned SharedBeastEyeCount = 17;
    constexpr std::uint32_t SharedBeastEyes = (1u << SharedBeastEyeCount) - 1;

    constexpr std::uint32_t ReadyBeastEyes(std::uint32_t pending, const BeastEyeMasks& state, bool betweenGroups) {
        constexpr std::uint32_t NativeEyes = (1u << (SharedBeastEyeCount + 1)) - 1;
        if (state.m_Active > NativeEyes || state.m_AfterDamageA > NativeEyes || state.m_AfterDamageB > NativeEyes)
            return 0;
        const auto eligible = betweenGroups && state.m_Active == 0 && state.m_AfterDamageA == 0
            ? state.m_AfterDamageB : state.m_Active & state.m_AfterDamageA;
        return pending & eligible & state.m_AfterDamageB & SharedBeastEyes;
    }
    struct BeastEyeRequests {
        std::uint32_t m_Mask = 0;
        std::uint64_t m_Received[SharedBeastEyeCount] = {};
    };
    void RequestBeastEyes(std::uintptr_t actor, std::uint64_t visit, const BeastEyeRequests& eyes);
    void CancelBeastEyes();
    /* Essai : appels du jeu a getGanonBeastWeakPointIdxFromBody et dernier indice rendu (module de developpement). */
    std::uint32_t WeakIndexCalls(std::int32_t* last = nullptr);

}
