#pragma once

#include <cstdint>
#include <string_view>

namespace coop::cutscene {
    /* Un voyage demande par la cinematique peut changer la visite locale.
       La pose doit toujours provenir de la meme visite du partenaire. */
    constexpr bool CanReplayForVisit(bool sameVisit, std::uint64_t queuedPeerTrack,
                                     std::uint64_t currentPeerTrack, bool joining) {
        return queuedPeerTrack != 0 && queuedPeerTrack == currentPeerTrack && (sameVisit || joining);
    }

    /* Het Grote Plateau (van de kaart 1.9.0 : tempel, toren en de vier heiligdommen liggen erin, de vlakte eromheen ligt lager).
       Zonder zweefdoek gaat Link voor een filmpje alleen naar een partner die hier ook staat : eronder strandt hij. */
    constexpr bool OnGreatPlateau(float x, float y, float z) {
        return x > -1500.0f && x < -400.0f && z > 1450.0f && z < 2400.0f && y > 145.0f;
    }

    /* Zo lang wacht een filmpje van de partner op een rustig moment. */
    constexpr std::uint64_t QuietWaitMs = 600000;
    /* Binnen deze afstand is een levende vijand een gevecht. */
    constexpr float FightRadiusM = 25.0f;

    /* Waarom een filmpje van de partner nu niet mag beginnen ; nullptr : het mag. */
    constexpr const char* NotNow(bool ready, bool dead, bool ownEvent, bool menu, bool onFoot, bool enemyNear) {
        return !ready ? "laden" : dead ? "dood" : ownEvent ? "eigen gesprek of filmpje" : menu ? "menu"
            : !onFoot ? "rijden, vallen, zweven, klimmen of zwemmen" : enemyNear ? "gevecht" : nullptr;
    }

    constexpr bool IsLocalQuestCutscene(std::string_view event) {
        /* Le roi remet la paravoile localement. La fin suit la mort de chaque boss, les souvenirs et la sauvegarde. */
        return event == "Demo154_1" || event == "Demo154_2"
            || event == "Demo145_0" || event == "Demo146_0" || event == "Demo146_1"
            || event == "Demo147_0" || event == "Demo148_0" || event == "Demo149_1" || event == "Demo139_0"
            /* Het Meesterzwaard : ieder trekt zijn eigen. Staat IsPlayed_Demo104_0 of IsPlayed_Demo109_0 aan, dan haalt de
               kaart (F-2) het trekken bij de sokkel weg : wie alleen meekeek, kreeg zijn zwaard nooit meer. */
            || event == "Demo104_0" || event == "Demo104_1" || event == "Demo109_0" || event == "Demo109_1" || event == "Demo109_2";
    }

    /*
     * Filmpjes die het spel niet zelf aankondigt : de gebeurtenis eromheen start ze met Demo_CallDemo, en dat gaat niet langs
     * main+0x110d1b8 (speelsessie 24-12-2026 : bij Vah Medoh kwam alleen Demo348_1 langs, Demo111_0 niet, dus de vriend zag niets).
     * Nagelopen in de spelbestanden van 1.9.0 welke gebeurtenis welk filmpje start :
     *  - First : een Divine Beast voor het eerst zien. De hele gebeurtenis mag bij de ander spelen (camera, stem, eigen vlaggen).
     *  - Inner : alleen het filmpje zelf ; de gebeurtenis eromheen verandert ook de quest of verplaatst Link.
     *  - Boss  : de grote terminal in een Divine Beast (eindbaas begint, of het Beast wordt bevrijd). Ieder zijn eigen terminal,
     *            dus de hele gebeurtenis, maar alleen als alle terminals aan staan.
     * Niet samen : Ruta tijdens het gesprek met de koning (Demo112_0) hoort bij dat gesprek ; het laatste filmpje van een baas
     * (Demo115/118/121/124) speelt al bij allebei, want de levens van de baas zijn gedeeld.
     */
    enum class LinkKind { None, First, Inner, Boss };
    struct Link {
        LinkKind m_Kind = LinkKind::None;
        std::string_view m_Play;  /* gebeurtenis die bij de ander speelt */
    };

    constexpr Link LinkFor(std::string_view event, std::string_view entry) {
        if (event == "Demo346_9" || event == "Demo348_1" || event == "Demo347_4")
            return { LinkKind::First, event };
        if (event == "Demo044_0")
            return entry.starts_with("ClearRemains") ? Link { LinkKind::Boss, event } : Link {};
        struct Row { std::string_view m_Event, m_Entry, m_Play; };
        for (const Row& row : { Row { "Demo004_0", "Demo004_0_FirstTower", "Demo164_0" },  /* alle torens komen omhoog */
                                Row { "Demo348_0", "Demo348_0", "Demo117_0" },             /* aan boord : Medoh, Rudania, Naboris, Ruta */
                                Row { "Demo346_6", "Demo346_6_Cannon03", "Demo114_0" },
                                Row { "Demo347_3", "Demo", "Demo123_0" },
                                Row { "Demo344_1", "Demo344_1", "Demo120_0" },
                                Row { "Demo401_0", "Demo401_0", "Demo177_0" } })           /* eerste keer Sidon */
            if (event == row.m_Event && entry == row.m_Entry)
                return { LinkKind::Inner, row.m_Play };
        return {};
    }

    /* Zo ver mag Link van de plek staan waar de vriend het filmpje kreeg, als die vriend intussen weg is. */
    constexpr float SpotRangeM = 60.0f;

    /* De grote terminal : alleen melden of naspelen als alle terminals aan staan en het Beast nog niet bevrijd is. Loopt de
       baas hier al (verschenen en niet dood), dan is er niets na te spelen. -1 (vlag niet te lezen) telt als nee. */
    constexpr bool BossPlayable(int allTerminals, int cleared, int appeared, int dead) {
        return allTerminals == 1 && cleared == 0 && (appeared != 1 || dead == 1);
    }

    /*
     * Korte camera-momenten van een EventTag (kist van een verslagen kamp, knop, deur, raadsel). Alleen de ingangen die,
     * nagelopen in Demo024_0/1/2 en Demo040_0 van 1.9.0, niets anders doen dan camera, geluid, wachten en (Signal) het
     * signaal van hun EventTag aanzetten. Ingangen die ook een vlag zetten of een acteur bewegen blijven gewoon spelen.
     */
    enum class ShortCamera { None, CameraOnly, Signal, CampChest };

    constexpr ShortCamera ShortCameraFor(std::string_view event, std::string_view entry) {
        if (event == "Demo040_0")
            return entry == "EnemyKillAll" ? ShortCamera::CampChest : ShortCamera::None;
        if (event != "Demo024_0" && event != "Demo024_1")
            return ShortCamera::None;
        if (entry.starts_with("NoSignalWait"))
            return ShortCamera::CameraOnly;
        if (entry == "EntryPoint0")
            return ShortCamera::Signal;
        if (event == "Demo024_1")
            return ShortCamera::None;
        if (entry == "RemainsWind_CrackWall" || entry == "RemainsElectric_DrumRotate")
            return ShortCamera::CameraOnly;
        for (const std::string_view signal : { "CDungeon022", "SignalWait30SE", "SignalWait90", "EntryPoint0Long", "EntryPoint0NoSE",
                                               "EntryPoint0LongNoSE", "Dungeon033", "Dungeon036_0", "Dungeon036_1",
                                               "RemainsWind_Stake1", "RemainsWind_Stake2" })
            if (entry == signal)
                return ShortCamera::Signal;
        return ShortCamera::None;
    }

    /* Kwam de laatste verandering in de wereld (vijand verslagen, knop, fakkel) van de partner ? Bij bijna gelijktijdig
       (TieMs) telt onze eigen daad ook : anders zou bij twee klappen tegelijk niemand het filmpje zien. 0 = nog nooit. */
    constexpr std::uint64_t CauseMs = 20000, TieMs = 1000;
    constexpr bool CausedByPartner(std::uint64_t ownMs, std::uint64_t partnerMs, std::uint64_t nowMs) {
        return partnerMs != 0 && nowMs - partnerMs <= CauseMs && (ownMs == 0 || partnerMs > ownMs + TieMs);
    }
}
