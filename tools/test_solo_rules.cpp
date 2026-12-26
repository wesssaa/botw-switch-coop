// Test van solo_rules.hpp : bij het compileren al uitgevoerd (static_assert).
#include "../plugin/overlay/source/program/solo_rules.hpp"
#include "../plugin/overlay/source/program/loot_rules.hpp"

using namespace coop::solo_rules;

// Elke rang van de Lynel, ook die van een opdracht.
static_assert(IsSolo("Enemy_Lynel_Junior") && IsSolo("Enemy_Lynel_Junior_Mountain") && IsSolo("Enemy_Lynel_Middle")
    && IsSolo("Enemy_Lynel_Senior") && IsSolo("Enemy_Lynel_Dark") && IsSolo("Enemy_Lynel_Gold"));
static_assert(IsLynel("Enemy_Lynel_Gold") && !IsLynel("Enemy_Giant_Junior") && !IsLynel(nullptr));
// Hinox, Stalnox, Talus, Molduga, lopende Guardian, krachtproef.
static_assert(IsSolo("Enemy_Giant_Junior") && IsSolo("Enemy_Giant_Bone") && IsSolo("Enemy_Golem_Middle") && IsSolo("Enemy_Golem_Fire_R")
    && IsSolo("Enemy_Sandworm") && IsSolo("Enemy_SandwormR") && IsSolo("Enemy_Guardian_A") && IsSolo("Enemy_Guardian_Mini_Senior")
    && IsSolo("Enemy_Guardian_Mini_Middle") && IsSolo("Enemy_Guardian_Mini_Junior"));
// Blijft gedeeld.
static_assert(!IsSolo("Enemy_Golem_Little") && !IsSolo("Enemy_Golem_Little_Ice") && !IsSolo("Enemy_Guardian_A_Fixed_Moss")
    && !IsSolo("Enemy_Guardian_B") && !IsSolo("Enemy_Guardian_C") && !IsSolo("Enemy_Guardian_Mini_Baby")
    && !IsSolo("Enemy_Guardian_Mini_Baby_Dark") && !IsSolo("Enemy_Guardian_Mini_Junior_Dark") && !IsSolo("Enemy_Bokoblin_Dark")
    && !IsSolo("Enemy_Moriblin_Senior") && !IsSolo("Enemy_SiteBoss_Bow_Castle") && !IsSolo("Enemy_Ganon") && !IsSolo("Lynel")
    && !IsSolo("") && !IsSolo(nullptr));
// Een baas die eerst voor allebei stierf, is nu los : dezelfde namen.
static_assert([] {
    for (const auto& r : coop::loot_rules::Rules)
        if (r.m_Both && !IsSolo(r.m_Name) && std::string_view(r.m_Name).find("_Dark") == std::string_view::npos
            && std::string_view(r.m_Name).find("_Gold") == std::string_view::npos)
            return false;
    return true;
}());

// De partner is klaar met de zijne.
static_assert(KeepOwn(10.0f, NeverHit, false));               // wij staan erbij
static_assert(KeepOwn(KeepRadius, NeverHit, false) && !KeepOwn(KeepRadius + 1.0f, NeverHit, false));
static_assert(KeepOwn(140.0f, FightUs - 1, false));           // even weggerend midden in het gevecht
static_assert(!KeepOwn(140.0f, FightUs, false));              // gevlucht : gewoon weg
static_assert(!KeepOwn(10.0f, NeverHit, true));               // later binnengekomen of herladen : al verslagen
static_assert(KeepOwn(10.0f, 1000000, true));                 // stand van de server midden in ons gevecht

// Samen : allebei net geraakt en dichtbij ; blijven is ruimer dan beginnen.
static_assert(Fights(60.0f, JoinUs - 1, false) && !Fights(61.0f, 0, false) && !Fights(5.0f, JoinUs, false) && !Fights(5.0f, NeverHit, false));
static_assert(Fights(80.0f, StayUs - 1, true) && !Fights(81.0f, 0, true) && !Fights(5.0f, StayUs, true));
static_assert(DiesTogether("Enemy_Lynel_Dark") && DiesTogether("Enemy_Giant_Bone") && DiesTogether("Enemy_Guardian_A")
    && !DiesTogether("Enemy_Guardian_Mini_Senior") && !DiesTogether("Enemy_Bokoblin_Junior") && !DiesTogether(nullptr));

// Schade van de server, in volgorde.
constexpr bool Is(Shared s, int life, int report) { return s.m_Life == life && s.m_Report == report; }
static_assert(Is(Share(1000, 0, 0, 0, true), 1000, 0));
static_assert(Is(Share(1000, 0, 0, 150, true), 850, 0));
static_assert(Is(Share(100, 0, 0, 150, true), 0, 0));        // nooit onder 0
static_assert(Is(Share(1000, 0, 400, 0, false), 400, 0));    // begin : het laagste leven
static_assert(Is(Share(350, 0, 400, 0, false), 350, 50));    // wij sloegen nog 50 na onze melding : aan de ander melden
static_assert(Is(Share(350, 0, 400, 30, false), 320, 50));   // ... en zijn klap daarna telt ook
static_assert(Is(Share(900, 100, 800, 25, true), 775, 0));   // een derde komt erbij : niets dubbel
static_assert(Is(Share(850, 100, 800, 0, true), 750, 0));    // onze klap was al gemeld en onderweg
static_assert(Is(Share(900, 0, 300, 0, true), 300, 0));      // de derde had er al meer af

// Nooit omhoog, wat er ook komt.
static_assert([] {
    for (int life = 1; life <= 60; life += 7)
        for (int before = 0; before <= 20; before += 5)
            for (int pool = 0; pool <= 60; pool += 6)
                for (int after = 0; after <= 20; after += 5)
                    for (bool joined : { false, true })
                        if (Share(life, before, pool, after, joined).m_Life > life)
                            return false;
    return true;
}());

// Twee spelers die tegelijk slaan terwijl het begint, komen op hetzelfde leven uit.
static_assert([] {
    for (int a = 0; a <= 100; a += 10)
        for (int b = 0; b <= 100; b += 10) {
            const int pool = 500; // allebei gemeld : 500 en 700 ; daarna sloegen ze nog a en b
            const auto first = Share(500 - a, 0, pool, 0, false), second = Share(700 - b, 0, pool, 0, false);
            if (first.m_Life - second.m_Report != second.m_Life - first.m_Report)
                return false;
        }
    return true;
}());

// Molduga : zwemmen over een duin is geen sprong, uit het zand komen wel.
static_assert([] {
    Surface s;
    float y = 100.0f;
    for (int i = 0; i < 50; i++)
        if (s.Out(y += 0.8f, 0.2f)) // 4 m/s omhoog
            return false;
    if (!s.Out(y + 4.0f, 0.2f))
        return false;
    for (int i = 0; i < 40; i++)    // verdoofd op het zand : 8 s lang nog boven
        if (!s.Out(y + 5.5f, 0.2f))
            return false;
    return !s.Out(y, 0.2f);         // weer onder
}());
// Na een sprong hoger het duin op : niet voor altijd "boven".
static_assert([] {
    Surface s;
    s.Out(100.0f, 0.2f);
    if (!s.Out(108.0f, 0.2f))
        return false;
    for (int i = 0; i < 100; i++)
        s.Out(104.0f, 0.2f);
    return !s.Out(104.0f, 0.2f);
}());
// Komt hij niet boven, dan valt hij toch ; en zelf teruggekregen leven wist "verslagen" niet.
static_assert(MayFall(true, 0) && !MayFall(false, BurrowWaitMs - 1) && MayFall(false, BurrowWaitMs));
static_assert(Restarted(5, 1, false) && !Restarted(5, 1, true) && !Restarted(1, 1, false));
// Verslagen door een ander : blijven, hoe ver hij ook zwemt. Talus en Stalnox eerst laten opstaan.
static_assert(Fights(300.0f, NeverHit, true, true) && !Fights(300.0f, 0, false, true) && !Fights(300.0f, 0, true, false));
static_assert(!Risen("Enemy_Golem_Junior", RiseMs - 1) && Risen("Enemy_Golem_Junior", RiseMs) && !Risen("Enemy_Giant_Bone", 0)
    && Risen("Enemy_Giant_Junior", 0) && Risen("Enemy_Lynel_Senior", 0) && Risen("Enemy_Sandworm", 0));
static_assert(Burrows("Enemy_SandwormR") && !Burrows("Enemy_Giant_Senior") && !Burrows(nullptr));

// De melding past in de banner (46 tekens) en noemt de goede baas.
static_assert(std::string_view(TogetherText("Enemy_Lynel_Senior", false)) == "Samen tegen de Lynel"
    && std::string_view(TogetherText("Enemy_Giant_Bone", false)) == "Samen tegen de Stalnox"
    && std::string_view(TogetherText("Enemy_Giant_Middle", true)) == "Fighting the Hinox together"
    && std::string_view(TogetherText("Enemy_Golem_Ice", false)) == "Samen tegen de Talus"
    && std::string_view(TogetherText("Enemy_Sandworm", true)) == "Fighting the Molduga together"
    && std::string_view(TogetherText("Enemy_Guardian_A", false)) == "Samen tegen de Guardian");

int main() { return 0; }
