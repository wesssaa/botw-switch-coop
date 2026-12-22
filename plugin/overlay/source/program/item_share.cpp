#include "item_share.hpp"

#include "clock.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "game.hpp"
#include "item_share_rules.hpp"
#include "net_probe.hpp"
#include "notify.hpp"
#include "saves.hpp"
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
        constexpr std::uint32_t PouchMask = (1u << 4) | (1u << 5) | (1u << 6) | (1u << 9);
        namespace rules = coop::item_share_rules;

        coop::game::PouchEntry s_Pouch[MaxPouch];
        std::uint32_t s_Known[MaxKnown];
        int s_KnownCount = 0;
        bool s_Baseline = false;
        std::uint64_t s_StageRevision = 0;
        bool s_Reloaded = false; /* eerste ronde na een laadscherm */

        /* Van de partner gekregen in deze sessie. */
        Msg s_Received[64];
        int s_ReceivedCount = 0;

        /* Tas van de vorige ronde, om te zien wat er dubbel bij komt. */
        std::uint32_t s_Before[MaxPouch];
        int s_BeforeCount = 0;
        std::uint64_t s_ChestUs = 0; /* laatste eigen kist */
        struct Double {
            char          m_Name[48] = {};
            std::uint64_t m_AtUs = 0; /* 0 = vrij */
        };
        Double s_Doubles[8];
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

        std::uint32_t BaseOf(std::uint32_t h) {
            std::uint32_t base = 0;
            return coop::config::ArmorDefence(h, base) >= 0 ? base : h;
        }

        bool Enabled(const char* name) { return rules::IsArmor(name) ? coop::config::g_ShareArmor : coop::config::g_ShareKeyItems; }

        /* Kwam er iets bij dat we al hadden ? */
        void FindDoubles(int n, std::uint64_t now) {
            for (int i = 0; i < n; i++) {
                const std::uint32_t h = NameCrc(s_Pouch[i].m_Name), base = BaseOf(h);
                int same = 0, before = 0, exact = 0, exactBefore = 0;
                for (int j = 0; j < n; j++) {
                    const std::uint32_t o = NameCrc(s_Pouch[j].m_Name);
                    same += BaseOf(o) == base;
                    exact += o == h;
                }
                for (int j = 0; j < s_BeforeCount; j++) {
                    before += BaseOf(s_Before[j]) == base;
                    exactBefore += s_Before[j] == h;
                }
                if (before == 0 || same <= before || exact <= exactBefore)
                    continue;
                bool known = false;
                for (const Double& d : s_Doubles)
                    known = known || (d.m_AtUs != 0 && std::strcmp(d.m_Name, s_Pouch[i].m_Name) == 0);
                for (Double& d : s_Doubles)
                    if (!known && d.m_AtUs == 0) {
                        std::memcpy(d.m_Name, s_Pouch[i].m_Name, sizeof(d.m_Name));
                        d.m_AtUs = now;
                        known = true;
                    }
            }
        }

        /* Dubbel uit een eigen kist, of een sleutelvoorwerp (daar is er maar een van) : het tweede gaat weer weg. */
        bool DropDoubles(std::uint64_t now) {
            for (Double& d : s_Doubles) {
                if (d.m_AtUs == 0)
                    continue;
                const bool key = rules::SharedKeyItem(d.m_Name);
                if (key || rules::FromChest(d.m_AtUs, s_ChestUs)) {
                    int before = 0, after = 0;
                    const bool ok = coop::game::RemoveInventoryItem(d.m_Name, 0, before, after) && after < before;
                    Logging.Log("[botw-coop] %s : %s hadden we al, tweede stuk %s (voorwerpen %d -> %d)", key ? "sleutelvoorwerp" : "kist", d.m_Name,
                        ok ? "weggehaald" : "NIET weggehaald", before, after);
                    d = Double {};
                    return true; /* tas is veranderd : volgende ronde opnieuw lezen */
                }
                if (now - d.m_AtUs > rules::FlagLateUs)
                    d = Double {}; /* niet uit een kist : zelf gekocht, mag */
            }
            return false;
        }

        void NoteReceived(const Msg& m) {
            for (int i = 0; i < s_ReceivedCount; i++)
                if (std::strcmp(s_Received[i].m_Name, m.m_Name) == 0)
                    return;
            if (s_ReceivedCount < 64)
                s_Received[s_ReceivedCount++] = m;
        }

        void Give(const Msg& m, int n) {
            std::uint32_t base = 0;
            const std::uint32_t h = NameCrc(m.m_Name);
            if (!rules::IsArmor(m.m_Name)) {
                base = h;
            } else if (coop::config::ArmorDefence(h, base) < 0 || base != h) {
                Logging.Log("[botw-coop] kleding : %s van J%d geweigerd (geen basiskleding)", m.m_Name, m.m_From);
                return;
            }
            if (OwnsFamily(n, base)) {
                Logging.Log("[botw-coop] kleding : %s van J%d, al in de tas", m.m_Name, m.m_From);
                Remember(h);
                return;
            }
            int before = 0, after = 0;
            const bool ok = coop::game::AddInventoryItem(m.m_Name, rules::IsArmor(m.m_Name) ? 0 : 1, before, after);
            Remember(h); /* niet terugsturen */
            Logging.Log("[botw-coop] kleding : %s van J%d %s (voorwerpen %d -> %d)", m.m_Name, m.m_From, ok && after > before ? "gekregen" : "NIET gekregen",
                before, after);
            if (ok && after > before) {
                NoteReceived(m);
                char msg[64];
                const char* shown = coop::config::ItemNameFor(h);
                std::snprintf(msg, sizeof(msg), Tr("%s van %s", "%s from %s"), shown != nullptr ? shown : m.m_Name,
                    m.m_From != 0 ? coop::net_probe::Name(m.m_From).c : Tr("je partner", "your partner"));
                coop::notify::Post(msg, coop::notify::TagExtra);
            }
        }

    }

    coop::mail::Result OnMail(std::uint64_t id, const char* line) {
        Msg m;
        int end = 0;
        bool valid = std::sscanf(line + 5, "%d %47s%n", &m.m_From, m.m_Name, &end) == 2 && line[5 + end] == '\0'
            && (line[0] == 'A' ? rules::IsArmor(m.m_Name) : rules::SharedKeyItem(m.m_Name)) && Enabled(m.m_Name);
        for (const char* c = m.m_Name; valid && *c != '\0'; c++)
            valid = (*c >= 'A' && *c <= 'Z') || (*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_';
        if (!valid)
            return coop::mail::Result::Done;
        if (s_PendingCount >= MaxPending)
            return coop::mail::Result::Later;
        m.m_Mail = id;
        s_Pending[s_PendingCount++] = m;
        return coop::mail::Result::Busy;
    }

    void MarkKnown(const char* name) {
        Remember(NameCrc(name));
    }

    void OnChestOpened(std::uint32_t flagHash) {
        s_ChestUs = coop::clock::NowUs();
        static int s_ChestLogs = 0;
        if (s_ChestLogs++ < 200)
            Logging.Log("[botw-coop] kist : %08x hier geopend, bij de partner blijft hij dicht en vol", flagHash);
    }

    void OnFrame() {
        Msg in;
        while (g_Incoming.Pop(in)) {
            if (!Enabled(in.m_Name))
                continue;
            if (s_PendingCount < MaxPending)
                s_Pending[s_PendingCount++] = in;
            else
                Logging.Log("[botw-coop] kleding : %s van J%d VERLOREN (wachtrij vol)", in.m_Name, in.m_From);
        }
        if (++s_Frames % EveryFrames != 0)
            return;
        if (!coop::config::g_ShareArmor && !coop::config::g_ShareKeyItems)
            return;
        const auto stage = coop::game::ReadLoadedStage();
        if (stage.m_Revision != s_StageRevision) {
            s_StageRevision = stage.m_Revision;
            s_Reloaded = true;
        }
        /* Partner even weg : wat we intussen krijgen, hoort hij als hij er weer is. Een relay die post bewaart krijgt het
           meteen, dan hoort hij het ook als wij er dan niet zijn. */
        if (stage.m_Revision == 0 || !coop::game::IsWorldReady()
                || (coop::session::g_Remote.Id() == 0 && !coop::mail::g_Others.load(std::memory_order_acquire)))
            return;
        /* Tas van een proef (Eventide, Zwaardproef) : wat je er nu in krijgt, ben je daarna kwijt. */
        if (coop::cutscene::IsEventActive() || coop::game::IsPouchTemporary() || coop::saves::SaveBusy())
            return;
        /* Hooguit 10 rondes wachten : bleef de kaart als open gemeld, dan werd er nooit meer kleding gedeeld. */
        static int s_MapWait = 0;
        if (coop::game::IsMapScreenOpen() && ++s_MapWait <= 10)
            return;
        s_MapWait = 0;
        const int n = coop::game::ReadPouch(s_Pouch, MaxPouch, PouchMask);
        if (n < 0)
            return;
        const std::uint64_t now = coop::clock::NowUs();
        int fresh = 0;
        for (int i = 0; i < n; i++)
            fresh += !IsKnown(NameCrc(s_Pouch[i].m_Name));
        if (!s_Baseline || (s_Reloaded && fresh > rules::MaxAfterLoad)) {
            s_KnownCount = 0;
            for (int i = 0; i < n; i++)
                Remember(NameCrc(s_Pouch[i].m_Name));
            Logging.Log("[botw-coop] kleding : tas opgenomen (%d stukken%s), nieuwe stukken worden gedeeld", s_KnownCount,
                s_Baseline ? ", andere save" : "");
            if (s_Baseline)
                s_ReceivedCount = 0;
            s_Baseline = true;
        }
        for (int i = 0; i < s_ReceivedCount;) {
            const Msg m = s_Received[i];
            if (OwnsFamily(n, NameCrc(m.m_Name))) {
                i++;
                continue;
            }
            /* Weg na een laadscherm : die save is van voor het krijgen. Anders verkocht of ingeleverd : niet teruggeven. */
            s_Received[i] = s_Received[--s_ReceivedCount];
            if (s_Reloaded && s_PendingCount < MaxPending) {
                Logging.Log("[botw-coop] kleding : %s van J%d is weg door het laden, opnieuw geven", m.m_Name, m.m_From);
                s_Pending[s_PendingCount] = m;
                s_Pending[s_PendingCount++].m_Mail = 0;   /* de post doet dit zelf ook opnieuw, met zijn eigen nummer */
            }
        }
        if (s_Reloaded)
            for (Double& d : s_Doubles)
                d = Double {};
        else
            FindDoubles(n, now);
        s_Reloaded = false;
        s_BeforeCount = n;
        for (int i = 0; i < n; i++)
            s_Before[i] = NameCrc(s_Pouch[i].m_Name);
        if (DropDoubles(now))
            return;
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
            coop::mail::Done(s_Pending[i].m_Mail);
        }
        const bool gave = s_PendingCount > 0;
        s_PendingCount = 0;
        if (gave)
            return; /* tas is veranderd : volgende ronde opnieuw lezen */
        for (int i = 0; i < n; i++) {
            const char* name = s_Pouch[i].m_Name;
            const std::uint32_t h = NameCrc(name);
            if (IsKnown(h))
                continue;
            std::uint32_t base = 0;
            const bool armor = rules::IsArmor(name);
            if (!Enabled(name) || (armor ? coop::config::ArmorDefence(h, base) < 0 || base != h : !rules::SharedKeyItem(name))) {
                Remember(h);
                Logging.Log("[botw-coop] kleding : nieuw %s, niet gedeeld (verbeterd, uitgezet of per speler)", name);
                continue;
            }
            Msg out;
            std::snprintf(out.m_Name, sizeof(out.m_Name), "%s", name);
            const bool ok = g_Outgoing.Push(out);
            if (ok)
                Remember(h);
            Logging.Log("[botw-coop] kleding : nieuw %s, naar de partner%s", out.m_Name, ok ? "" : " (wachtrij vol, zo opnieuw)");
        }
    }

}
