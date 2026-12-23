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

    void Install();
    void SetLocalActor(std::uintptr_t actor);
    void PlayPending(std::uintptr_t puppet);
    void ReceiveShield(unsigned charges);
    void ForgetPuppet();
    void ClearRemote();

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
    bool Playing(const Pair& pair);
    void Stop(Pair& pair);

#ifdef COOP_TEST_CHAMPION_FX
    void DebugEmit(Effect effect);
#endif

}
