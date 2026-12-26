// c++ -std=c++23 tools/test_minigame_shield.cpp ; geen spel nodig. Een nagedane tas en Link, een stap per 0,4 s.
#include "../plugin/overlay/source/program/minigame_shield_rules.hpp"

#include <cstdio>

using namespace coop::minigame_shield;

static int s_Bad = 0;
static void Check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok" : "FOUT", what);
    s_Bad += !ok;
}

struct Bag {
    int m_Others = 0, m_Slots = 4;
    bool m_Ours = false, m_Held = false, m_OtherHeld = false;
    bool m_GiveFails = false, m_EquipFails = false, m_ClearFails = false, m_Guarded = true, m_Menu = false, m_Ground = true;
    int m_Given = 0, m_Cleared = 0, m_Late = 0;
    std::uint64_t m_Ready = 0;     // 0 : niet klaar geworden
    Steps m_Steps;

    void Run(std::uint64_t ms = 60000) {
        m_Ready = 0;
        for (std::uint64_t t = 400; t <= ms; t += 400) {
            Look l;
            l.m_Have = m_Ours, l.m_Held = m_Held, l.m_Other = m_OtherHeld, l.m_Spare = m_Others > 0;
            l.m_Room = m_Others + m_Ours < m_Slots;
            l.m_Guarded = m_Guarded, l.m_Menu = m_Menu, l.m_Ground = m_Ground, l.m_Waited = t;
            switch (m_Steps.Next(l, t + 100000)) {
                case Act::Ready: m_Ready = t; return;
                case Act::Late: m_Ready = t; m_Late++; return;
                case Act::Clear: m_Cleared++; if (!m_ClearFails) m_Others--; break;
                case Act::Give: m_Given++; if (!m_GiveFails) m_Ours = true; break;
                case Act::Equip: if (!m_EquipFails) { m_Held = true; m_OtherHeld = false; } break;
                case Act::EquipOther: m_OtherHeld = true; break;
                default: break;
            }
        }
    }
};

int main() {
    { Bag b; b.Run(); Check(b.m_Held && b.m_Given == 1 && b.m_Cleared == 0 && b.m_Ready <= 2000, "lege tas : een schild gegeven en om"); }
    { Bag b; b.m_Others = 2; b.m_OtherHeld = true; b.Run(); Check(b.m_Held && b.m_Given == 1, "zijn eigen schild om : toch het snelle, voor iedereen gelijk"); }
    { Bag b; b.m_Others = 4; b.m_OtherHeld = true; b.Run(); Check(b.m_Held && b.m_Cleared == 1 && b.m_Others == 3, "volle tas : precies een schild opzij"); }
    { Bag b; b.m_Ours = b.m_Held = true; b.Run(); Check(b.m_Ready == 400 && b.m_Given == 0, "volgende ronde : al om, meteen klaar"); }
    { Bag b; b.m_Guarded = false; b.m_Others = 4; b.Run(); Check(b.m_Ready == 0 && b.m_Given == 0 && b.m_Cleared == 0, "save niet vastgelegd : nooit aan de tas, ook niet na de grens"); }
    { Bag b; b.m_GiveFails = true; b.m_Others = 2; b.m_OtherHeld = true; b.Run(); Check(b.m_Given == MaxGiven && b.m_Late == 0 && b.m_Ready > BagMs, "geven lukt niet : twee keer proberen, dan met zijn eigen"); }
    { Bag b; b.m_GiveFails = true; b.m_Others = 1; b.Run(); Check(b.m_OtherHeld && b.m_Ready != 0 && b.m_Late == 0, "en zijn eigen gaat vanzelf om"); }
    { Bag b; b.m_ClearFails = true; b.m_Others = 4; b.m_OtherHeld = true; b.Run(); Check(b.m_Cleared == MaxCleared && b.m_Given == 0 && b.m_Ready != 0, "plek maken lukt niet : met zijn eigen"); }
    { Bag b; b.m_EquipFails = true; b.Run(); Check(b.m_Late == 1 && b.m_Ready == LimitMs + (400 - LimitMs % 400) % 400, "omdoen lukt niet : na 45 s wacht niemand meer"); }
    { Bag b; b.m_GiveFails = true; b.Run(); Check(b.m_Late == 1, "helemaal geen schild : ook dan houdt het wachten op"); }
    { Bag b; b.m_Menu = true; b.Run(20000); Check(b.m_Given == 0 && b.m_Ready == 0, "menu open : van de tas afblijven"); b.m_Menu = false; b.Run(); Check(b.m_Held, "menu dicht : verder"); }
    { Bag b; b.m_Ground = false; b.Run(20000); Check(b.m_Given == 1 && !b.m_Held, "in de lucht : nog niet omdoen"); b.m_Ground = true; b.Run(); Check(b.m_Held && b.m_Given == 1, "geland : om, niet nog een gegeven"); }
    Check(Ours(true, 0, Life) && !Ours(true, 0, 2600) && !Ours(true, 0x80, Life) && !Ours(false, 0, Life), "zijn eigen Dageraadschild (minder heel, of met bonus) telt niet als het onze");
    std::printf("%s : %d fout\n", s_Bad == 0 ? "ALLES GOED" : "NIET GOED", s_Bad);
    return s_Bad != 0;
}
