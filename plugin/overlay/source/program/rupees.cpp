#include "rupees.hpp"
#include "minigame_guard.hpp"
#include "rupee_rules.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "flags.hpp"
#include "fountain_rules.hpp"
#include "game.hpp"
#include "notify.hpp"
#include "player_damage.hpp"
#include "saves.hpp"
#include "test_switch.hpp"
#include "worlds.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cstdio>
#include <cstring>

namespace coop::rupees {

    namespace {

        constexpr std::uint32_t Crc32(const char* s) {
            std::uint32_t crc = 0xffffffffu;
            for (; *s; ++s) {
                crc ^= static_cast<std::uint8_t>(*s);
                for (int k = 0; k < 8; k++)
                    crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
            }
            return ~crc;
        }

        constexpr std::uint32_t RupeeHash = Crc32("CurrentRupee");
        constexpr int Interval = 15; /* beelden : ~0,5 s bij 30 beelden/s */

        /* Speldraad -> netwerkdraad. */
        coop::flags::Queue<OutMsg> s_Out;

        /* Netwerkdraad : huidige verbinding (0 = geen), laatst ontvangen RUPT (ack << 32 | totaal) en een teller. */
        std::atomic<std::uint32_t> s_Session { 0 };
        std::uint32_t s_SessionCounter = 0;
        std::atomic<std::uint64_t> s_In { 0 };
        std::atomic<std::uint32_t> s_InCount { 0 };
        std::atomic<std::uint64_t> s_NetIn { 0 };   /* laatste RUPN (ack << 32 | teller) */
        std::atomic<std::uint32_t> s_NetCount { 0 };
        std::atomic<std::uint32_t> s_SentSeq { 0 }; /* hoogste volgnr dat de deur uit is */

        /* Speldraad. */
        Ledger s_Ledger;
        std::uint64_t s_Frames = 0;
        std::uint32_t s_AnnouncedSession = 0;
        std::uint64_t s_Revision = 0;
        std::uint32_t s_Load = 0;        /* spelstand waar de wereld van nu bij hoort */
        bool s_NewLoad = true;           /* er is een andere spelstand geladen sinds de laatst gelezen stand */
        bool s_OutOfWorld = true;
        std::uint32_t s_InSeen = 0;
        std::uint32_t s_NetSeen = 0;
        std::int32_t s_FountainPrice = -1;
        std::int32_t s_Arrived = -1;     /* stand op het eerste beeld na het laden van een spelstand */
        std::uint64_t s_NetWorld = 0;    /* wereld waar de eigen teller bij hoort */
        coop::saves::Money s_Marked;     /* laatst aan saves.cpp gegeven */
        int s_Logs = 0;

        constexpr int MaxLogs = 300;

        bool ReadMoney(std::int32_t& value) {
            return coop::flags::ReadSavedS32(RupeeHash, value) && value >= 0 && value <= MaxRupees;
        }

        std::uint64_t World() {
            std::uint32_t load = 0;
            coop::world_rules::Progress progress;
            return coop::saves::WorldMark(load, progress);
        }

        /* Hoeveel spullen er in de tas zitten ; -1 : niet te lezen. */
        int CountPouch() {
            static coop::game::PouchEntry s_Pouch[420];
            const int n = coop::game::ReadPouch(s_Pouch, static_cast<int>(std::size(s_Pouch)));
            int count = n < 0 ? -1 : 0;
            for (int i = 0; i < n; i++) {
                const auto& e = s_Pouch[i];
                const bool pile = e.m_Type == 2 || e.m_Type >= 7;
                if (e.m_InInventory)
                    count += pile && e.m_Value > 0 ? e.m_Value : 1;
            }
            return count;
        }

        /* Verkocht : tijdens een gesprek gingen er in de laatste twee seconden spullen uit de tas. Elke ronde. */
        bool Sold() {
            static int s_Counts[4] = { -1, -1, -1, -1 };
            if (!coop::cutscene::IsEventActive()) {
                for (int& c : s_Counts)
                    c = -1;
                return false;
            }
            const int count = CountPouch();
            bool sold = false;
            for (const int before : s_Counts)
                sold |= count >= 0 && before > count;
            for (int i = 0; i < 3; i++)
                s_Counts[i] = s_Counts[i + 1];
            s_Counts[3] = count;
            return sold;
        }

        /* Wat er net aan een gedeelde fontein betaald is ; delta : verandering van het geld in deze ronde. */
        std::int32_t PaidFountain(std::int32_t delta) {
            namespace rules = coop::fountain_rules;
            constexpr std::uint32_t HorseGod = Crc32("RevivalGreatFairy5");
            const bool talking = coop::cutscene::IsEventActive();
            std::int32_t price = -1;
            if (!coop::flags::ReadSavedS32(Crc32("AmountRupeeForNextRevivalFountain"), price))
                price = -1;
            std::int32_t paid = rules::Paid(talking, s_FountainPrice, price);
            s_FountainPrice = price;
            if (coop::config::SyncFlagGroup(HorseGod) <= 0)
                return 0; /* oudere lijst : ieder zijn eigen fonteinen */
            coop::game::PlayerState st;
            const int open = delta == -rules::HorseGodPrice && talking ? coop::flags::Query(HorseGod) : -1;
            if (paid == 0 && open >= 0 && (open & 1) == 0 && coop::game::ReadPlayer(st)) {
                float d2 = 0.0f;
                for (int i = 0; i < 3; i++)
                    d2 += (st.m_Pos[i] - rules::HorseGodSpot[i]) * (st.m_Pos[i] - rules::HorseGodSpot[i]);
                if (d2 < rules::HorseGodRange * rules::HorseGodRange)
                    paid = rules::HorseGodPrice;
            }
            if (paid != 0)
                Logging.Log("[botw-coop] rupees : %d betaald aan een fontein, die is van iedereen", paid);
            return paid;
        }

#ifdef COOP_TEST_KIT
        /* Proef (geldproef.sh) : het geld verandert zoals bij een winkel, een fontein of een vondst. Geeft wat aan een fontein ging ;
           het herkennen van een echte fontein (PaidFountain) valt hier buiten. */
        std::int32_t TestMoney(std::int32_t& current) {
            namespace test = coop::test_switch;
            const int order = test::g_Money.load(std::memory_order_acquire);
            const int kind = order / test::MoneyUnit, amount = order % test::MoneyUnit;
            if (kind < test::Buy || kind > test::Find || coop::saves::SaveBusy())
                return 0;
            const std::int32_t value = kind == test::Find ? current + amount : current - amount;
            test::g_Money.store(0, std::memory_order_release);
            const bool ok = value >= 0 && value <= MaxRupees && coop::flags::WriteSavedS32(RupeeHash, current, value);
            Logging.Log("[botw-coop] test : geld %d -> %d, %s : %s", current, value,
                kind == test::Find ? "gevonden" : kind == test::PayFountain ? "fontein" : "gekocht", ok ? "gedaan" : "GEWEIGERD");
            if (!ok)
                return 0;
            current = value;
            return kind == test::PayFountain ? amount : 0;
        }

        /* Elk beeld in de wereld : opslaan of doodgaan voor de proef. */
        void TestOrder() {
            namespace test = coop::test_switch;
            const int kind = test::g_Money.load(std::memory_order_acquire) / test::MoneyUnit;
            if (kind != test::Save && kind != test::Die)
                return;
            test::g_Money.store(0, std::memory_order_release);
            if (kind == test::Save)
                Logging.Log("[botw-coop] test : opslaan %s", coop::game::RequestAutoSave(true) ? "gevraagd" : "GEWEIGERD");
            else
                Logging.Log("[botw-coop] test : dodelijke klap %s", coop::player_damage::ApplyReaction(4000, 1, nullptr) ? "gegeven" : "GEWEIGERD");
        }
#endif

        /* Elk beeld : wat er in een opslag van nu hoort te staan. */
        void Mark() {
            std::int32_t money = 0;
            coop::saves::Money mark;
            if (!coop::saves::SaveBusy() && ReadMoney(money)) {
                mark.m_Money = money;
                if (s_Ledger.Own(money, mark.m_Net))
                    mark.m_World = World();
                if (mark.m_World != s_Marked.m_World || mark.m_Net != s_Marked.m_Net || money != s_Marked.m_Money)
                    coop::saves::SetMoney(s_Marked = mark);
            }
        }

        Step Take(std::uint32_t session, std::int32_t value, bool foreign, bool sale = false, std::int32_t paid = 0) {
            const Step step = s_Ledger.Sample(session, value, foreign, s_SentSeq.load(std::memory_order_acquire),
                [](const OutMsg& m) { return s_Out.Push(m); }, sale, paid);
            if (step == Step::Joined)
                Logging.Log("[botw-coop] rupees : binnenkomst in de gedeelde portemonnee met %d (volgnr %u)", value, s_Ledger.Seq());
            else if (step == Step::Loaded)
                Logging.Log("[botw-coop] rupees : eigen save geladen, eigen uitgaven en verkopen sinds die opslag gaan terug (volgnr %u)", s_Ledger.Seq());
            else if (step == Step::Rejoined)
                Logging.Log("[botw-coop] rupees : opnieuw verbonden, laatste gedeelde totaal %d, stand nu %d (volgnr %u)",
                    s_Ledger.Total(), value, s_Ledger.Seq());
            else if (step == Step::Sent && s_Logs < MaxLogs) {
                s_Logs++;
                Logging.Log("[botw-coop] rupees : eigen verandering %+d (stand %d, volgnr %u)", s_Ledger.LastDelta(), value, s_Ledger.Seq());
            }
            return step;
        }

    }

    void OnFrame() {
        if (!g_ShareRupees)
            return;
        const std::uint32_t session = s_Session.load(std::memory_order_acquire);
        std::uint32_t load = 0;
        coop::saves::KorokMark(load);
        const bool ready = coop::game::IsWorldReady();
        std::int32_t current = 0;
        if (!ready || load != s_Load) {
            /* De wereld gaat weg : wat er sinds de vorige ronde verdiend of betaald is telt nog mee. Wordt er een spelstand
               geladen, dan niet : die kan er al (half) in staan. */
            if (!s_OutOfWorld && load == s_Load && !coop::minigame_guard::Isolated() && ReadMoney(current))
                Take(session, current, false);
            s_OutOfWorld = true;
            s_NewLoad |= load != s_Load;
            s_Arrived = s_FountainPrice = -1;
            if (!ready)
                s_Load = load; /* pas buiten de wereld : de teller loopt al voor het laadscherm op */
            return;
        }
#ifdef COOP_TEST_KIT
        TestOrder();
#endif
        if (s_NewLoad && s_Arrived < 0 && ReadMoney(current))
            s_Arrived = current;
        const bool shared = coop::worlds::Shared();
        if (shared && !s_OutOfWorld)
            Mark();
        if (++s_Frames % Interval != 0 || !shared)
            return; /* een save die niet bij deze wereld hoort houdt zijn eigen geld */
        const auto revision = coop::game::ReadLoadedStage().m_Revision;
        if (revision == 0 || !ReadMoney(current))
            return;

        /* Terug in de wereld met een stand die niet van ons komt (andere save, nieuw spel) : opnieuw binnenkomen. */
        const bool reentered = s_OutOfWorld || revision != s_Revision;
        bool foreign = s_NewLoad || (reentered && current != s_Ledger.Seen());
        if (s_NewLoad) {
            /* Alleen zeker als de spelstand uit deze wereld komt en precies het geld heeft dat erbij opgeschreven staat. */
            const auto saved = coop::saves::LoadedMoney();
            if (saved.m_World != 0 && saved.m_World == World() && saved.m_Money == s_Arrived) {
                s_Ledger.Load(saved.m_Money, saved.m_Net);
                s_NetWorld = saved.m_World;
                foreign = false;
            } else {
                Logging.Log("[botw-coop] rupees : geladen save zonder zekere stand, er gaat niets terug");
            }
            coop::saves::SetMoney(s_Marked = {});
        }
        if (World() != s_NetWorld) {
            s_Ledger.ForgetNet(); /* de teller hoort bij een andere wereld */
            s_NetWorld = World();
        }
        s_OutOfWorld = s_NewLoad = false;
        s_Revision = revision;
        std::int32_t paid = PaidFountain(current - s_Ledger.Seen());
#ifdef COOP_TEST_KIT
        if (!foreign && session != 0)
            paid += TestMoney(current);
#endif
        const Step step = Take(session, current, foreign, Sold(), paid);
        if (step == Step::Offline || step == Step::Joined || step == Step::Loaded || step == Step::Rejoined)
            return;

        /* Het totaal eerst lezen, de teller eerst verwerken : hij komt altijd voor het totaal binnen. */
        const std::uint32_t count = s_InCount.load(std::memory_order_acquire);
        const std::uint64_t packed = s_In.load(std::memory_order_acquire);
        if (const std::uint32_t nets = s_NetCount.load(std::memory_order_acquire); nets != s_NetSeen) {
            s_NetSeen = nets;
            const std::uint64_t net = s_NetIn.load(std::memory_order_acquire);
            s_Ledger.ReceiveNet(static_cast<std::int32_t>(net & 0xffffffffu), static_cast<std::uint32_t>(net >> 32));
        }
        if (count != s_InSeen) {
            s_InSeen = count;
            s_Ledger.Receive(static_cast<std::int32_t>(packed & 0xffffffffu), static_cast<std::uint32_t>(packed >> 32));
        }
        if (!s_Ledger.Pending() || step == Step::Full /* onze eigen verandering is nog niet weg */
            || coop::cutscene::IsEventActive() || coop::saves::SaveBusy())
            return; /* later schrijven ; het totaal blijft bewaard */
        const std::int32_t value = s_Ledger.Target();
        if (value != current) {
            if (!coop::flags::WriteSavedS32(RupeeHash, current, value))
                return;
            if (s_Logs < MaxLogs) {
                s_Logs++;
                Logging.Log("[botw-coop] rupees : gedeeld totaal %d (ack %u, %d onbevestigd) : stand %d -> %d",
                    s_Ledger.Total(), s_Ledger.Ack(), s_Ledger.Unacked(), current, value);
            }
        }
        s_Ledger.Written(value);
        if (s_AnnouncedSession != session) {
            s_AnnouncedSession = session;
            char msg[48];
            std::snprintf(msg, sizeof(msg), coop::config::Tr("Rupees gedeeld: %d", "Rupees shared: %d"), static_cast<int>(value));
            coop::notify::Post(msg, coop::notify::TagExtra);
            Logging.Log("[botw-coop] rupees : eerste synchronisatie, gedeelde stand %d", value);
        }
    }

    void OnConnected() {
        if (++s_SessionCounter == 0)
            ++s_SessionCounter;
        s_Session.store(s_SessionCounter, std::memory_order_release);
    }

    void OnDisconnected() {
        s_Session.store(0, std::memory_order_release);
    }

    bool OnLine(const char* line) {
        if (std::strncmp(line, "RUPN ", 5) == 0) {
            int net = 0;
            unsigned joined = 0;
            if (g_ShareRupees && std::sscanf(line, "RUPN %d %u", &net, &joined) == 2) {
                s_NetIn.store((static_cast<std::uint64_t>(joined) << 32) | static_cast<std::uint32_t>(net), std::memory_order_release);
                s_NetCount.fetch_add(1, std::memory_order_acq_rel);
            }
            return true;
        }
        if (std::strncmp(line, "RUPT ", 5) != 0)
            return false;
        int total = -1;
        unsigned ack = 0;
        int end = 0;
        if (!g_ShareRupees || s_Session.load(std::memory_order_relaxed) == 0
            || std::sscanf(line, "RUPT %d %u%n", &total, &ack, &end) != 2 || line[end] != '\0'
            || total < 0 || total > MaxRupees)
            return true;
        s_In.store((static_cast<std::uint64_t>(ack) << 32) | static_cast<std::uint32_t>(total), std::memory_order_release);
        s_InCount.fetch_add(1, std::memory_order_acq_rel);
        return true;
    }

    int TakeLine(char* out, std::size_t size) {
        OutMsg m {};
        while (s_Out.Pop(m)) {
            if (m.m_Session != s_Session.load(std::memory_order_relaxed))
                continue; /* van een eerdere verbinding : de binnenkomst stuurt de stand opnieuw */
            /* De regel ervoor hoort bij hetzelfde volgnr ; een oudere server kent hem niet en slaat hem over. */
            char extra[40] = "";
            if (m.m_Join && !m.m_HaveOwn)
                std::snprintf(extra, sizeof(extra), "RUPW - %u\n", static_cast<unsigned>(m.m_Seq));
            else if (m.m_Join || m.m_Own != 0)
                std::snprintf(extra, sizeof(extra), "%s %d %u\n", m.m_Join ? "RUPW" : "RUPK", static_cast<int>(m.m_Own), static_cast<unsigned>(m.m_Seq));
            const int len = std::snprintf(out, size, m.m_Join ? "%sRUPJ %d %u\n" : "%sRUP %d %u\n", extra,
                static_cast<int>(m.m_Value), static_cast<unsigned>(m.m_Seq));
            if (len > 0 && static_cast<std::size_t>(len) < size) {
                s_SentSeq.store(m.m_Seq, std::memory_order_release);
                return len;
            }
        }
        return 0;
    }

}
