#pragma once

#include "champion_fx.hpp"

#include <cstdint>

/*
 * Teleport zoals het spel hem zelf toont (wens 25-12-2026) : oplossen in blauwe lichtdraden en zo weer verschijnen.
 *
 * Uit het spel (EventFlow/Demo005_0 en Demo005_1, 1.9.0) : effect "Demo005_0_warp" (draden vanaf hoofd, romp, armen en benen, 90
 * beelden) met Demo_PlayerWarpEffectSet 0 -> 1 in 120 beelden ; bij aankomst "Demo005_1_warp_appear" en 1 -> 0 in 60 beelden. Die
 * actie (main+0x711630) zet op elk materiaal "uk_proc_discard". Hier dezelfde effecten en dezelfde functies, maar korter, zodat
 * niemand hoeft te wachten : Link kan gewoon blijven lopen, zweven en klimmen. De effecten zitten in Effect/GameResident, dus altijd
 * geladen. Het geluid van de teleport zit alleen in het geluidsbestand van dat filmpje en is hier waarschijnlijk stil.
 *
 * De anderen horen het met ACT 198 (gaat weg) en 199 (is er) ; een oudere mod kent die niet en toont het zoals vroeger.
 * warp_look=0 in romfs/botw-coop.txt zet het uit.
 */
namespace coop::game {
    struct PlayerState;
}

namespace coop::warp_look {

    constexpr std::uint64_t OutMs = 650, InMs = 700; /* oplossen, verschijnen */
    constexpr std::uint64_t MapOutMs = 1800;         /* kaartreis van het spel zelf : zijn reeks "Warp" is al 10 beelden bezig */
    constexpr std::uint64_t ThreadsMs = 1500;        /* zo lang lopen de draden na de aankomst door ; het spel dooft ze ook zelf */
    constexpr std::uint64_t LingerMs = 250;          /* is hij opgelost, dan de draden van het vertrek ook : anders bleven ze staan tot hij terug was */
    constexpr std::uint64_t HealMs = 2500;
    constexpr std::uint64_t GoneMs = 20000;          /* nooit langer onzichtbaar */
    constexpr std::uint64_t AskMs = 400;             /* zo lang geen Leave meer : de sprong gaat niet door */
    constexpr std::uint64_t NextMs = 2500;           /* na een reis volgt meteen de sprong : zo lang nog niet verschijnen */
    constexpr std::uint64_t LandMs = 600;            /* ACT 199 zonder sprong op het scherm : dan toch verschijnen */
    constexpr float JumpM = 15.0f, OutJumpM = 1.5f;  /* zo'n stap in een beeld is een sprong ; terwijl hij weg is, telt een kleine ook */
    constexpr float SeenM = 80.0f;                   /* verder weg : gewoon neerzetten en weghalen */

    enum class Phase : std::uint8_t { None, Out, Gone, In };

    /* Hoe ver is hij opgelost ? Zonder spel te testen (tools/test_warp_look.cpp). */
    class Fader {
    public:
        constexpr Phase Now() const { return m_Phase; }
        constexpr float Level(std::uint64_t now) const {
            const float t = now <= m_Since || m_Ms == 0 ? 0.0f : now - m_Since >= m_Ms ? 1.0f
                : static_cast<float>(now - m_Since) / static_cast<float>(m_Ms);
            return m_Phase == Phase::None ? 0.0f : m_Phase == Phase::Gone ? 1.0f
                : m_Phase == Phase::Out ? m_From + (1.0f - m_From) * t : m_From * (1.0f - t);
        }
        /* waar : hij begint nu op te lossen (en deed dat nog niet) */
        constexpr bool Leave(std::uint64_t now, std::uint64_t ms) {
            if (m_Phase == Phase::Out || m_Phase == Phase::Gone)
                return false;
            Start(Phase::Out, Level(now), now, ms);
            return true;
        }
        constexpr bool Appear(std::uint64_t now, std::uint64_t ms) {
            if (m_Phase != Phase::Out && m_Phase != Phase::Gone)
                return false;
            Start(Phase::In, Level(now), now, ms);
            return true;
        }
        /* Hij komt net uit het niets : eerst helemaal weg. */
        constexpr void AppearNew(std::uint64_t now, std::uint64_t ms) { Start(Phase::In, 1.0f, now, ms); }
        constexpr void Step(std::uint64_t now) {
            if (m_Phase == Phase::Out && now - m_Since >= m_Ms)
                Start(Phase::Gone, 1.0f, now, GoneMs);
            else if (m_Phase == Phase::In && now - m_Since >= m_Ms)
                m_Phase = Phase::None;
        }
        constexpr bool GoneTooLong(std::uint64_t now) const { return m_Phase == Phase::Gone && now - m_Since >= GoneMs; }
        constexpr std::uint64_t Since() const { return m_Since; }
    private:
        constexpr void Start(Phase phase, float from, std::uint64_t now, std::uint64_t ms) {
            m_Phase = phase;
            m_From = from;
            m_Since = now;
            m_Ms = ms;
        }
        Phase m_Phase = Phase::None;
        float m_From = 0.0f;
        std::uint64_t m_Since = 0, m_Ms = 0;
    };

    /* Alles op deze acteur zo ver oplossen (0 gewoon, 1 weg). Speldraad. */
    void Dissolve(std::uintptr_t actor, float level);

    /* Lichtdraden van een vertrek of aankomst op een acteur. */
    class Threads {
    public:
        void Out(std::uintptr_t actor, std::uint64_t now, std::uint64_t ms);
        void In(std::uintptr_t actor, std::uint64_t now, bool sound);
        void Heal(std::uintptr_t actor, std::uint64_t now, bool sound); /* overeind geholpen : genezend licht zoals van een fee */
        void Step(std::uint64_t now);
        void Stop();
    private:
        coop::champion_fx::Pair m_Pair {};
        std::uint64_t m_Until = 0;
    };

    /* Een pop : een per speler, van remote_actor.cpp. Speldraad. */
    class Pop {
    public:
        void Leave(std::uintptr_t actor, std::uint64_t now, std::uint64_t ms);
        void Landed(std::uint64_t now);                                 /* ACT 199 */
        void Moved(std::uintptr_t actor, std::uint64_t now, float step); /* zijn stap op het scherm, in meters */
        void New(std::uintptr_t actor, std::uint64_t now);              /* net binnen of terug van een reis */
        /* Hij valt weg (verbinding, laadscherm) : waar zolang hij nog oplost, daarna mag hij weg. */
        bool Vanish(std::uintptr_t actor, std::uint64_t now);
        void Back(std::uint64_t now);                                   /* hij viel weg, maar is er toch weer */
        void Heal(std::uintptr_t actor, std::uint64_t now) { m_Light.Heal(actor, now, false); }
        void Forget();                                                  /* acteur weg */
        /* Elk beeld ; waar : zet level ook op zijn kleren en wapens. */
        bool Step(std::uintptr_t actor, std::uint64_t now, float& level);
        bool Out() const { return m_Fader.Now() == Phase::Out || m_Fader.Now() == Phase::Gone; }
    private:
        void Show(std::uintptr_t actor, std::uint64_t now, bool threads);
        Fader m_Fader;
        Threads m_Threads, m_Light;
        std::uint64_t m_LandAt = 0;
        bool m_Vanishing = false, m_Touched = false;
    };

    /*
     * De eigen Link (warp.cpp). Leave : elk beeld vragen tot het waar is, dan pas springen of reizen ; vraagt niemand meer, dan
     * verschijnt hij vanzelf weer. OnFrame : elk beeld, ook tijdens laden ; moving : de mod verplaatst hem of houdt hem vast ;
     * more : het verzoek loopt nog, dus na een reis volgt meteen de sprong.
     */
    bool Leave(const coop::game::PlayerState& st);
    void OnFrame(bool ready, const coop::game::PlayerState& st, bool moving, bool more);

    /* De eigen Link is overeind geholpen : elke draad, het licht begint het volgende beeld. */
    void HealOwn();

}
