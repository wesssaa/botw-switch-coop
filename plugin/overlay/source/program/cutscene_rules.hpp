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
            || event == "Demo147_0" || event == "Demo148_0" || event == "Demo149_1" || event == "Demo139_0";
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
