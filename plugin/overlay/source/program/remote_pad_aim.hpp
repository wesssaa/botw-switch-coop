#pragma once

#include <cstdint>

namespace coop::input_inject {
    /* Commandes du pilote de développement, transportées par PAD. */
    class RemotePadAim {
    public:
        static constexpr std::uint64_t Guard = 1ull << 43;
        static constexpr std::uint64_t Fire = 1ull << 42;
        static constexpr std::uint64_t ZR = 0x200;
        static constexpr std::uint64_t B = 0x2;

        struct Input {
            std::uint64_t buttons;
            bool useSticks;
        };

        constexpr Input Apply(std::uint64_t now, std::uint64_t buttons, std::uint64_t until) {
            const bool fresh = now < until;
            const bool guarded = (buttons & Guard) != 0;
            const bool draw = (buttons & ZR) != 0;
            // Après la fin du mouvement du stick, la visée reste tendue le temps de recevoir la prochaine image.
            const bool canHold = guarded && draw && (fresh || (m_Held && now - until < GraceMs));

            if (m_Cancelling) {
                if (now - m_CancelStarted < CancelMs)
                    return {ZR | B, false};
                m_Cancelling = false;
                return {0, false};
            }
            if (m_Held && fresh && guarded && (buttons & Fire) != 0 && !draw) {
                m_Held = false;
                return {0, false};
            }
            if (canHold) {
                m_Held = true;
                return {fresh ? buttons & ~(Guard | Fire) : ZR, fresh};
            }
            if (m_Held) {
                // B annule la visée avant que le jeu ne voie le relâchement de ZR.
                m_Held = false;
                m_Cancelling = true;
                m_CancelStarted = now;
                return {ZR | B, false};
            }
            return {fresh && !guarded ? buttons & ~Fire : 0, fresh && !guarded};
        }

    private:
        static constexpr std::uint64_t GraceMs = 950;
        static constexpr std::uint64_t CancelMs = 350;
        bool m_Held = false;
        bool m_Cancelling = false;
        std::uint64_t m_CancelStarted = 0;
    };
}
