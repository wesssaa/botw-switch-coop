#pragma once

#include <atomic>
#include <cstdint>
#include <cstring>

#include "seqvalue.hpp"

/*
 * Wie er meespeelt : nummer (P1 is de host), kleur, bijnaam, plek en leven van elke andere speler, ook van wie niet onze maat is
 * (session::g_Remote : de ene speler die we als pop zien). De relay geeft de nummers (SEAT) en de plek van de anderen (SPOT) ;
 * van de maat komt de plek uit MTX en HP. Een oudere relay stuurt geen SEAT : dan is het nummer 0 en heeft hij geen kleur.
 * Een schrijver (netwerkdraad), lezen mag vanaf elke draad. Los te testen : tools/test_players.cpp.
 */
namespace coop::players {

    constexpr int Max = 3;                          /* anderen tegelijk */
    constexpr std::uint64_t SpotLifetimeMs = 3000;  /* zoals session::RemotePlayer : daarna telt de plek niet meer */
    constexpr std::uint64_t LifeLifetimeMs = 4000;
    constexpr std::uint64_t SilentMs = 20000;       /* zonder SEAT (oudere relay) en zo lang stil : plaats voor een ander */
    constexpr int NickHex = 192;

    /* Kleur 0xRRGGBB : P1 blauw, P2 rood, P3 groen, P4 geel. Zelfde waarden : tools/launcher/PlayerColors.cs. */
    constexpr std::uint32_t Colors[4] = { 0x4a9eff, 0xff4a42, 0x4ad760, 0xffd92e };
    constexpr std::uint32_t NoColor = 0xff7800;     /* oranje, zoals de partner voor er nummers waren */

    constexpr std::uint32_t ColorOf(int number) { return number >= 1 && number <= 4 ? Colors[number - 1] : NoColor; }

    constexpr const char* ColorName(int number, bool english) {
        constexpr const char* Nl[4] = { "blauw", "rood", "groen", "geel" };
        constexpr const char* En[4] = { "blue", "red", "green", "yellow" };
        return number < 1 || number > 4 ? "" : english ? En[number - 1] : Nl[number - 1];
    }

    struct Info {
        int  m_Id = 0;                    /* nummer van de verbinding, 0 : vak leeg */
        int  m_Number = 0;                /* spelernummer, 0 : onbekend */
        char m_Nick[NickHex + 1] = {};    /* bijnaam in hex */
    };

    struct Spot {
        int           m_Id = 0;
        float         m_Pos[3] = {};
        float         m_Forward[2] = {};  /* kijkrichting (x, z) */
        char          m_Stage[64] = {};
        std::uint64_t m_TimeMs = 0;
    };

    struct Life {
        int           m_Id = 0;
        int           m_Life = 0, m_Max = 0;   /* kwarten */
        std::uint64_t m_TimeMs = 0;
    };

    class Table {
    public:
        /* ---- Netwerkdraad ---- */

        /* SEAT. Waar : deze speler was er nog niet. */
        bool Seat(int id, int number, const char* nick, std::uint64_t now) {
            const bool known = SlotOf(id) >= 0;
            const int i = Slot(id, now);
            if (i < 0)
                return false;
            m_Work[i].m_Number = number;
            m_Seated[i] = true;
            SetNick(i, nick);
            return !known;
        }

        void Nick(int id, const char* nick, std::uint64_t now) {
            if (const int i = Slot(id, now); i >= 0)
                SetNick(i, nick);
        }

        void SetSpot(int id, const float pos[3], float forwardX, float forwardZ, const char* stage, std::uint64_t now) {
            const int i = Slot(id, now);
            if (i < 0)
                return;
            Spot s;
            s.m_Id = id;
            std::memcpy(s.m_Pos, pos, sizeof(s.m_Pos));
            s.m_Forward[0] = forwardX;
            s.m_Forward[1] = forwardZ;
            std::memcpy(s.m_Stage, stage, ::strnlen(stage, sizeof(s.m_Stage) - 1));
            s.m_TimeMs = now;
            m_Spot[i].Store(s);
        }

        void SetLife(int id, int life, int max, std::uint64_t now) {
            if (const int i = Slot(id, now); i >= 0)
                m_Life[i].Store({ id, life, max, now });
        }

        /* Net voor het eerst iets van hem gezien (een plek, dus hij is in zijn wereld) : "doet mee". */
        bool FirstSeen(int id) {
            const int i = SlotOf(id);
            if (i < 0 || m_Seen[i])
                return false;
            return m_Seen[i] = true;
        }

        bool Seen(int id) const {
            const int i = SlotOf(id);
            return i >= 0 && m_Seen[i];
        }

        /* SEAT met nummer 0, of BYE. Waar : hij stond er. */
        bool Gone(int id) {
            const int i = SlotOf(id);
            if (i < 0)
                return false;
            Empty(i);
            return true;
        }

        void Clear() {
            for (int i = 0; i < Max; i++)
                Empty(i);
            m_Own.store(0, std::memory_order_relaxed);
        }

        void SetOwn(int number) { m_Own.store(number, std::memory_order_relaxed); }

        /* ---- Elke draad ---- */

        int Own() const { return m_Own.load(std::memory_order_relaxed); }

        /* Aantal anderen in de sessie. */
        int Count() const { return m_Count.load(std::memory_order_relaxed); }

        /* Loopt op met elke speler die erbij komt. */
        int Joins() const { return m_Joins.load(std::memory_order_relaxed); }

        /* Is de speler met dit nummer er nu ? */
        bool Has(int number) const {
            Info info;
            for (int i = 0; number > 0 && i < Max; i++)
                if (At(i, info) && info.m_Number == number)
                    return true;
            return false;
        }

        bool At(int slot, Info& out) const { return Load(m_Info[slot], out) && out.m_Id != 0; }

        bool Find(int id, Info& out) const {
            for (int i = 0; id > 0 && i < Max; i++)
                if (At(i, out) && out.m_Id == id)
                    return true;
            out = {};
            return false;
        }

        int NumberOf(int id) const {
            Info info;
            return Find(id, info) ? info.m_Number : 0;
        }

        /* Verse plek ; stage : alleen in deze scene (nullptr : overal). */
        bool SpotAt(int slot, const char* stage, std::uint64_t now, Spot& out) const {
            Info info;
            return At(slot, info) && Load(m_Spot[slot], out) && out.m_Id == info.m_Id && now - out.m_TimeMs < SpotLifetimeMs
                && (stage == nullptr || std::strcmp(stage, out.m_Stage) == 0);
        }

        bool LifeAt(int slot, std::uint64_t now, Life& out) const {
            Info info;
            return At(slot, info) && Load(m_Life[slot], out) && out.m_Id == info.m_Id && now - out.m_TimeMs < LifeLifetimeMs;
        }

    private:
        template <typename T>
        static bool Load(const SeqValue<T>& value, T& out) {
            for (int attempt = 0; attempt < 8; attempt++)
                if (value.TryLoad(out))
                    return true;
            return false;
        }

        int SlotOf(int id) const {
            for (int i = 0; i < Max; i++)
                if (id > 0 && m_Work[i].m_Id == id)
                    return i;
            return -1;
        }

        /* Vak van deze speler, zo nodig een nieuw ; -1 : alles bezet. */
        int Slot(int id, std::uint64_t now) {
            int i = SlotOf(id);
            for (int k = 0; id > 0 && i < 0 && k < Max; k++)
                if (m_Work[k].m_Id == 0)
                    i = k;
            for (int k = 0; id > 0 && i < 0 && k < Max; k++)
                if (!m_Seated[k] && now - m_HeardMs[k] > SilentMs)
                    i = k;
            if (i < 0)
                return -1;
            m_HeardMs[i] = now;
            if (m_Work[i].m_Id != id) {
                m_Work[i] = {};
                m_Work[i].m_Id = id;
                m_Seated[i] = m_Seen[i] = false;
                Publish(i);
                m_Joins.fetch_add(1, std::memory_order_relaxed);
            }
            return i;
        }

        void SetNick(int i, const char* nick) {
            char clean[NickHex + 1] = {};
            std::memcpy(clean, nick, ::strnlen(nick, NickHex));
            std::memcpy(m_Work[i].m_Nick, clean, sizeof(clean));
            Publish(i);
        }

        void Empty(int i) {
            m_Work[i] = {};
            m_Seated[i] = m_Seen[i] = false;
            Publish(i);
        }

        void Publish(int i) {
            m_Info[i].Store(m_Work[i]);
            int n = 0;
            for (const Info& info : m_Work)
                n += info.m_Id != 0;
            m_Count.store(n, std::memory_order_relaxed);
        }

        Info             m_Work[Max];             /* netwerkdraad */
        bool             m_Seated[Max] = {};      /* genoemd in SEAT : blijft tot de relay zegt dat hij weg is */
        bool             m_Seen[Max] = {};
        std::uint64_t    m_HeardMs[Max] = {};
        SeqValue<Info>   m_Info[Max];
        SeqValue<Spot>   m_Spot[Max];
        SeqValue<Life>   m_Life[Max];
        std::atomic<int> m_Own { 0 }, m_Count { 0 }, m_Joins { 0 };
    };

    inline Table g_Table;

    /* Met drie of vier spelers staat overal bij wie iets is (nummer), en vragen we aan wie iets moet. */
    inline bool Many() { return g_Table.Count() >= 2; }

}
