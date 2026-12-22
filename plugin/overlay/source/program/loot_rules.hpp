#pragma once

#include <cstdint>
#include <string_view>

/*
 * Buit van vijanden voor twee spelers : wie krijgt er iets als de partner de laatste klap geeft ?
 *
 * Dit is de enige plek waar die keuze staat. Alleen een naam met `true` geeft beide spelers buit : de kopie van de
 * andere speler sterft dan echt (enemy_life.cpp) en laat haar eigen buit vallen. Een naam met `false`, of een naam die
 * hier niet staat, houdt het oude gedrag : een keer buit, de kopie wordt weggehaald (objects.cpp).
 * Exacte namen uit ActorInfo.product.sbyml (1.9.0), dus geen losse armen, zwakke plekken of beenplaten.
 */
namespace coop::loot_rules {

    /* AANNAMES, nog niet door de gebruiker bevestigd. */
    inline constexpr bool BlackGivesBoth = false; /* zwarte rang (Senior) */
    inline constexpr bool GoldGivesBoth = true;   /* gouden rang (Master Mode) */

    struct Rule {
        const char* m_Name;
        bool        m_Both;
    };

    inline constexpr Rule Rules[] = {
        /* Zilver : wit met paarse strepen. */
        { "Enemy_Bokoblin_Dark", true }, { "Enemy_Moriblin_Dark", true }, { "Enemy_Lizalfos_Dark", true },
        { "Enemy_Bokoblin_Gold", GoldGivesBoth }, { "Enemy_Moriblin_Gold", GoldGivesBoth }, { "Enemy_Lizalfos_Gold", GoldGivesBoth },
        { "Enemy_Bokoblin_Senior", BlackGivesBoth }, { "Enemy_Moriblin_Senior", BlackGivesBoth },
        { "Enemy_Moriblin_Senior_Volcano", BlackGivesBoth }, { "Enemy_Lizalfos_Senior", BlackGivesBoth },
        /* Lynels, elke rang. */
        { "Enemy_Lynel_Junior", true }, { "Enemy_Lynel_Junior_Mountain", true }, { "Enemy_Lynel_Middle", true },
        { "Enemy_Lynel_Senior", true }, { "Enemy_Lynel_Dark", true }, { "Enemy_Lynel_Gold", true },
        /* Hinox. Niet de Stalnox (Enemy_Giant_Bone*) : bij leven 0 valt eerst zijn oog eruit. */
        { "Enemy_Giant_Junior", true }, { "Enemy_Giant_Middle", true }, { "Enemy_Giant_Senior", true },
        /* Talus, ook de vuur- en ijssoort. Niet de kleintjes (Enemy_Golem_Little*). */
        { "Enemy_Golem_Junior", true }, { "Enemy_Golem_Middle", true }, { "Enemy_Golem_Senior", true },
        { "Enemy_Golem_Fire", true }, { "Enemy_Golem_Ice", true }, { "Enemy_Golem_Fire_R", true },
        /* Molduga. */
        { "Enemy_Sandworm", true }, { "Enemy_SandwormR", true },
    };

    constexpr bool BothGetLoot(const char* name) {
        if (name == nullptr)
            return false;
        for (const Rule& r : Rules)
            if (std::string_view(name) == r.m_Name)
                return r.m_Both;
        return false;
    }

    /* Ouder dan dit is het bericht "leven 0" geen verse dood meer (laadscherm, vijand hier nog niet geladen). Keuze. */
    inline constexpr std::uint64_t FreshUs = 3000000;

    enum class Verdict { Die, SavedState, Stale, NotSeenAlive, AlreadyLooted };

    /*
     * Mag onze kopie van een vijand uit de lijst sterven na een LIFE met waarde 0 ?
     * from : afzender, 0 = opgeslagen stand van de server (wie later binnenkomt krijgt geen oude buit).
     * seenAlive : wij zagen deze vijand hier al levend voordat het bericht kwam.
     * looted : deze vijand is hier sinds de laatste bloedmaan al gestorven.
     */
    constexpr Verdict Judge(int from, std::uint64_t ageUs, bool seenAlive, bool looted) {
        if (from <= 0)
            return Verdict::SavedState;
        if (ageUs > FreshUs)
            return Verdict::Stale;
        if (!seenAlive)
            return Verdict::NotSeenAlive;
        return looted ? Verdict::AlreadyLooted : Verdict::Die;
    }

    inline const char* Reason(Verdict v) {
        switch (v) {
            case Verdict::Die: return "mag sterven";
            case Verdict::SavedState: return "opgeslagen stand van de server";
            case Verdict::Stale: return "bericht te oud";
            case Verdict::NotSeenAlive: return "hier nog niet levend gezien";
            case Verdict::AlreadyLooted: return "hier al gestorven sinds de laatste bloedmaan";
        }
        return "?";
    }

}
