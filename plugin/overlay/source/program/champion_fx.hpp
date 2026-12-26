#pragma once

#include <atomic>
#include <cstdint>

namespace coop::champion_fx {

    enum Effect : unsigned { Wind = 1, Lightning, Count };
    constexpr std::uint64_t MaxAgeMs = 800;
    constexpr unsigned ShieldCode = 3; /* KAGO 3..6 : bouclier de Daruk, 0..3 charges affichées */
    constexpr unsigned MaxShieldCharges = 3;
    constexpr std::uint64_t ShieldRefreshMs = 200;
    inline std::atomic<std::uint64_t> g_Local[Count] {};
    inline std::atomic<std::uint64_t> g_Remote[Count] {};
    inline std::atomic<unsigned> g_LocalShield { 0 };

    constexpr const char* Names[Count] = { nullptr, "Kago_Wind", "Kago_Lightning" };
    constexpr const char* ShieldNames[] = { nullptr, "Kago_ShieldCount_01", "Kago_ShieldCount_02", "Kago_ShieldCount_03" };

    void Install();
    void SetLocalActor(std::uintptr_t actor);
    /* Op de pop (champion_pop.cpp). */
    void PlayPending(std::uintptr_t puppet);
    void ReceiveShield(unsigned charges);
    void ForgetPuppet();
    void ClearRemote();

    /* Effecten die op de eigen Link kunnen lopen en die de pop overneemt (anim_state.cpp, NoteEffects). */
    constexpr const char* Watched[] = { "Chemical_Fire", "Chemical_Electricity", "Chemical_Wet", "Breath" };
    constexpr int WatchedCount = sizeof(Watched) / sizeof(Watched[0]);
    /* Flits op het wapen als een trap van het opladen vol is, elk wapen : het spel start hem op Link zelf (main+0xcb32d4). */
    constexpr const char* ChargeFlash = "ChargeLvUp";
    inline std::atomic<bool> g_LocalFlash { false }; /* nog te melden */
    bool LocalRuns(int watched); /* loopt nu, of begon sinds de vorige vraag */

    /* Losse effecten van het spel (ELink), ook voor rune_share.cpp. Alleen 1.9.0. */
    struct Handle {
        std::uintptr_t m_Effect = 0;
        std::uint32_t m_Id = 0;
    };
    std::uintptr_t EffectUser(std::uintptr_t actor); /* 0 : heeft geen effecten */
    bool Alive(const Handle& handle);
    void Create(std::uintptr_t user, const char* name, Handle& handle);
    void Fade(Handle& handle);                       /* mag ook als het effect al weg is */

    /* Beeld (ELink) en geluid (SLink) van een acteur met dezelfde sleutel, zoals het spel ze zelf start. */
    enum Part : int { Visual = 0, Sound = 1, Both = 2 };
    struct Pair {
        Handle m_Visual, m_Sound;
    };
    void Emit(std::uintptr_t actor, const char* name, Part part, Pair& pair); /* onbekende sleutel of geen gebruiker : niets */
    /* Zet beeld en geluid vast op een plek (wereldmatrix 3x4). Nodig voor ArrowHit en Chemical_Explosion : die hebben in ELink
       Matrix 0 en volgen hun acteur niet, dus zonder dit spelen ze op (0, 0, 0). Het spel doet het na elke start zelf ook. */
    void Place(Pair& pair, const float (&mtx)[12]);
    bool Playing(const Pair& pair);
    void Stop(Pair& pair);

#ifdef COOP_TEST_KIT
    /* De ontploffing (Chemical_Explosion) die het spel bij from start, komt van to, met beeld en geluid van to. 0, 0 : uit. */
    void RedirectExplosion(std::uintptr_t from, std::uintptr_t to);
#endif

#ifdef COOP_TEST_CHAMPION_FX
    void DebugEmit(Effect effect);
#endif

}
