#pragma once

#if defined(COOP_TEST_RUTA) && defined(COOP_REMOTE_PAD)
#include "seqvalue.hpp"

namespace coop::ruta_telemetry {
    struct Packet {
        char m_Text[824] = {};
        std::size_t m_Size = 0;
        std::uint64_t m_Us = 0;
    };

    inline std::atomic<bool> g_Enabled { false };
    inline coop::SeqValue<Packet> g_Latest;
    /* Image (anim_state::Frames) du dernier A ajoute par la parade chronometree (bit 40 de PAD). */
    inline std::atomic<std::uint32_t> g_ParryFrame { 0 };

    void CapturePad(std::uint64_t sequence, std::uint64_t received, bool commandedA, bool appliedA);
    void OnFrame();
}
#endif
