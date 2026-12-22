#include "item_share.hpp"

#include "config.hpp"
#include "cutscene.hpp"
#include "game.hpp"
#include "net_probe.hpp"
#include "notify.hpp"
#include "session.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cstdint>
#include <cstdio>
#include <cstring>

using coop::config::Tr;

/* Meldingen worden bewust afgekapt (balk van max. 46 tekens). */
#pragma GCC diagnostic ignored "-Wformat-truncation"

namespace coop::item_share {

    namespace {

        constexpr int EveryFrames = 60;
        constexpr int MaxPouch = 200;
        constexpr int MaxKnown = 256;
        constexpr int MaxPending = 32;
        constexpr std::uint32_t ArmorMask = (1u << 4) | (1u << 5) | (1u << 6);

        coop::game::PouchEntry s_Pouch[MaxPouch];
        std::uint32_t s_Known[MaxKnown];
        int s_KnownCount = 0;
        bool s_Baseline = false;
        int s_LastPartner = 0;
        std::uint64_t s_Frames = 0;

        /* Recus, en attente d'un moment ou le monde est pret. */
        Msg s_Pending[MaxPending];
        int s_PendingCount = 0;

        std::uint32_t NameCrc(const char* s) {
            std::uint32_t crc = 0xffffffffu;
            for (; *s; ++s) {
                crc ^= static_cast<std::uint8_t>(*s);
                for (int k = 0; k < 8; k++)
                    crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
            }
            return ~crc;
        }

        bool IsKnown(std::uint32_t h) {
            for (int i = 0; i < s_KnownCount; i++)
                if (s_Known[i] == h)
                    return true;
            return false;
        }

        void Remember(std::uint32_t h) {
            if (!IsKnown(h) && s_KnownCount < MaxKnown)
                s_Known[s_KnownCount++] = h;
        }

        /* Heeft de speler een kledingstuk uit deze keten (basis baseHash), in welke versie ook ? n = gelezen tas. */
        bool OwnsFamily(int n, std::uint32_t baseHash) {
            for (int i = 0; i < n; i++) {
                std::uint32_t base = 0;
                const std::uint32_t h = NameCrc(s_Pouch[i].m_Name);
                if (h == baseHash || (coop::config::ArmorDefence(h, base) >= 0 && base == baseHash))
                    return true;
            }
            return false;
        }

        void Give(const Msg& m, int n) {
            std::uint32_t base = 0;
            const std::uint32_t h = NameCrc(m.m_Name);
            if (coop::config::ArmorDefence(h, base) < 0 || base != h) {
                Logging.Log("[botw-coop] kleding : %s van J%d geweigerd (geen basiskleding)", m.m_Name, m.m_From);
                return;
            }
            if (OwnsFamily(n, base)) {
                Logging.Log("[botw-coop] kleding : %s van J%d, al in de tas", m.m_Name, m.m_From);
                Remember(h);
                return;
            }
            int before = 0, after = 0;
            const bool ok = coop::game::AddInventoryItem(m.m_Name, 0, before, after);
            Remember(h); /* niet terugsturen */
            Logging.Log("[botw-coop] kleding : %s van J%d %s (voorwerpen %d -> %d)", m.m_Name, m.m_From, ok && after > before ? "gekregen" : "NIET gekregen",
                before, after);
            if (ok && after > before) {
                char msg[64];
                const char* shown = coop::config::ItemNameFor(h);
                std::snprintf(msg, sizeof(msg), Tr("%s van %s", "%s from %s"), shown != nullptr ? shown : m.m_Name, coop::net_probe::Name(m.m_From).c);
                coop::notify::Post(msg);
            }
        }

    }

    void OnFrame() {
        Msg in;
        while (g_Incoming.Pop(in)) {
            if (!coop::config::g_ShareArmor)
                continue;
            if (s_PendingCount < MaxPending)
                s_Pending[s_PendingCount++] = in;
        }
        if (++s_Frames % EveryFrames != 0)
            return;
        const int partner = coop::session::g_Remote.Id();
        if (!coop::config::g_ShareArmor || !coop::game::IsWorldReady() || partner == 0) {
            s_Baseline = false; /* na een laadbeurt of verbinding : tas opnieuw opnemen */
            if (partner == 0)
                s_PendingCount = 0;
            return;
        }
        if (coop::cutscene::IsEventActive())
            return;
        /* Hooguit 10 rondes wachten : bleef de kaart als open gemeld, dan werd er nooit meer kleding gedeeld. */
        static int s_MapWait = 0;
        if (coop::game::IsMapScreenOpen() && ++s_MapWait <= 10)
            return;
        s_MapWait = 0;
        const int n = coop::game::ReadPouch(s_Pouch, MaxPouch, ArmorMask);
        if (n < 0)
            return;
        if (!s_Baseline || partner != s_LastPartner) {
            s_KnownCount = 0;
            for (int i = 0; i < n; i++)
                Remember(NameCrc(s_Pouch[i].m_Name));
            s_Baseline = true;
            s_LastPartner = partner;
            Logging.Log("[botw-coop] kleding : tas opgenomen (%d stukken), nieuwe stukken worden gedeeld", s_KnownCount);
        }
        /* Zelfde stuk twee keer in deze ronde (dubbel ontvangen) : de tas is hierboven een keer gelezen, dus de tweede
           keer zou OwnsFamily het nieuwe stuk niet zien en kwam het er dubbel bij. */
        for (int i = 0; i < s_PendingCount; i++) {
            bool repeated = false;
            for (int j = 0; j < i && !repeated; j++)
                repeated = std::strcmp(s_Pending[j].m_Name, s_Pending[i].m_Name) == 0;
            if (repeated)
                Logging.Log("[botw-coop] kleding : %s van J%d dubbel ontvangen, een keer gegeven", s_Pending[i].m_Name, s_Pending[i].m_From);
            else
                Give(s_Pending[i], n);
        }
        const bool gave = s_PendingCount > 0;
        s_PendingCount = 0;
        if (gave)
            return; /* tas is veranderd : volgende ronde opnieuw lezen */
        for (int i = 0; i < n; i++) {
            const std::uint32_t h = NameCrc(s_Pouch[i].m_Name);
            if (IsKnown(h))
                continue;
            Remember(h);
            std::uint32_t base = 0;
            if (coop::config::ArmorDefence(h, base) < 0 || base != h) {
                Logging.Log("[botw-coop] kleding : nieuw %s, niet gedeeld (verbeterd of onbekend)", s_Pouch[i].m_Name);
                continue;
            }
            Msg out;
            std::snprintf(out.m_Name, sizeof(out.m_Name), "%s", s_Pouch[i].m_Name);
            const bool ok = g_Outgoing.Push(out);
            Logging.Log("[botw-coop] kleding : nieuw %s, naar de partner%s", out.m_Name, ok ? "" : " (wachtrij vol)");
        }
    }

}
