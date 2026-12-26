#include "pops.hpp"

#include "clock.hpp"
#include "config.hpp"
#include "gear.hpp"
#include "pvp.hpp"
#include "remote_actor.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cstdio>
#include <cstdlib>

namespace coop::pops {

    namespace {
        static_assert(Extra == 2);
        constexpr const Instance* Copies[Extra] = { &g_pop2, &g_pop3 };

        struct Slot {
            std::atomic<int> m_Id { 0 };         /* netwerkdraad schrijft */
            std::atomic<int> m_Release { 0 };    /* speldraad : deze speler heeft nu de gewone pop */
            int m_ShownFrames = 0;               /* speldraad */
            bool m_Used = false;                 /* speldraad : dan blijft hij draaien, ook om op te ruimen */
        };
        Slot s_Slots[Extra];
        std::atomic<bool> s_Any { false };
        int s_Logs = 0;

        constexpr int ShownFrames = 5;           /* zo lang moet de gewone pop er staan voor de kopie weg mag */

        int IdOf(const char* line) {
            const char* const space = std::strchr(line, ' ');
            return space != nullptr ? std::atoi(space + 1) : 0;
        }

        int Find(int id) {
            for (int i = 0; id > 0 && i < Extra; i++)
                if (s_Slots[i].m_Id.load(std::memory_order_relaxed) == id)
                    return i;
            return -1;
        }

        void Free(int i, const char* why) {
            if (s_Logs++ < 200)
                Logging.Log("[botw-coop] poppen : pop %d van J%d weg (%s)", i + 2, s_Slots[i].m_Id.load(std::memory_order_relaxed), why);
            Copies[i]->m_Forget();
            s_Slots[i].m_Id.store(0, std::memory_order_release);
        }

        /* Vak voor een nieuwe speler. Alles bezet (vier spelers) : dan het vak van wie intussen onze maat is. */
        int Take(int id) {
            for (int i = 0; i < Extra; i++)
                if (const int old = s_Slots[i].m_Id.load(std::memory_order_relaxed); old != 0 && old == coop::session::g_Remote.Id()
                    && s_Slots[1 - i].m_Id.load(std::memory_order_relaxed) != 0)
                    Free(i, "plaats voor een ander");
            for (int i = 0; i < Extra && i < coop::config::g_OtherPops; i++)
                if (s_Slots[i].m_Id.load(std::memory_order_relaxed) == 0) {
                    Copies[i]->m_Forget();
                    s_Slots[i].m_Release.store(0, std::memory_order_relaxed);
                    s_Slots[i].m_Id.store(id, std::memory_order_release);
                    s_Any.store(true, std::memory_order_release);
                    if (s_Logs++ < 200)
                        Logging.Log("[botw-coop] poppen : J%d (P%d) krijgt pop %d", id, coop::players::g_Table.NumberOf(id), i + 2);
                    return i;
                }
            return -1;
        }
    }

    void Receive(const char* line) {
        const int id = IdOf(line);
        int i = Find(id);
        if (std::strncmp(line, "BYE ", 4) == 0) {
            if (i >= 0)
                Free(i, "andere scene of weg");
            return;
        }
        /* Een vak begint bij zijn plek : de relay stuurt die eerst, en daarna alles wat bij hem hoort. */
        if (i < 0 && id > 0 && id != coop::session::g_LocalId && std::strncmp(line, "MTX ", 4) == 0)
            i = Take(id);
        if (i >= 0)
            Copies[i]->m_Receive(line, true);
    }

    void Direct(const char* line) {
        if (!s_Any.load(std::memory_order_relaxed))
            return;
        const int i = Find(IdOf(line));
        if (i < 0)
            return;
        if (s_Slots[i].m_Release.load(std::memory_order_acquire) == s_Slots[i].m_Id.load(std::memory_order_relaxed))
            Free(i, "hij heeft nu de gewone pop");
        else
            Copies[i]->m_Receive(line, true);
    }

    void Gone(int id) {
        if (const int i = Find(id); i >= 0)
            Free(i, "speler weg");
    }

    void Clear() {
        for (int i = 0; i < Extra; i++)
            if (s_Slots[i].m_Id.load(std::memory_order_relaxed) != 0)
                Free(i, "verbinding dicht");
    }

    void OnFrame() {
        if (!s_Any.load(std::memory_order_acquire))
            return;
        for (int i = 0; i < Extra; i++) {
            Slot& slot = s_Slots[i];
            const int id = slot.m_Id.load(std::memory_order_acquire);
            slot.m_Used |= id != 0;
            if (!slot.m_Used)
                continue;
            Copies[i]->m_OnFrame();
            float pos[3];
            const bool shown = id != 0 && id == coop::session::g_Remote.Id()
                && (!Copies[i]->m_Pos(pos) || (coop::remote_actor::PuppetPos(pos) && coop::gear::Dressed()));
            slot.m_ShownFrames = shown ? slot.m_ShownFrames + 1 : 0;
            if (slot.m_ShownFrames >= ShownFrames)
                slot.m_Release.store(id, std::memory_order_release);
        }
    }

    bool At(int slot, int& id, float out[3]) {
        id = s_Slots[slot].m_Id.load(std::memory_order_acquire);
        return id != 0 && id != coop::session::g_Remote.Id() && Copies[slot]->m_Pos(out);
    }

    bool PosOf(int id, float out[3]) {
        if (id == 0)
            return false;
        if (id == coop::session::g_Remote.Id() && coop::remote_actor::PuppetPos(out))
            return true;
        const int i = Find(id);
        return i >= 0 && Copies[i]->m_Pos(out);
    }

    void NearestAttacker(const float at[3], int except, float (&from)[3]) {
        if (!coop::pvp::g_FriendlyFire.load(std::memory_order_relaxed) || !coop::players::Many())
            return;
        const auto far = [at](const float p[3]) {
            const float dx = p[0] - at[0], dy = p[1] - at[1], dz = p[2] - at[2];
            return dx * dx + dy * dy + dz * dz;
        };
        coop::players::Info info;
        for (int i = 0; i < coop::players::Max; i++) {
            float pos[3];
            if (coop::players::g_Table.At(i, info) && info.m_Id != except && PosOf(info.m_Id, pos) && far(pos) < far(from))
                std::memcpy(from, pos, sizeof(from));
        }
    }

    void Hit(int id, int level, const float attacker[3], int windowMs) {
        float pos[3];
        if (id == coop::session::g_Remote.Id() && (Find(id) < 0 || coop::remote_actor::PuppetPos(pos)))
            coop::remote_actor::PredictHitReaction(level, attacker, windowMs);
        else if (const int i = Find(id); i >= 0)
            Copies[i]->m_Hit(level, attacker, windowMs);
    }

}
