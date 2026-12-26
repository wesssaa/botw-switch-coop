#include "quest_share.hpp"

#include "clock.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "game.hpp"
#include "notify.hpp"
#include "quest_share_rules.hpp"
#include "minigame_guard.hpp"
#include "saves.hpp"
#include "trade_description.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cstdio>
#include <cstring>

using coop::config::Tr;

/* Meldingen worden bewust afgekapt (balk van max. 46 tekens). */
#pragma GCC diagnostic ignored "-Wformat-truncation"

namespace coop::quest_share {

    namespace {
        namespace rules = coop::quest_share_rules;

        constexpr int MaxPouch = 420;
        constexpr std::uint64_t SettleMs = 2500; /* flags.cpp ziet een vlag hooguit 1 s later */
        constexpr std::uint64_t PouchMs = 300;   /* tas lezen vlak na het gesprek : wat hij daarna opraapt is geen beloning */
        constexpr std::uint64_t RetryMs = 5000;

        coop::game::PouchEntry s_Before[MaxPouch], s_After[MaxPouch];
        int s_BeforeCount = -1;          /* -1 : geen opname */
        std::uint64_t s_IdleSince = 0;   /* einde van het laatste gesprek of filmpje */
        std::uint32_t s_Step = 0;        /* queststap van dit gesprek */
        int s_AfterCount = -1;           /* -1 : na dit gesprek nog niet gelezen */
        bool s_OtherPouch = false;       /* proef met een eigen tas (Eventide, Zwaardproef) : de tas ervoor en erna is een andere */
        bool s_Chest = false;

        std::uint32_t s_Awaiting[rules::AwaitingSlots]; /* stappen die van de partner kwamen (rond) */
        int s_AwaitingNext = 0;

        Msg s_Waiting[rules::WaitingMax];               /* nog te geven */
        int s_WaitingCount = 0;
        std::uint64_t s_NextGive = 0;

        /* Hoeveel van dit voorwerp : stuks voor een wapen, som voor een stapel. */
        int Total(const coop::game::PouchEntry* pouch, int n, const char* name, bool equipment) {
            int sum = 0;
            for (int i = 0; i < n; i++)
                if (std::strcmp(pouch[i].m_Name, name) == 0)
                    sum += equipment ? 1 : pouch[i].m_Value;
            return sum;
        }

        void SendRewards() {
            const int n = s_AfterCount;
            for (int i = 0; i < n; i++) {
                const auto& e = s_After[i];
                bool earlier = false;
                for (int j = 0; j < i && !earlier; j++)
                    earlier = std::strcmp(s_After[j].m_Name, e.m_Name) == 0;
                if (earlier)
                    continue;
                const bool equipment = rules::IsEquipment(e.m_Type);
                const int gained = Total(s_After, n, e.m_Name, equipment) - Total(s_Before, s_BeforeCount, e.m_Name, equipment);
                if (gained <= 0)
                    continue;
                Msg m;
                m.m_Flag = s_Step;
                std::snprintf(m.m_Name, sizeof(m.m_Name), "%s", e.m_Name);
                m.m_Type = e.m_Type;
                m.m_Value = equipment ? e.m_Value : 0;
                m.m_Count = gained;
                const bool shared = rules::SharedReward(m.m_Name, m.m_Type, m.m_Value, m.m_Count);
                const bool sent = shared && g_Outgoing.Push(m);
                Logging.Log("[botw-coop] quest : %08x gaf ons %s x%d -> %s", s_Step, m.m_Name, gained,
                    sent ? "ook voor de partner" : shared ? "wachtrij vol" : "niet via deze weg gedeeld");
            }
        }

        /* Gesprek of filmpje volgen : tas ervoor en erna. */
        void Watch(std::uint64_t now) {
            const bool temporary = coop::game::IsPouchTemporary();
            if (coop::cutscene::IsEventActive()) {
                if (s_BeforeCount < 0) {
                    s_BeforeCount = coop::game::ReadPouch(s_Before, MaxPouch);
                    s_Step = 0;
                    s_Chest = false;
                    s_OtherPouch = false;
                }
                s_OtherPouch = s_OtherPouch || temporary;
                s_IdleSince = 0;
                s_AfterCount = -1;
                return;
            }
            if (s_BeforeCount < 0)
                return;
            if (s_IdleSince == 0)
                s_IdleSince = now;
            s_OtherPouch = s_OtherPouch || temporary;
            if (s_AfterCount < 0 && now - s_IdleSince >= PouchMs)
                s_AfterCount = coop::game::ReadPouch(s_After, MaxPouch);
            if (now - s_IdleSince < SettleMs)
                return;
            if (s_Step != 0 && s_OtherPouch)
                Logging.Log("[botw-coop] quest : %08x met een andere tas (proef), niets doorgegeven", s_Step);
            else if (s_Step != 0 && s_Chest)
                Logging.Log("[botw-coop] quest : %08x met een kist, inhoud blijft per speler", s_Step);
            else if (s_Step != 0)
                SendRewards();
            s_BeforeCount = -1;
            s_Step = 0;
        }

        bool Give(const Msg& m) {
            const bool equipment = rules::IsEquipment(m.m_Type);
            int n = coop::game::ReadPouch(s_After, MaxPouch);
            if (n < 0)
                return false;
            const int before = Total(s_After, n, m.m_Name, equipment);
            int a = 0, b = 0;
            if (!coop::game::AddInventoryItem(m.m_Name, equipment ? m.m_Value : m.m_Count, a, b))
                return false;
            n = coop::game::ReadPouch(s_After, MaxPouch);
            if (n < 0 || Total(s_After, n, m.m_Name, equipment) <= before)
                return false;
            coop::game::SavePouchToGameData();
            return true;
        }

        void SaveOwed();

        void GiveWaiting(std::uint64_t now) {
            if (s_WaitingCount == 0 || now < s_NextGive || s_BeforeCount >= 0 || coop::saves::SaveBusy()
                    || coop::game::IsPouchTemporary())   /* wat je in de tas van een proef krijgt, ben je daarna kwijt */
                return;
            s_NextGive = now + 500;
            Msg& m = s_Waiting[0];
            if (!Give(m)) {
                static std::uint32_t s_Told = 0;
                s_NextGive = now + RetryMs;
                if (s_Told != m.m_Flag) {
                    s_Told = m.m_Flag;
                    coop::notify::Post(Tr("Questbeloning wacht: tas vol?", "Quest reward waiting: bag full?"));
                    Logging.Log("[botw-coop] quest : beloning %s van %08x past niet, later opnieuw", m.m_Name, m.m_Flag);
                }
                const Msg first = m; /* achteraan : iets anders past misschien wel */
                std::memmove(&s_Waiting[0], &s_Waiting[1], sizeof(Msg) * (s_WaitingCount - 1));
                s_Waiting[s_WaitingCount - 1] = first;
                return;
            }
            const int got = rules::IsEquipment(m.m_Type) ? 1 : m.m_Count;
            char what[128], msg[160];
            coop::transfers::DescribeItem(what, sizeof(what), coop::notify::ItemName(m.m_Name), got, 0, 0, 0);
            std::snprintf(msg, sizeof(msg), Tr("Questbeloning: %s", "Quest reward: %s"), what);
            coop::notify::Post(msg);
            Logging.Log("[botw-coop] quest : beloning %s x%d van %08x gekregen", m.m_Name, got, m.m_Flag);
            m.m_Count -= got;
            if (m.m_Count > 0)
                return;
            s_WaitingCount--;
            std::memmove(&s_Waiting[0], &s_Waiting[1], sizeof(Msg) * s_WaitingCount);
            SaveOwed();
        }

        /* Binnengekomen, nog zonder hun vlag : die wacht soms op een gesprek of op de zweefdoek. */
        Msg s_Early[rules::EarlySlots];
        int s_EarlyNext = 0;
        /* Al aangenomen beloningen (vlag en naam) : STATE stuurt ze soms nog eens. */
        constexpr int MaxTaken = 2048;   /* ruim : 457 stappen, meestal een beloning ; vergeten = dubbel geven */
        std::uint64_t s_Taken[MaxTaken];
        int s_TakenNext = 0;
        bool s_Match = false;            /* er kwam een stap of een beloning bij : opnieuw naast elkaar leggen */

        std::uint64_t KeyOf(const Msg& m) { return (static_cast<std::uint64_t>(m.m_Flag) << 32) | coop::flags::Crc32(m.m_Name); }

        bool Has(const std::uint64_t* list, int n, std::uint64_t key) {
            for (int i = 0; i < n; i++)
                if (list[i] == key)
                    return true;
            return false;
        }

        /* Uit de geladen spelstand : nog te krijgen, de server stuurt ze bij zijn stand opnieuw (saves.hpp, ReadOwed). */
        std::uint64_t s_Restored[coop::saves::MaxOwed];
        int s_RestoredCount = 0;
        bool s_LoadPending = false;      /* save gelezen, de wereld ervan nog niet geladen */
        bool s_ReadOwed = false;

        /* Van een stap uit de geladen spelstand alleen wat er nog miste ; de rest zat al in de tas. */
        bool AlreadyGiven(const Msg& m) {
            const std::uint64_t key = KeyOf(m);
            bool restored = false;
            for (int i = 0; i < s_RestoredCount; i++) {
                if (s_Restored[i] == key)
                    return false;
                restored = restored || static_cast<std::uint32_t>(s_Restored[i] >> 32) == m.m_Flag;
            }
            return restored;
        }

        bool IsAwaited(std::uint32_t flag) {
            for (const std::uint32_t f : s_Awaiting)
                if (f == flag)
                    return true;
            return false;
        }

        /* Voor de volgende save : wat er nog aan moet komen (s_Taken : is er al) en wat op plek wacht. */
        void SaveOwed() {
            if (s_LoadPending)
                return;
            static std::uint64_t keys[coop::saves::MaxOwed];
            int count = 0;
            bool all = true;
            for (int i = 0; i < s_RestoredCount; i++)
                if (!Has(s_Taken, MaxTaken, s_Restored[i]))
                    all = rules::AddOwed(keys, count, coop::saves::MaxOwed, s_Restored[i]) && all;
            for (int i = 0; i < s_WaitingCount; i++)
                all = rules::AddOwed(keys, count, coop::saves::MaxOwed, KeyOf(s_Waiting[i])) && all;
            for (const Msg& m : s_Early) /* hun stap staat er al, maar de rij was vol */
                if (m.m_Flag != 0 && IsAwaited(m.m_Flag) && !Has(s_Taken, MaxTaken, KeyOf(m)) && !AlreadyGiven(m))
                    all = rules::AddOwed(keys, count, coop::saves::MaxOwed, KeyOf(m)) && all;
            if (static bool s_Told = false; !all && !s_Told) {
                s_Told = true;
                Logging.Log("[botw-coop] quest : meer dan %d beloningen wachten, de rest staat niet in de save", coop::saves::MaxOwed);
            }
            coop::saves::SetOwed(keys, count);
        }

        void TakeIncoming() {
            Msg in;
            while (g_Incoming.Pop(in)) {
                if (!rules::SharedReward(in.m_Name, in.m_Type, in.m_Value, in.m_Count))
                    continue;
                /* Stap hier al gedaan en niet van de partner gekregen : die beloning is er al. De server stuurt ze bij elk
                   laden allemaal. */
                if (!IsAwaited(in.m_Flag) && coop::flags::Query(in.m_Flag) >= 0 && (coop::flags::Query(in.m_Flag) & 1) != 0)
                    continue;
                s_Match = true;
                bool known = false;
                for (const Msg& m : s_Early)
                    known = known || (m.m_Flag != 0 && m.m_Flag == in.m_Flag && std::strcmp(m.m_Name, in.m_Name) == 0);
                if (!known) {
                    const int slot = rules::SlotFor(s_EarlyNext, rules::EarlySlots, [](int i) { return s_Early[i].m_Flag == 0; });
                    if (s_Early[slot].m_Flag != 0)
                        Logging.Log("[botw-coop] quest : te veel beloningen zonder stap, %s van %08x vergeten", s_Early[slot].m_Name, s_Early[slot].m_Flag);
                    s_Early[slot] = in;
                    s_EarlyNext = (slot + 1) % rules::EarlySlots;
                }
            }
            if (!s_Match)
                return;
            s_Match = false;
            bool added = false;
            for (Msg& m : s_Early) {
                if (m.m_Flag == 0 || !IsAwaited(m.m_Flag))
                    continue;
                if (s_WaitingCount >= rules::WaitingMax) {
                    s_Match = true; /* straks verder ; wat hier blijft staat via SaveOwed wel in de save */
                    if (added)
                        SaveOwed();
                    return;
                }
                if (!Has(s_Taken, MaxTaken, KeyOf(m)) && !AlreadyGiven(m)) {
                    s_Taken[s_TakenNext] = KeyOf(m);
                    s_TakenNext = (s_TakenNext + 1) % MaxTaken;
                    s_Waiting[s_WaitingCount++] = m;
                    added = true;
                }
                m = Msg {};
            }
            if (added)
                SaveOwed();
        }
    }

    void OnLocalStep(std::uint32_t flag) {
        if (s_BeforeCount >= 0)
            s_Step = flag;
    }

    void OnRemoteStep(std::uint32_t flag) {
        s_Awaiting[s_AwaitingNext] = flag;
        s_AwaitingNext = (s_AwaitingNext + 1) % rules::AwaitingSlots;
        s_Match = true;
    }

    bool Measuring() { return s_BeforeCount >= 0; }

    void OnChestOpened() { s_Chest = true; }

    void OnFrame() {
        /* Een save geladen : die bepaalt wat we hebben ; de relay stuurt daarna vlaggen en beloningen opnieuw. */
        static std::uint32_t s_Loaded = 0;
        const auto loaded = static_cast<std::uint32_t>(coop::saves::ReadEvents().m_Loaded);
        if (loaded != s_Loaded) {
            s_Loaded = loaded;
            s_WaitingCount = 0;
            std::memset(s_Awaiting, 0, sizeof(s_Awaiting));
            std::memset(s_Taken, 0, sizeof(s_Taken));
            s_RestoredCount = 0;
            s_LoadPending = true;
            s_ReadOwed = false;
            s_BeforeCount = -1;   /* de tas van voor het laden zegt niets meer */
            s_Step = 0;
        }
        if (!coop::game::IsWorldReady())
            s_ReadOwed = s_LoadPending;
        if (!coop::game::IsWorldReady() || !coop::config::g_ShareRewards || coop::minigame_guard::Isolated())
            return;
        if (s_ReadOwed) {
            s_ReadOwed = s_LoadPending = false;
            s_RestoredCount = coop::saves::ReadOwed(s_Restored);
            for (int i = 0; i < s_RestoredCount; i++)
                OnRemoteStep(static_cast<std::uint32_t>(s_Restored[i] >> 32));
            if (s_RestoredCount > 0)
                Logging.Log("[botw-coop] quest : %d beloningen uit deze save wachten nog op plek in de tas", s_RestoredCount);
        }
        const std::uint64_t now = coop::clock::NowMs();
        Watch(now);
        TakeIncoming();
        GiveWaiting(now);
    }

}
