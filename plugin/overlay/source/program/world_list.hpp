#pragma once

#include <cstdint>

/*
 * Wat er in de gezamenlijke wereld niet meer staat (HashId's) : omgehakte bomen (trees.cpp), kapotgemaakte voorwerpen
 * (vanish.cpp). De relay bewaart de lijst en geeft hem na elke lading opnieuw ; tot die er is geldt onze eigen kopie.
 * Open adressering, zodat elke acteur in elke ronde opgezocht kan worden. Alleen spelthread.
 */
namespace coop::world_list {

    class HashSet {
    public:
        static constexpr int MaxCount = 2048; /* zelfde grens als MAX_GONE in relay.py */

        bool Has(std::uint32_t hash) const { return hash != 0 && m_Slots[Find(hash)] == hash; }
        /* false : vol. */
        bool Add(std::uint32_t hash) {
            if (hash == 0)
                return false;
            const std::uint32_t at = Find(hash);
            if (m_Slots[at] == hash)
                return true;
            if (m_Count >= MaxCount)
                return false;
            m_Slots[at] = hash;
            m_Count++;
            return true;
        }
        void Remove(std::uint32_t hash) {
            std::uint32_t at = Find(hash);
            if (hash == 0 || m_Slots[at] != hash)
                return;
            m_Slots[at] = 0;
            m_Count--;
            /* Wat erachter staat kan door dit vak heen geschoven zijn : opnieuw plaatsen. */
            for (at = (at + 1) % Size; m_Slots[at] != 0; at = (at + 1) % Size) {
                const std::uint32_t other = m_Slots[at];
                m_Slots[at] = 0;
                m_Slots[Find(other)] = other;
            }
        }
        void Clear() {
            for (std::uint32_t& slot : m_Slots)
                slot = 0;
            m_Count = 0;
        }
        int Count() const { return m_Count; }

    private:
        static constexpr std::uint32_t Size = 4096; /* macht van twee, hoogstens half vol : er is altijd een leeg vak */
        std::uint32_t Find(std::uint32_t hash) const {
            std::uint32_t at = (hash * 0x9E3779B1u) >> 20;
            while (m_Slots[at] != 0 && m_Slots[at] != hash)
                at = (at + 1) % Size;
            return at;
        }
        std::uint32_t m_Slots[Size] = {};
        int m_Count = 0;
    };

    /*
     * Net geladen : alles staat er weer, en wat daarvan mag blijven weet alleen de relay (FRSH, STATE ~1 s na het laden). Tot
     * zijn lijst er is nog niets weghalen volgens onze eigen kopie. Komt hij niet, dan geldt die kopie toch.
     */
    class ListWait {
    public:
        void Loading(std::uint64_t frame) { m_Until = frame + MaxFrames; } /* elk beeld dat de wereld niet klaar is */
        void Received() { m_Until = 0; }
        bool Waiting(std::uint64_t frame) const { return frame < m_Until; }

    private:
        static constexpr std::uint64_t MaxFrames = 300; /* ~10 s */
        std::uint64_t m_Until = 0;
    };

    /*
     * Terug wanneer het spel het zelf terugzet : wie ver genoeg weg was, vindt bij terugkomst een nieuw geladen gebied. Staat
     * iets uit de lijst er dan weer, dan vraagt REGR aan de relay of dat mag. Heeft de ander het nog weg zien zijn, dan komt
     * het opnieuw uit de lijst en gaat het hier ook weg ; anders vergeet de relay het voor allebei. Zonder antwoord : weg.
     * Alleen voor wat in deze lading al weg was ; na doodgaan of laden beslist de relay (FRSH).
     */
    class Regrow {
    public:
        enum class Answer { Remove, Ask, Wait };

        /* Weg in deze wereld, op deze plek. */
        void Note(std::uint32_t hash, const float pos[3]) {
            Item* slot = Get(hash);
            if (slot == nullptr) {
                slot = &m_Items[m_Next];
                m_Next = (m_Next + 1) % Max;
            }
            *slot = Item { hash, pos[0], pos[2], false, 0 };
        }
        /* Af en toe : waar is onze speler ? */
        void Move(const float player[3]) {
            for (Item& i : m_Items) {
                const float dx = i.m_X - player[0], dz = i.m_Z - player[2];
                i.m_Away |= i.m_Hash != 0 && dx * dx + dz * dz > Away * Away;
            }
        }
        /* Het staat er weer. Ask : nu vragen. */
        Answer See(std::uint32_t hash, std::uint64_t frame) {
            Item* i = Get(hash);
            if (i == nullptr || !i->m_Away)
                return Answer::Remove;
            if (i->m_AskedAt == 0) {
                i->m_AskedAt = frame;
                return Answer::Ask;
            }
            return frame - i->m_AskedAt < WaitFrames ? Answer::Wait : Answer::Remove;
        }
        /* Kan door het spel zelf teruggezet zijn : dan beslist See. */
        bool MayBeBack(std::uint32_t hash) {
            const Item* i = Get(hash);
            return i != nullptr && i->m_Away;
        }
        /* Antwoord van de relay : blijft weg. false : wij vroegen niets. */
        bool Keep(std::uint32_t hash) {
            Item* i = Get(hash);
            if (i == nullptr || i->m_AskedAt == 0)
                return false;
            *i = Item {};
            return true;
        }
        void Forget(std::uint32_t hash) {
            if (Item* i = Get(hash); i != nullptr)
                *i = Item {};
        }
        void Clear() {
            for (Item& i : m_Items)
                i = Item {};
        }

    private:
        struct Item {
            std::uint32_t m_Hash = 0;
            float         m_X = 0.0f, m_Z = 0.0f;
            bool          m_Away = false;
            std::uint64_t m_AskedAt = 0;
        };
        Item* Get(std::uint32_t hash) {
            for (Item& i : m_Items)
                if (hash != 0 && i.m_Hash == hash)
                    return &i;
            return nullptr;
        }
        static constexpr int           Max = 256;
        static constexpr float         Away = 300.0f;    /* m : dichterbij herlaadt het spel het gebied niet */
        static constexpr std::uint64_t WaitFrames = 150; /* op antwoord van de relay */
        Item m_Items[Max] = {};
        int  m_Next = 0;
    };

}
