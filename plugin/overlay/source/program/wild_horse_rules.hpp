#pragma once

#include <cstdint>
#include <string_view>

/*
 * Wilde paarden : zuivere regels, nagerekend door tools/test_wild_horses.cpp.
 *
 * De kaart van 1.9.0 heeft geen gewone paarden, wel 39 punten WildHorseCreateTag. Het spel maakt daar bij het laden een groepje
 * paarden omheen, zonder nummer. Aantal en soorten zijn bij iedereen gelijk (horse_seed.hpp). Elk paard krijgt hier een nummer uit het
 * punt en zijn plek in de kring. Vier bijzondere paarden en de ezels staan wel op de kaart en houden hun eigen nummer.
 */
namespace coop::wild_horse_rules {

    struct Tag {
        std::uint32_t m_Hash;
        float m_Pos[3];
    };

    /* MainField, 1.9.0. 0x8a895052 ligt 4 m naast 0x2edccf87 en telt als dat punt. */
    inline constexpr Tag Tags[] = {
        { 0x061fa443, { -767.6f, 130.2f, 1403.5f } }, { 0x0a1fee11, { 1112.6f, 162.4f, -22.0f } },
        { 0x11273bfb, { -2151.5f, 326.8f, -1454.1f } }, { 0x131e459c, { 1949.2f, 120.8f, 2210.2f } },
        { 0x18010640, { 2179.7f, 120.9f, 1840.6f } }, { 0x24464833, { 3914.1f, 155.0f, -2658.8f } },
        { 0x2edccf87, { -1192.8f, 171.1f, 2632.5f } }, { 0x3884a1a2, { -1539.0f, 198.5f, -349.2f } },
        { 0x3c670b6f, { 3173.2f, 112.8f, 3656.4f } }, { 0x542e6a2a, { 186.7f, 164.4f, 844.8f } },
        { 0x544f6efb, { -1819.5f, 190.2f, 626.7f } }, { 0x57618766, { -1786.6f, 354.5f, -1150.6f } },
        { 0x60bc21e4, { 3926.0f, 143.7f, -2298.4f } }, { 0x6419750a, { 1784.9f, 117.9f, 2036.5f } },
        { 0x734c2603, { -641.2f, 232.5f, 3257.2f } }, { 0x7729cf70, { 1342.4f, 233.4f, 1071.6f } },
        { 0x77664649, { 380.1f, 155.5f, 3434.5f } }, { 0x7d545825, { -1810.1f, 344.4f, -2867.1f } },
        { 0x85926256, { -819.9f, 134.7f, 1181.8f } }, { 0x93bd4727, { 2673.2f, 178.5f, 1967.2f } },
        { 0x94342448, { -2503.4f, 267.7f, -1280.8f } }, { 0x97c2f91b, { 1879.1f, 120.9f, 1902.6f } },
        { 0x9befad26, { 1195.6f, 115.1f, 504.4f } }, { 0x9e079d1b, { 937.6f, 129.2f, 3514.2f } },
        { 0xa6e03401, { -1684.9f, 215.2f, -255.1f } }, { 0xa90f14f1, { 222.3f, 119.7f, 2928.4f } },
        { 0xabfc968a, { -267.0f, 133.3f, 3635.1f } }, { 0xb35aa805, { 2937.9f, 228.8f, 2425.8f } },
        { 0xb6230384, { 1489.8f, 261.1f, 1030.4f } }, { 0xbb65d6ec, { 1945.6f, 128.9f, 1710.2f } },
        { 0xc64a71cc, { -3702.9f, 249.3f, -2167.5f } }, { 0xd1e70497, { -1336.1f, 196.9f, -807.1f } },
        { 0xe0c5c98d, { 1791.5f, 119.9f, 1808.9f } }, { 0xe9ee1205, { -1148.9f, 139.2f, 142.8f } },
        { 0xeaccdbd2, { 629.5f, 152.9f, 3516.1f } }, { 0xeb176899, { 949.0f, 136.2f, 531.2f } },
        { 0xec7aac80, { 887.4f, 133.9f, 352.8f } }, { 0xf29552c0, { -270.9f, 133.7f, 1074.2f } },
    };

    inline constexpr float TagRadius = 40.0f;   /* het spel zet ze 5 m van het punt neer ; keuze, met ruimte om weg te lopen */
    inline constexpr int   MaxPerTag = 8;

    /* Nummer van het punt waar dit paard bij hoort, op de plek waar het voor het eerst gezien is. 0 = geen. */
    constexpr std::uint32_t TagAt(const float (&pos)[3]) {
        std::uint32_t best = 0;
        float bestSq = TagRadius * TagRadius;
        for (const Tag& t : Tags) {
            const float x = pos[0] - t.m_Pos[0], y = pos[1] - t.m_Pos[1], z = pos[2] - t.m_Pos[2];
            if (const float d = x * x + y * y + z * z; d < bestSq) {
                bestSq = d;
                best = t.m_Hash;
            }
        }
        return best;
    }

    constexpr const Tag* Find(std::uint32_t hash) {
        for (const Tag& t : Tags)
            if (t.m_Hash == hash)
                return &t;
        return nullptr;
    }

    constexpr std::uint32_t NumberOf(std::uint32_t tag, int index) {
        return tag ^ (0x9e3779b9u * static_cast<std::uint32_t>(index + 1));
    }

    enum class Kind { None, Herd, Placed };

    /* Herd : gewoon paard, kan van een punt komen. 21, 22 en 23 zijn die van Bokoblin-ruiters, zadels en teugels heten
       GameRomHorseSaddle_* en GameRomHorseReins_*. Placed : alleen met zijn nummer op de kaart, ook de 9 ezels bij stallen en reizigers.
       Epona (amiibo) hoort bij een speler. */
    constexpr Kind KindOf(const char* name) {
        constexpr std::string_view Prefix = "GameRomHorse";
        if (name == nullptr)
            return Kind::None;
        std::string_view rest(name);
        if (rest.starts_with("Animal_Donkey_"))
            return Kind::Placed;
        if (!rest.starts_with(Prefix))
            return Kind::None;
        rest.remove_prefix(Prefix.size());
        if (rest.empty())
            return Kind::Herd;
        if (rest.size() == 2 && rest[0] >= '0' && rest[0] <= '9' && rest[1] >= '0' && rest[1] <= '9') {
            const int n = (rest[0] - '0') * 10 + rest[1] - '0';
            return n >= 1 && n <= 20 ? Kind::Herd : Kind::None;
        }
        return rest == "00L" || rest == "Nushi" || rest == "Zelda" || rest == "Bone" ? Kind::Placed : Kind::None;
    }

    /* Naam in het bericht EAS : dit nummer is nu van de afzender. Een oudere mod kent zo'n reeks niet en doet niets. */
    inline constexpr char TakenName[] = "CoopTaken";
    inline constexpr std::uint64_t TakenEveryMs = 2000;
    inline constexpr std::uint64_t TakenForMs = 10000;

    inline constexpr float HandsRadius = 4.0f;  /* opstappen kan van iets verder dan bij een hert ; schatting */
    inline constexpr float FreeRadius = 12.0f;  /* daarna loopt het weer gelijk */

    /* Volgt dit paard de partner even niet, omdat wij erbij staan ? */
    constexpr bool InHands(bool before, float distance) { return distance < (before ? FreeRadius : HandsRadius); }

    /* Mag ons wilde paard weg nu de partner het heeft ? Staan we erbij, dan eerst kijken of we zelf aan het opstappen zijn. */
    constexpr bool MayRemove(bool ours, bool tacked, bool riding, float distance, std::uint64_t heldMs) {
        if (ours || tacked)
            return false;
        return distance >= HandsRadius || (!riding && heldMs >= 1500);
    }

}
