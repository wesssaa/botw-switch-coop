#pragma once

#include <cstdint>

/*
 * Wanneer telt een treffer van de partner ? Zonder afhankelijkheden, na te rekenen tijdens het compileren
 * (tools/test_pvp_rules.cpp). Standaard staat elkaar raken UIT : dan telt alleen soort 4 (steen, kist, ton), en voor die soort
 * maakt niets hieronder uit, zodat er met UIT niets verandert.
 */
namespace coop::pvp::rules {

    enum Kind : std::int32_t { Melee = 1, Arrow = 2, Thrown = 3, Natural = 4 }; /* 3 : geworpen wapen ; 4 : steen, kist, ton */

    /* Mag deze soort verstuurd en toegepast worden ? */
    constexpr bool Passes(bool on, std::int32_t kind) { return kind == Natural || (on && kind >= Melee && kind <= Thrown); }

    constexpr std::uint64_t LoadedMs = 2000;   /* na laden, teleport of filmpje */
    constexpr std::uint64_t RevivedMs = 3000;  /* na een redding, fee of Mipha */
    constexpr std::uint64_t DownMs = 3000;     /* zo lang ligt hij hoogstens */
    constexpr std::uint64_t UpMs = 1500;       /* tijdens en net na het opstaan */
    constexpr std::uint64_t DodgeMs = 450;     /* salto achteruit of zijsprong : een slag gaat ernaast */

    constexpr std::uint64_t SameSwingMs = 300; /* berichten die samen aankomen (haperende verbinding) : een klap */

    /* Tijden in clock::NowMs, 0 = nog niet gebeurd. */
    struct Victim {
        bool m_Alive = true;
        bool m_Running = true;       /* het spel rekent schade uit (niet in een menu of stilgezet) */
        bool m_HostAway = false;
        std::uint64_t m_ReadyMs = 0; /* sinds wanneer hij gewoon kan spelen */
        std::uint64_t m_RevivedMs = 0, m_FellMs = 0, m_UpMs = 0, m_DodgeMs = 0, m_HitMs = 0;
    };

    enum class Verdict : std::uint8_t { Hit, Off, Dead, Paused, Loading, Revived, Down, Dodged, JustHit, Count };
    constexpr const char* Reasons[] = { "raak", "elkaar raken staat uit", "al dood", "spel staat stil (menu of wachten)", "net geladen", "net gered",
                                        "ligt of staat net op", "ontweken", "net al geraakt" };
    static_assert(sizeof(Reasons) / sizeof(Reasons[0]) == static_cast<unsigned>(Verdict::Count));

    constexpr bool Within(std::uint64_t since, std::uint64_t now, std::uint64_t ms) { return since != 0 && now - since < ms; }

    constexpr Verdict Judge(bool on, std::int32_t kind, const Victim& v, std::uint64_t now) {
        if (!Passes(on, kind))
            return Verdict::Off;
        if (!v.m_Alive)
            return Verdict::Dead;
        if (kind == Natural)
            return Verdict::Hit;
        if (!v.m_Running || v.m_HostAway)
            return Verdict::Paused;
        if (Within(v.m_ReadyMs, now, LoadedMs))
            return Verdict::Loading;
        if (Within(v.m_RevivedMs, now, RevivedMs))
            return Verdict::Revived;
        if (Within(v.m_UpMs, now, UpMs) || (v.m_FellMs > v.m_UpMs && Within(v.m_FellMs, now, DownMs)))
            return Verdict::Down;
        if (kind == Melee && Within(v.m_DodgeMs, now, DodgeMs))
            return Verdict::Dodged;
        if (kind == Melee && Within(v.m_HitMs, now, SameSwingMs))
            return Verdict::JustHit;
        return Verdict::Hit;
    }

    /* Aanval min verdediging, altijd minstens een kwart hart (zoals het spel). */
    constexpr int Damage(int attack, int defence) { return attack - defence < 1 ? 1 : attack - defence; }

    /* Ontploffing van onze bompijl : zover van het lichaam telt hij nog (zelfde maat als de runebom, bombs.cpp). */
    constexpr float BlastRadius = 4.0f, BlastHeavy = 2.5f;
    constexpr int BombArrowAttack = 50;

    /* Urbosa : bliksem rond Link. Straal en kracht (x3) zijn een schatting, niet uit het spel gelezen. */
    constexpr float LightningRadius = 8.0f, LightningHeight = 4.0f;
    constexpr int LightningPower = 3;

}
