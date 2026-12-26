#pragma once

#include <atomic>
#include <cstdint>
#include <cstring>

#include "players.hpp"
#include "session.hpp"

/*
 * Een pop voor elke speler (V1.2). De pop van de maat (session::g_Remote) is en blijft remote_actor.cpp met zijn hulpbestanden. Voor de
 * derde en vierde speler worden diezelfde bestanden nog twee keer gebouwd, met eigen variabelen (pop_copy.hpp). Bij twee spelers
 * gebeurt hier niets.
 *
 * De relay stuurt van iemand die niet onze maat is, maar wel in dezelfde scene staat, dezelfde regels met "POP " ervoor (CAP POPS).
 * Wordt hij onze maat, dan blijft zijn kopie staan tot de gewone pop zijn kleren aan heeft : zo knippert hij niet.
 */
#ifndef COOP_POP
#define COOP_POP 1   /* 1 : de pop van de maat ; pop2.cpp en pop3.cpp zetten 2 en 3 */
#endif

namespace coop::pops {

    constexpr int Extra = coop::players::Max - 1;

    /* Een kopie van de popbestanden. */
    struct Instance {
        bool (*m_Receive)(const char* line, bool live);  /* netwerkdraad */
        void (*m_Forget)();                              /* netwerkdraad : hij is weg, of het vak krijgt een ander */
        void (*m_OnFrame)();                             /* speldraad */
        bool (*m_Pos)(float out[3]);                     /* speldraad */
        void (*m_Hit)(int level, const float attacker[3], int windowMs); /* remote_actor::PredictHitReaction */
    };
    extern const Instance g_pop2, g_pop3;

    /* ---- Netwerkdraad ---- */
    void Receive(const char* line);              /* wat na "POP " staat */
    void Direct(const char* line);               /* gewone regel : ook voor de kopie die er van deze speler nog staat */
    void Gone(int id);
    void Clear();

    /* ---- Speldraad ---- */
    void OnFrame();
    /* Plek van de kopie in dit vak en van wie hij is ; onwaar als er geen staat. */
    bool At(int slot, int& id, float out[3]);
    /* Plek van de pop van deze speler, wie het ook is. Vlak na een wissel van maat staat van hem soms alleen de kopie er nog. */
    bool PosOf(int id, float out[3]);
    /* Van wie kwam de klap die `except` op deze plek kreeg ? from is al onze eigen plek ; met elkaar raken aan en meer dan twee
       spelers wordt het de speler die het dichtst bij hem staat. */
    void NearestAttacker(const float at[3], int except, float (&from)[3]);
    /* Wij raakten deze speler (pvp.cpp) : zijn pop reageert meteen, ook als hij de maat is. */
    void Hit(int id, int level, const float attacker[3], int windowMs = 0);

    /*
     * Wapens van de poppen zijn losse acteurs die op naam worden gezocht, en twee spelers dragen vaak hetzelfde. Elke pop zegt hier
     * welke van hem zijn. name : ook waar een lege plek op die naam wacht (nullptr : alleen wat er al staat).
     */
    using ClaimsFn = bool (*)(std::uintptr_t actor, const char* name);
    /* m tot de dichtste vlam aan een wapen van welke speler ook, heel groot als er geen is (weapons.cpp, FlameAt). Speldraad. */
    using FlameFn = float (*)(const float pos[3]);
    inline FlameFn g_Flames[coop::players::Max] = {};
    inline float FlameDistance(const float pos[3]) {
        float nearest = 1e6f;
        for (const FlameFn flame : g_Flames)
            if (flame != nullptr)
                if (const float distance = flame(pos); distance < nearest)
                    nearest = distance;
        return nearest;
    }
    /* Kleren laden : het spel doet het stuk voor stuk (ruim 1100 reeksbestanden per stuk). Een pop tegelijk, dan is de eerste snel
       compleet in plaats van alle drie pas op het laatst. Speldraad. */
    inline int g_DressTurn = 0;
    inline std::uint64_t g_DressTurnMs = 0;
    constexpr std::uint64_t DressTurnMs = 10000; /* daarna mag de volgende, ook als deze nog bezig is */
    inline bool TakeDressTurn(int pop, std::uint64_t now) {
        if (g_DressTurn == pop)
            return true;
        if (g_DressTurn != 0 && now - g_DressTurnMs < DressTurnMs)
            return false;
        g_DressTurn = pop;
        g_DressTurnMs = now;
        return true;
    }
    inline void EndDressTurn(int pop) {
        if (g_DressTurn == pop)
            g_DressTurn = 0;
    }
    inline ClaimsFn g_Claims[coop::players::Max] = {};
    inline bool Claimed(std::uintptr_t actor, const char* name) {
        for (const ClaimsFn claims : g_Claims)
            if (claims != nullptr && claims(actor, name))
                return true;
        return false;
    }

}
