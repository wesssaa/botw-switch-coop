// Proeven van de regels voor elkaar raken (plugin pvp_rules.hpp), berekend door de compiler zoals test_pvp_geom.cpp :
// aarch64-none-elf-g++ -std=gnu++23 -fsyntax-only
#include "../plugin/overlay/source/program/pvp_rules.hpp"

#include <initializer_list>

using namespace coop::pvp::rules;

#define Check(what, ok) if (!(ok)) return __LINE__

consteval int Run() {
    const std::uint64_t now = 100000;
    // Elke mogelijke toestand van de geraakte speler.
    for (int bits = 0; bits < 128; bits++) {
        Victim v;
        v.m_Alive = (bits & 1) == 0;
        v.m_Running = (bits & 2) == 0;
        v.m_HostAway = (bits & 4) != 0;
        v.m_ReadyMs = (bits & 8) != 0 ? now - 10 : 1;
        v.m_RevivedMs = (bits & 16) != 0 ? now - 10 : 0;
        v.m_FellMs = (bits & 32) != 0 ? now - 10 : 0;
        v.m_DodgeMs = (bits & 64) != 0 ? now - 10 : 0;
        for (int kind = -1; kind <= 6; kind++)
            if (kind != Natural)
                Check("UIT : zwaard, pijl en geworpen wapen tellen nooit", Judge(false, kind, v, now) == Verdict::Off);
        for (const bool on : { false, true })
            Check("steen of kist : AAN en UIT gelijk, alleen niet als hij al dood is",
                  Judge(on, Natural, v, now) == (v.m_Alive ? Verdict::Hit : Verdict::Dead));
        for (int kind = Melee; kind <= Thrown; kind++) {
            const bool safe = (bits & (kind == Melee ? 127 : 63)) != 0;
            Check("AAN : raak, behalve in een beschermde toestand", (Judge(true, kind, v, now) == Verdict::Hit) == !safe);
        }
    }
    Check("onbekende soort telt ook met AAN niet", !Passes(true, 0) && !Passes(true, 5));

    Victim v;
    v.m_ReadyMs = 1;
    v.m_FellMs = now - 2000;
    Check("ligt nog", Judge(true, Melee, v, now) == Verdict::Down);
    v.m_UpMs = now - 1400;
    Check("staat net op", Judge(true, Arrow, v, now) == Verdict::Down);
    v.m_UpMs = now - 1600;
    Check("staat weer : raak", Judge(true, Melee, v, now) == Verdict::Hit);
    v.m_DodgeMs = now - 100;
    Check("een pijl ontwijk je niet met een zijsprong", Judge(true, Melee, v, now) == Verdict::Dodged && Judge(true, Arrow, v, now) == Verdict::Hit);
    v.m_DodgeMs = 0;
    v.m_RevivedMs = now - 2999;
    Check("net gered", Judge(true, Melee, v, now) == Verdict::Revived);
    v.m_RevivedMs = now - 3000;
    Check("daarna weer raak", Judge(true, Melee, v, now) == Verdict::Hit);

    v.m_RevivedMs = 0;
    v.m_HitMs = now;
    Check("vijf klappen in een beeld zijn er een, een pijl telt wel", Judge(true, Melee, v, now) == Verdict::JustHit && Judge(true, Arrow, v, now) == Verdict::Hit);
    Check("met UIT verandert er niets", Judge(false, Melee, v, now) == Verdict::Off && Judge(false, Natural, v, now) == Verdict::Hit);
    v.m_HitMs = now - 300;
    Check("de volgende slag telt weer", Judge(true, Melee, v, now) == Verdict::Hit);

    Check("verdediging gaat eraf, minstens een kwart", Damage(22, 8) == 14 && Damage(5, 30) == 1);
    return 0;
}
static_assert(Run() == 0);

int main() { return 0; }
